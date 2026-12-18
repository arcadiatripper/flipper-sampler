// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The effect rack (0.5.0): one per plugin, after the pads (and the record), in the order of the screen:
//
//   fx pads → filter → punch → distort → crush → tape → chorus → noise → echo → space → all (→ the LP · HP pads)
//
// Ten slots, each with a big knob (amount, 0..1) and a lamp. A slot whose big knob is 0, whose lamp is off, or the
// whole rack with "fx on" off, is not computed at all and its output is the input, bit for bit; switching a slot on or
// off (or to another model) crossfades over 10 ms, so it never clicks. The all slot's big knob scales every other big
// knob; its own input · width · tone · output are live only when they are away from neutral.
//
// Where a slot's sound comes from (Airwindows models by Chris Johnson, MIT License; third_party/airwindows/README.md
// says which plugin each one is):
//   filter   our own state-variable filter, LP · BP · HP, 12 or 24 dB, clean or ladder (a saturating ladder for LP 24,
//            a saturating SVF for the rest); the big knob closes it (0 = open = off); first or at the end (after space)
//   punch    our own one-knob compressor: feedback (the gain it put on itself steers it, the default) or classic
//            (feed-forward); snap = how fast it grabs, mix = parallel
//   distort  soft · tube · clip · fold (Airwindows models) and our own fuzz, 2× oversampled; tone (tilt), focus (one
//            band pushed in and taken back out after), mix, flux
//   crush    rate (an Airwindows model, in steps or smooth) and our own bits; mix, flux
//   tape     an Airwindows tape model with one drive knob (the other values centred, flutter off); flux
//   chorus   an Airwindows ensemble chorus: speed, range, mix
//   noise    wear (Airwindows TapeDust), cassette or vinyl, only while the sound plays (gone within 0.15 s)
//   echo     tape (an Airwindows model), our own digital ping-pong or grain echo; the time follows the DAW's tempo
//   space    room · rock · galaxy · light · tiny (Airwindows models); decay, our own pre-delay and stereo width on the
//            reverb, flux
//   all      input (an Airwindows clipper), width (an Airwindows widener above 100 %, our own mid/side below), tone,
//            output
//
// Flux: a slow wander of each slot's level or drive, drawn from the DAW's beat position, so a bounce sounds as it
// was heard. Noise draws its random numbers again on every 16th note of the beat for the same reason.
//
// The fx pads (16, momentary or latched) work whether the rack is on or not:
//   cut · cut 1/8 · cut 1/16       the fader closed, or opened and closed on the DAW's grid
//   stutter 1/2 · 1/4 · 1/8 · 1/16 · 1/32   the sound from the press (or the next 16th or beat) repeated at that length
//   stop · back · half · rev       tape stop over a beat, backspin, half speed, reverse; released: back in place
//   LP · HP                        a filter closing over one beat at the end of the rack
//   echo                           a throw: what plays while it is held goes into the echo, the tail rings on
//   crush                          the crush slot hard while held
// The stutters and the tape pads share one read head: the last one pressed plays (letting it go brings back the one
// held before it). Several cuts, filters, the throw and the crush can be held with it.
// (0.6.3) The two touch strips, in the settings (parameters a host automates):
//   repeat   held: like a stutter pad, at one of seven steps (1 bar, 1/2 … 1/64) or their triplets; a new step while
//            held keeps the press's anchor (the loop is cut again from the same point, from the ring), so a slide
//            stays on the grid. It takes the read head like a pad (the last one pressed plays)
//   filter   held: left of the centre a low-pass closing, right of it a high-pass, the centre open; let go, it opens
//            again within 20 ms
//
// Threads: prepare on the message thread (it builds every model: allocates); set, padDown, padUp, process, reset and
// releasePads on the audio thread, which never allocates, locks or does I/O there; padsLit from anywhere.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace flipper::fx
{
enum class Slot : uint8_t { filter, punch, distort, crush, tape, chorus, noise, echo, space, all };
constexpr int numSlots = 10;
const char* slotId (Slot);  // "filter", ... (parameter and file names)

enum class FilterType : uint8_t { lp, bp, hp };
enum class Circuit : uint8_t { clean, ladder };
enum class PunchMode : uint8_t { classic, feedback };
enum class DistortType : uint8_t { soft, tube, fuzz, clip, fold };
enum class NoiseType : uint8_t { dust, hiss, crackle };  // wear, cassette, vinyl (host indices 0, 1, 2)
enum class EchoMode : uint8_t { tape, digital, grain, chip };
enum class SpaceModel : uint8_t { room, rock, galaxy, light, tiny };
constexpr int numDistortTypes = 5, numNoiseTypes = 3, numEchoModes = 4, numSpaceModels = 5;

// the echo's times, shortest first: 1/16, 1/8t, 1/16., 1/8, 1/4t, 1/8., 1/4, 1/4., 1/2, 1 bar
constexpr int numEchoTimes = 10;
double echoBeats (int time);
const char* echoTimeName (int time);

// what the Airwindows model of a slot is called (credits, tests); "" = our own
const char* modelName (Slot, int variant);

// (0.6.3) the repeat strip's steps, left to right: 1 bar, 1/2, 1/4, 1/8, 1/16, 1/32, 1/64 (triplets: two thirds of each)
constexpr int numRepeatSteps = 7;
double repeatBeats (int step, bool triplet);
const char* repeatStepName (int step, bool triplet);  // "1 bar", "1/8", "1/8T"
// the echo's ms range in "ms" mode (0.6.3)
constexpr float echoMsMin = 1.0f, echoMsMax = 2000.0f;
// (0.7.0 sweep) the echo's time as it plays for a time asked of it (s) at a rate: digital and grain halved while longer
// than their line, no shorter than 20 ms; tape halved or doubled into its tape's reach (what the ms knob shows)
double echoPlayedSeconds (EchoMode, double seconds, double sampleRate);

// the filter's cutoff (Hz) at a big knob value (0 = open, 1 = closed as far as it goes): what the screen shows
double filterCutoffHz (FilterType, float amount);

struct Settings
{
    bool on = true;                         // fx on (the all slot's lamp): off = every slot (not the fx pads)
    std::array<float, numSlots> amount {};  // the big knobs, 0..1 (all: scales the others; 1 by default)
    std::array<bool, numSlots> lamp {};     // each slot's lamp (on by default; all: see on)

    FilterType filterType = FilterType::lp;
    bool filter24 = false;  // 24 dB (else 12)
    float filterReso = 0.2f;
    Circuit filterCircuit = Circuit::clean;
    bool filterEnd = false;  // at the end (after space, before all); else follow slot order

    PunchMode punchMode = PunchMode::feedback;
    float punchSnap = 0.4f;  // attack 1 ms (0) .. 30 ms (1)
    float punchMix = 1.0f;

    DistortType distortType = DistortType::soft;
    float distortTone = 0.0f;   // -1 (dark) .. 1 (bright), ±6 dB tilt
    float distortFocus = 0.0f;  // 0 = every frequency, else one band, 80 Hz (→0) .. 8 kHz (1)
    float distortMix = 1.0f, distortFlux = 0.0f;

    enum class CrushMode : uint8_t { bit, lossy, both };
    CrushMode crushMode = CrushMode::bit;
    bool crushDelta = false;
    float crushRate = 0.5f;    // how far the rate comes down
    bool crushSmooth = false;  // smooth (else steps)
    float crushBits = 8.0f;    // 1..16
    float crushMix = 1.0f, crushFlux = 0.0f;

    float tapeFlux = 0.0f, tapeWow = 0.0f, tapeFlutter = 0.0f;

    float chorusSpeed = 0.5f, chorusRange = 0.5f, chorusMix = 0.8f;

    NoiseType noiseType = NoiseType::dust;
    float noiseTone = 0.0f;  // -1..1
    float noiseFlux = 0.0f;

    EchoMode echoMode = EchoMode::tape;
    int echoTime = 5;  // 1/8. (echoBeats)
    bool echoSync = true;     // (0.6.3) the time on the DAW's beat; off: echoMs
    bool echoPingPong = true; // (0.6.4) digital: the repeats left and right in turn; off: each side echoes itself
    float echoMs = 375.0f;    // echoMsMin .. echoMsMax
    float echoRepeats = 0.4f, echoTone = 0.0f;
    float echoGrainPitch = 0.0f;   // grain: each grain read this many semitones up or down (-24 .. 24, 0.6.0)
    bool echoGrainReverse = false;  // grain: each grain read backwards (0.6.0)

    SpaceModel spaceModel = SpaceModel::room;
    float spaceDecay = 0.5f;
    float spacePredelay = 0.0f;  // ms, 0..250
    float spaceTone = 0.0f;      // -1 (dark / high-cut) .. 0 (flat) .. +1 (bright / low-cut air)
    float spaceStereo = 1.0f;    // 0..2 (the reverb's width; 1 = as it is)
    float spaceFlux = 0.0f;

    float allInput = 0.0f;   // 0..1 = 0..18 dB into the clipper
    float allWidth = 1.0f;   // 0..2
    float allTone = 0.0f;    // -1..1, ±6 dB tilt
    float allOutput = 0.0f;  // dB, -24..12

    // the order the slots before the master run in (0.6.0, dragged on the screen): filter .. space by default. The
    // filter's place "end" still puts it after all of them
    std::array<uint8_t, numSlots - 1> order { 0, 1, 2, 3, 4, 5, 6, 7, 8 };

    bool padLatch = false;  // a press latches (a second press lets go) instead of holding
    int padKicksIn = 0;     // when a stutter or tape pad starts: 0 at once, 1 on the next 16th, 2 on the next beat

    // (0.6.3) the touch strips (the header's notes: Rack.h); the kicks-in above applies to the repeat strip's press
    bool repeatHeld = false;
    int repeatStep = 3;  // 0 = 1 bar … 6 = 1/64
    bool repeatTriplet = false;
    bool filterHeld = false;
    float filterPos = 0.0f;  // -1 (low-pass closed) .. 0 (open) .. 1 (high-pass closed)
    // (0.7.1) the digital and grain echoes' tone on all that goes into the line (the first repeat too); off, as a
    // project from before played it: the tone on the feedback only (1.2 .. 18 kHz low-pass, 4.6 kHz at 0)
    bool echoToneFirst = true;

    Settings()
    {
        lamp.fill (true);
        amount[(size_t) Slot::all] = 1.0f;
    }
    bool operator== (const Settings&) const = default;
};

// (0.7.0) how long what these slots hold rings on after their input stops, to tell the host (its "tail"): the echo
// until its repeats are 60 dB down, the space its own rest (3 + 15 s at the longest decay). 0 when neither is on;
// at most cap
double tailSeconds (const Settings&, double bpm, double sampleRate, double cap = 30.0);

enum class Pad : uint8_t
{
    cut, cut8, cut16,                                   // fader (red)
    stutter2, stutter4, stutter8, stutter16, stutter32,  // stutter (yellow)
    stop, back, half, rev,                              // tape (teal)
    lowpass, highpass, echo, crush                      // throw (blue)
};
constexpr int numPads = 16;
enum class PadGroup : uint8_t { fader, stutter, tape, throwing };
PadGroup padGroup (Pad);
const char* padId (Pad);  // "cut", "cut8", ..., "crush"

// where the DAW is at the start of a process call: the beat (quarter notes since its start) and the tempo (0 = none
// told: 120). A call that goes on from the last one at the same tempo keeps the rack's own count, so the grid lands
// on the same frames at any block size
struct Transport
{
    double beat = 0.0;
    double bpm = 0.0;
};

class Rack
{
public:
    Rack();
    ~Rack();

    // (0.6.4, the drum branch's cells) inserts: only the first five slots' models (filter, punch, distort, crush, tape)
    // and the master, the delay lines and the pads' buffers tiny; for a rack whose other slots stay at 0 and which
    // gets no pads (a cell's inserts). Everything else as full
    enum class Build : uint8_t { full, inserts, echoReturn, spaceReturn };
    void prepare (double sampleRate, int maxBlock, Build = Build::full);  // builds every model afresh (allocates; message thread)
    bool prepared() const;
    void set (const Settings&);
    const Settings& settings() const;

    void padDown (Pad);  // from the next process call's first frame
    void padUp (Pad);
    void releasePads();  // every pad let go (latched ones too)
    uint32_t padsLit() const;  // bit n: pad n is engaged (held or latched)

    // in place; frames any number (split inside at 32-frame steps, counted from prepare)
    void process (float* left, float* right, int frames, const Transport&);
    // a DAW reset: the pads let go and the read head back to the live sound; the slots' tails keep ringing
    void reset();
    // user Panic (!): immediately silence all pads, delay/pre-delay/tape rings, and wet echo/space tails (audio-thread safe, 0 allocs)
    void silenceTails();

    // tests and the meter: whether a slot computes now (on, fading or draining a model's tail)
    bool slotRunning (Slot) const;
    bool idle() const;  // nothing computed (every slot off, no pad, no fade)

    struct Impl;

private:
    std::unique_ptr<Impl> impl;
};
} // namespace flipper::fx
