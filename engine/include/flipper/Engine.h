// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Up to 128 slices ("pads" here) on one sample, played in real time by a shared pool of voices.
//
//   classic path   the region read at one rate with the sinc kernel (pitch and length together)
//   stretch path   a baked buffer when one is ready, otherwise Signalsmith Stretch live
//
// Voices: a note takes a free voice from the pool (the oldest is taken over when all are busy). Mono (the
// sample's setting) cuts every sound when a new note starts; poly lets them overlap. Keys mode plays one slice
// on many notes (Event::transpose). A sounding note keeps the part of the sample it started on: when setRegion
// gives its slice another start (or none), or a new source comes, it fades out there over 5 ms. A keys-mode note
// (Event::keys) moves to the slice that starts on its part now, if one does: the keys slice follows its part
// through a skip or a keep before it. Under a sounding note the slice's level (over 5 ms) and pitch follow; its
// direction and fades stay as the note started, and the next note plays the new ones.
//
// Baking: the range (setRange: the part of the sample that is chopped) is baked once with the sample's stretch
// settings, and every slice that plays the sample as it is (no tune, not reversed) plays its part of that one
// buffer (a range longer than rangeBakeLimitSeconds once stretched is not baked: its slices bake on their own, each
// up to bakeLimitSeconds, as in 0.1). A tuned or reversed slice gets a bake of its own, and keys-mode notes get
// theirs (one per slice and transpose, made the first time a note is played). A bake starts when the settings stay
// put for a moment, on a background thread (Rubber Band R3, or Signalsmith slice by slice with each slice's attack
// kept when the drum switch is on). Live Signalsmith covers the time before a bake is ready and knob moves while a
// note sounds. Offline renders (bounces) wait for the bake, so what was heard is what is bounced.
//
// Lazy chop: scanStart plays the range from its start; every tap event while it plays records where the playback
// is (readTaps) until the range ends or scanStop.
//
// The record (0.5.0 step 6, Record.h): the range as a record on a turntable, beside the pads. setRecord gives the
// parameters (play, start and stop times, the host's grab and hand, the fader); Event::Type::record events give MIDI
// and the screen's inputs at their frames (jog, touch, wheel, hold, a needle drop, the DAW's start and stop). The
// needle reads the range (looping in it) at the platter's speed: repitch reads the sample at the range's rate times
// the speed, keep tempo reads the range's bake at the speed (until it is ready: the sample at the tempo's rate, like
// a tape; an offline render waits for it), and a machine reads its copy or its bake its own way at the speed (black
// a 20-bit step, grey its 16-bit phase, purple its 4.12 step up to 4x), through its own output stage. Backwards is the
// same read going the other way. Then its fader, then into the mix (the effect rack comes after the engine). The cue:
// where the needle was last put by hand (a drop, or where the hand let go) while the DAW was stopped; each DAW start
// takes the needle back there, so a bounce starts where the take did.
//
// Threads: setup calls (prepare, setSource) from the message thread; setRegion, setRange, setPadParams,
// setSampleInfo and process from the audio thread; status and readTaps from anywhere (readTaps: one reader).
// The audio thread never allocates, locks or frees (except while waiting for a bake in an offline render).
#pragma once

#include "Audio.h"
#include "Pad.h"
#include "Record.h"
#include "Stretch.h"

#include <array>
#include <atomic>
#include <cmath>
#include <memory>

