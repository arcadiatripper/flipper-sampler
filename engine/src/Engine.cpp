// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Engine.h"
#include "flipper/Interp.h"
#include "flipper/Machine.h"
#include "flipper/Published.h"
#include "flipper/Render.h"
#include "flipper/Scratch.h"

#include "SignalsmithStretcher.h"
#include "Grain.h"

#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <numbers>
#include <thread>

namespace flipper
{
namespace
{
constexpr int chunk = 256;             // voices render at most this many frames at a time
constexpr double fadeSeconds = 0.005;  // retrigger choke and engine switches
// the shortest fade in, fade out on a release, and fade where a body runs out: a fade knob at 0 is 0.1 ms, so an edge
// is a ramp of a few samples, not a step (레네 2026-10-15: fades 0 by default, "0.1 ms is practical too")
constexpr double edgeSeconds = 0.0001;
int64_t edgeFrames (double sr) { return std::max<int64_t> (1, (int64_t) std::llround (edgeSeconds * sr)); }
constexpr auto bakeSettle = std::chrono::milliseconds (150);

struct BakeKey
{
    uint64_t sourceId = 0;
    int64_t start = 0, end = 0;
    double speed = 1.0, semis = 0.0;
    uint64_t hitsHash = 0;  // drum switch: where the bake is cut (slice starts and ends; the attack is kept at each)
    uint8_t needed = 0;  // 0 = nothing to bake (the slice does not stretch, shares the range's bake, or is too long)
    uint8_t reverse = 0, loop = 0, drums = 0, backend = 0, context = 1;
    uint8_t machine = 0;  // machine::Kind: a bake of the time only (speed / p, 0 st) kept as the machine keeps it (Machine.h)
    uint8_t clarity = 0;  // purple: machine::Clarity, the rate it keeps the bake at
    uint8_t record = 0;   // machine::RecordSpeed: the pitch its read gives back (Renderer::record)
    double up = 1.0;      // the record speed's factor the bake is recorded at (keyFor)
    bool operator== (const BakeKey&) const = default;
    // the same sound, whichever engine baked it (a quick Signalsmith bake stands in until R3 is done), whatever
    // slice starts the drum switch kept (a marker moved: the old bake plays until the new one is ready) and at
    // whichever clarity and record speed the machine keeps it (the old one plays, at its own pitch, until the new one
    // is ready)
    bool sameSound (const BakeKey& o) const
    {
        BakeKey a = *this;
        a.backend = o.backend;
        a.hitsHash = o.hitsHash;
        a.clarity = o.clarity;
        a.record = o.record;
        a.up = o.up;
        return a == o;
    }
};

// (0.7.0 sweep) the bytes every engine in the process holds in bakes, and reserves for the ones being made
std::atomic<int64_t>& heldBakeBytes()
{
    static std::atomic<int64_t> held { 0 };
    return held;
}
std::atomic<int64_t> totalBakeLimit { Engine::totalBakeByteLimit };

// (0.7.1) the bakes of every engine in the process (8 flippers with their kits had 60 bakers on every core at once:
// the host's own threads waited): at most half the cores' worth at a time, the others wait their turn
struct BakeGate
{
    std::mutex m;
    int busy = 0, most = 0;              // (tests: the most at once)
    int firstWaiting = 0;                // (0.7.1) bakers with a note waiting for its bake: they go before the others
    std::atomic<bool> firstOn { true };  // (tests: off, every baker in turn)
    std::atomic<int64_t> rounds { 0 };   // (tests: every baker's looks, idle ones too)
    static int limit()
    {
        static const int n = std::max (1, (int) std::thread::hardware_concurrency() / 2);
        return n;
    }
    bool tryEnter (bool first)
    {
        std::lock_guard lk (m);
        if (busy >= limit() || (! first && firstWaiting > 0))
            return false;
        ++busy;
        most = std::max (most, busy);
        return true;
    }
    void leave()
    {
        std::lock_guard lk (m);
        --busy;
    }
    void waiting (bool first, int d)
    {
        if (! first)
            return;
        std::lock_guard lk (m);
        firstWaiting += d;
    }
};
BakeGate& bakeGate()
{
    static BakeGate g;
    return g;
}

struct Baked
{
    BakeKey key;
    Audio audio;              // clean and purple
    machine::Recording rec;   // black and grey: the stretched sound as the machine recorded it
    double scale = 1.0;  // audio frames (ticks) per frame of the stretched sound (a machine's bake is at its rate)
    int64_t frames = 0;  // the stretched sound's length at the engine's rate
    int64_t bytes = 0;   // (0.7.0 sweep) what it holds, counted in heldBakeBytes while it lives
    void hold()
    {
        bytes = (int64_t) sizeof (float) * audio.channels() * audio.frames()
                + (int64_t) sizeof (int32_t) * (int64_t) (rec.adc[0].size() + rec.adc[1].size());
        heldBakeBytes().fetch_add (bytes);
    }
    ~Baked() { heldBakeBytes().fetch_sub (bytes); }
};

// (0.7.0) the bus a black output rings on: bright 0, dark 1 (grey 2, purple 3), less bright 4, less dark 5; -1: none
static int blackBus (machine::Filter f)
{
    switch (f)
    {
        case machine::Filter::bright: return 0;
        case machine::Filter::dark: return 1;
        case machine::Filter::lessBright: return 4;
        case machine::Filter::lessDark: return 5;
        case machine::Filter::none: case machine::Filter::moving: break;
    }
    return -1;
}

// the machines' output stages at the engine's rate, shared by the voices (each keeps its own state)
struct MachineOuts
{
    std::array<machine::Output, 5> black;       // black's outputs: none (7-8), bright (6), dark (3); (0.7.0) less bright (5), less dark (4)
    machine::Moving moving;                     // black's moving filter (outputs 1-2)
    machine::Output grey;                       // grey's LC lowpass and de-emphasis
    machine::Output purple;                     // purple's board: the pre-amplifier's lowpass
    machine::Output cyan;                       // cyan (e16): ES5506 44.64 kHz DAC reconstruction lowpass
    void prepare (double sr)
    {
        machine::grey::stored();  // its table built here, not on the audio thread
        black[0].prepare (sr, machine::blackRate, machine::Output::Shape::none);
        black[1].prepare (sr, machine::blackRate, machine::Output::Shape::out6);
        black[2].prepare (sr, machine::blackRate, machine::Output::Shape::out3);
        black[3].prepare (sr, machine::blackRate, machine::Output::Shape::out5);
        black[4].prepare (sr, machine::blackRate, machine::Output::Shape::out4);
        moving.prepare (sr, machine::blackRate);
        grey.prepare (sr, machine::greyRate, machine::Output::Shape::grey);
        purple.prepare (sr, machine::purpleRate, machine::Output::Shape::purple);
        cyan.prepare (sr, machine::cyanRate, machine::Output::Shape::cyan);
    }
    // the output a machine's ticks go through (black: by its filter, moving's steps at its own rate aside)
    const machine::Output& of (machine::Kind kind, machine::Filter filter) const
    {
        if (kind == machine::Kind::grey)
            return grey;
        if (kind == machine::Kind::purple)
            return purple;
        if (kind == machine::Kind::cyan)
            return cyan;
        switch (filter)
        {
            case machine::Filter::bright: return black[1];
            case machine::Filter::dark: return black[2];
            case machine::Filter::lessBright: return black[3];
            case machine::Filter::lessDark: return black[4];
            case machine::Filter::none: case machine::Filter::moving: break;
        }
        return black[0];
    }
};

// the rate a machine reads at to make a pitch (its bake holds the time only)
double pitchRate (double semis, bool melody = false)
{
    const double limit = melody ? interp::maxRate : maxRatio;
    return interp::clampRate (std::min (std::exp2 (semis / 12.0), limit));
}

// purple / cyan clarity from the rate its copy keeps the sample at
machine::Clarity clarityOfRate (machine::Kind kind, double keptRate)
{
    if (kind == machine::Kind::cyan)
        return keptRate >= 37000.0 ? machine::Clarity::clear
             : keptRate >= 26000.0 ? machine::Clarity::normal
             : keptRate >= 16000.0 ? machine::Clarity::muffled
                                   : machine::Clarity::lofi;
    return keptRate >= 24000.0 ? machine::Clarity::clear : (keptRate >= 12000.0 ? machine::Clarity::normal : machine::Clarity::muffled);
}

// copy samples (ticks) a machine reads per tick at a rate p of the source (the slice's or the key's), its record speed
// given back (machine::readStep): black N / 128 and grey's phase step at the pitch plus speedBack, purple its 4.12 step
// Extend the phase increment for high melody notes while keeping the modeled recording and output stages.
double machineRead (machine::Kind kind, machine::RecordSpeed speed, double keptRate, double up, double p, bool melody)
{
    if (melody)
    {
        const double step = p * (keptRate / machine::rateOf (kind)) / up;
        if ((kind == machine::Kind::black && step > 4.0)
            || (kind == machine::Kind::purple && step > (double) machine::gauss::maxStep / 4096.0)
            || (kind == machine::Kind::cyan && step > (double) machine::cyan::maxStep / 2048.0))
            return step;
    }
    return machine::readStep (kind, speed, keptRate, up, p);
}

double machineRead (machine::Kind kind, machine::RecordSpeed speed, double keptRate, double p, bool melody = false)
{
    return machineRead (kind, speed, keptRate, machine::speedUp (kind, speed, clarityOfRate (kind, keptRate)), p, melody);
}

// A pad's region of the source, as a voice reads it.
struct Region
{
    const Audio* audio = nullptr;
    int64_t start = 0, n = 0;
    bool reverse = false, loop = false;
    // source frame of segment index j in [0, n)
    int64_t src (int64_t j) const { return reverse ? start + n - 1 - j : start + j; }
};

struct Ctx
{
    GrainSettings grain;
    bool sustainGrain = false;
    Region reg;
    PadParams params;
    Resolved res;
    const Baked* baked = nullptr;  // a bake that holds what the slice wants now
    int64_t bakedFrom = 0, bakedLen = 0;  // where the region sits in it (the range's bake holds many slices)
    bool context = true, declick = true, stagger = true;
    bool frozen = false;  // a note fading out on a part its slice no longer names: it keeps the way it plays
    // the machine (Machine.h): its copy of this source when the engine is one and the copy is ready
    const machine::Copy* copy = nullptr;
    const MachineOuts* outs = nullptr;
    machine::ModeBus* buses = nullptr;  // the fixed outputs' modes after the voices: bright, dark, grey
    machine::Settings mach;
    bool keys = false;
    bool machineOn = false;   // a machine plays (its bake, when there is one, is the machine's)
    // how black pitches this note: a pad's on the grid (machine), a melody note by the melody choice (machine::Melody;
    // Engine::setMelodyExact off puts them on the grid too)
    machine::Melody melody = machine::Melody::machine;
    bool bakeComing = false;  // the slice's slot asks for a bake (a stretched machine note bridges until it comes)
};

using Stretcher = SignalsmithStretcher;

class Voice
{
public:
    std::atomic<const Baked*> uses[2] { nullptr, nullptr };  // published for the baker's clean-up
    std::atomic<const machine::Copy*> usesCopy[2] { nullptr, nullptr };
    // what the voice plays (set by the engine with each note)
    int pad = 0, id = -1, slot = -1;  // id: the note that releases it; slot: its bake slot (-1 = none)
    double transpose = 0.0;
    double glideCur = 0.0, glideTarget = 0.0;
    bool gliding = false;
    uint64_t order = 0;  // start order (the oldest is taken over first)
    // the part the note started on (source frames) and the slice's settings as it last played them: a chop edit
    // or a new sample under a sounding note never moves it to another part (Impl::follow). Direction, fade in and
    // fade out stay as the note started; level and pitch follow the slice
    int64_t regStart = 0, regN = 0;
    PadParams params;
    Resolved res;
    bool orphan = false;  // its slice names another part now (or none): it fades out on its own
    bool keys = false;    // a keys-mode note: it moves to the slice that starts on its part (Impl::follow)
    double hitE0 = 0.0;   // black's moving filter: its envelope when the note hit (a new hit on the slice starts from there)

    void prepare (double sr, bool withStretcher)
    {
        sampleRate = sr;
        hasStretcher = withStretcher;
        if (withStretcher)
        {
            st.presetDefault (2, (float) sr);
            seekLen = st.blockSamples() + st.intervalSamples();
            inLatency = st.inputLatency();
            outLatency = st.outputLatency();
        }
        else
            seekLen = inLatency = outLatency = 0;
        const size_t inSize = (size_t) std::max (seekLen, (int) std::ceil (chunk * maxRatio) + 8) + 8;
        for (auto& b : in)
            b.assign (withStretcher ? inSize : 0, 0.0f);
        for (auto& b : body)
            b.assign ((size_t) chunk, 0.0f);
        for (auto& b : bufB)
            b.assign ((size_t) chunk, 0.0f);
        fadeLen = std::max (1, (int) (fadeSeconds * sr));
        // a chunk's ticks (the fastest machine at this rate) and a run-in's
        const size_t entries = (size_t) chunk * (size_t) (std::ceil (machine::greyRate / sr) + 1.0) + 512;
        for (auto& e : ent)
            e.assign (entries, {});
        entN = entAt = {};
        for (auto& b : rd.body)
            b.assign ((size_t) chunk, 0.0f);
        for (auto& e : rd.ent)
            e.assign (entries, {});
        rd = ReadChunk { std::move (rd.body), std::move (rd.ent) };
        staged = false;
        active = false;
    }

    bool isActive() const { return active; }
    bool isHeld() const { return active && held && ! releasing && chokeLeft < 0; }
    bool isChoking() const { return active && chokeLeft >= 0; }
    bool isReleasing() const { return active && releasing; }
    double position() const { return cur.segPos (*this); }

    // wait: chunks to play at the key before a live stretch starts (PrimeGate; 0 = at once)
    bool usesMelodyEnvelope = false;
    double sourceEndRelease = 0.0;

    void start (const Ctx& c, float velocity, int wait = 0)
    {
        active = true;
        bridgeLeft = wait;
        held = true;
        releasing = false;
        t = 0;
        relK = 0;
        chokeLeft = -1;
        gainVel = velocity;
        gainNow = gainTarget = c.params.gain;
        gainStep = 0.0;
        svfIc1[0] = svfIc1[1] = svfIc2[0] = svfIc2[1] = 0.0f;
        filterLast = 99.0f;
        updateFilter (c.params.filter);
        old.kind = Kind::none;
        xfade = 0;
        bodyLen = bodyRead = 0;
        bodyMade = 0;
        bodyEnded = false;
        rd.len = rd.read = 0;
        rd.ended = false;
        staged = false;
        machineBridgeOk = true;
        cur = make (c, 0.0, true);
        publish();
    }

    void noteOff (const Ctx& c)
    {
        if (! active || releasing || c.params.play == Play::oneShot)
            return;
        held = false;
        releasing = true;
        relLast = t > 0 ? heldEnv (c.params, t - 1) : 0.0;
        relK = 0;
        relLen = std::max (edgeFrames (sampleRate), (int64_t) (c.params.release * sampleRate));
    }

    void choke()
    {
        // (0.7.0 loudness) a voice cut younger than the fade goes as fast as it came: a chord's notes in mono (or a
        // choke group hit at once) each faded over 5 ms from full and played together, +5 dB for two, +23 for 16;
        // one started on this very frame never sounds
        if (active && chokeLeft < 0)
        {
            chokeLeft = (int) std::min<int64_t> (fadeLen, t + relK);
            chokeLen = std::max (1, chokeLeft);
            if (chokeLeft <= 0)
            {
                chokeLeft = -1;
                active = false;
                cur.kind = old.kind = Kind::none;
                publish();
            }
        }
    }

    void kill()
    {
        active = false;
        cur.kind = old.kind = Kind::none;
        publish();
    }

    // adds n frames into left / right. The body (the sound before the envelope) is made in fixed chunks counted
    // from the trigger, so the output does not depend on the host's block size; the envelope, note-off and
    // fades are applied per sample. A level change while the note sounds ramps over 5 ms (a step would click).
    void render (const Ctx& c, float* left, float* right, int n)
    {
        if (c.params.gain != gainTarget)
        {
            gainTarget = c.params.gain;
            gainStep = (gainTarget - gainNow) / (double) fadeLen;
        }
        if (c.params.filter != filterLast)
            updateFilter (c.params.filter);
        for (int i = 0; i < n && active;)
        {
            if (rd.read >= rd.len)
            {
                if (rd.ended)
                {
                    kill();
                    return;
                }
                if (! staged)
                    generate (c);
                promote();
                if (rd.len == 0)
                {
                    kill();
                    return;
                }
            }
            // (0.6.4) the next chunk is made `lead` frames before this one runs out (each voice its own: 0, 64, 128
            // or 192), so voices that started together do not all make theirs in the same short host block
            int m = std::min (n - i, rd.len - rd.read);
            if (! staged && ! rd.ended && lead > 0)
            {
                const int at = rd.len - lead;
                if (rd.read >= at)
                    generate (c);
                else
                    m = std::min (m, at - rd.read);
            }
            for (int k = 0; k < m; ++k, ++i, ++rd.read)
            {
                double env;
                if (! releasing)
                    env = heldEnv (c.params, t++);
                else
                {
                    ++relK;
                    env = relK >= relLen ? 0.0 : relLast * (1.0 - (double) relK / (double) relLen);
                    if (relK >= relLen)
                        active = false;
                }
                if (gainNow != gainTarget)
                {
                    gainNow += gainStep;
                    if ((gainStep > 0.0 && gainNow >= gainTarget) || (gainStep < 0.0 && gainNow <= gainTarget) || gainStep == 0.0)
                        gainNow = gainTarget;
                }
                double g = env * gainNow * gainVel;
                if (chokeLeft >= 0)
                {
                    g *= (double) chokeLeft / (double) chokeLen;
                    if (--chokeLeft <= 0)
                        active = false;
                }
                if (rd.declickOn)
                    g *= std::clamp ((rd.remaining - (double) rd.read) / (double) rd.endFade, 0.0, 1.0);
                if (rd.entAt[0] < rd.entN[0] || rd.entAt[1] < rd.entN[1])
                    toBuses (c, i, g);
                float sL = (float) ((double) rd.body[0][(size_t) rd.read] * g);
                float sR = (float) ((double) rd.body[1][(size_t) rd.read] * g);
                if (filterActive)
                {
                    // Cytomic / TPT 12 dB/oct State-Variable Filter (zero alloc, zero denormals, per-voice stereo)
                    const float v3L = sL - svfIc2[0];
                    const float v1L = svfA1 * svfIc1[0] + svfA2 * v3L;
                    const float v2L = svfIc2[0] + svfA2 * svfIc1[0] + svfA3 * v3L;
                    svfIc1[0] = 2.0f * v1L - svfIc1[0];
                    svfIc2[0] = 2.0f * v2L - svfIc2[0];
                    const float v3R = sR - svfIc2[1];
                    const float v1R = svfA1 * svfIc1[1] + svfA2 * v3R;
                    const float v2R = svfIc2[1] + svfA2 * svfIc1[1] + svfA3 * v3R;
                    svfIc1[1] = 2.0f * v1R - svfIc1[1];
                    svfIc2[1] = 2.0f * v2R - svfIc2[1];
                    sL = filterHp ? (sL - svfK * v1L - v2L) : v2L;
                    sR = filterHp ? (sR - svfK * v1R - v2R) : v2R;
                }
                left[i] += sL;
                right[i] += sR;
                if (! active)
                {
                    kill();
                    return;
                }
            }
        }
    }

private:
    // the body frame's steps and pulses to their outputs' buses at the voice's level (frame i of the bus's window)
    void toBuses (const Ctx& c, int i, double g)
    {
        for (int l = 0; l < 2; ++l)
            while (rd.entAt[(size_t) l] < rd.entN[(size_t) l] && rd.ent[(size_t) l][(size_t) rd.entAt[(size_t) l]].at <= rd.read)
            {
                const Entry& e = rd.ent[(size_t) l][(size_t) rd.entAt[(size_t) l]++];
                if (c.buses != nullptr)
                    c.buses[e.bus].add (i, e.a * g, e.b * g, e.d);
            }
    }

    // how fast a waiting stretched note reads its slice: at its key (runRepitch clamps the rate the same way)
    static double bridgeRate (const Ctx& c) { return pitchRate (c.res.semis, c.keys); }

    // stretch mode through a machine: its bake when there is one, its bridge while the bake comes (the copy at the
    // key's pitch; when its read runs out first, the stretcher plays the rest clean), clean when no bake will come
    // (a slice too long to bake, no note slot free)
    static bool machineStretch (const Ctx& c)
    {
        return c.machineOn && c.res.path == Resolved::Path::stretch && (c.baked == nullptr || c.baked->key.machine != 0);
    }
    bool machineBridges (const Ctx& c) const
    {
        return machineStretch (c) && c.baked == nullptr && c.bakeComing && c.copy != nullptr && machineBridgeOk;
    }
    bool wantsMachine (const Ctx& c) const { return machineStretch (c) && (c.baked != nullptr || machineBridges (c)); }

    // bridge: a stretched note waiting for its turn to start the stretcher (PrimeGate) plays at its key the way
    // repitch does, while timePos keeps where the stretched sound would be; it hands over with a crossfade
    // machine: the repitch path through an old machine's copy (Machine.h)
    enum class Kind : uint8_t { none, repitch, baked, live, bridge, machine, grain };
    // machine: what it reads. copy: the machine's copy of the sample at the slice's rate (repitch). bridge: the copy
    // at the key's pitch while the stretched time runs on (timePos). bake: the time-only bake at the key's pitch
    enum class Feed : uint8_t { copy, bridge, bake };
    struct Renderer
    {
        grain::State cloud;
        Kind kind = Kind::none;
        double pos = 0.0;  // repitch, bridge, machine: segment position of the next frame
        double timePos = 0.0;  // bridge: where the stretched sound is
        int64_t idx = 0;   // baked: next frame, from the region's start in the bake
        int64_t from = 0, len = 0;  // baked: the region in the bake
        const Baked* baked = nullptr;
        bool ended = false;
        // machine: tick j of the read sits j * fpt frames after the renderer's frame 0
        int64_t frame = 0, made = 0, endTick = -1;  // made: the next tick to read; endTick: the first past the end
        double q = 0.0, rate = 1.0, fpt = 1.0, ticks = 0.0;  // q: read position of tick `made` (ticks into the part)
        uint64_t serial = 0;
        Feed feed = Feed::copy;
        machine::Kind machine = machine::Kind::clean;  // the machine it plays (its copy's or its bake's)
        machine::RecordSpeed record = machine::RecordSpeed::normal;  // the speed its copy or bake was recorded at
        const machine::Copy* copy = nullptr;  // its own (it fades out on it when the engine takes another)
        const Audio* src = nullptr;           // purple: what it reads (the copy's audio or the bake's), at its store rate
        const machine::Recording* rec = nullptr;  // black, grey: what the machine recorded (the copy's or the bake's)
        int64_t first = 0;                    // the region's first frame (tick) in it (purple: its block's first, or
                                              // backwards the block's last)
        int64_t count = 0;                    // black, grey: ticks of the part
        double segPerFrame = 1.0;             // segment frames (of the slice's part) per frame of it
        int64_t at = 0;  // the note's time (body frames since the trigger) at its first frame: the moving filter's
        // black: the address counter's step N (q moves N / 128 a tick; 0: an exact note, q moves rate, a 20-bit
        // fraction); grey: the 16-bit phase of tick `made` and its step; purple: the voice's 4.12 position of tick
        // `made` (from `first`) and its pitch step
        int step = 128;
        double up = 1.0;  // the factor its copy or bake was recorded at (the record speed's)
        int64_t ph = 0, inc = 65536;
        machine::cyan::VoiceFilter cyanF;  // cyan (e16): per-voice 4-pole K1/K2 digital filter state
        // purple: the first tick that sounds (the ones before it are the key-on's; none for a renderer that carries a
        // sounding note on), where `first` is before the region's own first frame (ticks), a one-shot's end position
        // (purple::endPosition) and a loop's length (4.12)
        int64_t sound = std::numeric_limits<int64_t>::min(), endPos = 0, loopLen = 1;
        double shift = 0.0;
        machine::Filter filter = machine::Filter::none;  // black: the output it plays through
        int tail = 0;                                     // frames the output rings on after the last tick
        machine::Moving::State out;                       // the DAC and the analog stage (out.steps: the fixed outputs)

        bool circuit() const { return machine != machine::Kind::clean; }
        double segPos (const Voice& v) const
        {
            switch (kind)
            {
                case Kind::grain:
                case Kind::repitch: return pos;
                case Kind::baked: return (double) idx * baked->key.speed;
                case Kind::live: return v.liveSeg;
                case Kind::bridge: return timePos;
                case Kind::machine: return feed == Feed::bridge ? timePos : pos;
                default: return 0.0;
            }
        }
        // output frames until the body ends (huge for loops)
        double remaining (const Voice& v, const Ctx& c) const
        {
            if (c.reg.loop)
                return 1e18;
            switch (kind)
            {
                case Kind::grain: return c.sustainGrain ? 1e18 : (double) (c.reg.n - frame);
                case Kind::repitch: return std::floor (((double) c.reg.n - 1.0 - pos) / c.res.ratio) + 1.0;
                case Kind::baked: return (double) (len - idx);
                case Kind::live: return std::ceil (((double) c.reg.n - v.liveSeg) / c.res.ratio);
                case Kind::bridge:  // the sooner of its time running out and its pitched read running out
                    return std::min (std::ceil (((double) c.reg.n - timePos) / c.res.ratio),
                                     std::floor (((double) c.reg.n - 1.0 - pos) / bridgeRate (c)) + 1.0);
                case Kind::machine:
                {
                    // the tick where the read passes the end (purple: where it falls silent), then the output's ring-out
                    double end = (double) endTick;
                    if (endTick < 0)
                        switch (machine)
                        {
                            case machine::Kind::black: end = (double) made + std::max (0.0, std::floor (((double) count - q) / rate)); break;
                            case machine::Kind::grey:
                                end = (double) made + std::max (0.0, std::floor ((double) ((count << 16) - ph) / (double) inc));
                                break;
                            case machine::Kind::cyan:
                                end = (double) made + std::max (0.0, std::floor ((double) ((count << 11) - ph) / (double) std::max<int64_t> (1, inc)));
                                break;
                            default:
                                end = (double) made + (sound > made ? (double) (sound - made) : 0.0)  // (no key-on: INT64_MIN)
                                      + std::max (0.0, std::ceil ((double) (endPos - ph) / (double) std::max<int64_t> (1, inc))) + 2.0;
                                break;
                        }
                    const double left = std::max (0.0, std::ceil (end * fpt + tail - (double) frame));
                    return feed == Feed::bridge ? std::min (left, std::ceil (((double) c.reg.n - timePos) / c.res.ratio)) : left;
                }
                default: return 0.0;
            }
        }
    };

    Renderer make (const Ctx& c, double segPos, bool allowBaked)
    {
        Renderer r;
        if (c.res.path == Resolved::Path::grain)
        {
            r.kind = Kind::grain;
            r.frame = (int64_t) std::clamp (segPos, 0.0, (double) (c.reg.n - 1));
            r.cloud.seed ^= (uint32_t) c.reg.start;
            if (c.copy != nullptr)
            {
                r.copy = c.copy;
                r.machine = c.copy->kind;
                r.filter = r.machine == machine::Kind::black ? c.mach.filter : machine::Filter::none;
                if (r.filter == machine::Filter::moving)
                    r.out.reset (hitE0, (double) bodyMade, 0, 0, c.outs->moving);
            }
        }
        else if (c.res.path == Resolved::Path::repitch && c.copy != nullptr)
            startMachine (r, c, segPos, Feed::copy);
        else if (c.res.path == Resolved::Path::repitch)
        {
            r.kind = Kind::repitch;
            r.pos = segPos;
        }
        else if (machineStretch (c) && c.baked != nullptr)
            startMachine (r, c, segPos, Feed::bake);  // (a machine's bake, never read clean)
        else if (machineBridges (c))
            startMachine (r, c, segPos, Feed::bridge);
        else if (allowBaked && c.baked != nullptr)
        {
            r.kind = Kind::baked;
            r.baked = c.baked;
            r.from = c.bakedFrom;
            r.len = c.bakedLen;
            r.idx = (int64_t) std::llround (segPos / c.baked->key.speed);
        }
        else if (bridgeLeft > 0)
        {
            r.kind = Kind::bridge;
            r.pos = r.timePos = segPos;
        }
        else if (! hasStretcher)
        {
            r.kind = Kind::repitch;  // (0.7.1: a repitch-only engine never gets here; were it to, no stretcher to touch)
            r.pos = segPos;
        }
        else
        {
            r.kind = Kind::live;
            startLive (c, segPos);
        }
        return r;
    }

    void switchTo (const Ctx& c, bool allowBaked)
    {
        const double p = cur.segPos (*this);
        const bool toLive = c.res.path == Resolved::Path::stretch && ! (allowBaked && c.baked != nullptr) && ! wantsMachine (c);
        if (toLive && cur.kind == Kind::live)
            return;  // the stretcher follows the knobs by itself
        if (old.kind != Kind::none)
            dropOld();  // one fade at a time (and one stretcher per voice)
        old = cur;
        cur = make (c, p, allowBaked);
        xfade = fadeLen;
        publish();
    }

    void transitions (const Ctx& c)
    {
        const bool wantStretch = c.res.path == Resolved::Path::stretch;
        if (c.res.path == Resolved::Path::grain || cur.kind == Kind::grain)
        {
            if ((cur.kind == Kind::grain) != (c.res.path == Resolved::Path::grain))
                switchTo (c, true);
            else if (cur.copy != c.copy || (cur.machine == machine::Kind::black && cur.filter != c.mach.filter))
            {
                // Keep the one-shot clock and the sweep through cache arrival / engine changes.
                // Do not carry read offsets between copies recorded at different sample rates.
                switchTo (c, true);
                cur.frame = old.frame;
                cur.cloud.scanPhase = old.cloud.scanPhase;
                cur.cloud.seed = old.cloud.seed;
            }
            liveWrapped = bakedWrapped = false;
            return;
        }
        switch (cur.kind)
        {
            case Kind::repitch:
                if (wantStretch || c.copy != nullptr)
                    switchTo (c, false);  // to stretch, or to the machine (picked, or its copy just came)
                break;
            case Kind::machine:
                if (cur.machine == machine::Kind::black && cur.filter != c.mach.filter && c.mach.kind == machine::Kind::black)
                    switchTo (c, cur.feed != Feed::copy);  // black's output: another filter, crossfaded
                else if (cur.feed == Feed::copy)
                {
                    if (wantStretch || c.copy == nullptr || c.copy->serial != cur.serial)
                        switchTo (c, false);  // to stretch, back to clean, or a new copy (another machine or sample)
                }
                else if (cur.feed == Feed::bake)
                {
                    if (! machineStretch (c) || c.baked == nullptr)
                        switchTo (c, false);  // repitch, clean, or the settings moved away from the bake
                    else if (c.baked != cur.baked && c.reg.loop && bakedWrapped)
                        switchTo (c, true);   // a better bake of the same sound: take it at the loop's seam
                }
                else
                {
                    // the bridge: its read at the key's pitch runs out before the stretched time does (a short slice
                    // pitched up): the stretcher plays the rest, clean
                    if (! c.reg.loop && cur.pos + (double) (chunk + fadeLen) * bridgeRate (c) > (double) c.reg.n - 1.0)
                        machineBridgeOk = false;
                    if (! wantsMachine (c) || c.baked != nullptr || c.copy->serial != cur.serial)
                        switchTo (c, true);  // its bake came, the machine or the mode changed, or a new copy
                }
                break;
            case Kind::live:
                if (! wantStretch)
                    switchTo (c, false);
                else if (wantsMachine (c))
                    switchTo (c, true);  // the machine was picked, or its copy came
                else if (c.baked != nullptr && c.reg.loop && liveWrapped)
                    switchTo (c, true);  // a held loop takes the bake at its seam
                break;
            case Kind::baked:
                if (! wantStretch || c.baked == nullptr || wantsMachine (c))
                    switchTo (c, false);  // the settings moved away from the bake (follow them live), or the machine
                else if (c.baked != cur.baked && c.reg.loop && bakedWrapped)
                    switchTo (c, true);   // a better bake of the same sound: take it at the loop's seam
                break;
            case Kind::bridge:
                // its turn, its bake, no stretch any more, or a slice that ends: the read at the key's pitch runs out
                // of it before the stretched time does (a short slice pitched up), and waiting one more chunk would
                // leave too little of it for the crossfade
                if (! wantStretch || c.baked != nullptr || bridgeLeft <= 0 || wantsMachine (c)
                    || (! c.reg.loop && cur.pos + (double) (chunk + fadeLen) * bridgeRate (c) > (double) c.reg.n - 1.0))
                {
                    bridgeLeft = 0;
                    switchTo (c, true);
                }
                break;
            default: break;
        }
        liveWrapped = bakedWrapped = false;
    }

    void dropOld()
    {
        old.kind = Kind::none;
        xfade = 0;
        publish();
    }

    void publish()
    {
        const auto bakeOf = [] (const Renderer& r) -> const Baked* {
            return r.kind == Kind::baked || (r.kind == Kind::machine && r.feed == Feed::bake) ? r.baked : nullptr;
        };
        const auto copyOf = [] (const Renderer& r) -> const machine::Copy* {
            return (r.kind == Kind::machine || r.kind == Kind::grain) && r.feed != Feed::bake ? r.copy : nullptr;
        };
        // cleanUp reads [0] then [1]. Publish the fading reader first so a pointer
        // moving from cur to old never disappears between those two loads.
        uses[1].store (bakeOf (old));
        uses[0].store (bakeOf (cur));
        usesCopy[1].store (copyOf (old));
        usesCopy[0].store (copyOf (cur));
    }

    static double heldEnvImpl (const PadParams& p, double sr, int64_t t)
    {
        const int64_t a = std::max (edgeFrames (sr), (int64_t) (p.attack * sr));
        const int64_t d = (int64_t) (p.decay * sr);
        if (t < a)
            return (double) t / (double) a;
        if (t < a + d)
            return 1.0 - (1.0 - p.sustain) * (double) (t - a) / (double) std::max<int64_t> (d, 1);
        return p.sustain;
    }
    double heldEnv (const PadParams& p, int64_t time) const { return heldEnvImpl (p, sampleRate, time); }

    void generate (const Ctx& c)
    {
        entN = entAt = {};
        entList = 0;
        entBase = 0;
        if (c.frozen)
            liveWrapped = bakedWrapped = false;  // the last 5 ms: no new renderer (and no live start)
        else
            transitions (c);
        bodyRemaining = cur.remaining (*this, c);
        declickOn = c.declick && ! c.reg.loop && bodyRemaining < 1e17;
        // where the body runs out (a slice at the next marker, the range at its end): the release
        endFade = (int) std::max (edgeFrames (sampleRate), (int64_t) (sourceEndRelease * sampleRate));
        const int got = run (cur, c, body, chunk);
        if (cur.kind == Kind::bridge && bridgeLeft > 0)
            --bridgeLeft;
        int len = got;
        if (xfade > 0)
        {
            entList = 1;
            const int gotOld = run (old, c, bufB, chunk);
            entList = 0;
            len = std::max (got, gotOld);
            int faded = 0;
            for (int i = 0; i < chunk; ++i)
            {
                if (xfade <= 0)
                    break;
                const double x = (double) xfade / (double) fadeLen;  // 1 -> 0 over the fade
                const double inGain = 0.5 - 0.5 * std::cos (std::numbers::pi * (1.0 - x));
                for (int ch = 0; ch < 2; ++ch)
                    body[(size_t) ch][(size_t) i] = (float) ((double) body[(size_t) ch][(size_t) i] * inGain
                                                             + (double) bufB[(size_t) ch][(size_t) i] * (1.0 - inGain));
                fadeIn[(size_t) i] = inGain;
                faded = i + 1;
                if (--xfade == 0)
                    dropOld();
            }
            // the steps and pulses for the buses the same way (the old renderer's end with its fade)
            for (int j = 0; j < entN[0]; ++j)
                if (Entry& e = ent[0][(size_t) j]; e.at < faded)
                {
                    e.a *= fadeIn[(size_t) e.at];
                    e.b *= fadeIn[(size_t) e.at];
                }
            int kept = 0;
            for (int j = 0; j < entN[1]; ++j)
            {
                Entry e = ent[1][(size_t) j];
                if (e.at < faded)
                {
                    e.a *= 1.0 - fadeIn[(size_t) e.at];
                    e.b *= 1.0 - fadeIn[(size_t) e.at];
                }
                else if (xfade == 0)
                    continue;
                ent[1][(size_t) kept++] = e;
            }
            entN[1] = kept;
        }
        bodyLen = len;
        bodyMade += chunk;
        bodyRead = 0;
        bodyEnded = len < chunk;
        staged = true;
    }

    // (0.6.4) the chunk just made becomes the one the voice plays (its buffers swapped, nothing copied)
    void promote()
    {
        std::swap (rd.body, body);
        std::swap (rd.ent, ent);
        rd.entN = entN;
        rd.entAt = {};
        rd.len = bodyLen;
        rd.read = 0;
        rd.ended = bodyEnded;
        rd.declickOn = declickOn;
        rd.remaining = bodyRemaining;
        rd.endFade = endFade;
        staged = false;
    }

    // --- the three ways to play --------------------------------------------------------------------------

    int run (Renderer& r, const Ctx& c, std::array<std::vector<float>, 2>& out, int n)
    {
        switch (r.kind)
        {
            case Kind::grain: return runGrain (r, c, out, n);
            case Kind::repitch: return runRepitch (r, c, out, n, c.res.ratio);
            case Kind::baked: return runBaked (r, c, out, n);
            case Kind::live: return runLive (c, out, n);
            case Kind::bridge: return runBridge (r, c, out, n);
            case Kind::machine: return runMachine (r, c, out, n);
            default:
                for (auto& b : out)
                    std::fill (b.begin(), b.begin() + n, 0.0f);
                return 0;
        }
    }

    template <machine::Kind K>
    void vintageGrain (Renderer& r, const Ctx& c, float* left, float* right, int n)
    {
        const auto& cp = *r.copy;
        const auto& g = c.reg;
        const auto slice = grain::Slice::mapped (cp, g.start, g.n, g.reverse);
        if (slice.length <= 0)
        {
            std::fill_n (left, n, 0.0f);
            std::fill_n (right, n, 0.0f);
            return;
        }
        const auto& fixed = c.outs->of (K, r.filter);
        const bool moving = r.filter == machine::Filter::moving;
        const double fpt = moving ? c.outs->moving.steps().framesPerTick() / c.outs->moving.factor() : fixed.framesPerTick();
        // Trigger lifetime and displayed position stay in source frames. Only
        // the grains and output circuit advance on this machine's clock.
        double position = r.pos * cp.scale;
        grain::render (r.cloud, c.grain, c.res.semis, position, (double) (slice.length - 1),
                       sampleRate / fpt, cp.scale * fpt, grain::reader<K> (cp, slice, c.mach.drive), [&] (auto tick) {
            auto read = [&] (int64_t j, double& l, double& h) {
                tick (j, l, h);
                if constexpr (K == machine::Kind::cyan) r.cyanF.process (c.mach.cyanFilter, l, h);
            };
            if (moving)
                c.outs->moving.run (r.out, read, left, right, n);
            else
                fixed.run (r.out.steps, read, left, right, n);
        });
        r.pos = std::clamp (position / cp.scale, 0.0, (double) (g.n - 1));
    }

    int runGrain (Renderer& r, const Ctx& c, std::array<std::vector<float>, 2>& out, int n)
    {
        const auto& g = c.reg;
        const int count = c.sustainGrain ? n : (int) std::clamp<int64_t> (g.n - r.frame, 0, n);
        auto* l = out[0].data();
        auto* h = out[1].data();
        using M = machine::Kind;
        switch (r.machine)
        {
            case M::black: vintageGrain<M::black> (r, c, l, h, count); break;
            case M::grey: vintageGrain<M::grey> (r, c, l, h, count); break;
            case M::purple: vintageGrain<M::purple> (r, c, l, h, count); break;
            case M::cyan: vintageGrain<M::cyan> (r, c, l, h, count); break;
            case M::clean:
            {
                const float* left = g.audio->channel (0);
                const float* right = g.audio->channel (1);
                grain::render (r.cloud, c.grain, c.res.semis, r.pos, (double) (g.n - 1), sampleRate, 1.0,
                    [&] (double at, double scale, double& a, double& b) {
                        const auto j = (int64_t) at;
                        const auto x = g.src (j), y = g.src (std::min (j + 1, g.n - 1));
                        const double frac = at - (double) j;
                        a += scale * (left[x] + frac * (left[y] - left[x]));
                        b += scale * (right[x] + frac * (right[y] - right[x]));
                    }, [&] (auto tick) {
                        for (int i = 0; i < count; ++i)
                        {
                            double a, b;
                            tick (i, a, b);
                            l[i] = (float) a;
                            h[i] = (float) b;
                        }
                    });
                break;
            }
        }
        r.frame += count;
        for (auto& b : out) std::fill (b.begin() + count, b.begin() + n, 0.0f);
        return count;
    }

    int runRepitch (Renderer& r, const Ctx& c, std::array<std::vector<float>, 2>& out, int n, double playRate)
    {
        const Region& g = c.reg;
        const double rate = interp::clampRate (playRate);
        const double fc = std::min (1.0, 1.0 / rate);
        const int half = interp::halfFor (rate);
        const double* w = interp::kaiser (half);
        const double step = std::numbers::pi * fc, cs = std::cos (step), sn = std::sin (step);
        const float* x0 = g.audio->channel (0);
        const float* x1 = g.audio->channel (1);
        const double last = (double) g.n - 1.0;
        // Exact octaves and other simple speeds revisit the same fractional positions.
        // At or below unity 16 phases fit in one maximum-width kernel. Above unity
        // only cache whole steps. Never round a speed or a position onto this grid.
        constexpr int slots = interp::maxHalf / interp::sincHalf;
        static_assert (slots <= 32);
        const int phases = rate <= 1.0 ? slots : 1;
        const bool reuse = std::floor (rate * phases) == rate * phases && std::floor (r.pos * phases) == r.pos * phases;
        unsigned ready = 0;
        double weights[2 * interp::maxHalf];
        int i = 0;
        for (; i < n; ++i)
        {
            if (g.loop)
                while (r.pos >= (double) g.n)
                    r.pos -= (double) g.n;
            else if (r.pos > last + 1e-9)
                break;
            const double fl = std::floor (r.pos);
            const double frac = r.pos - fl;
            const auto idx = (int64_t) fl;
            double a = 0.0, b = 0.0;
            if (frac == 0.0 && rate == 1.0)
            {
                const int64_t s = g.src (idx);
                a = x0[s];
                b = x1[s];
            }
            else
            {
                const int64_t j0 = idx - half + 1;
                const auto kernel = [&] (auto feed) {
                    const double first = step * (frac + (double) (half - 1));
                    double s = std::sin (first), co = std::cos (first);
                    for (int tp = 0; tp < 2 * half; ++tp)
                    {
                        const int k = tp - half + 1;
                        const double theta = step * (frac - (double) k);
                        const double sinc = std::abs (theta) < 1e-12 ? 1.0 : s / theta;
                        const double h = fc * sinc * (w[half - k] * (1.0 - frac) + w[half - k + 1] * frac);
                        const double s2 = s * cs - co * sn;
                        co = co * cs + s * sn;
                        s = s2;
                        feed (tp, h);
                    }
                };
                const auto convolve = [&] (auto add) {
                    if (! reuse)
                        return kernel (add);
                    const int phase = (int) (frac * phases);
                    auto* taps = weights + phase * 2 * half;
                    if ((ready & (1u << phase)) == 0)
                    {
                        kernel ([&] (int tp, double h) { taps[tp] = h; });
                        ready |= 1u << phase;
                    }
                    for (int tp = 0; tp < 2 * half; ++tp)
                        add (tp, taps[tp]);
                };
                if (j0 >= 0 && j0 + 2 * half <= g.n)
                {
                    const int64_t offset = g.src (j0);
                    const float* p0 = x0 + offset;
                    const float* p1 = x1 + offset;
                    const int stride = g.reverse ? -1 : 1;
                    convolve ([&] (int tp, double h) {
                        a += h * (double) p0[tp * stride];
                        b += h * (double) p1[tp * stride];
                    });
                }
                else
                {
                    convolve ([&] (int tp, double h) {
                        int64_t j = j0 + tp;
                        if (j < 0 || j >= g.n)
                        {
                            if (! g.loop) return;
                            j %= g.n;
                            if (j < 0) j += g.n;
                        }
                        const int64_t src = g.src (j);
                        a += h * (double) x0[src];
                        b += h * (double) x1[src];
                    });
                }
            }
            out[0][(size_t) i] = (float) a;
            out[1][(size_t) i] = (float) b;
            r.pos += rate;
        }
        for (int k = i; k < n; ++k)
            out[0][(size_t) k] = out[1][(size_t) k] = 0.0f;
        return i;
    }

    // at the key (its pitch, not its speed), while timePos moves at the stretched speed
    int runBridge (Renderer& r, const Ctx& c, std::array<std::vector<float>, 2>& out, int n)
    {
        int got = runRepitch (r, c, out, n, bridgeRate (c));
        if (c.reg.loop)
            r.timePos = std::fmod (r.timePos + (double) n * c.res.ratio, (double) c.reg.n);
        else
        {
            got = std::min (got, (int) std::clamp (std::ceil (((double) c.reg.n - r.timePos) / c.res.ratio), 0.0, (double) n));
            for (int k = got; k < n; ++k)
                out[0][(size_t) k] = out[1][(size_t) k] = 0.0f;
            r.timePos += (double) n * c.res.ratio;
        }
        return got;
    }

    // --- the machine (Machine.h) ------------------------------------------------------------------------

    static double ticksOf (const Ctx& c, const machine::Copy& cp) { return std::max (1.0, std::round ((double) c.reg.n * cp.scale)); }

    // copy and bridge read the copy at the slice's place; bake reads the region in the bake (from bakedFrom, in frames
    // of the stretched sound), already reversed when the slice plays backwards
    void startMachine (Renderer& r, const Ctx& c, double segPos, Feed feed)
    {
        r.kind = Kind::machine;
        r.feed = feed;
        r.machine = feed == Feed::bake ? (machine::Kind) c.baked->key.machine : c.copy->kind;
        if (feed == Feed::bake)
        {
            const Baked& b = *c.baked;
            r.baked = &b;
            r.copy = nullptr;
            r.serial = 0;
            r.src = &b.audio;
            r.rec = &b.rec;
            r.first = (int64_t) std::llround ((double) c.bakedFrom * b.scale);
            r.ticks = std::max (1.0, (double) c.bakedLen * b.scale);
            r.segPerFrame = b.key.speed / b.scale;
            r.record = (machine::RecordSpeed) b.key.record;
            r.up = b.key.up;
        }
        else
        {
            r.copy = c.copy;
            r.record = machine::speedOf (c.copy->code);
            r.serial = c.copy->serial;
            r.src = &c.copy->kept.audio;
            r.rec = &c.copy->kept.rec;
            r.first = (int64_t) std::llround ((double) c.reg.start * c.copy->scale);
            r.ticks = ticksOf (c, *c.copy);
            r.segPerFrame = 1.0 / c.copy->scale;
            r.up = machine::speedUp (r.machine, r.record, machine::clarityOf (c.copy->code));
        }
        r.pos = r.timePos = segPos;
        r.frame = 0;
        r.endTick = -1;
        r.at = bodyMade;
        startCircuit (r, c, segPos);
    }

    static void setPitch (Renderer& r, const Ctx& c)
    {
        const double p = r.feed == Feed::copy ? interp::clampRate (c.res.ratio) : bridgeRate (c);
        if (r.machine == machine::Kind::purple || r.machine == machine::Kind::cyan)
        {
            const double phaseScale = r.machine == machine::Kind::purple ? 4096.0 : 2048.0;
            const double step = machineRead (r.machine, r.record, r.src->sampleRate, p, c.keys);
            r.inc = std::llround (step * phaseScale);
            r.rate = (double) r.inc / phaseScale;
            return;
        }
        const double pitch = 12.0 * std::log2 (p);
        const double semis = pitch + machine::speedBack (r.machine, r.record);
        if (r.machine == machine::Kind::black)
        {
            if (c.keys && p / r.up > 4.0)
            {
                r.step = 0;
                r.rate = p / r.up;
            }
            else if (! machine::black::onGrid (c.melody, pitch))
            {
                r.step = 0;
                r.rate = machine::black::exactStep (p / r.up);
            }
            else
            {
                r.step = machine::black::step (semis);
                r.rate = (double) r.step / 128.0;
            }
        }
        else
        {
            r.inc = machine::grey::step (semis);
            r.rate = (double) r.inc / 65536.0;
        }
    }

    // purple: where the voice reads in what it plays. Its start (a note's key-on) on the block the region starts in
    // (backwards: the last sample of the block it ends in), so the chip's decoder would key on there; a one-shot ends
    // at the end block after the blocks the region covers; a loop keeps the region's own length (the chip rounds a
    // loop to whole blocks: a loop out of time with the DAW would be worse), so it repeats from that block start
    void placePurple (Renderer& r, const Ctx& c) const
    {
        constexpr int64_t bs = machine::brr::blockSamples;
        const bool backwards = r.feed != Feed::bake && c.reg.reverse;  // a bake is reversed already
        const int64_t total = r.src != nullptr ? r.src->frames() : 0;
        if (backwards)
        {
            const int64_t last = r.first + r.count - 1;  // the region's last tick
            const int64_t blockLast = std::min ((last / bs + 1) * bs - 1, std::max<int64_t> (0, total - 1));
            r.shift = (double) (blockLast - last);
            r.first = blockLast;  // read downwards from here
        }
        else
        {
            const int64_t start = (r.first / bs) * bs;
            r.shift = (double) (r.first - start);
            r.first = start;
        }
        const auto span = (int64_t) std::ceil ((double) r.count + r.shift);
        r.endPos = machine::purple::endPosition ((span + bs - 1) / bs - 1);  // the end flag on the slice's last block
        r.loopLen = std::max<int64_t> (1, std::llround (r.ticks * 4096.0));
    }