namespace flipper
{
// The sample at the engine's sample rate, with its hits (transient starts, engine frames). Immutable once shared.
struct Source
{
    Audio audio;
    std::vector<int64_t> hits;
    uint64_t id = 0;  // unique per source (bakes are keyed by it)
};

// How hard a hit plays (0.2.6, 레네's pick "곡선 한 줄": one curve for every pad, as on hardware samplers). The level a
// velocity (0..1) gives: full = every hit at full level, soft = light hits louder (v^0.5), linear = v, hard = light
// hits quieter (v^2). A hit at 127 is full level in each.
enum class VelocityCurve : uint8_t { full, soft, linear, hard };
inline float velocityGain (VelocityCurve c, float v)
{
    v = v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f;  // NaN: 0
    switch (c)
    {
        case VelocityCurve::full: return 1.0f;
        case VelocityCurve::soft: return std::sqrt (v);
        case VelocityCurve::hard: return v * v;
        default: return v;
    }
}

struct Event
{
    enum class Type : uint8_t { noteOn, noteOff, allOff, scanStart, scanStop, tap, record, scanArm, scanKey, scanSeek };
    int offset = 0;  // frame in the block
    Type type = Type::noteOn;
    int pad = 0;            // record: the input's source (record::maxSources)
    float velocity = 1.0f;  // 0..1
    int note = -1;          // the note that starts or stops the sound (0..127); -1 = the pad itself
    double transpose = 0.0; // note-on in keys mode: semitones on top of the pad
    bool keys = false;      // note-on in keys mode: the note follows its part when the slices are renumbered
    // note-on in scratch mode (0.5.0 step 7): the record scratches the pad's slice with its pattern (Scratch.h) from the
    // DAW's next 16th (setBeat), over and over until its note-off, which stops it at once; a new one takes over
    bool scratch = false;
    // (0.6.2) a scratch note-on's own gesture (scratch::Shape; -1: the slice's, else the record row's): the fx pads'
    // chirp and baby play that one on the slice on the platter
    int8_t shape = -1;
    record::Input input = record::Input::jog;  // record: what the input does (Record.h)
    double value = 0.0;                        // and its value
    int64_t scanFrom = 0, scanUntil = -1;  // seek: engine frames; -1 plays to the range end and accepts cuts
    uint32_t scanToken = 0;                 // arm: session id; seek: playback pass
    static Event recordInput (int offset, record::Input in, double value, int source = 0)
    {
        Event e;
        e.offset = offset;
        e.type = Type::record;
        e.input = in;
        e.value = value;
        e.pad = source;
        return e;
    }
};

class Engine
{
public:
    static constexpr int numPads = 128;  // slices
    static constexpr int rangePad = numPads;  // status (rangePad): the range's bake and the lazy chop playback
    static constexpr int maxVoices = 32;
    static constexpr double bakeLimitSeconds = 60.0;       // longer slices stay live (memory)
    static constexpr double noteBakeLimitSeconds = 20.0;   // the same for keys-mode notes
    static constexpr double rangeBakeLimitSeconds = 120.0; // the shared bake of the range (longer: per slice)
    // (0.7.0 sweep) the limits above count the bake's length at the engine's rate as the machine keeps it (its ticks),
    // so at a high rate a machine's bake (made at the engine's rate first) could ask for gigabytes. In bytes too: one
    // bake whose stretcher input and output (4 bytes a frame and channel) pass bakeByteLimit is not baked (it plays as a
    // slice too long to bake), and one that would take the bakes every engine in the process holds past
    // totalBakeByteLimit is not either (until its settings change); both play live (docs/DESIGN.md, the machines). At
    // 44.1 and 48 kHz nearly every bake the length limits allow stays (purple muffled's longest range at x1 is about
    // 0.55 GB); one instance with every slot full at 48 kHz holds about 1.7 GB
    static constexpr int64_t bakeByteLimit = int64_t (1) << 30;
    static constexpr int64_t totalBakeByteLimit = int64_t (4) << 30;
    static int64_t bakeBytesHeld();               // what every engine's bakes hold now (tests)
    static void setTotalBakeLimit (int64_t bytes); // tests: totalBakeByteLimit by default

    Engine();
    ~Engine();

    // setup (message thread)
    void prepare (double sampleRate, int maxBlockSize);
    void clearPlayback();  // between streams only, while processing is stopped. Keep the sample and bakes.
    double sampleRate() const { return rate; }
    void setSource (std::shared_ptr<const Source>);  // audio already at sampleRate(); nullptr = no sample
    std::shared_ptr<const Source> source() const;
    void setNonRealtime (bool offlineRender);
    void setUseRubberBand (bool);  // R3 bakes (on by default when built with Rubber Band)
    void setBaking (bool);         // off = every stretched pad plays live (tests)
    void setStretchContext (bool); // off = the stretcher hears only the region (the Python model's way; tests)
    void setDeclick (bool);        // short fade where a one-shot body ends (off for tests)
    void setLiveStagger (bool);    // spread live voices' spectral work over the blocks (off for tests)
    // (0.7.1) an engine that only ever repitches (a drum cell: classic, no tempo): its voices make no live
    // stretcher (some 0.7 MB each, 23 MB an engine: 16 cells in 8 flippers took 3 GB). Before prepare
    void setRepitchOnly (bool);
    // A dedicated, single-pad drum engine. Configure before first prepare.
    // Only pad 0 receives events. No stretch slots, scan, or record deck.
    void configureDrumCell();
    // (0.7.5) an engine never given the record's hold (a drum cell: the kit gives its cells no record settings): no
    // hold ring (8 s of stereo, 3 MB an engine). Its hold would stay live, which leaves the sound as it is. Before prepare
    void setNoHold (bool);
    // (0.7.1, tests) the process's bakers: the most baking at once, the most allowed, every look they took
    struct BakeStats
    {
        int most = 0, limit = 0;
        int64_t rounds = 0;
    };
    static BakeStats bakeStatsForTests();
    static void resetBakeStatsForTests();
    static void setBakePriorityForTests (bool);  // off: a played note's bake waits its turn as any other
    void setVelocityCurve (VelocityCurve);  // full = every hit at full level (linear by default)
    void setHiss (bool);           // off = black's and grey's hiss left out (comparisons with the circuit references)
    // melody (keys mode) notes on black at their exact pitch (0.5.0): read with a 20-bit phase step instead of the
    // machine's N / 128 grid, still dropping and repeating samples. Pads mode and the key knob keep the grid. On by
    // default (melodyExactDefault); off = every note on the grid, as the machine plays (up to 27 cents off an octave down)
    static constexpr bool melodyExactDefault = true;
    void setMelodyExact (bool);
    bool melodyExact() const;
    // (Flipper 2.0) Melody mode portamento glide time in ms (0 = off / bypassed, up to 2000 ms)
    static constexpr float maxMelodyGlideMs = 2000.0f;
    struct MelodyEnvelope
    {
        bool enabled = false;
        double attack = 0.0, decay = 0.0, sustain = 1.0, release = 0.0;  // seconds and linear level
    };
    void setMelodyEnvelope (const MelodyEnvelope&);  // audio thread, for new keys voices
    void setMelodyGlideMs (float ms);
    float melodyGlideMs() const;
    // black's and grey's record level (dB into the converter), NaN = automatic (the peak at -0.5 dBFS). Tests: a level
    // fixed as the circuit references are made (set before the copies are made: a new level makes them again)
    void setRecordLevel (double db);