    // black, grey and purple: their recording (purple: its decoded samples) read the machine's way from segPos (ticks
    // of the part), the output stage started from silence there (a note: purple keys on), or run in over what came
    // before (a switch under a sounding note)
    void startCircuit (Renderer& r, const Ctx& c, double segPos)
    {
        const MachineOuts& o = *c.outs;
        const bool purple = r.machine == machine::Kind::purple;
        r.count = std::max<int64_t> (1, std::llround (r.ticks));
        r.filter = r.machine == machine::Kind::black ? c.mach.filter : machine::Filter::none;
        setPitch (r, c);
        const bool moving = r.filter == machine::Filter::moving;
        const machine::Output& fixed = o.of (r.machine, r.filter);
        r.fpt = moving ? o.moving.steps().framesPerTick() / o.moving.factor() : fixed.framesPerTick();
        r.tail = moving ? o.moving.steps().ringOut() / o.moving.factor() + (int) std::ceil (0.005 * sampleRate) : fixed.ringOut();
        const double q0 = segPos / r.segPerFrame;  // ticks into the part
        // the run-in: the window and the filters' memory (grey's LC rings longest), in frames at this rate
        const int preroll = segPos > 0.0 ? (int) std::ceil ((r.machine == machine::Kind::grey ? 0.004 : 0.0015) * sampleRate) : 0;
        const auto firstTick = -(int64_t) std::ceil ((double) preroll / r.fpt);
        r.made = firstTick;
        r.q = q0 + (double) firstTick * r.rate;
        r.ph = (int64_t) std::llround (q0 * (r.machine == machine::Kind::cyan ? 2048.0 : 65536.0)) + firstTick * r.inc;
        r.cyanF.reset();
        if (purple)
        {
            placePurple (r, c);
            // a note keys on at its first tick (the chip's silent ticks, then the read from the block's start); a
            // renderer that carries a sounding note on reads on from where it is
            r.sound = segPos > 0.0 ? std::numeric_limits<int64_t>::min() : (int64_t) machine::purple::keyOnTicks;
            r.ph = segPos > 0.0 ? std::llround ((q0 + r.shift) * 4096.0) + firstTick * r.inc : 0;
        }
        const double e0 = hitE0, since = (double) bodyMade - (double) preroll;
        if (moving)
            r.out.reset (e0, since, firstTick, -preroll, o.moving);
        else
            r.out.steps.reset (firstTick, -preroll);
        r.frame = -preroll;
        if (preroll > 0)
        {
            entBase = 0;  // its steps and pulses reach the buses aged, at the chunk's first frame
            std::array<float, chunk> scratchL, scratchR;
            const Region& g = c.reg;
            for (int done = 0; done < preroll;)
            {
                const int m = std::min (chunk, preroll - done);
                circuitFrames (r, c, g, scratchL.data(), scratchR.data(), m);
                done += m;
            }
        }
        r.frame = 0;
        r.endTick = r.endTick >= 0 && r.endTick < r.made ? r.endTick : -1;
    }

    // the bus a renderer's output rings on (Impl::buses: bright, dark, grey, purple), -1: none (black's none and moving)
    static int busOf (const Renderer& r)
    {
        if (r.machine == machine::Kind::grey)
            return 2;
        if (r.machine == machine::Kind::purple)
            return 3;
        if (r.machine != machine::Kind::black)
            return -1;
        return blackBus (r.filter);
    }
    // a step or pulse at the renderer's frame for the bus: by body frame (before the chunk: at its start, aged)
    void toKeep (int64_t frame, int bus, double a, double b, double d)
    {
        int64_t k = frame - entBase;
        if (k < 0)
        {
            d += (double) -k;
            k = 0;
        }
        int& n = entN[(size_t) entList];
        auto& list = ent[(size_t) entList];
        if (k >= chunk || n >= (int) list.size())
            return;
        list[(size_t) n++] = { (int32_t) k, bus, a, b, d };
    }

    // n frames of black's, grey's or purple's output from r.frame on (r.frame moves on by n)
    void circuitFrames (Renderer& r, const Ctx& c, const Region& g, float* outL, float* outR, int n)
    {
        if (r.machine == machine::Kind::purple)
        {
            purpleFrames (r, c, g, outL, outR, n);
            return;
        }
        if (r.machine == machine::Kind::cyan)
        {
            cyanFrames (r, c, g, outL, outR, n);
            return;
        }
        const MachineOuts& o = *c.outs;
        const machine::Recording& rec = *r.rec;
        const int64_t total = rec.frames();
        const int32_t* x0 = rec.adc[0].data();
        const int32_t* x1 = rec.adc[1].data();
        const int64_t count = r.count;
        const bool backwards = r.feed != Feed::bake && g.reverse;  // a bake is reversed already
        const bool blk = r.machine == machine::Kind::black;
        const double gain = machine::driveGain (c.mach.drive);
        const int16_t* stored = blk ? nullptr : machine::grey::stored();  // grey: what its 12-bit storage gives back
        // the DAC's value in the source's level: the drive's level given back, the record level divided out (its sign
        // undoes the front end's inversion)
        const double scale = machine::driveBack (c.mach.drive) / (total > 0 ? rec.gain : 1.0)
                             * (blk ? machine::black::level / 2048.0 : machine::circuit::greyLevel / 32768.0);
        auto index = [&] (int64_t k) {
            return std::clamp<int64_t> (backwards ? r.first + count - 1 - k : r.first + k, 0, std::max<int64_t> (0, total - 1));
        };
        auto read = [&] (int64_t j, double& a, double& b) {
            a = b = 0.0;
            if (total <= 0)
                return;
            if (blk)
            {
                // the address counter: the sample under it, no interpolation; a one-shot ends at the first tick whose
                // step would pass the end
                if (g.loop && (r.q >= (double) count || r.q < 0.0))
                {
                    if (r.q >= (double) count)
                        bakedWrapped = bakedWrapped || r.feed == Feed::bake;
                    r.q -= std::floor (r.q / (double) count) * (double) count;
                }
                if (! g.loop && r.q + r.rate > (double) count)
                {
                    if (r.endTick < 0)
                        r.endTick = j;
                }
                else if (r.q >= 0.0)
                {
                    const int64_t at = index ((int64_t) r.q);
                    a = machine::black::code (x0[at], gain) * scale;
                    b = machine::black::code (x1[at], gain) * scale;
                }
                r.q += r.rate;
            }
            else
            {
                // the 16-bit phase: the two samples around it, the difference times the fraction rounded down
                const int64_t whole = count << 16;
                if (g.loop && (r.ph >= whole || r.ph < 0))
                {
                    if (r.ph >= whole)
                        bakedWrapped = bakedWrapped || r.feed == Feed::bake;
                    r.ph = ((r.ph % whole) + whole) % whole;
                }
                if (! g.loop && r.ph + r.inc > whole)
                {
                    if (r.endTick < 0)
                        r.endTick = j;
                }
                else if (r.ph >= 0)
                {
                    const int64_t i = r.ph >> 16, fr = r.ph & 0xFFFF;
                    const int64_t i0 = index (i);
                    const bool more = i + 1 < count;
                    const int64_t i1 = more ? index (i + 1) : (g.loop ? index (0) : -1);
                    auto value = [&] (int32_t adc) { return (int) stored[machine::grey::sample16 (adc, gain) + 32768]; };
                    const int a0 = value (x0[i0]), b0 = value (x1[i0]);
                    const int a1 = i1 >= 0 ? value (x0[i1]) : 0, b1 = i1 >= 0 ? value (x1[i1]) : 0;
                    a = (double) machine::grey::between (a0, a1, fr) * scale;
                    b = (double) machine::grey::between (b0, b1, fr) * scale;
                }
                r.ph += r.inc;
            }
            r.made = j + 1;
        };
        const int bus = c.buses != nullptr ? busOf (r) : -1;
        if (r.filter == machine::Filter::moving && blk)
            o.moving.run (r.out, read, outL, outR, n);
        else if (bus >= 0 && std::abs (c.params.filter) < 0.001f)
        {
            const int64_t f0 = r.frame;
            auto keep = [&] (int i, double a, double b, double d) { toKeep (f0 + i, bus, a, b, d); };
            o.of (r.machine, r.filter).run (r.out.steps, read, outL, outR, n, keep);
        }
        else
            o.of (r.machine, r.filter).run (r.out.steps, read, outL, outR, n);
        r.frame += n;
    }

    // purple: the sound chip's voice (machine::purple) on the decoded samples, tick by tick, its 16-bit output held
    // and through the board's lowpass (its modes on the purple bus)
    void purpleFrames (Renderer& r, const Ctx& c, const Region& g, float* outL, float* outR, int n)
    {
        const MachineOuts& o = *c.outs;
        const Audio& a = *r.src;
        const int64_t total = a.frames();
        const float* x0 = a.channel (0);
        const float* x1 = a.channel (a.channels() > 1 ? 1 : 0);
        const int64_t count = r.count;
        const bool backwards = r.feed != Feed::bake && g.reverse;  // a bake is reversed already
        const double gain = machine::driveGain (c.mach.drive);
        const double scale = machine::driveBack (c.mach.drive) / 32768.0;
        // sample k of the part (from `first`) as the 16-bit value the chip decoded: 0 outside a one-shot, a loop wraps
        auto value = [&] (const float* x, int64_t k) {
            if (g.loop)
                k = ((k % count) + count) % count;
            else if (k < 0)
                return 0;
            const int64_t at = backwards ? r.first - k : r.first + k;
            return at >= 0 && at < total ? (int) (x[at] * 32768.0f) : 0;
        };
        auto read = [&] (int64_t j, double& va, double& vb) {
            va = vb = 0.0;
            r.made = j + 1;
            if (j < r.sound || total <= 0)
                return;  // the key-on's silent ticks (the position waits)
            if (g.loop && (r.ph >= r.loopLen || r.ph < 0))
            {
                if (r.ph >= r.loopLen)
                    bakedWrapped = bakedWrapped || r.feed == Feed::bake;
                r.ph = ((r.ph % r.loopLen) + r.loopLen) % r.loopLen;
            }
            if ((g.loop || ((r.endTick < 0 || j < r.endTick) && r.endPos >= 0)) && r.ph >= 0)
            {
                const int64_t k = r.ph >> 12;
                const int phase = (int) ((r.ph >> 4) & 0xff);
                va = machine::purple::level (machine::gauss::read (phase, value (x0, k), value (x0, k + 1), value (x0, k + 2), value (x0, k + 3)), gain) * scale;
                vb = machine::purple::level (machine::gauss::read (phase, value (x1, k), value (x1, k + 1), value (x1, k + 2), value (x1, k + 3)), gain) * scale;
            }
            // a one-shot: the decoder reaches the end block on this tick's step: silent from two ticks on
            if (! g.loop && r.endTick < 0 && r.ph >= r.endPos)
                r.endTick = j + 2;
            r.ph += r.inc;
        };
        const int bus = (c.buses != nullptr && std::abs (c.params.filter) < 0.001f) ? 3 : -1;
        if (bus >= 0)
        {
            const int64_t f0 = r.frame;
            auto keep = [&] (int i, double a1, double b1, double d) { toKeep (f0 + i, bus, a1, b1, d); };
            o.purple.run (r.out.steps, read, outL, outR, n, keep);
        }
        else
            o.purple.run (r.out.steps, read, outL, outR, n);
        r.frame += n;
    }

    // cyan (e16): ES5505/ES5506 11-bit fixed-point linear interpolation + per-voice 4-pole K1/K2 digital filter + 44.64 kHz DAC
    void cyanFrames (Renderer& r, const Ctx& c, const Region& g, float* outL, float* outR, int n)
    {
        const MachineOuts& o = *c.outs;
        const Audio& a = *r.src;
        const int64_t total = a.frames();
        const float* x0 = a.channel (0);
        const float* x1 = a.channel (a.channels() > 1 ? 1 : 0);
        const int64_t count = r.count;
        const bool backwards = r.feed != Feed::bake && g.reverse;
        const double gain = machine::driveGain (c.mach.drive);
        const double scale = machine::driveBack (c.mach.drive) / 32768.0;
        const auto filt = c.mach.cyanFilter;
        auto index = [&] (int64_t k) {
            return std::clamp<int64_t> (backwards ? r.first + count - 1 - k : r.first + k, 0, std::max<int64_t> (0, total - 1));
        };
        auto read = [&] (int64_t j, double& va, double& vb) {
            va = vb = 0.0;
            if (total > 0)
            {
                if (g.loop)
                {
                    const int64_t whole = count << 11;
                    if (r.ph >= whole)
                        bakedWrapped = bakedWrapped || r.feed == Feed::bake;
                    if (r.ph >= whole || r.ph < 0)
                        r.ph = ((r.ph % whole) + whole) % whole;
                }
                if (! g.loop && (r.ph >> 11) >= count)
                {
                    if (r.endTick < 0)
                        r.endTick = j;
                }
                else if (r.ph >= 0)
                {
                    const int64_t i = r.ph >> 11, fr = r.ph & 2047;
                    const int64_t i0 = index (i);
                    const bool more = i + 1 < count;
                    const int64_t i1 = more ? index (i + 1) : (g.loop ? index (0) : -1);
                    const int a0 = machine::cyan::sample16 (x0[i0], gain), b0 = machine::cyan::sample16 (x1[i0], gain);
                    const int a1 = i1 >= 0 ? machine::cyan::sample16 (x0[i1], gain) : 0;
                    const int b1 = i1 >= 0 ? machine::cyan::sample16 (x1[i1], gain) : 0;
                    va = (double) machine::cyan::between (a0, a1, fr) * scale;
                    vb = (double) machine::cyan::between (b0, b1, fr) * scale;
                }
                r.ph += r.inc;
            }
            r.cyanF.process (filt, va, vb);
            r.made = j + 1;
        };
        o.cyan.run (r.out.steps, read, outL, outR, n);
        r.frame += n;
    }

    // black and grey: their recording read the machine's way, its DAC and the analog stage after it (Output, Moving).
    // purple: the decoded copy through the sound chip's voice, its 16-bit output held and through the board's lowpass
    int runMachine (Renderer& r, const Ctx& c, std::array<std::vector<float>, 2>& out, int n)
    {
        const Region& g = c.reg;
        // the bridge ends where the stretched time does
        const int limit = r.feed == Feed::bridge && ! g.loop
                              ? (int) std::clamp (std::ceil (((double) g.n - r.timePos) / c.res.ratio), 0.0, (double) n)
                              : n;
        int i = limit;
        {
            setPitch (r, c);  // the pitch follows the slice
            const int64_t f0 = r.frame;
            entBase = f0;  // body frame 0
            circuitFrames (r, c, g, out[0].data(), out[1].data(), limit);
            if (r.endTick >= 0)
            {
                // the output has died away a tail after the last tick
                const auto last = (int64_t) std::ceil ((double) r.endTick * r.fpt + r.tail);
                i = (int) std::clamp<int64_t> (last - f0, 0, limit);
            }
            // where the read is now (the tick under the output time), in segment frames
            const double back = (double) r.made - (double) r.frame / r.fpt;
            double now;
            if (r.machine == machine::Kind::purple)
            {
                // the position moved only on the ticks after the key-on's
                const double heard = (double) r.made - back, from = std::max (heard, (double) r.sound);
                now = (double) r.ph / 4096.0 - std::max (0.0, (double) r.made - from) * r.rate;
                if (g.loop && now < 0.0)
                    now += r.ticks;  // the read wrapped ahead of the output
                now -= r.shift;
            }
            else
            {
                now = (r.machine == machine::Kind::black ? r.q
                       : r.machine == machine::Kind::cyan ? (double) r.ph / 2048.0
                                                          : (double) r.ph / 65536.0) - back * r.rate;
                if (g.loop && now < 0.0)
                    now += (double) r.count;  // the read wrapped ahead of the output
            }
            r.pos = std::clamp (now * r.segPerFrame, 0.0, (double) g.n);
        }
        for (int k = i; k < n; ++k)
            out[0][(size_t) k] = out[1][(size_t) k] = 0.0f;
        if (r.feed == Feed::bridge)
            r.timePos = g.loop ? std::fmod (r.timePos + (double) n * c.res.ratio, (double) g.n) : r.timePos + (double) n * c.res.ratio;
        return i;
    }

    int runBaked (Renderer& r, const Ctx& c, std::array<std::vector<float>, 2>& out, int n)
    {
        const Audio& a = r.baked->audio;
        const int64_t len = r.len;
        const float* b0 = a.channel (0) + r.from;
        const float* b1 = a.channel (1) + r.from;
        int i = 0;
        for (; i < n; ++i)
        {
            if (r.idx >= len)
            {
                if (! c.reg.loop || len == 0)
                    break;
                r.idx = 0;
                bakedWrapped = true;
            }
            out[0][(size_t) i] = b0[r.idx];
            out[1][(size_t) i] = b1[r.idx];
            ++r.idx;
        }
        for (int k = i; k < n; ++k)
            out[0][(size_t) k] = out[1][(size_t) k] = 0.0f;
        return i;
    }

    // input for the stretcher: segment index j; outside the region it reads the rest of the source (context)
    // or silence; a loop repeats the region
    void fillInput (const Ctx& c, int64_t from, int count)
    {
        const Region& g = c.reg;
        const float* x0 = g.audio->channel (0);
        const float* x1 = g.audio->channel (1);
        // Wrap once per span, including the negative pre-roll at the start
        // of a loop. Non-looped notes still read their surrounding context.
        if (g.loop || (from >= 0 && from + count <= g.n))
        {
            if (from < 0 || from >= g.n)
            {
                from %= g.n;
                if (from < 0) from += g.n;
            }
            for (int done = 0; done < count;)
            {
                const int length = (int) std::min<int64_t> (count - done, g.n - from);
                const int64_t offset = g.src (from);
                if (g.reverse)
                {
                    std::reverse_copy (x0 + offset + 1 - length, x0 + offset + 1, in[0].data() + done);
                    std::reverse_copy (x1 + offset + 1 - length, x1 + offset + 1, in[1].data() + done);
                }
                else
                {
                    std::memcpy (in[0].data() + done, x0 + offset, sizeof (float) * (size_t) length);
                    std::memcpy (in[1].data() + done, x1 + offset, sizeof (float) * (size_t) length);
                }
                done += length;
                from = 0;
            }
            return;
        }
        const int64_t frames = g.audio->frames();
        for (int k = 0; k < count; ++k)
        {
            int64_t j = from + k;
            float a = 0.0f, b = 0.0f;
            if (j >= 0 && j < g.n)
            {
                const int64_t s = g.src (j);
                a = x0[s];
                b = x1[s];
            }
            else if (c.context)
            {
                const int64_t s = g.reverse ? g.start + g.n - 1 - j : g.start + j;
                if (s >= 0 && s < frames)
                {
                    a = x0[s];
                    b = x1[s];
                }
            }
            in[0][(size_t) k] = a;
            in[1][(size_t) k] = b;
        }
    }

    void liveProcess (const Ctx& c, float* const* outs, int n)
    {
        const double semis = c.res.semis;
        if (semis != semisSet)
        {
            st.setTransposeSemitones ((float) semis);
            semisSet = semis;
        }
        inTarget += (double) n * c.res.ratio;
        const auto want = (int64_t) std::llround (inTarget);
        const int k = (int) std::clamp<int64_t> (want - fed, 0, (int64_t) in[0].size());
        fillInput (c, fed, k);
        float* ins[2] { in[0].data(), in[1].data() };
        st.process (ins, k, outs, n);
        fed += k;
    }

    void startLive (const Ctx& c, double segPos)
    {
        // Voices started together would do their spectral work in the same blocks; each new one starts a
        // quarter interval further along (it begins that much earlier in the input and drops as much more).
        const int count = liveCounter != nullptr ? *liveCounter : 0;
        const int delta = c.stagger && liveCounter != nullptr ? ((*liveCounter)++ % 4) * st.intervalSamples() / 4 : 0;
        const double from = segPos - (double) delta * c.res.ratio;
        const auto p = (int64_t) std::floor (from);
        st.reset();
        // (0.7.0 sweep) the random phases (stretches past 2x) from the live start's number since prepare or all off:
        // the same notes render the same, each start still its own phases
        st.reseed ((long) (((uint32_t) count * 2654435761u) >> 1));
        semisSet = c.res.semis;
        st.setTransposeSemitones ((float) semisSet);
        // the stretcher's history: the samples before p + inputLatency (python-stretch seeks with the first
        // inputLatency samples and reads on from there)
        fillInput (c, p + inLatency - seekLen, seekLen);
        float* ins[2] { in[0].data(), in[1].data() };
        st.seek (ins, seekLen, c.res.ratio);
        fed = p + inLatency;
        inTarget = from + (double) inLatency;
        // prime: run outputLatency frames (plus the stagger) and drop them, so the pad sounds on its trigger sample
        float* outs[2] { bufB[0].data(), bufB[1].data() };
        for (int left = outLatency + delta; left > 0;)
        {
            const int m = std::min (chunk, left);
            liveProcess (c, outs, m);
            left -= m;
        }
        liveSeg = segPos;
    }

    int runLive (const Ctx& c, std::array<std::vector<float>, 2>& out, int n)
    {
        float* outs[2] { out[0].data(), out[1].data() };
        liveProcess (c, outs, n);
        int valid = n;
        if (c.reg.loop)
        {
            liveSeg += (double) n * c.res.ratio;
            if (liveSeg >= (double) c.reg.n)
            {
                liveSeg = std::fmod (liveSeg, (double) c.reg.n);
                liveWrapped = true;
            }
        }
        else
        {
            const double rem = std::ceil (((double) c.reg.n - liveSeg) / c.res.ratio);
            valid = (int) std::clamp (rem, 0.0, (double) n);
            liveSeg += (double) n * c.res.ratio;
        }
        for (int k = valid; k < n; ++k)
            out[0][(size_t) k] = out[1][(size_t) k] = 0.0f;
        return valid;
    }

public:
    int* liveCounter = nullptr;  // shared by the engine's voices (stagger)
    int lead = 0;                // (0.6.4) frames before a chunk's end that the next one is made (the voice's place in four)

private:
    double sampleRate = 48000.0;
    Stretcher st { 0 };
    bool hasStretcher = true;  // (0.7.1) false in a repitch-only engine (st never made)
    int seekLen = 0, inLatency = 0, outLatency = 0, fadeLen = 240;
    std::array<std::vector<float>, 2> in, body, bufB;
    int bodyLen = 0, bodyRead = 0, endFade = 1;
    int64_t bodyMade = 0;  // body frames made since the trigger
    int bridgeLeft = 0;  // chunks the bridge still plays
    bool machineBridgeOk = true;  // false once a machine's bridge ran out of its read (the note stays clean until its bake)
    bool bodyEnded = false, declickOn = false;
    double bodyRemaining = 0.0;

    bool active = false, held = false, releasing = false, liveWrapped = false, bakedWrapped = false;
    int64_t t = 0, relK = 0, relLen = 1;
    double relLast = 0.0, gainVel = 1.0;
    double gainNow = 1.0, gainTarget = 1.0, gainStep = 0.0;  // the slice's level, ramped when it moves
    int chokeLeft = -1, chokeLen = 1, xfade = 0;
    Renderer cur, old;
    // the steps (black) and pulses (grey) the chunk gives the fixed outputs' buses, by body frame: [0] the current
    // renderer's (a new one's run-in first, aged to frame 0), [1] the one fading out; scaled by the crossfade as the
    // chunk is made and by the voice's level as it plays
    struct Entry
    {
        int32_t at = 0, bus = 0;
        double a = 0.0, b = 0.0, d = 0.0;
    };
    std::array<std::vector<Entry>, 2> ent;
    std::array<int, 2> entN {}, entAt {};
    // (0.6.4) the chunk being played; generate() makes the next one in body / ent above (staged), promote() swaps it in
    struct ReadChunk
    {
        std::array<std::vector<float>, 2> body;
        std::array<std::vector<Entry>, 2> ent;
        std::array<int, 2> entN {}, entAt {};
        int len = 0, read = 0, endFade = 1;
        bool ended = false, declickOn = false;
        double remaining = 0.0;
    } rd;
    bool staged = false;
    int entList = 0;
    int64_t entBase = 0;  // the renderer's frame at body frame 0
    std::array<double, chunk> fadeIn {};
    void updateFilter (float f)
    {
        if (! std::isfinite (f))
            f = 0.0f;
        f = std::clamp (f, -1.0f, 1.0f);
        filterLast = f;
        if (std::abs (f) < 0.001f)
        {
            filterActive = false;
            return;
        }
        filterActive = true;
        filterHp = f > 0.0f;
        // Musical DJ 1-knob log sweep: LP 18 kHz -> 120 Hz, HP 35 Hz -> 8 kHz (Q = 0.85)
        const double amt = (double) std::abs (f);
        const double hz = filterHp ? 35.0 * std::pow (8000.0 / 35.0, amt) : 18000.0 * std::pow (120.0 / 18000.0, amt);
        const double fc = std::clamp (hz, 20.0, sampleRate * 0.44);
        const double g = std::tan (3.14159265358979323846 * fc / std::max (8000.0, sampleRate));
        constexpr double k = 1.0 / 0.85;
        svfK = (float) k;
        svfA1 = (float) (1.0 / (1.0 + g * (g + k)));
        svfA2 = (float) (g * (double) svfA1);
        svfA3 = (float) (g * (double) svfA2);
    }

    int64_t fed = 0;
    double inTarget = 0.0, liveSeg = 0.0, semisSet = 0.0;
    float svfIc1[2] {}, svfIc2[2] {};
    float filterLast = 0.0f, svfA1 = 0.0f, svfA2 = 0.0f, svfA3 = 0.0f, svfK = 1.1765f;
    bool filterActive = false, filterHp = false;
};

// --- the record (0.5.0 step 6, flipper/Record.h) ------------------------------------------------------------------

// what the record reads and how (Deck::render): the sample or the range's bake (clean), or what a machine keeps (its
// copy of the sample or its bake of the range), with the range's place in it
struct DeckReader
{
    enum class Kind : uint8_t { none, clean, machine };
    Kind kind = Kind::none;
    machine::Kind machine = machine::Kind::clean;
    machine::Filter filter = machine::Filter::none;  // black's output
    const Audio* audio = nullptr;              // clean: the sample or the bake; purple: its copy's or bake's samples
    const machine::Recording* rec = nullptr;   // black, grey: what the machine recorded
    const Baked* baked = nullptr;              // the bake it reads (none: the sample or the copy)
    const machine::Copy* copy = nullptr;
    uint64_t serial = 0;
    int64_t rangeStart = 0, rangeN = 0;  // the range it was made for (source frames)
    int64_t first = 0;                   // the range's first frame (tick) in what it reads
    int64_t count = 1;                   // the range's whole frames (ticks) there: the read wraps at it
    double perSource = 1.0;              // its frames (ticks) per source frame
    double step = 1.0;                   // frames per output frame (clean) or per tick (a machine) at speed 1
    // the read: clean, the next frame's place; a machine, tick `made`'s (frames, ticks into the range)
    double pos = 0.0;
    int64_t ph = 0;                      // grey: the 16-bit phase of tick `made`
    int64_t made = 0, frame = 0;         // a machine: the next tick to read, the output frames made
    double fpt = 1.0, stepNow = 0.0;
    machine::Moving::State out;          // a machine: the output stage's state (out.steps for the fixed outputs)
    machine::cyan::VoiceFilter cyanF;    // cyan (e16): 4-pole digital filter state on the deck

    bool same (const DeckReader& o) const
    {
        return kind == o.kind && machine == o.machine && filter == o.filter && audio == o.audio && rec == o.rec && baked == o.baked
               && serial == o.serial && rangeStart == o.rangeStart && rangeN == o.rangeN && first == o.first && count == o.count
               && step == o.step && perSource == o.perSource;
    }
    // the same read but another step (a key or speed change): it carries on, no crossfade
    bool sameButStep (const DeckReader& o) const
    {
        return kind == o.kind && machine == o.machine && filter == o.filter && audio == o.audio && rec == o.rec && baked == o.baked
               && serial == o.serial && rangeStart == o.rangeStart && rangeN == o.rangeN && first == o.first && count == o.count
               && perSource == o.perSource;
    }
    bool circuit() const { return kind == Kind::machine; }
    // what a machine reads: its decoded samples (purple, in audio) or its recording (black, grey, in rec)
    bool readsAudio() const { return kind == Kind::clean || machine == machine::Kind::purple || machine == machine::Kind::cyan; }
    bool moving() const { return machine == machine::Kind::black && filter == machine::Filter::moving; }
    // where the needle is under what is heard now (frames of the range from its start, 0 .. rangeN)
    double heard() const
    {
        double at = pos;
        if (kind == Kind::machine)
        {
            const double ahead = (double) made - (double) frame / fpt;
            at = (machine == machine::Kind::grey ? (double) ph / 65536.0
                  : machine == machine::Kind::purple ? (double) ph / 4096.0
                  : machine == machine::Kind::cyan ? (double) ph / 2048.0 : pos) - ahead * stepNow;
        }
        const auto n = (double) count;
        at -= std::floor (at / n) * n;
        return std::clamp (at / perSource, 0.0, (double) std::max<int64_t> (0, rangeN));
    }
};

// what the engine gives the record for a part of the block
struct DeckCtx
{
    const Audio* source = nullptr;
    int64_t start = 0, n = 0;  // the range (source frames)
    double ratio = 1.0;        // the range's rate: source frames a frame at speed 1 moves the needle
    DeckReader want;           // what it reads now (kind none: nothing to read)
    const MachineOuts* outs = nullptr;
    machine::Settings mach;
    const int64_t* starts = nullptr;  // the slices' starts in the range, in order (black's moving filter opens on them)
    int numStarts = 0;
    double beatsPerFrame = 0.0;       // the DAW's tempo (scratch patterns; 120 BPM without one)
    double beat = 0.0;                // the DAW's beat at this part's first frame (cue mode, 0.5.1)
    bool playing = false;             // and whether it plays
};

// The record's sound: the platter's speed frame by frame, the needle reading the range at it (DeckReader), the read
// level (none at rest), the fader, into the engine's mix. A change of what it reads (another engine, a bake that came,
// the range moved, a needle drop) crossfades over 5 ms; a key or speed change carries on with the new step.
// Scratch patterns (0.5.0 step 7, Scratch.h): a pad hit in scratch mode waits for its 16th, then the needle goes to
// the slice (where the hand has it at that point of the cycle: the slice's start at a cycle's start) and the pattern's
// hand drives the platter and its fader the fader, frame by frame, until the pad is let go (the record then stops where
// it is and follows the platter). One record: a new hit takes over. A pattern never moves the cue, and a DAW start
// does not take the needle back while one runs.
class Deck
{
public:
    // a pattern hit (the engine's note-on in scratch mode)
    struct Pattern
    {
        int pad = -1, id = -1;     // the slice and the note that holds it
        int shape = -1;            // the pad's own shape (scratch::Shape; -1: the record row's pick)
        double at = 0.0, n = 0.0;  // the slice (source frames)
        double strength = 1.0;     // the hit (velocity curve applied): the stroke's share
        double gain = 1.0;         // the slice's level
        int64_t wait = 0;          // frames until it starts (its 16th)
        double into = 0.0;         // beats into the cycle it starts at (a hit just after its 16th)
        int64_t age = 0;           // frames since the hit (while it waits)
        int64_t stopAfter = -1;    // let go before it started: it plays as long as it was held
    };

    static const machine::Recording& emptyRecording()
    {
        static const machine::Recording none;
        return none;
    }

    static constexpr int window = machine::ModeBus::window;
    std::atomic<const Baked*> uses[2] { nullptr, nullptr };  // published for the baker's clean-up
    std::atomic<const machine::Copy*> usesCopy[2] { nullptr, nullptr };
    record::Platter platter;

    void prepare (double sr, const MachineOuts& outs)
    {
        sampleRate = sr;
        hasWaiting = scratching = false;
        platter.prepare (sr);
        fader.prepare (sr, record::faderSeconds);
        fader.reset (record::faderGain (settings));
        levelStep = 1.0 / std::max (1.0, 0.002 * sr);  // the read level's slew: no click when a record starts at once
        fadeLen = std::max (1, (int) std::lround (fadeSeconds * sr));
        buses[0].prepare (outs.black[1]);
        buses[1].prepare (outs.black[2]);
        buses[2].prepare (outs.grey);
        buses[3].prepare (outs.purple);
        buses[4].prepare (outs.black[3]);
        buses[5].prepare (outs.black[4]);
        kill();
        chokeLeft = -1;
        motorSet = recovering = false;
        startSet = stopSet = -1.0;
    }

    // the parameters, at the start of a process (frame-exact: the plugin splits its block where one moves)
    void set (const record::Settings& s)
    {
        // the hold (0.6.1, "판 잡기"): the motor off over the hold's stop time; let go, back on over its start time until it
        // is at full speed (where a record following the song locks to it again)
        if (s.brake != settings.brake)
        {
            recovering = ! s.brake;
            if (s.brake)
                stopPatterns();  // (held: a pattern's hand comes off too)
        }
        if (recovering && (! s.motor || s.brake || platter.motorSpeed() >= 1.0))
            recovering = false;
        const bool motor = s.motor && ! s.brake;
        const double start = recovering ? s.brakeStartSeconds : s.startSeconds;
        const double stop = s.brake ? s.brakeStopSeconds : s.stopSeconds;
        if (motor != motorSet || start != startSet || stop != stopSet)
        {
            if (motor && ! motorSet)
                hitNext = true;  // black's moving filter opens as the record starts
            platter.setMotor (motor, start, stop);
            motorSet = motor;
            startSet = start;
            stopSet = stop;
        }
        if (s.grab != settings.grab)
            platter.setGrab (s.grab, s.hand);
        else if (s.hand != settings.hand)
            platter.setHand (s.hand);
        platter.setPush (s.push);
        settings = s;
        if (! scratching)
            fader.set (record::faderGain (s));
    }

    // --- scratch patterns ---
    void hitPattern (const Pattern& p)
    {
        if (settings.brake)
            return;  // (0.6.1) the record is held: no pattern moves it
        waiting = p;
        waiting.age = 0;
        waiting.stopAfter = -1;
        hasWaiting = true;
    }
    // the note that holds a pattern let go: a running one stops at once, a waiting one plays as long as it was held
    void releasePattern (int id)
    {
        if (hasWaiting && waiting.id == id && waiting.stopAfter < 0)
            waiting.stopAfter = waiting.age;
        if (scratching && running.id == id)
            stopPattern();
    }
    void stopPatterns()
    {
        hasWaiting = false;
        stopPattern();
    }
    bool patternRunning() const { return scratching; }
    bool patternWaiting() const { return hasWaiting; }
    int patternPad() const { return scratching ? running.pad : -1; }
    int patternShape() const { return scratching ? shapeNow : -1; }
    double patternCap() const { return scratching ? capNow : 1.0; }
    double patternPhase() const { return scratching ? phase : 0.0; }
    // where the needle is in the scratched slice (0 .. 1)
    double patternPlace() const
    {
        return scratching && running.n > 0.0 ? std::clamp ((needle - running.at) / running.n, 0.0, 1.0) : 0.0;
    }

    // an input at its frame (Event::Type::record); beat: the DAW's beat at that frame, and whether it plays
    // The cue (0.6.1) is set only by "set cue" (and a slice put on the record, which is set cue at the slice's start): a
    // needle drop, a hand or a pattern never moves it. Following the song, the needle is at the cue on the DAW's beat
    // cueBeat (the beat the cue was set or gone back to on while the DAW played); set while the DAW is stopped, the cue
    // waits for the next DAW start (that beat becomes cueBeat): the record starts from the cue.
    void input (const Event& e, int64_t rangeStart, int64_t rangeN, double beat, bool playing)
    {
        using record::Input;
        switch (e.input)
        {
            case Input::jog: platter.jog (e.value); break;
            case Input::touch: platter.touch (e.pad, e.value); break;
            case Input::wheel: platter.wheel (e.value); break;
            case Input::hold: platter.hold (e.pad, e.value >= 0.5); break;
            case Input::release: platter.releaseAll(); break;
            case Input::cueHere:
                if (rangeN > 0)
                {
                    // the needle stays where it is (following the song: locked to the song from here)
                    cue = wrap (needle, rangeStart, rangeN);
                    anchor (beat, playing);
                }
                break;
            case Input::toCue:
                if (rangeN > 0)
                {
                    stopPatterns();
                    needle = wrap (cue, rangeStart, rangeN);
                    anchor (beat, playing);  // (following the song: it runs on from the cue, from this beat)
                    restart = true;
                    hitNext = true;
                }
                break;
            case Input::drop:
                if (std::isfinite (e.value) && rangeN > 0)
                {
                    stopPatterns();  // the person's hand wins
                    needle = wrap (e.value, rangeStart, rangeN);
                    restart = true;
                    hitNext = true;
                }
                break;
            case Input::transport:
                dawPlaying = e.value >= 0.5;
                if (! dawPlaying)
                    stopPatterns();  // the DAW stopped: so does a pattern (0.5.1: one played from MIDI kept going)
                // (source bit 2: the record does not follow the DAW, only a pattern stops)
                if (dawPlaying && (e.pad & 2) == 0 && rangeN > 0 && ! scratching && ! hasWaiting)
                {
                    // a DAW start: a cue set while it was stopped starts here; the needle goes to where the song has it
                    // (followSong puts it on the song's place at once)
                    if (cueWaits)
                        anchor (beat, true);
                    const double to = wrap (cue, rangeStart, rangeN);
                    if (to != needle)
                    {
                        needle = to;
                        restart = true;
                    }
                }
                break;
        }
    }

    // the needle and cue as a project or a new sample sets them (source frames; cueAtBeat: the DAW's beat the cue is on
    // while following the song, NaN = it waits for the next DAW start)
    void place (double at, double cueAt, double cueAtBeat, int64_t rangeStart, int64_t rangeN)
    {
        needle = rangeN > 0 ? wrap (at, rangeStart, rangeN) : 0.0;
        cue = rangeN > 0 ? wrap (cueAt, rangeStart, rangeN) : 0.0;
        cueWaits = ! std::isfinite (cueAtBeat);
        cueBeat = cueWaits ? 0.0 : cueAtBeat;
        restart = true;
    }

    void kill()
    {
        cur = old = {};
        xfade = 0;
        level = 0.0;
        for (auto& b : buses)
            b.reset();
        publish();
    }

    // fades out over 5 ms (a new sample on its way), then stays silent until resetCue (the new sample)
    void choke()
    {
        chokeLeft = chokeLeft < 0 ? fadeLen : chokeLeft;
        stopPatterns();
    }
    bool choking() const { return chokeLeft >= 0; }
    bool choked() const { return chokeLeft == 0; }
    void unchoke() { chokeLeft = -1; }
    bool sounding() const { return level > 0.0 || xfade > 0 || ! idleBuses(); }
    // stopped, nothing held, silent: render does nothing (no cost)
    bool idle() const { return platter.resting() && ! sounding() && fader.settled() && ! hasWaiting; }
    bool active() const { return ! platter.resting() || hasWaiting; }

    // a part of the block: split where a waiting pattern starts (the needle goes to its slice at that frame)
    void render (const DeckCtx& c, float* left, float* right, int n)
    {
        int done = 0;
        while (done < n)
        {
            if (hasWaiting && waiting.wait <= 0)
            {
                beginPattern (c);
                continue;
            }
            int part = n - done;
            if (hasWaiting)
                part = (int) std::min<int64_t> (part, waiting.wait);
            // (0.6.1) following the song: a part ends where the motor reaches full speed or a hand lets go, so the record
            // locks to the song again on that frame (not where a block happens to end: a bounce is what was heard)
            if (settings.sync && c.playing)
                part = std::min (part, platter.framesToSettle());
            partAt = done;  // (the DAW's beat at this part: c.beat is at the window's first frame)
            renderPart (c, left + done, right + done, part);
            if (hasWaiting)
            {
                waiting.wait -= part;
                waiting.age += part;
            }
            done += part;
        }
        if (hasWaiting && waiting.wait <= 0)
            beginPattern (c);
    }

    void renderPart (const DeckCtx& c, float* left, float* right, int n)
    {
        if (n <= 0)
            return;
        bpf = c.beatsPerFrame > 0.0 && std::isfinite (c.beatsPerFrame) ? c.beatsPerFrame : 2.0 / sampleRate;  // (120 BPM)
        ratioNow = c.ratio;
        if (c.n <= 0 || c.source == nullptr || c.want.kind == DeckReader::Kind::none)
        {
            // nothing to read: the platter still turns
            for (int i = 0; i < n; ++i)
            {
                advance();
                fader.next();
            }
            handWas = platter.handOn();
            if (cur.kind != DeckReader::Kind::none)
                kill();
            return;
        }
        if (chokeLeft == 0)
        {
            // faded out for a new sample: silent until it comes (the platter turns on), so the switch is never put
            // off by the record starting to read again
            for (int i = 0; i < n; ++i)
            {
                advance();
                fader.next();
            }
            handWas = platter.handOn();
            return;
        }
        followSong (c);
        if (! scratching && platter.resting() && level <= 0.0 && xfade == 0 && idleBuses())
        {
            for (int i = 0; i < n && ! fader.settled(); ++i)
                fader.next();
            if (! cur.sameButStep (c.want) || restart)
                kill();  // (a new reader starts when it moves)
            restart = false;
            chokeLeft = -1;
            handWas = false;  // (0.6.1: a hand letting go never moves the cue)
            return;
        }
        // the speed, frame by frame, and the read level (none at rest, slewed so an instant start does not click; a
        // choke fades it out over 5 ms)
        const bool soundedBefore = level > 0.0;  // (at this part's first frame, where a new read starts)
        for (int i = 0; i < n; ++i)
        {
            spd[(size_t) i] = advance();
            fad[(size_t) i] = fader.next();
            handWas = platter.handOn();
            const double target = record::speedGain (spd[(size_t) i]);
            level = level < target ? std::min (target, level + levelStep) : std::max (target, level - levelStep);
            double k = 1.0;
            if (chokeLeft >= 0)
            {
                k = (double) chokeLeft / (double) fadeLen;
                chokeLeft = std::max (0, chokeLeft - 1);
            }
            lvl[(size_t) i] = level * k;
        }
        // what it reads: another source, bake, engine, filter or range (or a needle drop) crossfades; another step
        // (a key or speed change) carries on
        if (cur.kind == DeckReader::Kind::none || restart || ! cur.sameButStep (c.want))
            switchTo (c, spd[0], soundedBefore);
        else
            cur.step = c.want.step;
        restart = false;
        // black's moving filter: the hits in this part (the record starting, a drop, a push forward, a slice start
        // passed while it plays)
        int hitCount = 0;
        if (cur.moving())
            hitCount = findHits (c, n);
        // the crossfade's gains, frame by frame
        for (int i = 0; i < n; ++i)
        {
            if (xfade > 0)
            {
                const double x = (double) xfade / (double) fadeLen;
                fadeIn[(size_t) i] = 0.5 - 0.5 * std::cos (std::numbers::pi * (1.0 - x));
                --xfade;
            }
            else
                fadeIn[(size_t) i] = 1.0;
        }
        std::fill (dryL.begin(), dryL.begin() + n, 0.0f);
        std::fill (dryR.begin(), dryR.begin() + n, 0.0f);
        run (cur, c, n, false, hitCount);
        if (old.kind != DeckReader::Kind::none)
        {
            run (old, c, n, true, 0);
            if (xfade == 0)
                old = {};
        }
        for (auto& b : buses)
            b.run (dryL.data(), dryR.data(), n);
        for (int i = 0; i < n; ++i)
        {
            const double g = lvl[(size_t) i] * fad[(size_t) i];
            const auto a = (float) ((double) dryL[(size_t) i] * g), b = (float) ((double) dryR[(size_t) i] * g);
            left[i] += std::isfinite (a) ? a : 0.0f;
            right[i] += std::isfinite (b) ? b : 0.0f;
        }
        needle = (double) c.start + cur.heard();
        if (chokeLeft == 0)
            kill();  // (faded out: silent until the new sample comes, resetCue)
        publish();
    }

    double needlePos() const { return needle; }
    double cuePos() const { return cue; }
    double cueBeatNow() const { return cueWaits ? std::numeric_limits<double>::quiet_NaN() : cueBeat; }
    bool synced() const { return syncedNow; }
    double faderNow() const { return fader.now(); }
    void resetCue (int64_t rangeStart)
    {
        needle = cue = (double) rangeStart;
        cueWaits = true;  // (a new sample: following the song it starts from the range's start at the next DAW start)
        cueBeat = 0.0;
        chokeLeft = -1;
    }

private:
    static constexpr double fadeSeconds = 0.005;
    // the cue's beat: the DAW's beat now while it plays, else the next DAW start's
    void anchor (double beat, bool playing)
    {
        cueWaits = ! playing || ! std::isfinite (beat);
        cueBeat = cueWaits ? 0.0 : beat;
    }
    static double wrap (double x, int64_t start, int64_t n)
    {
        if (n <= 0 || ! std::isfinite (x))
            return (double) start;
        double r = x - (double) start;
        r -= std::floor (r / (double) n) * (double) n;
        return (double) start + std::clamp (r, 0.0, (double) n - 1e-6);
    }

    bool idleBuses() const
    {
        for (auto& b : buses)
            if (! b.idle())
                return false;
        return true;
    }

    void publish()
    {
        auto bakeOf = [] (const DeckReader& r) { return r.baked; };
        auto copyOf = [] (const DeckReader& r) { return r.baked == nullptr ? r.copy : nullptr; };
        // cleanUp reads [0] then [1]. Publish the fading reader first so a pointer
        // moving from cur to old never disappears between those two loads.
        uses[1].store (bakeOf (old));
        uses[0].store (bakeOf (cur));
        usesCopy[1].store (copyOf (old));
        usesCopy[0].store (copyOf (cur));
    }

    // cue mode (0.5.1): while the DAW plays, the needle is where the song is: the cue at the song's beat 0, on from
    // there at speed 1 (the range's own beats: source frames a beat = ratio / beats a frame), looping in the range.
    // While nothing else has the record (no hand, no pattern, no push, the motor at full speed) a needle more than
    // 2 ms away from there is put back (5 ms crossfade): the DAW starting or jumping, a hand or a pattern let go
    void followSong (const DeckCtx& c)
    {
        syncedNow = false;
        if (! settings.sync || ! c.playing || c.n <= 0 || ! std::isfinite (c.beat))
            return;
        const double beat = c.beat + (double) partAt * bpf;  // (this part's first frame)
        if (cueWaits)
            anchor (beat, true);  // (the DAW plays and the cue still waits: a project opened as it plays)
        const double ratio = c.ratio > 0.0 && std::isfinite (c.ratio) ? c.ratio : 1.0;
        // (0.6.1) the cue on the beat it was set on; a project from before 0.6.1 has its cue on the song's beat 0
        const double want = wrap (cue + (beat - cueBeat) * ratio / bpf, c.start, c.n);
        if (scratching || hasWaiting || platter.handOn() || platter.driven() || platter.pushed() || platter.motorSpeed() < 1.0)
            return;
        syncedNow = true;
        double d = std::abs (needle - want);
        d = std::min (d, (double) c.n - d);  // (round the loop)
        if (d > 0.002 * sampleRate * ratio || std::abs (platter.speed() - 1.0) > 1e-9)
        {
            platter.settle();
            if (d > 0.002 * sampleRate * ratio)
            {
                needle = want;
                restart = true;
            }
        }
    }

    // --- scratch patterns ---
    double cycleSeconds() const { return cycleBeats / (bpf * sampleRate); }
    int shapeOf (const Pattern& p) const
    {
        const int s = p.shape >= 0 && p.shape < scratch::numShapes ? p.shape : settings.pattern;
        return std::clamp (s, 0, scratch::numShapes - 1);
    }
    static double beatsOf (double b) { return std::isfinite (b) && b > 0.0 ? std::clamp (b, 0.125, 16.0) : 1.0; }
    double strokeOf (const Pattern& p) const
    {
        const double ratio = ratioNow > 0.0 && std::isfinite (ratioNow) ? ratioNow : 1.0;
        return scratch::stroke (scratch::shapeDef (shapeNow), p.n / (ratio * sampleRate), cycleSeconds(), p.strength);
    }

    // a waiting pattern starts: the needle where its hand has the record at its phase (the slice's start at a cycle's
    // start), read from there (5 ms crossfade when the record sounds), black's moving filter opening on it
    void beginPattern (const DeckCtx& c)
    {
        hasWaiting = false;
        if (c.n <= 0 || c.source == nullptr)
            return;
        running = waiting;
        scratching = true;
        bpf = c.beatsPerFrame > 0.0 && std::isfinite (c.beatsPerFrame) ? c.beatsPerFrame : 2.0 / sampleRate;
        ratioNow = c.ratio;
        cycleBeats = beatsOf (settings.patternBeats);
        shapeNow = shapeOf (running);
        phase = std::isfinite (running.into) && running.into > 0.0 ? std::fmod (running.into / cycleBeats, 1.0) : 0.0;
        strokeSec = strokeOf (running);
        const double ratio = c.ratio > 0.0 && std::isfinite (c.ratio) ? c.ratio : 1.0;
        needle = wrap (running.at + strokeSec * scratch::hand (scratch::shapeDef (shapeNow), phase) * sampleRate * ratio, c.start, c.n);
        restart = true;
        hitNext = true;
        capNow = scratch::fader (scratch::shapeDef (shapeNow), phase, cycleBeats, scratch::faderTravelSeconds / cycleSeconds());
    }

    void stopPattern()
    {
        if (! scratching)
            return;
        scratching = false;
        platter.letGo();
        fader.set (record::faderGain (settings));  // the fader back where the person has it
        capNow = 1.0;
    }