    // audio thread (or any one thread, before process)
    void setSampleInfo (const SampleInfo&);
    void setRegion (int pad, int64_t start, int64_t end);  // engine frames; end <= start = empty slice
    void setRange (int64_t start, int64_t end);            // the chopped part: shared bake, lazy chop playback
    void setPadParams (int pad, const PadParams&);
    // the DAW's beat at the next process's first frame and whether it plays (0.5.0 step 7: scratch patterns start on its
    // 16ths; not playing, they start at once). Without a call the beat runs on from the last one at the host's tempo
    void setBeat (double beat, bool playing);
    void process (float* left, float* right, int frames, const Event* events, int numEvents, double hostBpm);
    void allNotesOff();

    // UI and tests (any thread)
    struct PadStatus
    {
        bool playing = false;
        float position = 0.0f;  // 0..1 through the region (the newest note)
        enum class Bake : uint8_t { none, live, baked } bake = Bake::none;  // none = nothing to stretch
    };
    PadStatus status (int pad) const;  // a slice, or rangePad
    bool isScanning() const;           // lazy chop playback running
    const Source* sourcePlaying() const;  // (0.7.0) the source the voices play now (the old one until a switch has faded)
    double scanPosition() const;       // where it is (engine frames)
    int readTaps (int64_t* out, int max);  // taps since the last call (engine frames), oldest first
    struct ScanKey
    {
        int64_t frame = -1;  // position of the scan at the key, or -1 when cuts aren't accepted
        uint32_t session = 0, pass = 0;
        int pad = 0;
    };
    bool readScanKey (ScanKey&);  // message thread only
    bool isNoteSounding (int note) const;  // a note (0..127) that started a sound still heard
    int voicesInUse() const;
    bool waitUntilBaked (double timeoutSeconds);  // all wanted bakes done (tests)
    int bakesDone() const;
    int sparesMade() const;  // (0.6.4) the machines' copies made ahead for the source now (tests)
    int oldCopies() const;   // (0.7.0 sweep) the machines' copies still kept of a source that is gone (tests, engine idle)
    bool machineCopyReady() const;  // (0.6.4) the copy the machine playing wants is there (tests; true when clean)

    // --- the record (0.5.0 step 6) ---------------------------------------------------------------------------------
    void setRecord (const record::Settings&);  // any one thread: read at the next process
    // the needle and its cue as fractions of the sample (a project opens), at the next process once the source given
    // last is the one playing
    // (0.6.1) cueBeat: the DAW's beat the cue is on while following the song (NaN: it waits for the next DAW start;
    // a project from before 0.6.1: 0, the song's start)
    void setNeedle (double needle, double cue, double cueBeat = 0.0);
    struct RecordStatus
    {
        double needle = 0.0;  // engine frames of the source
        double cue = 0.0;
        double cueBeat = 0.0;  // the DAW's beat the cue is on (NaN: waits for the next DAW start; 0.6.1)
        bool held = false;     // the hold is on (0.6.1)
        double turns = 0.0;   // the platter's turns since it was prepared (the white line: the fraction)
        double speed = 0.0;   // 1 = 33 1/3 rpm
        double motor = 0.0;   // the platter's own speed under the hand
        double fader = 1.0;   // the fader's level now (0..1)
        double framesPerTurn = 0.0;  // source frames a turn moves the needle (1.8 s at the range's rate)
        bool hand = false, playing = false;  // the hand on it (a person's or a pattern's); the motor on
        bool sounding = false;
        // scratch patterns (0.5.0 step 7): one runs (on this slice, this shape), where the pattern's fader is (0 closed
        // .. 1 open, before the curve) and how far through its cycle it is (0 .. 1)
        bool scratching = false;
        int scratchPad = -1, pattern = -1;
        // (레네, after 0.7.2: the deck's state shown) following the song (cue mode while the DAW plays) and locked to it now
        bool following = false, synced = false;
        double cap = 1.0, phase = 0.0;
    };
    RecordStatus recordStatus() const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl;
    double rate = 48000.0;
};
} // namespace flipper