    // one frame of the platter: a pattern's hand when one runs (and its fader), else the platter as it is
    double advance()
    {
        if (! scratching)
            return platter.step();
        const scratch::Def* d = &scratch::shapeDef (shapeNow);
        const double x0 = strokeSec * scratch::hand (*d, phase);
        double next = phase + bpf / cycleBeats;
        if (next >= 1.0)
        {
            // a new cycle: it takes the record row's pick and length (and the tempo) as they are now
            const double over = (next - 1.0) * cycleBeats;  // beats into the new cycle
            cycleBeats = beatsOf (settings.patternBeats);
            shapeNow = shapeOf (running);
            d = &scratch::shapeDef (shapeNow);
            strokeSec = strokeOf (running);
            next = std::min (over / cycleBeats, 0.999999);
        }
        const double x1 = strokeSec * scratch::hand (*d, next);
        phase = next;
        const double v = platter.drive ((x1 - x0) * sampleRate);
        capNow = scratch::fader (*d, phase, cycleBeats, scratch::faderTravelSeconds / cycleSeconds());
        const double g = record::faderGain (capNow, settings.curve, settings.cutIn, false) * running.gain;
        fader.set (std::isfinite (g) ? g : 0.0);
        if (running.stopAfter >= 0 && --running.stopAfter <= 0)
            stopPattern();
        return v;
    }

    // a new read from the needle; the old one fades out over 5 ms while the record sounds
    void switchTo (const DeckCtx& c, double speedNow, bool sounding)
    {
        // (sounding: as the part began, not as it ends, so the crossfade does not hang on where a block ends)
        const bool fade = cur.kind != DeckReader::Kind::none && sounding;
        if (fade)
        {
            old = cur;
            xfade = fadeLen;
        }
        else
        {
            old = {};
            xfade = 0;
        }
        cur = c.want;
        start (cur, c, needle - (double) c.start, speedNow);
        passAt = needle;
        publish();
    }

    // the read from `at` (source frames into the range), at the speed it has now
    void start (DeckReader& r, const DeckCtx& c, double at, double speedNow)
    {
        const double place = at * r.perSource;
        r.pos = place;
        r.made = 0;
        r.frame = 0;
        r.stepNow = r.step * speedNow;
        if (r.kind != DeckReader::Kind::machine)
            return;
        const MachineOuts& o = *c.outs;
        const bool moving = r.moving();
        const machine::Output& fixed = o.of (r.machine, r.filter);
        r.fpt = moving ? o.moving.steps().framesPerTick() / o.moving.factor() : fixed.framesPerTick();
        // the run-in: the output stage's memory filled from what came before (when it moves)
        const int preroll = std::abs (speedNow) > 1e-9 ? (int) std::ceil ((r.machine == machine::Kind::grey ? 0.004 : 0.0015) * sampleRate) : 0;
        // (purple: no key-on: the needle is on a record that turns, the voice plays on)
        const auto firstTick = -(int64_t) std::ceil ((double) preroll / r.fpt);
        r.made = firstTick;
        r.pos = place + (double) firstTick * r.stepNow;
        r.ph = (int64_t) std::llround (r.pos * (r.machine == machine::Kind::purple ? 4096.0 : (r.machine == machine::Kind::cyan ? 2048.0 : 65536.0)));
        r.cyanF.reset();
        if (moving)
            r.out.reset (0.0, 1.0e9, firstTick, -preroll, o.moving);
        else
            r.out.steps.reset (firstTick, -preroll);
        r.frame = -preroll;
        std::array<double, window> steady;
        steady.fill (speedNow);
        for (int done = 0; done < preroll;)
        {
            const int m = std::min (window, preroll - done);
            std::array<float, window> sl {}, sr {};
            circuit (r, c, sl.data(), sr.data(), m, steady.data(), Weight::none, 0);
            done += m;
        }
        r.frame = 0;
    }

    static int busOf (const DeckReader& r)
    {
        if (r.machine == machine::Kind::grey)
            return 2;
        if (r.machine == machine::Kind::purple)
            return 3;
        if (r.machine != machine::Kind::black)
            return -1;
        return blackBus (r.filter);
    }

    // black's 20-bit step; grey's comes as its phase step, purple's as its 4.12 step (just under 4x at most)
    static double blackStep (double x) { return std::round (x * 1048576.0) / 1048576.0; }

    // one reader's n frames into the dry buffers (old: fading out)
    void run (DeckReader& r, const DeckCtx& c, int n, bool fadingOut, int hitCount)
    {
        std::array<float, window> l {}, rr {};
        if (r.kind == DeckReader::Kind::clean)
            clean (r, l.data(), rr.data(), n);
        else
        {
            const Weight w = fadingOut ? Weight::fadeOut : Weight::fadeIn;
            if (hitCount > 0 && r.moving())
            {
                // split where the hits land (the filter takes one at a time)
                int from = 0;
                for (int h = 0; h <= hitCount; ++h)
                {
                    const int to = h < hitCount ? hits[(size_t) h] : n;
                    if (to > from)
                        circuit (r, c, l.data() + from, rr.data() + from, to - from, spd.data() + from, w, from);
                    if (h < hitCount)
                        r.out.hitAt = r.out.steps.frame;  // the frame `to`, oversampled
                    from = std::max (from, to);
                }
            }
            else
                circuit (r, c, l.data(), rr.data(), n, spd.data(), w, 0);
        }
        for (int i = 0; i < n; ++i)
        {
            const double g = fadingOut ? 1.0 - fadeIn[(size_t) i] : fadeIn[(size_t) i];
            dryL[(size_t) i] += (float) ((double) l[(size_t) i] * g);
            dryR[(size_t) i] += (float) ((double) rr[(size_t) i] * g);
        }
    }

    // clean: the windowed sinc at the speed's rate (its cutoff follows it), wrapping in the range
    void clean (DeckReader& r, float* outL, float* outR, int n)
    {
        const float* x0 = r.audio->channel (0) + r.first;
        const float* x1 = r.audio->channel (r.audio->channels() > 1 ? 1 : 0) + r.first;
        const auto count = (double) r.count;
        interp::Taps taps;
        for (int i = 0; i < n; ++i)
        {
            const double rate = spd[(size_t) i] * r.step;
            r.pos -= std::floor (r.pos / count) * count;
            if (lvl[(size_t) i] > 0.0)
            {
                const double fl = std::floor (r.pos);
                interp::sincTaps (r.pos - fl, std::max (1.0, std::abs (rate)), taps);
                const auto idx = (int64_t) fl;
                outL[i] = (float) interp::readWrapped (x0, r.count, idx, taps);
                outR[i] = (float) interp::readWrapped (x1, r.count, idx, taps);
            }
            else
                outL[i] = outR[i] = 0.0f;
            r.pos += rate;
            r.stepNow = rate;
        }
    }

    // the crossfade's level for a reader's steps and pulses to the buses (none: a run-in, heard by nobody)
    enum class Weight : uint8_t { none, fadeIn, fadeOut };

    // a machine's read at the speeds (frame by frame), its DAC and output stage (Output, Moving), the fixed outputs'
    // steps and pulses to the record's own buses at the crossfade's level (frame `at` of the part on). purple: the
    // sound chip's voice at a 4.12 step that follows the speed (backwards too: the chip cannot, the record can), no
    // key-on, wrapping in the range
    void circuit (DeckReader& r, const DeckCtx& c, float* outL, float* outR, int n, const double* speeds, Weight weight, int at)
    {
        const MachineOuts& o = *c.outs;
        const bool pur = r.machine == machine::Kind::purple;
        const bool cyn = r.machine == machine::Kind::cyan;
        const bool pcm = pur || cyn;
        const machine::Recording& rec = pcm || r.rec == nullptr ? emptyRecording() : *r.rec;
        const int64_t total = pcm ? (r.audio != nullptr ? r.audio->frames() : 0) : rec.frames();
        const int32_t* x0 = pcm ? nullptr : rec.adc[0].data();
        const int32_t* x1 = pcm ? nullptr : rec.adc[rec.adc[1].empty() ? 0 : 1].data();
        const float* p0 = pcm && total > 0 ? r.audio->channel (0) : nullptr;
        const float* p1 = pcm && total > 0 ? r.audio->channel (r.audio->channels() > 1 ? 1 : 0) : nullptr;
        const int64_t count = r.count;
        const bool blk = r.machine == machine::Kind::black;
        const double gain = machine::driveGain (c.mach.drive);
        const int16_t* stored = blk || pcm ? nullptr : machine::grey::stored();
        const double scale = pcm ? machine::driveBack (c.mach.drive) / 32768.0
                                 : machine::driveBack (c.mach.drive) / (total > 0 ? rec.gain : 1.0)
                                       * (blk ? machine::black::level / 2048.0 : machine::circuit::greyLevel / 32768.0);
        const bool moving = r.moving();
        const int over = moving ? o.moving.factor() : 1;
        const int64_t f0 = r.out.steps.frame;
        auto index = [&] (int64_t k) {
            k = ((k % count) + count) % count;
            return std::clamp<int64_t> (r.first + k, 0, std::max<int64_t> (0, total - 1));
        };
        auto read = [&] (int64_t j, double& a, double& b) {
            const auto f = std::clamp<int64_t> ((r.out.steps.frame - f0) / over, 0, n - 1);
            const double sp = speeds[f] * r.step;
            a = b = 0.0;
            if (total > 0)
            {
                if (blk)
                {
                    r.pos -= std::floor (r.pos / (double) count) * (double) count;
                    const int64_t i = index ((int64_t) r.pos);
                    a = machine::black::code (x0[i], gain) * scale;
                    b = machine::black::code (x1[i], gain) * scale;
                    r.stepNow = blackStep (sp);
                    r.pos += r.stepNow;
                }
                else if (pur)
                {
                    const int64_t whole = count << 12;
                    r.ph = ((r.ph % whole) + whole) % whole;
                    const int64_t k = r.ph >> 12;
                    const int phase = (int) ((r.ph >> 4) & 0xff);
                    auto value = [&] (const float* x, int64_t i) { return (int) (x[index (i)] * 32768.0f); };
                    a = machine::purple::level (machine::gauss::read (phase, value (p0, k), value (p0, k + 1), value (p0, k + 2), value (p0, k + 3)), gain) * scale;
                    b = machine::purple::level (machine::gauss::read (phase, value (p1, k), value (p1, k + 1), value (p1, k + 2), value (p1, k + 3)), gain) * scale;
                    const int64_t inc = std::clamp<int64_t> (std::llround (sp * 4096.0), -machine::gauss::maxStep, machine::gauss::maxStep);
                    r.stepNow = (double) inc / 4096.0;
                    r.ph += inc;
                }
                else if (cyn)
                {
                    const int64_t whole = count << 11;
                    r.ph = ((r.ph % whole) + whole) % whole;
                    const int64_t k = r.ph >> 11, fr = r.ph & 2047;
                    const int64_t i0 = index (k), i1 = index (k + 1);
                    const int a0 = machine::cyan::sample16 (p0[i0], gain), b0 = machine::cyan::sample16 (p1[i0], gain);
                    const int a1 = machine::cyan::sample16 (p0[i1], gain), b1 = machine::cyan::sample16 (p1[i1], gain);
                    a = (double) machine::cyan::between (a0, a1, fr) * scale;
                    b = (double) machine::cyan::between (b0, b1, fr) * scale;
                    r.cyanF.process (c.mach.cyanFilter, a, b);
                    const int64_t inc = std::clamp<int64_t> (std::llround (sp * 2048.0), -machine::cyan::maxStep, machine::cyan::maxStep);
                    r.stepNow = (double) inc / 2048.0;
                    r.ph += inc;
                }
                else
                {
                    const int64_t whole = count << 16;
                    r.ph = ((r.ph % whole) + whole) % whole;
                    const int64_t i = r.ph >> 16, fr = r.ph & 0xFFFF;
                    auto value = [&] (int32_t adc) { return (int) stored[machine::grey::sample16 (adc, gain) + 32768]; };
                    const int64_t i0 = index (i), i1 = index (i + 1);
                    a = (double) machine::grey::between (value (x0[i0]), value (x0[i1]), fr) * scale;
                    b = (double) machine::grey::between (value (x1[i0]), value (x1[i1]), fr) * scale;
                    const int64_t inc = std::llround (sp * 65536.0);
                    r.stepNow = (double) inc / 65536.0;
                    r.ph += inc;
                }
            }
            r.made = j + 1;
        };
        const int bus = busOf (r);
        if (moving)
            o.moving.run (r.out, read, outL, outR, n);
        else if (bus >= 0)
        {
            auto keep = [&] (int i, double a, double b, double d) {
                const double x = fadeIn[(size_t) (at + i)];
                const double w = weight == Weight::fadeIn ? x : (weight == Weight::fadeOut ? 1.0 - x : 0.0);
                if (w > 0.0)
                    buses[(size_t) bus].add (at + i, a * w, b * w, d);
            };
            o.of (r.machine, r.filter).run (r.out.steps, read, outL, outR, n, keep);
        }
        else
            o.of (r.machine, r.filter).run (r.out.steps, read, outL, outR, n);
        r.frame += n;
    }

    // black's moving filter: the frames in this part where it opens (at most hits.size())
    int findHits (const DeckCtx& c, int n)
    {
        int count = 0;
        auto add = [&] (int i) {
            if (count < (int) hits.size() && (count == 0 || hits[(size_t) count - 1] < i))
                hits[(size_t) count++] = i;
        };
        if (hitNext)
        {
            add (0);
            hitNext = false;
        }
        // (the needle as the platter moves it, frame by frame from the read's start: the same at any block size)
        double at = passAt;
        const double end = (double) (c.start + c.n), len = (double) c.n;
        for (int i = 0; i < n; ++i)
        {
            const double v = spd[(size_t) i];
            if (v >= 0.5 && lastSpeed < 0.5)
                add (i);  // a push forward
            lastSpeed = v;
            const double next = at + v * c.ratio;
            if (v >= 0.5)
                for (int k = 0; k < c.numStarts; ++k)
                {
                    // a slice start passed going forward (the needle wraps at the range's end)
                    const auto s = (double) c.starts[k];
                    if ((s > at && s <= next) || (next >= end && s <= next - len))
                    {
                        add (i);
                        break;
                    }
                }
            at = next >= end ? next - len : (next < (double) c.start ? next + len : next);
        }
        passAt = at;
        return count;
    }

    // scratch patterns: the one waiting for its 16th, the one running (its shape, cycle, stroke in seconds of groove,
    // where it is in its cycle, its fader before the curve)
    Pattern waiting, running;
    bool syncedNow = false;
    bool hasWaiting = false, scratching = false;
    int shapeNow = 0;
    double cycleBeats = 1.0, strokeSec = 0.0, phase = 0.0, capNow = 1.0, bpf = 0.0, ratioNow = 1.0;
    double sampleRate = 48000.0, levelStep = 1.0, level = 0.0, lastSpeed = 0.0;
    double needle = 0.0, cue = 0.0, passAt = 0.0;
    double cueBeat = 0.0;    // the DAW's beat the cue is on while following the song (0.6.1; before: the song's beat 0)
    bool cueWaits = false;   // set while the DAW was stopped: the next DAW start is its beat
    bool motorSet = false, recovering = false;
    int partAt = 0;  // frames into the render call where the part being rendered starts  // the motor as last given to the platter; spinning up after a hold
    double startSet = -1.0, stopSet = -1.0;
    bool dawPlaying = false, restart = false, hitNext = false, handWas = false;
    int fadeLen = 240, xfade = 0, chokeLeft = -1;
    record::Settings settings;
    record::Ramp fader;
    DeckReader cur, old;
    std::array<machine::ModeBus, 6> buses;  // its own fixed outputs (bright, dark, grey, purple, less bright, less dark): the fader comes after them
    std::array<double, window> spd {}, lvl {}, fadeIn {}, fad {};
    std::array<float, window> dryL {}, dryR {};
    std::array<int, 8> hits {};
};
} // namespace


// --------------------------------------------------------------------------------------------------------------

uint64_t mix64 (uint64_t x)  // splitmix64
{
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

struct Engine::Impl
{
    static constexpr int noteSlots = 24;
    static constexpr int rangeSlot = rangePad;
    static constexpr int numSlots = numPads + 1 + noteSlots;
    static constexpr double noteSlotSeconds = 60.0;  // a keys-mode note not played for this long lets its bake go
    static constexpr int scanId = 4000;  // the lazy chop playback's voice

    struct Pad
    {
        std::atomic<int64_t> start { 0 }, end { 0 };
        PadParams params;
        Resolved res;          // as it is (no transpose), this block
        // (0.7.4) what res was resolved from: resolve () reads only these, so the same ones give the same res (it
        // ran 65 times a block in every engine, a pow and a log2 each)
        struct ResFrom
        {
            double tune = 0.0, fine = 0.0, bpm = 0.0, key = 0.0, cents = 0.0, speed = 0.0, host = 0.0;
            bool sync = false, loop = false, drums = false, valid = false;
            Mode mode = Mode::stretch;
        } resFrom;
        bool shares = false;   // plays its part of the range's bake, this block
        std::atomic<bool> sharesNow { false }, playing { false };
        std::atomic<float> position { 0.0f };
    };

    // One bake: what a slice at one transpose wants, and the bake once it is ready. Slot i < numPads is slice i as
    // it is (unused while it shares the range's bake), slot rangeSlot is the range; the others hold keys-mode notes
    // and are reused, the least recently played first.
    struct Slot
    {
        int pad = -1;            // audio thread; -1 = free
        double transpose = 0.0;  // audio thread
        int64_t lastUse = 0;     // audio thread: engine frame of the last note
        BakeKey published;       // audio thread
        BakeKey heldOffline;     // (0.7.0 round 2) audio thread: the key the last offline block had (a mid-note wait needs it to hold)
        Published<BakeKey> wanted;
        Published<BakeKey> refused;  // (0.7.0 sweep) the baker's: a key it will not bake (memory), played live
        std::atomic<Baked*> ready { nullptr };
        std::atomic<uint64_t> rank { 0 };      // the block it was last played in (the baker's order)
        std::atomic<uint8_t> bakeState { 0 };  // PadStatus::Bake, kept by the baker (it alone frees bakes)
        // baker side
        BakeKey seen;
        std::chrono::steady_clock::time_point seenAt {};

        // Baker only. The audio thread may already have published the live
        // fallback or a new request. Refuse only the request we actually tried.
        void refuseSeen()
        {
            refused.write (seen);
            bakeState.store ((uint8_t) PadStatus::Bake::none);
        }
    };

    std::array<Pad, numPads + 1> pads;  // the slices, then the range (rangePad)
    std::array<Slot, numSlots> slots;
    int ahead = -1; // audio thread only, at most one speculative note in an unused slot
    std::array<Voice, maxVoices> voices;
    bool drumCell = false;
    bool repitchOnly = false;  // (0.7.1) setRepitchOnly
    bool noHold = false;       // (0.7.5) setNoHold
    uint64_t voiceOrder = 0;
    int64_t framesDone = 0;
    double sr = 48000.0;

    // source: owned on the message side, borrowed by the audio thread
    mutable std::mutex sourceMutex;
    std::shared_ptr<const Source> owner;
    std::atomic<const Source*> pending { nullptr };
    const Source* active = nullptr;
    std::atomic<const Source*> usingSource { nullptr };
    bool switching = false;

    Published<SampleInfo> infoIn;
    SampleInfo info;          // this block
    double hostBpm = 0.0;     // this block
    bool infoSame = false;    // (0.7.4) this block: resolve's part of info and the host tempo as the last block's
    // the DAW's beat (setBeat, audio thread): at the block's first frame, and whether it plays; beats a frame
    double beatNow = 0.0, beatsPerFrame = 0.0;
    bool beatPlaying = false;
    std::atomic<bool> nonRealtime { false }, useRubberBand { stretch::haveRubberBand() }, baking { true },
        context { true }, declick { true }, stagger { true }, melodyExact { Engine::melodyExactDefault };
    MelodyEnvelope melodyEnvelope;
    std::atomic<float> glideMs { 0.0f };
    double lastMelodyTranspose = 0.0;
    bool hasLastMelody = false;
    std::atomic<VelocityCurve> velocityCurve { VelocityCurve::linear };
    int liveStarts = 0;  // audio thread
    // Starting a live stretch costs a few ms of its work at once (the stretcher is primed, so the note sounds on its
    // trigger sample). Notes that start together before their bakes are ready (a chord, sixteen pads on one beat)
    // would put all of that in one block: they take turns, one stretcher a chunk, and the others play at their key
    // meanwhile (the voice's bridge). Counted in the engine's time, so it does not depend on the host's blocks.
    struct PrimeGate
    {
        double credit = 1.0;
        int64_t at = 0;
        // a stretcher to prime at frame `now`: the chunks it waits for its turn
        int take (int64_t now)
        {
            credit = std::min (1.0, credit + (double) std::max<int64_t> (0, now - at) / (double) chunk);
            at = std::max (at, now);
            credit -= 1.0;
            return credit >= 0.0 ? 0 : (int) std::ceil (-credit - 1e-9);
        }
    } primeGate;  // audio thread
    std::atomic<uint64_t> keysPublished { 0 }, keysSeen { 0 };
    std::array<std::atomic<uint64_t>, 2> sounding {};  // notes 0..127 heard at the end of the last block

    // the machine (Machine.h): the baker makes the copy of the source the engine asks for (copyWant, a
    // machine::copyCode from the audio thread) and swaps it in; the audio thread takes it once per block (copyActive)
    std::atomic<machine::Copy*> copyReady { nullptr };
    std::atomic<uint8_t> copyWant { 0 };
    std::atomic<bool> copyCancel { false };     // the copy being made is no longer wanted
    // (0.7.0 sweep) a copy (or the spares) the baker could not allocate: given up for that source and code, so its
    // notes play clean and an offline render does not wait for it
    std::atomic<uint64_t> copyFailedSource { 0 }, spareFailedSource { 0 };
    std::atomic<uint8_t> copyFailedCode { 0 };
    const machine::Copy* copyActive = nullptr;  // audio thread, this block
    // (0.6.4, 레네: purple sounded bright, then dark, after a switch to it) copies made ahead, while the baker has
    // nothing else to do, for the machines not playing: the source now, at the engine's clarity, record speed and
    // record level, so a switch plays the machine from its first note (until its copy was made the notes played
    // clean, without the machine's output filter; black and grey the same, shorter). By Kind; sources up to
    // spareSeconds (memory). The audio thread plays one when the wanted copy is not there; the baker then makes it the
    // wanted one (and the one it replaces a spare again)
    std::array<std::atomic<machine::Copy*>, 5> spares {};
    std::atomic<uint8_t> spareStyle { 0 };  // audio thread → baker: the clarity (low four bits) and record speed
    static constexpr double spareSeconds = 90.0;
    machine::Kind machineNow = machine::Kind::clean;  // audio thread, this block: the machine that plays (a built one)
    uint64_t copySerial = 0;                    // baker thread
    MachineOuts outs;                           // the machines' output stages at the engine's rate
    mutable std::array<machine::ModeBus, 6> buses;  // the fixed outputs' modes after the voices: bright, dark, grey, purple, less bright, less dark
    machine::Hiss hiss;                         // black's and grey's, while they sound
    machine::Board board;                       // purple's board after the voices: its coupling highpass
    std::atomic<bool> hissOn { true };
    std::atomic<double> recordDb { std::numeric_limits<double>::quiet_NaN() };  // black, grey: NaN = automatic
    // black's moving filter: each slice's envelope at its last hit (a new hit starts from where it is)
    struct Hit
    {
        int64_t frame = std::numeric_limits<int64_t>::min();
        double e = 0.0;
    };
    std::array<Hit, numPads + 1> hits {};
    std::atomic<int> inUse { 0 };

    // the record (0.5.0 step 6): its settings (any one thread), a needle a project gives it, what it reads this block
    Deck deck;
    Published<record::Settings> recordIn;
    std::atomic<bool> needlePending { false };
    std::atomic<double> needleWant { 0.0 }, cueWant { 0.0 }, cueBeatWant { 0.0 };
    record::Brake brake;  // the hold (0.6.1) on the pads' sound (the record has its own: its motor)
    Published<Engine::RecordStatus> recordOut;
    DeckCtx deckCtx;  // audio thread, this block
    std::array<int64_t, numPads> deckStarts {};
    int numDeckStarts = 0;

    // lazy chop
    bool scanning = false;  // audio thread
    bool scanArmed = false, scanCuts = false;
    uint32_t scanSession = 0, scanPass = 0;
    int64_t scanEnd = 0;
    static constexpr uint32_t scanKeysSize = 512;
    std::array<Engine::ScanKey, scanKeysSize> scanKeys {};
    std::atomic<uint32_t> scanKeysRead { 0 }, scanKeysWrite { 0 };
    double scanPos = 0.0;   // audio thread: source frame being played
    std::atomic<bool> scanOut { false };
    std::atomic<double> scanPosOut { 0.0 };
    static constexpr uint32_t tapRingSize = 512;
    std::array<std::atomic<int64_t>, tapRingSize> tapRing {};
    std::atomic<uint32_t> tapWrite { 0 };
    uint32_t tapRead = 0;  // the reader's

    std::atomic<uint64_t> epoch { 0 }, blocks { 0 };

    // baker
    std::thread baker;
    std::mutex bakeMutex;
    std::condition_variable bakeCv, readyCv;
    bool running = false;
    std::atomic<int> urgentSlot { -1 }, bakingSlot { -1 };
    std::atomic<bool> hitWaiting { false };  // (0.7.1) a note started on a slot without its bake (the gate's first)
    std::atomic<int> hitSlot { -1 };         // (0.7.1) that slot: first until its exact bake (the quick pass is not it)
    std::atomic<bool> cancelBake { false };
    std::atomic<bool> quitting { false };  // (0.7.0 sweep) stopBaker: no new bake or copy starts
    std::atomic<int> done { 0 };
    struct Retired
    {
        Baked* baked = nullptr;
        std::shared_ptr<const Source> source;
        uint64_t epoch = 0;
        machine::Copy* copy = nullptr;
    };
    std::vector<Retired> retired;  // baker thread only (and the destructor)
    std::vector<std::shared_ptr<const Source>> sourcesToRetire;  // guarded by sourceMutex

    Impl()
    {
        interp::kaiser (16);
        (void) Deck::emptyRecording();
        for (size_t i = 0; i < voices.size(); ++i)
        {
            voices[i].liveCounter = &liveStarts;
            voices[i].lead = (int) (i % 4) * (chunk / 4);
        }
        for (int i = 0; i <= numPads; ++i)
            slots[(size_t) i].pad = i;
        pads[(size_t) rangePad].params.attack = 0.001;  // the lazy chop playback: a one-shot of the range
        infoIn.write ({});
        recordIn.write ({});
        recordOut.write ({});
    }

    ~Impl()
    {
        stopBaker();
        for (auto& s : slots)
            delete s.ready.exchange (nullptr);
        delete copyReady.exchange (nullptr);
        for (auto& sp : spares)
            delete sp.exchange (nullptr);
        for (auto& r : retired)
        {
            delete r.baked;
            delete r.copy;
        }
    }

    void startBaker()
    {
        std::lock_guard lk (bakeMutex);
        if (running)
            return;
        running = true;
        baker = std::thread ([this] { bakerLoop(); });
    }

    void stopBaker()
    {
        {
            std::lock_guard lk (bakeMutex);
            running = false;
            quitting = true;
            cancelBake = true;
            copyCancel = true;  // (0.7.0 sweep) the copy too: a long source's took half a minute to finish
        }
        bakeCv.notify_all();
        readyCv.notify_all();
        if (baker.joinable())
            baker.join();
        cancelBake = false;
        copyCancel = false;
        quitting = false;
    }

    Region regionOf (const Pad& p) const
    {
        Region r;
        if (active == nullptr)
            return r;
        r.audio = &active->audio;
        const int64_t frames = active->audio.frames();
        r.start = std::clamp<int64_t> (p.start.load (std::memory_order_relaxed), 0, frames);
        const int64_t end = std::clamp<int64_t> (p.end.load (std::memory_order_relaxed), r.start, frames);
        r.n = end - r.start;
        r.reverse = p.params.reverse;
        r.loop = p.params.play == Play::loop;
        return r;
    }

    // the part a voice plays: the one its note started on, read the way the slice plays now (or played last, for
    // an orphan)
    Region regionOf (const Voice& v, const PadParams& params) const
    {
        Region r;
        if (active == nullptr)
            return r;
        r.audio = &active->audio;
        r.start = v.regStart;
        r.n = v.regN;
        r.reverse = params.reverse;
        r.loop = params.play == Play::loop;
        return r;
    }

    // a pad's res for this block, from its last one when what it reads is the same, to the bit (-0 and 0 apart; a
    // NaN of the same bits gives the same res)
    // infoSame: the sample's part and the host tempo as the last block's (every pad is resolved every block, so each
    // one's resFrom holds the last block's)
    void resolvePad (Pad& p, bool infoSame)
    {
        auto& f = p.resFrom;
        auto same = [] (double a, double b) { return std::bit_cast<uint64_t> (a) == std::bit_cast<uint64_t> (b); };
        if (f.valid && same (f.tune, p.params.tune) && same (f.fine, p.params.fine)
            && (infoSame
                || (same (f.bpm, info.bpm) && same (f.key, info.key) && same (f.cents, info.cents) && same (f.speed, info.speed) && same (f.host, hostBpm)
                    && f.sync == info.sync && f.loop == info.loop && f.drums == info.drums && f.mode == info.mode)))
            return;
        p.res = resolve (p.params, info, hostBpm);
        f = { p.params.tune, p.params.fine, info.bpm, info.key, info.cents, info.speed, hostBpm, info.sync, info.loop, info.drums, true, info.mode };
    }

    Resolved resolved (int pad, double transpose, bool melody = false) const
    {
        const Pad& p = pads[(size_t) pad];
        return transpose == 0.0 && ! melody ? p.res : resolve (p.params, info, hostBpm, transpose, melody);
    }

    // a slice that plays the sample as it is, inside the range, plays its part of the range's bake (when the range
    // bakes at all: process checks that)
    bool sharesRange (int pad) const
    {
        if (pad < 0 || pad >= numPads || ! pads[(size_t) pad].params.plain())
            return false;
        const Region r = regionOf (pads[(size_t) pad]), whole = regionOf (pads[(size_t) rangePad]);
        return r.n > 0 && whole.n > 0 && r.start >= whole.start && r.start + r.n <= whole.start + whole.n;
    }

    // where the drum switch cuts a bake of [start, end) (relative to start; it keeps the attack at each): every slice
    // start in it, and every slice end inside it. A slice can end where none starts (a skipped part after it); cut
    // only at starts, the skipped audio would be stretched into its tail. An end that is a start too comes twice
    // (the bake drops repeats)
    template <typename F>
    void sliceCuts (int64_t start, int64_t end, F&& f) const
    {
        for (int i = 0; i < numPads; ++i)
        {
            const auto& p = pads[(size_t) i];
            const int64_t a = p.start.load (std::memory_order_relaxed), b = p.end.load (std::memory_order_relaxed);
            if (b > a && a >= start && a < end)
                f (a - start);
            if (b > a && b > start && b < end)
                f (b - start);
        }
    }

    BakeKey keyFor (int pad, double transpose, bool note) const
    {
        BakeKey k;
        const Pad& p = pads[(size_t) pad];
        // (0.7.4) the cheap reasons first (none changes anything: the same key as when the region was read first)
        if (active == nullptr || ! baking.load() || (transpose == 0.0 && p.shares))
            return k;
        const Resolved res = resolved (pad, transpose, note);
        if (res.path != Resolved::Path::stretch)
            return k;
        const Region r = regionOf (p);
        if (r.n <= 0)
            return k;
        k.sourceId = active->id;
        k.start = r.start;
        k.end = r.start + r.n;
        k.speed = res.ratio;
        k.semis = res.semis;
        const double limit = pad == rangePad ? rangeBakeLimitSeconds : (note ? noteBakeLimitSeconds : bakeLimitSeconds);
        const double pRate = pitchRate (res.semis, note);
        const double kept = machine::storeRate (machineNow, info.machine.clarity);
        const double machineScale = kept / sr;
        // High notes can need much longer time-only bakes. A pitch-shifted bake fits more of these cases
        // within the same duration budget, including when the machine has a high recording rate.
        const bool machineBake = machineNow != machine::Kind::clean
                                 && (! note || (double) r.n * pRate / res.ratio * machineScale <= limit * sr);
        const double scale = machineBake ? machineScale : 1.0;
        if (machineBake)
        {
            // the machine makes the pitch (it reads the bake at pRate), the stretcher only the time
            k.speed = res.ratio / pRate;
            k.semis = 0.0;
            k.machine = (uint8_t) machineNow;
            k.clarity = (machineNow == machine::Kind::purple || machineNow == machine::Kind::cyan) ? (uint8_t) info.machine.clarity : 0;
            // the record speed, made invisible: the bake is recorded at the speed that makes the machine's read at
            // this key give exactly what it gives at normal (its read at normal over its read at this speed: black
            // 45 4/3, 78 128/54 = 2.370 for 2.34), so pitch and tempo are the same as at normal, the machine's own
            // steps included
            if (info.machine.speed != machine::RecordSpeed::normal)
            {
                const double atNormal = machineRead (machineNow, machine::RecordSpeed::normal, kept, pRate, note);
                const double atSpeed = machineRead (machineNow, info.machine.speed, kept, pRate, note);
                k.record = (uint8_t) info.machine.speed;
                k.up = atSpeed > 0.0 && atNormal > 0.0 ? atNormal / atSpeed : 1.0;
            }
        }
        k.reverse = r.reverse;
        k.loop = r.loop;
        k.drums = info.drums && ! r.reverse;
        if (k.drums)
            sliceCuts (k.start, k.end, [&k] (int64_t h) { k.hitsHash += mix64 ((uint64_t) h); });
        k.backend = (uint8_t) (! k.drums && useRubberBand.load() && stretch::haveRubberBand() ? stretch::Backend::rubberband
                                                                                                : stretch::Backend::signalsmith);
        k.context = context.load();
        k.needed = (double) r.n / k.speed * scale <= limit * sr ? 1 : 0;
        // (0.7.0 sweep) and in bytes: a machine's bake is made at the engine's rate before it is kept at the machine's
        if (k.needed && bakeBytes (k, active->audio.channels()) > Engine::bakeByteLimit)
            k.needed = 0;
        return k;
    }

    // (0.7.0 sweep) the bytes a bake's stretch holds while it is made: its input (a loop three times over, the context
    // around it) and its output at the engine's rate, 4 bytes a frame and channel (what it keeps is no more than that)
    int64_t bakeBytes (const BakeKey& k, int channels) const
    {
        const double n = (double) (k.end - k.start);
        const double in = k.loop ? 3.0 * n : n + (k.context ? 0.5 * sr : 0.0);
        const double bytes = 4.0 * (double) std::max (1, channels) * (in + in / std::max (k.speed, 1e-9));
        return bytes < 9.0e18 ? (int64_t) bytes : std::numeric_limits<int64_t>::max();
    }

    Ctx ctxFor (const Voice& v) const
    {
        Ctx c;
        const Pad& p = pads[(size_t) v.pad];
        c.params = v.params;  // follow keeps it up to date
        c.res = v.orphan ? v.res : resolved (v.pad, v.transpose, v.keys);
        c.keys = v.keys;
        c.reg = regionOf (v, c.params);
        // Lazy chop auditions the continuous source so cuts follow the playhead.
        if (v.id == scanId && c.res.path == Resolved::Path::grain) c.res = {};
        c.grain = info.grain;
        c.sustainGrain = v.pad != rangePad && v.id != scanId && c.params.play != Play::oneShot;
        c.frozen = v.orphan;
        c.context = context.load (std::memory_order_relaxed);
        c.declick = declick.load (std::memory_order_relaxed);
        c.stagger = stagger.load (std::memory_order_relaxed);
        c.copy = copyActive;
        c.outs = &outs;
        c.buses = buses.data();
        c.mach = info.machine;
        c.machineOn = machineNow != machine::Kind::clean;
        c.melody = v.keys && melodyExact.load (std::memory_order_relaxed) ? info.machine.melody : machine::Melody::machine;
        if (v.slot >= 0 && ! v.orphan)
        {
            const Slot& s = slots[(size_t) v.slot];
            const bool mine = v.slot == rangeSlot ? v.transpose == 0.0 && (v.pad == rangePad || p.shares)
                                                  : s.pad == v.pad && s.transpose == v.transpose;
            c.bakeComing = mine && s.published.needed;
            // a bake for the other direction (reverse switched while the note sounds) belongs to the next note
            if (mine && s.published.needed)
                if (const Baked* b = s.ready.load(); b != nullptr && b->key.sameSound (s.published) && (bool) b->key.reverse == c.reg.reverse)
                {
                    // where the region sits in the bake: all of it (its own), or a part (the range's)
                    const int64_t frames = b->frames, end = c.reg.start + c.reg.n;
                    if (b->key.start == c.reg.start && b->key.end == end)
                    {
                        c.bakedFrom = 0;
                        c.bakedLen = frames;
                    }
                    else if (! c.reg.reverse && ! c.reg.loop && c.reg.start >= b->key.start && end <= b->key.end)
                    {
                        c.bakedFrom = std::min (frames, (int64_t) std::llround ((double) (c.reg.start - b->key.start) / b->key.speed));
                        c.bakedLen = std::min (frames, (int64_t) std::llround ((double) (end - b->key.start) / b->key.speed)) - c.bakedFrom;
                    }
                    if (c.bakedLen > 0)
                        c.baked = b;
                }
        }
        return c;
    }

    bool slotInUse (int slot) const
    {
        for (const auto& v : voices)
            if (v.isActive() && v.slot == slot)
                return true;
        return false;
    }

    void publish (int i)
    {
        Slot& s = slots[(size_t) i];
        BakeKey k = s.pad >= 0 ? keyFor (s.pad, s.transpose, i > rangeSlot) : BakeKey {};
        if (i == ahead && (nonRealtime.load() || k != s.published || framesDone - s.lastUse > (int64_t) (sr * 5)))
        {
            // A change of slice, source, rate or sound cancels the prediction. Never chase automation.
            ahead = -1;
            s.pad = -1;
            k = {};
        }
        BakeKey refused {};
        if (k.needed && s.refused.tryRead (refused) && refused == k)
            k.needed = 0;  // (0.7.0 sweep) the baker gave it up (memory): it plays live, as a slice too long to bake
        if (k == s.published)
            return;
        s.published = k;
        s.wanted.write (k);
        keysPublished.fetch_add (1);
        if (bakingSlot.load() == i)
            cancelBake = true;
    }

    // the slot for a slice at a transpose: the range's (a slice as it is that shares it), the slice's own, a
    // note slot that has it, or the least recently played free one (-1 = none free: the note plays live)
    int slotFor (int pad, double transpose)
    {
        if (transpose == 0.0)
            return pads[(size_t) pad].shares ? rangeSlot : pad;
        int pick = -1;
        for (int i = rangeSlot + 1; i < numSlots; ++i)
        {
            const Slot& s = slots[(size_t) i];
            if (s.pad == pad && s.transpose == transpose)
                return i;
            if (pick >= 0 && slots[(size_t) pick].pad < 0)
                continue;  // a never used slot is the best pick
            if (s.pad < 0 || ((pick < 0 || s.lastUse < slots[(size_t) pick].lastUse) && ! slotInUse (i)))
                pick = i;
        }
        if (pick < 0)
            return -1;
        if (pick == ahead) ahead = -1;
        Slot& s = slots[(size_t) pick];
        s.pad = pad;
        s.transpose = transpose;
        publish (pick);
        return pick;
    }

    // At high rates, prepare one neighbouring pitch on the existing low-priority baker.
    // Don't displace any real notes, allocate audio memory here or change the live stretch path.
    void prepareNeighbour (int pad, double transpose, int at)
    {
        if (ahead >= 0 || sr < 88200.0 || transpose < 12.0 || nonRealtime.load() || ! baking.load()
            || machineNow != machine::Kind::clean || active == nullptr || info.drums
            || heldBakeBytes().load() > totalBakeLimit.load() / 2)
            return;
        const double next = transpose - 1.0;
        int spare = -1;
        for (int i = rangeSlot + 1; i < numSlots; ++i)
        {
            const auto& s = slots[(size_t) i];
            if (s.pad == pad && s.transpose == next) return;
            if (s.pad < 0) spare = i;
        }
        if (spare < 0) return;
        const auto key = keyFor (pad, next, true);
        if (! key.needed || bakeBytes (key, active->audio.channels()) > 12 * 1024 * 1024) return;
        auto& s = slots[(size_t) spare];
        s.pad = pad;
        s.transpose = next;
        s.lastUse = framesDone + at;
        s.rank.store (0, std::memory_order_relaxed);
        publish (spare);
        ahead = spare;
    }

    Voice& allocate()
    {
        for (auto& v : voices)
            if (! v.isActive())
                return v;
        // all busy: take over the one that matters least (fading out, then releasing, then the oldest)
        Voice* best = &voices[0];
        int bestRank = -1;
        for (auto& v : voices)
        {
            const int r = v.isChoking() ? 2 : (v.isReleasing() ? 1 : 0);
            if (r > bestRank || (r == bestRank && v.order < best->order))
            {
                best = &v;
                bestRank = r;
            }
        }
        best->kill();
        return *best;
    }

    void process (float* left, float* right, int frames, const Event* events, int numEvents, double host)
    {
        epoch.fetch_add (1);  // odd: inside a block
        const uint64_t block = blocks.fetch_add (1, std::memory_order_relaxed) + 1;
        std::fill (left, left + frames, 0.0f);
        std::fill (right, right + frames, 0.0f);
        info = infoIn.read();
        hostBpm = std::isfinite (host) && host > 0.0 ? host : 0.0;
        beatsPerFrame = (hostBpm > 0.0 ? hostBpm : 120.0) / 60.0 / sr;

        // a new source: let the voices on the old one (and the record) fade, then switch
        if (const Source* next = pending.load(); next != active)
        {
            bool any = false;
            for (auto& v : voices)
                if (v.isActive())
                {
                    v.choke();
                    any = true;
                }
            if (deck.sounding())
            {
                deck.choke();
                any = true;
            }
            switching = any;
            if (! any)
            {
                active = next;
                usingSource.store (active);
                switching = false;
                deck.stopPatterns();
                deck.kill();
                deck.resetCue (regionOf (pads[(size_t) rangePad]).start);  // a new sample: the needle at the range's start
            }
        }
        else
        {
            // Undo can put the exact active source back while its voices are fading.
            // Let those fades finish but accept the very next note on this source.
            switching = false;
            if (deck.choked())
                deck.unchoke();
        }

        // the machine's copy of this source, when the engine is a machine and the copy is ready (until then clean;
        // purple at another clarity plays its copy until the new one is ready)
        const auto wantMachine = machine::isBuilt (info.machine.kind) ? info.machine.kind : machine::Kind::clean;
        const uint8_t wantCode = wantMachine == machine::Kind::clean ? 0 : machine::copyCode (wantMachine, info.machine.clarity, info.machine.speed);
        if (copyWant.exchange (wantCode, std::memory_order_relaxed) != wantCode)
            copyCancel.store (true, std::memory_order_relaxed);
        // A cold Grain bounce must start with the same coupling filter as a
        // warmed-up session. Still fade when changing engines under a note.
        if (wantMachine == machine::Kind::purple && info.mode == Mode::grain && board.idle()
            && inUse.load (std::memory_order_relaxed) == 0 && ! deck.sounding())
            board.startWet();
        machineNow = wantMachine;
        spareStyle.store ((uint8_t) ((uint8_t) info.machine.clarity | (uint8_t) info.machine.speed << 4), std::memory_order_relaxed);
        {
            auto fits = [&] (const machine::Copy* c) { return c != nullptr && active != nullptr && c->sourceId == active->id && c->kind == wantMachine; };
            const machine::Copy* cp = copyReady.load();
            if (wantMachine != machine::Kind::clean && ! (fits (cp) && cp->code == wantCode))
                if (const machine::Copy* sp = spares[(size_t) wantMachine].load(); fits (sp) && sp->code == wantCode)
                    cp = sp;  // made ahead (the baker makes it the wanted one next)
            copyActive = wantMachine != machine::Kind::clean && fits (cp) ? cp : nullptr;
        }

        // the range first: a slice shares its bake only when there is one (a range too long to bake leaves each
        // slice to bake on its own, as a tuned slice does)
        // (0.7.4) what resolve reads from the sample and the host, against the last block's (to the bit)
        {
            auto same = [] (double a, double b) { return std::bit_cast<uint64_t> (a) == std::bit_cast<uint64_t> (b); };
            const auto& f = pads[(size_t) rangePad].resFrom;
            infoSame = f.valid && same (f.bpm, info.bpm) && same (f.key, info.key) && same (f.cents, info.cents) && same (f.speed, info.speed)
                       && same (f.host, hostBpm) && f.sync == info.sync && f.loop == info.loop && f.drums == info.drums && f.mode == info.mode;
        }
        resolvePad (pads[(size_t) rangePad], infoSame);
        // A kit runs up to sixteen engines. In a drum cell there are no slice
        // or melody bakes to resolve, publish or expire. Keep machine copies.
        const int padCount = drumCell ? 1 : numPads + 1;
        const bool rangeBakes = ! drumCell && keyFor (rangePad, 0.0, false).needed != 0;
        for (int i = 0; i < padCount; ++i)
        {
            auto& p = pads[(size_t) i];
            resolvePad (p, infoSame);
            p.shares = rangeBakes && sharesRange (i);
            p.sharesNow.store (p.shares, std::memory_order_relaxed);
        }
        // the notes follow the chop before the slots publish: a keys-mode note that moves to another slice takes its
        // note slot along, which then keeps asking for the bake it has
        for (auto& v : voices)
            if (v.isActive())
                follow (v);
        const auto expiry = (int64_t) (noteSlotSeconds * sr);
        for (int i = 0; i < (drumCell ? 0 : numSlots); ++i)
        {
            Slot& s = slots[(size_t) i];
            if (i > rangeSlot && s.pad >= 0 && framesDone - s.lastUse > expiry && ! slotInUse (i))
                s.pad = -1;
            publish (i);
        }
        for (const auto& v : voices)
            if (v.isActive() && v.slot >= 0)
                slots[(size_t) v.slot].rank.store (block, std::memory_order_relaxed);
        // (0.7.0 sweep) an offline render under sounding notes waits here for the machine's copy and their bakes, as a
        // note's start does: a note switches on the block the engine or its settings changed in (it switched whenever the
        // baker happened to finish, so two bounces differed)
        if (nonRealtime.load())
        {
            bool sounding = false;
            for (const auto& v : voices)
                sounding = sounding || v.isActive();
            if (sounding && active != nullptr && copyWant.load() != 0 && ! copyMatches (copyActive))
                waitForCopy();
            // (0.7.0 round 2) only once its key has held for a block: under a tempo ramp or a knob's automation the key
            // moves every block and the note plays the live stretch, as it does live (it waited for a bake each block:
            // a 4 s bounce took 106 s)
            for (const auto& v : voices)
                if (v.isActive() && v.slot >= 0)
                    if (Slot& s = slots[(size_t) v.slot]; s.published.needed)
                    {
                        const bool held = s.heldOffline == s.published;
                        s.heldOffline = s.published;
                        if (const Baked* b = s.ready.load(); held && (b == nullptr || ! (b->key == s.published)))
                            waitForBake (v.slot);
                    }
        }
        if (! drumCell) prepareDeck (events, numEvents, block);

        int pos = 0;
        for (int e = 0; e < numEvents; ++e)
        {
            const int at = std::clamp (events[e].offset, pos, frames);
            renderAll (left, right, pos, at);
            pos = at;
            apply (events[e], at);
        }
        renderAll (left, right, pos, frames);

        // the lazy chop playback ends with its voice (the range's end, all off, a new sample)
        if (scanning)
        {
            bool alive = false;
            for (const auto& v : voices)
                alive = alive || (v.isActive() && v.id == scanId && ! v.isChoking());
            scanning = alive;
        }
        scanOut.store (scanning, std::memory_order_relaxed);
        scanPosOut.store (scanPos, std::memory_order_relaxed);

        // status for the UI
        std::array<const Voice*, numPads + 1> newest {};
        uint64_t bits[2] {};
        int count = 0;
        for (const auto& v : voices)
        {
            if (! v.isActive())
                continue;
            ++count;
            auto& n = newest[(size_t) v.pad];
            if (n == nullptr || v.order > n->order)
                n = &v;
            if (v.id >= 0 && v.id < 128 && ! v.isChoking())
                bits[v.id >> 6] |= 1ull << (v.id & 63);
        }
        const int scratched = deck.patternPad();
        for (int i = 0; i < padCount; ++i)
        {
            auto& p = pads[(size_t) i];
            const Voice* v = newest[(size_t) i];
            p.playing.store (v != nullptr || i == scratched, std::memory_order_relaxed);
            if (i == scratched)  // scratched: where the needle is in it
                p.position.store ((float) deck.patternPlace(), std::memory_order_relaxed);
            else if (v != nullptr && v->regN > 0)  // through the part it plays (a new chop's regions come with the next note)
                p.position.store ((float) std::clamp (v->position() / (double) v->regN, 0.0, 1.0), std::memory_order_relaxed);
        }
        sounding[0].store (bits[0], std::memory_order_relaxed);
        sounding[1].store (bits[1], std::memory_order_relaxed);
        inUse.store (count, std::memory_order_relaxed);
        // the machine's output stage, after all its voices: black's and grey's hiss while they sound, purple's board
        // (its coupling highpass)
        if (const bool on = wantMachine == machine::Kind::black || wantMachine == machine::Kind::grey; on || ! hiss.idle())
            hiss.process (left, right, frames, framesDone, wantMachine, on && hissOn.load (std::memory_order_relaxed));
        if (const bool on = wantMachine == machine::Kind::purple; on || ! board.idle())
            board.process (left, right, frames, on);
        if (! drumCell) publishDeck();
        framesDone += frames;
        beatNow += (double) frames * beatsPerFrame;  // (setBeat sets it again before the next block)
        epoch.fetch_add (1);
    }

    // --- the record ----------------------------------------------------------------------------------------------

    // what a machine reads per tick to play a rate p of the source (black's N / 128 and grey's phase step at its pitch,
    // purple's 4.12 step), at speed 1
    static double machineStep (machine::Kind kind, machine::RecordSpeed speed, double keptRate, double p)
    {
        if (kind == machine::Kind::purple || kind == machine::Kind::cyan)
            return machineRead (kind, speed, keptRate, p);
        const double semis = 12.0 * std::log2 (p) + machine::speedBack (kind, speed);
        return kind == machine::Kind::black ? (double) machine::black::step (semis) / 128.0 : (double) machine::grey::step (semis) / 65536.0;
    }

    // the block's settings and needle, the waits of an offline render, and what the record reads now
    void prepareDeck (const Event* events, int numEvents, uint64_t block)
    {
        const auto& rs = recordIn.read();
        deck.set (rs);
        brake.set (rs.brake, rs.brakeStartSeconds, rs.brakeStopSeconds);
        const Region range = regionOf (pads[(size_t) rangePad]);
        if (needlePending.load() && ! switching && active != nullptr && pending.load() == active)
        {
            needlePending = false;
            const auto frames = (double) active->audio.frames();
            deck.place (needleWant.load() * frames, cueWant.load() * frames, cueBeatWant.load(), range.start, range.n);
        }
        bool inputs = false;
        for (int e = 0; e < numEvents && ! inputs; ++e)
            inputs = events[e].type == Event::Type::record || (events[e].type == Event::Type::noteOn && events[e].scratch);
        const bool busy = active != nullptr && range.n > 0 && (deck.active() || deck.sounding() || inputs);
        const bool stretch = pads[(size_t) rangePad].res.path == Resolved::Path::stretch;
        if (busy && stretch)
            slots[(size_t) rangeSlot].rank.store (block, std::memory_order_relaxed);  // the baker's first
        if (busy && nonRealtime.load())
        {
            // an offline render plays what a real-time pass would after baking: the machine's copy, the range's bake
            if (copyWant.load() != 0 && ! copyMatches (copyActive))
                waitForCopy();
            const Slot& s = slots[(size_t) rangeSlot];
            if (stretch && s.published.needed)
                if (const Baked* b = s.ready.load(); b == nullptr || ! (b->key == s.published))
                    waitForBake (rangeSlot);
        }
        deckCtx = deckContext (range);
        deckCtx.beatsPerFrame = beatsPerFrame;
        // the slices' starts in the range, in order (black's moving filter opens on them)
        numDeckStarts = 0;
        if (busy && deckCtx.want.moving())
        {
            for (int i = 0; i < numPads; ++i)
            {
                const Region r = regionOf (pads[(size_t) i]);
                if (r.n > 0 && r.start >= range.start && r.start < range.start + range.n)
                    deckStarts[(size_t) numDeckStarts++] = r.start;
            }
            std::sort (deckStarts.begin(), deckStarts.begin() + numDeckStarts);
        }
        deckCtx.starts = deckStarts.data();
        deckCtx.numStarts = numDeckStarts;
    }

    DeckCtx deckContext (const Region& range) const
    {
        DeckCtx c;
        if (active == nullptr || range.n <= 0)
            return c;
        const Resolved& res = pads[(size_t) rangePad].res;
        c.source = &active->audio;
        c.start = range.start;
        c.n = range.n;
        c.ratio = res.ratio;
        c.outs = &outs;
        c.mach = info.machine;
        DeckReader& w = c.want;
        w.rangeStart = range.start;
        w.rangeN = range.n;
        // keep tempo: the range's bake when it is ready (the machine's, when one plays)
        const Baked* bake = nullptr;
        if (res.path == Resolved::Path::stretch)
        {
            const Slot& s = slots[(size_t) rangeSlot];
            if (const Baked* b = s.ready.load(); s.published.needed && b != nullptr && b->key.sameSound (s.published) && ! b->key.reverse && b->frames > 0)
                bake = b;
        }
        if (machineNow != machine::Kind::clean && copyActive != nullptr)
        {
            w.kind = DeckReader::Kind::machine;
            w.machine = machineNow;
            w.filter = machineNow == machine::Kind::black ? info.machine.filter : machine::Filter::none;
            machine::RecordSpeed speed;
            double kept, p;
            if (bake != nullptr && bake->key.machine == (uint8_t) machineNow)
            {
                // the time-only bake, read at the key's pitch
                w.baked = bake;
                w.audio = &bake->audio;
                w.rec = &bake->rec;
                w.first = 0;
                w.perSource = bake->scale / bake->key.speed;
                w.count = std::max<int64_t> (1, std::llround ((double) bake->frames * bake->scale));
                speed = (machine::RecordSpeed) bake->key.record;
                kept = bake->audio.sampleRate > 0.0 ? bake->audio.sampleRate : machine::storeRate (machineNow, info.machine.clarity);
                p = pitchRate (res.semis);
            }
            else
            {
                // the copy at the range's rate (keep tempo before its bake is ready: like a tape)
                const machine::Copy& cp = *copyActive;
                w.copy = &cp;
                w.serial = cp.serial;
                w.audio = &cp.kept.audio;
                w.rec = &cp.kept.rec;
                w.perSource = cp.scale;
                w.first = std::llround ((double) range.start * cp.scale);
                w.count = std::max<int64_t> (1, std::llround ((double) range.n * cp.scale));
                speed = machine::speedOf (cp.code);
                kept = cp.kept.audio.sampleRate > 0.0 ? cp.kept.audio.sampleRate : machine::storeRate (machineNow, machine::clarityOf (cp.code));
                p = interp::clampRate (res.ratio);
            }
            w.step = machineStep (machineNow, speed, kept, p);
            const bool hasData = ! w.readsAudio() ? w.rec != nullptr && w.rec->frames() > 0 : w.audio != nullptr && w.audio->frames() > 0;
            if (! hasData)
                w = {};
            else
                return c;
            w.rangeStart = range.start;
            w.rangeN = range.n;
        }
        w.kind = DeckReader::Kind::clean;
        if (bake != nullptr && bake->key.machine == 0 && bake->audio.frames() > 0)
        {
            w.baked = bake;
            w.audio = &bake->audio;
            w.first = 0;
            w.count = bake->audio.frames();
            w.perSource = 1.0 / bake->key.speed;
            w.step = 1.0;
        }
        else
        {
            w.audio = &active->audio;
            w.first = range.start;
            w.count = range.n;
            w.perSource = 1.0;
            w.step = res.ratio;
        }
        return c;
    }

    void publishDeck()
    {
        const auto& rs0 = recordIn.read();
        Engine::RecordStatus st;
        st.needle = deck.needlePos();
        st.cue = deck.cuePos();
        st.cueBeat = deck.cueBeatNow();
        st.held = rs0.brake;
        st.turns = deck.platter.turns();
        st.speed = deck.platter.speed();
        st.motor = deck.platter.motorSpeed();
        st.fader = deck.faderNow();
        st.framesPerTurn = record::secondsPerTurn * sr * pads[(size_t) rangePad].res.ratio;
        st.hand = deck.platter.handOn() || deck.platter.driven();
        st.playing = deck.platter.motorOn();
        st.sounding = deck.sounding();
        st.scratching = deck.patternRunning();
        st.scratchPad = deck.patternPad();
        st.pattern = deck.patternShape();
        st.cap = deck.patternCap();
        st.phase = deck.patternPhase();
        st.following = rs0.sync && beatPlaying;
        st.synced = st.following && deck.synced();
        recordOut.write (st);
    }

    // the voices, then the fixed outputs' buses after them, a bus window at a time
    void renderAll (float* left, float* right, int from, int to)
    {
        for (int a = from; a < to;)
        {
            const int b = std::min (to, a + machine::ModeBus::window);
            renderVoices (left, right, a, b);
            for (auto& bus : buses)
                bus.run (left + a, right + a, b - a);
            if (! noHold)  // (0.7.5: a cell's hold is never on, and a hold that is off leaves the sound as it is)
                brake.process (left + a, right + a, b - a);  // (the hold: the pads as if on a held record; untouched when off)
            if (! drumCell && active != nullptr)
            {
                deckCtx.beat = beatNow + (double) a * beatsPerFrame;
                deckCtx.playing = beatPlaying;
                deck.render (deckCtx, left + a, right + a, b - a);
            }
            a = b;
        }
    }

    void renderVoices (float* left, float* right, int from, int to)
    {
        if (to <= from || active == nullptr)
            return;
        if (scanning)  // every path reads the source at the range's ratio, frame by frame
            scanPos = std::min ((double) scanEnd, scanPos + (double) (to - from) * pads[(size_t) rangePad].res.ratio);
        for (auto& v : voices)
        {
            if (! v.isActive())
                continue;
            if (v.gliding)
            {
                const double gMs = (double) std::max (1.0f, glideMs.load (std::memory_order_relaxed));
                const double tau = std::max (0.002, gMs * 0.001 / 3.0);
                const double k = 1.0 - std::exp (-(double) (to - from) / (std::max (8000.0, sr) * tau));
                v.glideCur += (v.glideTarget - v.glideCur) * k;
                if (std::abs (v.glideTarget - v.glideCur) < 0.015)
                {
                    v.glideCur = v.glideTarget;
                    v.gliding = false;
                }
                v.transpose = v.glideCur;
            }
            follow (v);
            const Ctx c = ctxFor (v);
            if (c.reg.n <= 0)
            {
                v.kill();  // nothing to read (it started on an empty part)
                continue;
            }
            v.render (c, left + from, right + from, to - from);
        }
    }

    // A sounding note keeps the part it started on. When its slice names another part now (a skip, a keep, a
    // re-chop, a marker removed, a new sample on its way) or none, the note fades out over 5 ms on its own part, as
    // it played: cutting it would click, and reading the slice's new part would jump. When only the slice's end
    // moved, it plays on to where it was going. The next note plays the new chop. A keys-mode note plays the keys
    // slice, which follows its part through a skip or a keep before it (the slices renumber): the note follows to
    // the slice that starts on its part now, and fades only when there is none (its part was skipped).
    void follow (Voice& v)
    {
        if (v.orphan)
            return;
        const Region now = regionOf (pads[(size_t) v.pad]);
        const bool moved = switching || now.n <= 0
                           || (v.id == scanId ? v.regStart < now.start || v.regStart >= now.start + now.n
                                              : now.start != v.regStart);
        if (moved && (switching || ! v.keys || ! repoint (v)))
        {
            v.orphan = true;  // params and res stay as the note last played them
            v.choke();
            return;
        }
        // the slice's settings, but the note's own direction and fades: flipping a sounding note or changing its
        // envelope under it would jump (the next note plays them)
        const PadParams own = v.params;
        v.params = pads[(size_t) v.pad].params;
        v.params.reverse = own.reverse;
        v.params.attack = own.attack;
        v.params.release = own.release;
        // A triggered grain must still end if the user switches to hold
        // after its note-off has been ignored.
        if (v.res.path == Resolved::Path::grain || info.mode == Mode::grain)
            v.params.play = own.play;
        if (v.usesMelodyEnvelope)
        {
            v.params.play = own.play;
            v.params.decay = own.decay;
            v.params.sustain = own.sustain;
        }
        v.res = resolved (v.pad, v.transpose, v.keys);
    }

    // a keys-mode note to the slice that starts on its part now (false: none does). Its bake goes with it: a note
    // slot is re-labelled (its bake stays the same sound), the slice's own slot becomes the new slice's
    bool repoint (Voice& v)
    {
        for (int j = 0; j < numPads; ++j)
        {
            const Region r = regionOf (pads[(size_t) j]);
            if (r.n <= 0 || r.start != v.regStart)
                continue;
            if (v.slot == v.pad)
                v.slot = j;
            else if (v.slot > rangeSlot && slots[(size_t) v.slot].pad == v.pad)
                slots[(size_t) v.slot].pad = j;
            v.pad = j;
            return true;
        }
        return false;
    }

    void startScan (int at, int64_t from = -1, int64_t until = -1)
    {
        Region r = regionOf (pads[(size_t) rangePad]);
        if (r.n <= 0 || switching)
            return;
        const int64_t end = r.start + r.n;
        const int64_t first = std::clamp (from, r.start, end - 1);
        const int64_t last = until < 0 ? end : std::clamp (until, first + 1, end);
        for (auto& v : voices)
            v.choke();
        scanning = true;
        scanCuts = until < 0;
        scanPos = (double) first;
        scanEnd = last;
        const bool subrange = first != r.start || last != end;
        r.start = first;
        r.n = last - first;
        start (rangePad, scanId, 0.0, 1.0f, at, false, subrange ? &r : nullptr);
    }

    void apply (const Event& e, int at)
    {
        switch (e.type)
        {
            case Event::Type::allOff:
                for (auto& v : voices)
                    v.choke();
                hasLastMelody = false;
                deck.stopPatterns();
                // (0.7.0 loudness) and nothing comes back after it: the hold's ring forgets what it caught (letting the
                // hold go replayed it), the pitch wheel's push on the record is let go (the record turned on)
                brake.reset();
                deck.platter.wheel (0.0);
                liveStarts = 0;  // (0.7.0 sweep) a host's reset before a bounce: the live starts count from 0 again
                return;
            case Event::Type::scanStart:
                startScan (at);
                return;
            case Event::Type::scanArm:
                if (scanning)
                    for (auto& v : voices)
                        if (v.id == scanId)
                            v.choke();
                scanning = false;
                scanSession = e.scanToken;
                scanPass = 0;
                scanArmed = true;
                return;
            case Event::Type::scanKey:
            {
                if (scanSession == 0)
                    return;
                const uint32_t w = scanKeysWrite.load (std::memory_order_relaxed);
                if (w - scanKeysRead.load (std::memory_order_acquire) == scanKeysSize)
                    return;
                const auto frame = scanning && scanCuts && scanPos < (double) scanEnd ? std::llround (scanPos) : -1;
                if (scanArmed && e.pad == 0)
                {
                    startScan (at);
                    if (! scanning)
                        return;  // the source hasn't reached the engine yet
                    scanArmed = false;
                }
                scanKeys[w % scanKeysSize] = { frame, scanSession, scanPass, e.pad };
                scanKeysWrite.store (w + 1, std::memory_order_release);
                return;
            }
            case Event::Type::scanSeek:
                scanPass = e.scanToken;
                startScan (at, e.scanFrom, e.scanUntil);
                return;
            case Event::Type::scanStop:
                for (auto& v : voices)
                    if (v.id == scanId)
                        v.choke();
                scanning = false;
                scanArmed = false;
                scanSession = 0;
                return;
            case Event::Type::tap:
                if (scanning)
                {
                    const uint32_t w = tapWrite.load (std::memory_order_relaxed);
                    tapRing[w % tapRingSize].store (std::llround (scanPos), std::memory_order_relaxed);
                    tapWrite.store (w + 1, std::memory_order_release);
                }
                return;
            case Event::Type::record:
            {
                const Region r = regionOf (pads[(size_t) rangePad]);
                deck.input (e, r.start, r.n, beatNow + (double) at * beatsPerFrame, beatPlaying);
                return;
            }
            default: break;
        }
        if (e.pad < 0 || e.pad >= numPads)
            return;
        const int id = e.note >= 0 ? e.note : 1000 + e.pad;
        if (e.type == Event::Type::noteOff)
        {
            for (auto& v : voices)
                if (v.isHeld() && v.id == id)
                    v.noteOff (ctxFor (v));
            deck.releasePattern (id);
            return;
        }
        if (active == nullptr || switching || regionOf (pads[(size_t) e.pad]).n <= 0)
            return;
        if (e.scratch)
        {
            hitPattern (e, id, at);
            return;
        }
        // mono: a new note cuts every sound (poly: they overlap)
        if (! info.poly)
            for (auto& v : voices)
                if (v.isActive())
                    v.choke();
        start (e.pad, id, std::isfinite (e.transpose) ? e.transpose : 0.0, velocityGain (velocityCurve.load (std::memory_order_relaxed), e.velocity),
               at, e.keys);
    }

    // scratch mode: the record scratches the pad's slice with its pattern from the DAW's nearest 16th (at once while
    // the DAW is stopped); mono cuts the voices as a note does
    void hitPattern (const Event& e, int id, int at)
    {
        const Region r = regionOf (pads[(size_t) e.pad]);
        Deck::Pattern p;
        p.pad = e.pad;
        p.id = id;
        p.shape = std::clamp (e.shape >= 0 ? (int) e.shape : pads[(size_t) e.pad].params.scratch, -1, scratch::numShapes - 1);
        p.at = (double) r.start;
        p.n = (double) r.n;
        p.strength = velocityGain (velocityCurve.load (std::memory_order_relaxed), e.velocity);
        p.gain = std::isfinite (pads[(size_t) e.pad].params.gain) ? std::max (0.0, pads[(size_t) e.pad].params.gain) : 1.0;
        // frames from this event (the deck has rendered up to it); an offline render waits for the machine's copy
        // and the range's bake in prepareDeck, as for the record's other inputs
        if (beatPlaying)
        {
            // (both in whole frames: the DAW's beat comes a little differently rounded with each block size, and a
            // bounce must sound as live did)
            const auto st = scratch::startAt (beatNow + (double) at * beatsPerFrame);
            p.wait = (int64_t) std::llround (st.wait / beatsPerFrame);
            p.into = (double) std::llround (st.into / beatsPerFrame) * beatsPerFrame;
        }
        if (! info.poly)
            for (auto& v : voices)
                if (v.isActive())
                    v.choke();
        deck.hitPattern (p);
    }

    void start (int pad, int id, double transpose, float gain, int at, bool keys = false, const Region* scanRange = nullptr)
    {
        const int slot = scanRange == nullptr ? slotFor (pad, transpose) : -1;
        if (slot >= 0)
        {
            auto& s = slots[(size_t) slot];
            if (slot == ahead) ahead = -1;
            s.lastUse = framesDone + at;
            s.rank.store (blocks.load (std::memory_order_relaxed), std::memory_order_relaxed);
            if (s.published.needed)
                if (const Baked* b = s.ready.load(); b == nullptr || ! (b->key == s.published))
                {
                    hitSlot.store (slot, std::memory_order_relaxed);
                    hitWaiting.store (true, std::memory_order_relaxed);  // (0.7.1: its baker goes first in the process)
                }
            if (s.published.needed && nonRealtime.load())
            {
                const Baked* b = s.ready.load();
                if (b == nullptr || ! (b->key == s.published))
                    waitForBake (slot);  // an offline render plays what a real-time pass would after baking
            }
        }
        if (nonRealtime.load() && copyWant.load() != 0 && ! copyMatches (copyActive) && active != nullptr)
            waitForCopy();  // an offline render plays the machine (at its clarity) from its first note
        if (keys && slot > rangeSlot && slots[(size_t) slot].published.needed)
            prepareNeighbour (pad, transpose, at);
        Voice& v = allocate();
        v.pad = pad;
        v.id = id;
        const float gMs = glideMs.load (std::memory_order_relaxed);
        const bool doGlide = keys && gMs > 0.5f && hasLastMelody && std::abs (lastMelodyTranspose - transpose) > 0.001;
        if (doGlide)
        {
            v.glideCur = lastMelodyTranspose;
            v.glideTarget = transpose;
            v.gliding = true;
            v.transpose = lastMelodyTranspose;
            v.slot = -1;  // glide plays live so pitch bends continuously
        }
        else
        {
            v.gliding = false;
            v.glideCur = v.glideTarget = transpose;
            v.transpose = transpose;
            v.slot = slot;
        }
        if (keys)
        {
            lastMelodyTranspose = transpose;
            hasLastMelody = true;
        }
        v.order = ++voiceOrder;
        const Region r = scanRange != nullptr ? *scanRange : regionOf (pads[(size_t) pad]);
        v.regStart = r.start;
        v.regN = r.n;
        v.params = pads[(size_t) pad].params;
        v.sourceEndRelease = v.params.release;
        v.usesMelodyEnvelope = keys && melodyEnvelope.enabled;
        if (v.usesMelodyEnvelope)
        {
            v.params.attack = melodyEnvelope.attack;
            v.params.decay = melodyEnvelope.decay;
            v.params.sustain = melodyEnvelope.sustain;
            v.params.release = melodyEnvelope.release;
            v.params.play = Play::hold;
        }
        v.keys = keys;
        v.res = resolved (pad, v.transpose, keys);
        v.orphan = false;
        {
            // black's moving filter: the hit pulls the slice's envelope open from where its last hit left it
            Hit& h = hits[(size_t) std::clamp (pad, 0, numPads)];
            const int64_t now = framesDone + at;
            h.e = h.frame == std::numeric_limits<int64_t>::min() ? 0.0 : outs.moving.envelopeAt (h.e, (double) (now - h.frame));
            h.frame = now;
            v.hitE0 = h.e;
        }
        const Ctx c = ctxFor (v);
        // (a machine's bridge needs no stretcher)
        const bool stretcher = c.res.path == Resolved::Path::stretch && c.baked == nullptr && ! (c.machineOn && c.bakeComing && c.copy != nullptr);
        const int wait = stretcher && ! nonRealtime.load() ? primeGate.take (framesDone + at) : 0;
        v.start (c, gain, wait);
    }

    // (0.7.0 sweep) an offline render waits as long as the bake takes (it gave up after 30 s and the bounce played
    // the bridge or the live stretch, not what was heard): until it is there, given up (memory), the source changes,
    // the render is real time again, or the baker stops (prepare, the engine going away)
    void waitForBake (int slot)
    {
        auto& s = slots[(size_t) slot];
        urgentSlot = slot;
        std::unique_lock lk (bakeMutex);
        bakeCv.notify_all();
        readyCv.wait (lk, [&] {
            const Baked* b = s.ready.load();
            return ! running || ! nonRealtime.load() || (b != nullptr && b->key == s.published) || s.refused.read() == s.published
                   || currentSource().get() != active;
        });
        lk.unlock();
        if (s.published.needed && s.refused.read() == s.published)
            publish (slot);  // given up: the note starts live, as it plays from the next block on
    }

    bool copyMatches (const machine::Copy* cp) const
    {
        return cp != nullptr && active != nullptr && cp->sourceId == active->id && cp->code == copyWant.load();
    }

    bool copyFailed (uint64_t sourceId, uint8_t code) const
    {
        return sourceId != 0 && copyFailedSource.load() == sourceId && copyFailedCode.load() == code;
    }

    void waitForCopy()  // (0.7.0 sweep) as long as it takes, as waitForBake
    {
        std::unique_lock lk (bakeMutex);
        bakeCv.notify_all();
        readyCv.wait (lk, [&] {
            return ! running || ! nonRealtime.load() || copyMatches (copyReady.load()) || currentSource().get() != active
                   || (active != nullptr && copyFailed (active->id, copyWant.load()));
        });
        if (const machine::Copy* cp = copyReady.load(); copyMatches (cp))
            copyActive = cp;
    }

    // --- baker thread ----------------------------------------------------------------------------------

    // the copy of the source the engine's machine wants, made off the audio thread (black and grey: a few ms a minute
    // of sound; purple's BRR takes longer, given up when another one is wanted)
    static bool sameLevel (double a, double b) { return (std::isnan (a) && std::isnan (b)) || a == b; }

    void retireCopy (machine::Copy* c)
    {
        if (c != nullptr)
            retired.push_back ({ nullptr, nullptr, epoch.load(), c });
    }

    bool buildCopy()
    {
        copyCancel = false;
        if (quitting.load())
            return false;  // (0.7.0 sweep) stopBaker came between: its cancel was cleared above
        const uint8_t want = copyWant.load();
        const auto src = currentSource();
        const machine::Copy* have = copyReady.load();
        const double level = recordDb.load();
        if (src == nullptr || want == 0 || (have != nullptr && have->sourceId == src->id && have->code == want && sameLevel (have->recordDb, level))
            || copyFailed (src->id, want))
            return false;
        // made ahead: in at once, and the one it replaces kept as its machine's spare when it still fits
        if (auto& slot = spares[(size_t) machine::kindOf (want)]; slot.load() != nullptr)
            if (const machine::Copy* sp = slot.load(); sp->sourceId == src->id && sp->code == want && sameLevel (sp->recordDb, level))
            {
                machine::Copy* old = copyReady.exchange (slot.exchange (nullptr));
                if (old != nullptr && old->sourceId == src->id && sameLevel (old->recordDb, level) && old->code == spareCode (old->kind))
                    retireCopy (spares[(size_t) old->kind].exchange (old));
                else
                    retireCopy (old);
                return true;
            }
        auto* c = makeCopy (*src, want, level);
        if (c == nullptr)
            return false;
        // swapped before the epoch is read: a block that may still have picked up the old one keeps it alive
        machine::Copy* old = copyReady.exchange (c);
        retired.push_back ({ nullptr, nullptr, epoch.load(), old });
        return true;
    }

    // the code a spare of this machine is made with: the engine's clarity and record speed now
    uint8_t spareCode (machine::Kind k) const
    {
        const uint8_t style = spareStyle.load (std::memory_order_relaxed);
        return machine::copyCode (k, (machine::Clarity) (style & 0x0f), (machine::RecordSpeed) (style >> 4));
    }

    // one spare a turn (purple first: its copy takes longest), when the baker had nothing else to do
    bool buildSpare()
    {
        const auto src = currentSource();
        if (src == nullptr || src->audio.frames() <= 0 || spareFailedSource.load() == src->id)
            return false;
        const double from = src->audio.sampleRate > 0.0 ? src->audio.sampleRate : sr;
        if (from <= 0.0 || (double) src->audio.frames() / from > spareSeconds)
            return false;
        const double level = recordDb.load();
        const uint8_t want = copyWant.load();
        for (const auto k : { machine::Kind::purple, machine::Kind::black, machine::Kind::grey, machine::Kind::cyan })
        {
            if (want != 0 && machine::kindOf (want) == k)
                continue;  // the machine playing: its copy is the wanted one
            const uint8_t code = spareCode (k);
            if (const machine::Copy* sp = spares[(size_t) k].load(); sp != nullptr && sp->sourceId == src->id && sp->code == code && sameLevel (sp->recordDb, level))
                continue;
            copyCancel = false;
            if (quitting.load())
                return false;
            auto* c = makeCopy (*src, code, level);
            if (c == nullptr)
                return false;  // another copy is wanted now
            retireCopy (spares[(size_t) k].exchange (c));
            return true;
        }
        return false;
    }

    machine::Copy* makeCopy (const Source& source, uint8_t want, double level)
    {
        const auto* src = &source;
        const auto kind = machine::kindOf (want);
        const auto clarity = machine::clarityOf (want);
        // the record speed: the source recorded as if its rate were that much higher (sped up)
        const double rate = machine::storeRate (kind, clarity), from = src->audio.sampleRate > 0.0 ? src->audio.sampleRate : sr;
        const double fast = from * machine::speedUp (kind, machine::speedOf (want), clarity);
        machine::Kept kept = machine::keep (src->audio, fast, kind, clarity, false, &copyCancel, level);
        if (copyCancel.load())
            return nullptr;
        auto* c = new machine::Copy;
        c->kept = std::move (kept);
        c->recordDb = level;
        c->scale = rate / (c->kept.rec.from > 0.0 ? c->kept.rec.from : fast);
        c->sourceId = src->id;
        c->kind = kind;
        c->code = want;
        c->serial = ++copySerial;
        return c;
    }

    void bakerLoop()
    {
        std::unique_lock lk (bakeMutex);
        int idle = 0;  // rounds with nothing to make (0.7.1: past a second of them it looks 10 times less often)
        bool kept = false;  // (0.7.1) a hit slot's next pass: its place in the gate kept (a wait gave it to another)
        while (running)
        {
            if (! kept)
                bakeCv.wait_for (lk, std::chrono::milliseconds (idle > 50 ? 200 : 20));
            if (! running)
                break;
            // (0.7.1) its turn among every engine's bakers in the process: one with a note waiting for its bake (a pad
            // just hit, an offline render's wait) before the ones baking ahead
            bool first = (hitWaiting.exchange (false) || urgentSlot.load() >= 0) && bakeGate().firstOn.load();
            bool entered = kept;
            if (! kept)
            {
                bakeGate().waiting (first, 1);
                while (running && ! (entered = bakeGate().tryEnter (first)))
                {
                    bakeCv.wait_for (lk, std::chrono::milliseconds (5));
                    // (0.7.1) a note that came while this one waited in turn: it goes first from now
                    if (! first && (hitWaiting.exchange (false) || urgentSlot.load() >= 0) && bakeGate().firstOn.load())
                    {
                        first = true;
                        bakeGate().waiting (true, 1);
                    }
                }
                bakeGate().waiting (first, -1);
            }
            kept = false;
            if (! entered)
                break;
            bakeGate().rounds.fetch_add (1, std::memory_order_relaxed);
            lk.unlock();
            // (0.7.0 sweep) a copy or a bake that cannot get its memory is given up (its notes play clean or live), not
            // the end of the host (std::terminate)
            bool madeCopy = false, didBake = false;
            try
            {
                madeCopy = buildCopy();
            }
            catch (const std::bad_alloc&)
            {
                if (const auto src = currentSource(); src != nullptr)
                {
                    copyFailedCode = copyWant.load();
                    copyFailedSource = src->id;
                }
                madeCopy = true;
            }
            try
            {
                didBake = bakeOne() || madeCopy;
            }
            catch (const std::bad_alloc&)
            {
                bakingSlot = -1;
                if (trying >= 0)
                    slots[(size_t) trying].refuseSeen();
                didBake = true;
            }
            if (! didBake)
            {
                try
                {
                    didBake = buildSpare();
                }
                catch (const std::bad_alloc&)
                {
                    if (const auto src = currentSource(); src != nullptr)
                        spareFailedSource = src->id;
                }
            }
            cleanUp();
            // (0.7.1) a hit slot keeps its place after its quick pass, until its exact bake (a round that made
            // nothing ends it: a bake given up does not hold the others back)
            if (const int h = hitSlot.load(); h >= 0)
            {
                if (didBake && slots[(size_t) h].bakeState.load() == (uint8_t) PadStatus::Bake::live && bakeGate().firstOn.load())
                    kept = true;
                else
                    hitSlot.store (-1, std::memory_order_relaxed);
            }
            if (! kept)
                bakeGate().leave();
            idle = didBake ? 0 : idle + 1;
            lk.lock();
            // (0.7.0 sweep) every round: an offline wait also ends on what is not a bake (a new source, given up)
            readyCv.notify_all();
        }
        // stopBaker may have taken the lock between the quick pass and its follow-up.
        // In that case the loop condition itself ends the worker with a reservation.
        if (kept)
            bakeGate().leave();
    }

    std::shared_ptr<const Source> currentSource() const
    {
        std::lock_guard lk (sourceMutex);
        return owner;
    }

    void retire (Baked* b)
    {
        if (b != nullptr)
            retired.push_back ({ b, nullptr, epoch.load() });
    }

    int trying = -1;  // (0.7.0 sweep) baker thread: the slot bakeOne is making (given up if its memory runs out)

    bool bakeOne()
    {
        trying = -1;
        const auto now = std::chrono::steady_clock::now();
        const auto src = currentSource();
        // (0.6.4) the machine's copy first: a bake started now would hold it back (seconds for a long range), and until
        // the copy comes the machine's notes play clean
        if (src != nullptr)
            if (const uint8_t want = copyWant.load(); want != 0)
                if (const machine::Copy* have = copyReady.load();
                    (have == nullptr || have->sourceId != src->id || have->code != want || ! sameLevel (have->recordDb, recordDb.load()))
                    && ! copyFailed (src->id, want))
                    return false;
        const bool offline = nonRealtime.load();
        const uint64_t generation = keysPublished.load();
        int best = -1;
        uint64_t bestRank = 0;
        BakeKey bestKey;
        const int urgent = urgentSlot.exchange (-1);
        for (int i = 0; i < numSlots; ++i)
        {
            auto& s = slots[(size_t) i];
            const BakeKey k = s.wanted.read();
            if (! (k == s.seen))
            {
                s.seen = k;
                s.seenAt = now;
            }
            const Baked* have = s.ready.load();
            const bool exact = have != nullptr && have->key == k;
            const bool playable = have != nullptr && have->key.sameSound (k);
            // A refusal is final for this key, even if no more audio blocks arrive.
            // Never spin retrying it or overwrite the refusal between two blocks.
            const bool declined = k.needed && ! exact && s.refused.read() == k;
            s.bakeState.store (! k.needed || declined ? 0 : (exact ? 2 : 1));
            if (! k.needed && i > rangeSlot && have != nullptr)
                retire (s.ready.exchange (nullptr));  // a note no longer wanted: free its memory
            if (! k.needed || declined || src == nullptr || k.sourceId != src->id || exact)
                continue;
            const bool settled = offline || i == urgent || now - s.seenAt >= bakeSettle;
            if (! settled)
                continue;
            // a slot with nothing baked yet first gets a quick Signalsmith bake (~50x real time), then R3 (~8x)
            BakeKey job = k;
            if (! playable && ! offline && i != urgent && k.backend != (uint8_t) stretch::Backend::signalsmith)
                job.backend = (uint8_t) stretch::Backend::signalsmith;
            // urgent first, then slots with nothing playable, then the most recently played
            const uint64_t rank = (i == urgent ? (3ull << 62) : 0) + (playable ? 0 : (1ull << 62)) + s.rank.load() + 1;
            if (best < 0 || rank > bestRank)
            {
                best = i;
                bestRank = rank;
                bestKey = job;
            }
        }
        keysSeen.store (generation);
        if (best < 0)
            return false;

        auto& s = slots[(size_t) best];
        const BakeKey k = bestKey;
        trying = best;
        cancelBake = false;
        if (quitting.load())
            return false;  // (0.7.0 sweep) stopBaker came between: its cancel was cleared above
        // (0.7.0 sweep) the bakes of every engine in the process stay within totalBakeLimit (this one's bytes reserved
        // while it is made); one that would pass it is given up until its settings change, and plays live
        struct Reserve
        {
            int64_t n = 0;
            ~Reserve() { heldBakeBytes().fetch_sub (n); }
        } reserve;
        reserve.n = bakeBytes (k, src->audio.channels());
        if (heldBakeBytes().fetch_add (reserve.n) + reserve.n > totalBakeLimit.load())
        {
            s.refuseSeen();
            return true;
        }
        bakingSlot = best;
        std::vector<int64_t> cuts;
        if (k.drums)
        {
            uint64_t hash = 0;
            sliceCuts (k.start, k.end, [&] (int64_t h) {
                cuts.push_back (h);
                hash += mix64 ((uint64_t) h);
            });
            if (hash != k.hitsHash)
            {
                bakingSlot = -1;
                return false;  // the slices moved since this was asked for: the next round has the new key
            }
            std::sort (cuts.begin(), cuts.end());
            cuts.erase (std::unique (cuts.begin(), cuts.end()), cuts.end());
        }
        render::Body body;
        body.speed = k.speed;
        body.semitones = k.semis;
        body.reverse = k.reverse;
        body.loop = k.loop;
        body.drums = k.drums;
        body.backend = (stretch::Backend) k.backend;
        body.context = k.context ? 0.25 : 0.0;
        Audio audio = render::body (src->audio, k.start, k.end, body, cuts, &cancelBake);
        const int64_t frames = audio.frames();
        double scale = 1.0;
        machine::Recording rec;
        if (k.machine != 0 && frames > 0 && ! cancelBake.load())
        {
            // a machine's bake: the stretched sound kept as its copy is (black and grey: recorded through the
            // machine's front end; a loop as it repeats)
            const auto kind = (machine::Kind) k.machine;
            const auto clarity = (machine::Clarity) k.clarity;
            const double from = (audio.sampleRate > 0.0 ? audio.sampleRate : sr) * k.up, rate = machine::storeRate (kind, clarity);
            machine::Kept kept = machine::keep (audio, from, kind, clarity, k.loop, &cancelBake, recordDb.load());
            audio = std::move (kept.audio);
            rec = std::move (kept.rec);
            scale = rate / (rec.from > 0.0 ? rec.from : from);
        }
        bakingSlot = -1;
        if (cancelBake.load() || ! s.wanted.read().sameSound (k))
            return false;
        auto* made = new Baked { k, std::move (audio), std::move (rec), scale, frames };
        made->hold();
        retire (s.ready.exchange (made));
        s.bakeState.store (s.wanted.read() == k ? 2 : 1);
        done.fetch_add (1);
        return true;
    }

    bool safeToFree (uint64_t retiredAt) const
    {
        // retired while a block was running: that block may have picked it up, wait until it is over
        return ! (retiredAt & 1u) || epoch.load() > retiredAt;
    }

    void cleanUp()
    {
        {
            std::lock_guard lk (sourceMutex);
            for (auto& s : sourcesToRetire)
                retired.push_back ({ nullptr, std::move (s), epoch.load() });
            sourcesToRetire.clear();
        }
        // bakes and spare copies of a source that is gone
        const auto src = currentSource();
        for (auto& sp : spares)
            if (const machine::Copy* c = sp.load(); c != nullptr && (src == nullptr || c->sourceId != src->id))
                retireCopy (sp.exchange (nullptr));
        // (0.7.0 sweep) and the machine's copy of it, once the audio thread has let go of that source (it was kept
        // until another copy replaced it, for ever when the engine is clean)
        if (const machine::Copy* c = copyReady.load(); c != nullptr && (src == nullptr || c->sourceId != src->id) && usingSource.load() == src.get())
            retireCopy (copyReady.exchange (nullptr));
        for (auto& s : slots)
            if (const Baked* b = s.ready.load(); b != nullptr && (src == nullptr || b->key.sourceId != src->id))
                retire (s.ready.exchange (nullptr));

        for (size_t i = 0; i < retired.size();)
        {
            auto& r = retired[i];
            bool inUse = ! safeToFree (r.epoch);
            if (! inUse && r.baked != nullptr)
            {
                for (auto& v : voices)
                    inUse = inUse || v.uses[0].load() == r.baked || v.uses[1].load() == r.baked;
                inUse = inUse || deck.uses[0].load() == r.baked || deck.uses[1].load() == r.baked;
            }
            if (! inUse && r.copy != nullptr)
            {
                for (auto& v : voices)
                    inUse = inUse || v.usesCopy[0].load() == r.copy || v.usesCopy[1].load() == r.copy;
                inUse = inUse || deck.usesCopy[0].load() == r.copy || deck.usesCopy[1].load() == r.copy;
            }
            if (! inUse && r.source != nullptr)
                inUse = usingSource.load() == r.source.get() || pending.load() == r.source.get();
            if (inUse)
            {
                ++i;
                continue;
            }
            {
                std::lock_guard lk (bakeMutex);
                delete r.baked;
                delete r.copy;
            }
            retired.erase (retired.begin() + (long) i);
        }
    }
};

Engine::Engine() : impl (std::make_unique<Impl>()) {}

bool Engine::machineCopyReady() const
{
    const uint8_t want = impl->copyWant.load();
    if (want == 0)
        return true;
    const auto src = impl->currentSource();
    std::lock_guard lk (impl->bakeMutex);
    const machine::Copy* cp = impl->copyReady.load();
    return src != nullptr && cp != nullptr && cp->sourceId == src->id && cp->code == want;
}

int Engine::sparesMade() const
{
    const auto src = impl->currentSource();
    int n = 0;
    std::lock_guard lk (impl->bakeMutex);
    for (auto& sp : impl->spares)
        if (const machine::Copy* c = sp.load(); c != nullptr && src != nullptr && c->sourceId == src->id)
            ++n;
    return n;
}

int Engine::oldCopies() const
{
    const auto src = impl->currentSource();
    int n = 0;
    auto old = [&] (const machine::Copy* c) { return c != nullptr && (src == nullptr || c->sourceId != src->id); };
    std::lock_guard lk (impl->bakeMutex);
    n += old (impl->copyReady.load()) ? 1 : 0;
    for (auto& sp : impl->spares)
        n += old (sp.load()) ? 1 : 0;
    return n;
}

Engine::~Engine() = default;

void Engine::clearPlayback()
{
    for (auto& v : impl->voices)
        v.kill();
    impl->deck.stopPatterns();
    impl->deck.kill();
    impl->deck.unchoke();
    impl->switching = false;
    impl->inUse.store (0, std::memory_order_relaxed);
    for (auto& bits : impl->sounding)
        bits.store (0, std::memory_order_relaxed);
    for (auto& p : impl->pads)
        p.playing.store (false, std::memory_order_relaxed);
    impl->brake.reset();
    impl->hasLastMelody = false;
    impl->liveStarts = 0;
    impl->scanning = false;
    impl->scanOut = false;
    for (auto& bus : impl->buses)
        bus.reset();
}

void Engine::prepare (double sampleRate, int)
{
    impl->stopBaker();
    clearPlayback();  // release the old readers before replacing their bakes
    rate = sampleRate;
    impl->sr = sampleRate;
    for (auto& v : impl->voices)
        v.prepare (sampleRate, ! impl->repitchOnly);
    for (int i = 0; i < Impl::numSlots; ++i)
    {
        auto& s = impl->slots[(size_t) i];
        delete s.ready.exchange (nullptr);
        s.pad = i <= rangePad ? i : -1;
        s.transpose = 0.0;
        s.lastUse = 0;
        s.published = {};
        s.wanted.write ({});
        s.refused.write ({});
        s.bakeState = 0;
    }
    impl->ahead = -1;
    impl->framesDone = 0;
    impl->primeGate = {};
    impl->liveStarts = 0;  // (0.7.0 sweep) the stagger and the live stretchers' seeds start over (a bounce repeats)
    impl->outs.prepare (sampleRate);
    impl->buses[0].prepare (impl->outs.black[1]);
    impl->buses[1].prepare (impl->outs.black[2]);
    impl->buses[2].prepare (impl->outs.grey);
    impl->buses[3].prepare (impl->outs.purple);
    impl->buses[4].prepare (impl->outs.black[3]);
    impl->buses[5].prepare (impl->outs.black[4]);
    impl->hits = {};
    impl->hiss.prepare (sampleRate);
    impl->board.prepare (sampleRate);
    if (! impl->drumCell) impl->deck.prepare (sampleRate, impl->outs);
    if (! impl->noHold)
        impl->brake.prepare (sampleRate);
    impl->startBaker();
}

void Engine::setSource (std::shared_ptr<const Source> s)
{
    impl->hasLastMelody = false;
    {
        std::lock_guard lk (impl->sourceMutex);
        if (impl->owner != nullptr)
            impl->sourcesToRetire.push_back (impl->owner);
        impl->owner = std::move (s);
        impl->pending.store (impl->owner.get());
        // (0.7.0 sweep) a copy or a bake being made of the old source is no longer wanted (it held up the new one's)
        impl->copyCancel = true;
        impl->cancelBake = true;
    }
    {
        std::lock_guard lk (impl->bakeMutex);
        impl->bakeCv.notify_all();  // (0.7.1: a baker resting between looks starts on it now)
    }
}

std::shared_ptr<const Source> Engine::source() const { return impl->currentSource(); }

void Engine::setSampleInfo (const SampleInfo& s) { impl->infoIn.write (s); }

void Engine::setRegion (int pad, int64_t start, int64_t end)
{
    if (pad < 0 || pad >= numPads)
        return;
    auto& p = impl->pads[(size_t) pad];
    p.start.store (start);
    p.end.store (end);
}

void Engine::setRange (int64_t start, int64_t end)
{
    auto& p = impl->pads[(size_t) rangePad];
    p.start.store (start);
    p.end.store (end);
}

void Engine::setNonRealtime (bool b)
{
    std::lock_guard lk (impl->bakeMutex);
    impl->nonRealtime = b;
    impl->readyCv.notify_all();  // (0.7.0 sweep) a wait for a bake ends when the render is real time again
}

int64_t Engine::bakeBytesHeld() { return heldBakeBytes().load(); }
void Engine::setTotalBakeLimit (int64_t bytes) { totalBakeLimit = bytes; }
void Engine::setUseRubberBand (bool b) { impl->useRubberBand = b && stretch::haveRubberBand(); }
void Engine::setBaking (bool b) { impl->baking = b; }
void Engine::setStretchContext (bool b) { impl->context = b; }
void Engine::setDeclick (bool b) { impl->declick = b; }
void Engine::setLiveStagger (bool b) { impl->stagger = b; }
void Engine::setVelocityCurve (VelocityCurve c) { impl->velocityCurve = c; }
void Engine::setHiss (bool b) { impl->hissOn = b; }
void Engine::setMelodyExact (bool b) { impl->melodyExact = b; }
bool Engine::melodyExact() const { return impl->melodyExact.load(); }
void Engine::setMelodyEnvelope (const MelodyEnvelope& env) { impl->melodyEnvelope = env; }
void Engine::setMelodyGlideMs (float ms) { impl->glideMs.store (std::isfinite (ms) ? std::clamp (ms, 0.0f, maxMelodyGlideMs) : 0.0f, std::memory_order_relaxed); }
float Engine::melodyGlideMs() const { return impl->glideMs.load (std::memory_order_relaxed); }
void Engine::setRecordLevel (double db) { impl->recordDb = std::isfinite (db) ? db : std::numeric_limits<double>::quiet_NaN(); }

void Engine::setPadParams (int pad, const PadParams& p)
{
    if (pad >= 0 && pad < numPads)
        impl->pads[(size_t) pad].params = p;
}

void Engine::setRepitchOnly (bool on) { impl->repitchOnly = on; }
void Engine::configureDrumCell()
{
    impl->drumCell = true;
    impl->repitchOnly = true;
    impl->noHold = true;
}
void Engine::setNoHold (bool on) { impl->noHold = on; }
Engine::BakeStats Engine::bakeStatsForTests()
{
    auto& g = bakeGate();
    std::lock_guard lk (g.m);
    return { g.most, BakeGate::limit(), g.rounds.load() };
}
void Engine::setBakePriorityForTests (bool on) { bakeGate().firstOn = on; }
void Engine::resetBakeStatsForTests()
{
    auto& g = bakeGate();
    std::lock_guard lk (g.m);
    g.most = g.busy;
}

void Engine::setBeat (double beat, bool playing)
{
    impl->beatNow = std::isfinite (beat) ? beat : 0.0;
    impl->beatPlaying = playing && std::isfinite (beat);
}

void Engine::process (float* left, float* right, int frames, const Event* events, int numEvents, double hostBpm)
{
    impl->process (left, right, frames, events, numEvents, hostBpm);
}

void Engine::allNotesOff()
{
    for (auto& v : impl->voices)
        v.choke();
}

Engine::PadStatus Engine::status (int pad) const
{
    PadStatus s;
    if (pad < 0 || pad > rangePad)
        return s;
    auto& p = impl->pads[(size_t) pad];
    s.playing = p.playing.load (std::memory_order_relaxed);
    s.position = p.position.load (std::memory_order_relaxed);
    const int slot = p.sharesNow.load (std::memory_order_relaxed) ? Impl::rangeSlot : pad;
    s.bake = (PadStatus::Bake) impl->slots[(size_t) slot].bakeState.load();
    return s;
}

bool Engine::isScanning() const { return impl->scanOut.load (std::memory_order_relaxed); }
const Source* Engine::sourcePlaying() const { return impl->usingSource.load(); }
double Engine::scanPosition() const { return impl->scanPosOut.load (std::memory_order_relaxed); }

int Engine::readTaps (int64_t* out, int max)
{
    auto& m = *impl;
    const uint32_t w = m.tapWrite.load (std::memory_order_acquire);
    if (w - m.tapRead > Impl::tapRingSize)
        m.tapRead = w - Impl::tapRingSize;  // overrun: the oldest are gone
    int n = 0;
    while (m.tapRead != w && n < max)
        out[n++] = m.tapRing[m.tapRead++ % Impl::tapRingSize].load (std::memory_order_relaxed);
    return n;
}

bool Engine::readScanKey (ScanKey& key)
{
    auto& m = *impl;
    const uint32_t r = m.scanKeysRead.load (std::memory_order_relaxed);
    if (r == m.scanKeysWrite.load (std::memory_order_acquire))
        return false;
    key = m.scanKeys[r % Impl::scanKeysSize];
    m.scanKeysRead.store (r + 1, std::memory_order_release);
    return true;
}

bool Engine::isNoteSounding (int note) const
{
    if (note < 0 || note >= 128)
        return false;
    return (impl->sounding[(size_t) (note >> 6)].load (std::memory_order_relaxed) >> (note & 63)) & 1u;
}

int Engine::voicesInUse() const { return impl->inUse.load (std::memory_order_relaxed); }

bool Engine::waitUntilBaked (double timeoutSeconds)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double> (timeoutSeconds);
    const uint64_t target = impl->keysPublished.load();
    while (std::chrono::steady_clock::now() < until)
    {
        bool all = impl->keysSeen.load() >= target;
        for (const auto& s : impl->slots)
            all = all && s.bakeState.load() != (uint8_t) PadStatus::Bake::live;
        // and the machine's copy (of the source the engine has now)
        if (const uint8_t want = impl->copyWant.load(); want != 0)
        {
            const auto src = impl->currentSource();
            const double level = impl->recordDb.load();
            std::lock_guard lk (impl->bakeMutex);
            const machine::Copy* cp = impl->copyReady.load();
            all = all && (src == nullptr || impl->copyFailed (src->id, want)
                          || (cp != nullptr && cp->sourceId == src->id && cp->code == want
                              && ((std::isnan (level) && std::isnan (cp->recordDb)) || level == cp->recordDb)));
        }
        if (all)
            return true;
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    }
    return false;
}

int Engine::bakesDone() const { return impl->done.load(); }

void Engine::setRecord (const record::Settings& s) { impl->recordIn.write (s); }

void Engine::setNeedle (double needle, double cue, double cueBeat)
{
    impl->needleWant = std::isfinite (needle) ? std::clamp (needle, 0.0, 1.0) : 0.0;
    impl->cueWant = std::isfinite (cue) ? std::clamp (cue, 0.0, 1.0) : 0.0;
    impl->cueBeatWant = cueBeat;  // (NaN: the cue waits for the next DAW start)
    impl->needlePending = true;
}

Engine::RecordStatus Engine::recordStatus() const { return impl->recordOut.read(); }
} // namespace flipper
