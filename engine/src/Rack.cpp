// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The effect rack (Rack.h). Everything runs in steps of 32 frames counted from prepare (a "tick"): the slots start,
// stop and change model there, the Airwindows models get their (smoothed) parameters there, and our own DSP glides
// across the tick frame by frame. A call that ends inside a tick goes on with it next time, so any block size gives
// the same sound.
#include "flipper/Rack.h"
#include "Airwindows.h"
#include "LiveLoss.h"
#include "Medium.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
 #include <xmmintrin.h>
#endif

namespace flipper::fx
{
namespace
{
constexpr int tickFrames = 32;

// very small numbers (a filter dying away) flushed to zero while the rack runs: they cost a hundred times more
struct NoDenormals
{
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
    unsigned int saved = _mm_getcsr();
    NoDenormals() { _mm_setcsr (saved | 0x8040u); }
    ~NoDenormals() { _mm_setcsr (saved); }
#elif defined(__aarch64__) || defined(_M_ARM64)
    uint64_t saved = 0;
    NoDenormals()
    {
        asm volatile ("mrs %0, fpcr" : "=r"(saved));
        asm volatile ("msr fpcr, %0" : : "r"(saved | (1ull << 24)));
    }
    ~NoDenormals() { asm volatile ("msr fpcr, %0" : : "r"(saved)); }
#endif
};

constexpr double pi = 3.14159265358979323846;
constexpr float pif = 3.14159265358979f;

float dbGain (float db) { return std::pow (10.0f, 0.05f * db); }
float clamp01 (float v) { return std::isfinite (v) ? std::clamp (v, 0.0f, 1.0f) : 0.0f; }
float clampTo (float v, float lo, float hi, float otherwise) { return std::isfinite (v) ? std::clamp (v, lo, hi) : otherwise; }
float cleanSample (float v) { return std::isfinite (v) ? std::clamp (v, -1000.0f, 1000.0f) : 0.0f; }

// tanh, close enough for the saturating filters (rational, |error| < 0.03, exactly ±1 past ±3)
float softClip (float x)
{
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

uint32_t hash32 (uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hashSigned (int64_t k, uint32_t seed)
{
    const uint32_t h = hash32 ((uint32_t) k ^ hash32 ((uint32_t) ((uint64_t) k >> 32) ^ seed));
    return (float) (h >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

float valueNoise (double x, uint32_t seed)
{
    const double f = std::floor (x);
    const auto i = (int64_t) f;
    const float t = (float) (x - f), s = t * t * (3.0f - 2.0f * t);
    const float a = hashSigned (i, seed), b = hashSigned (i + 1, seed);
    return a + (b - a) * s;
}

// flux: a slow wander, -1..1, drawn from the beat (a new value every two beats, a little faster movement on top)
float fluxAt (double beat, uint32_t seed)
{
    if (! std::isfinite (beat))
        return 0.0f;
    return 0.75f * valueNoise (beat * 0.5, seed) + 0.25f * valueNoise (beat * 2.0, seed ^ 0x68e31da4u);
}

struct Rng
{
    uint32_t s = 0x6d2b79f5u;
    void seed (uint32_t v) { s = hash32 (v) | 1u; }
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float uni() { return (float) (next() >> 8) * (1.0f / 16777216.0f); }  // [0, 1)
    float bip() { return uni() * 2.0f - 1.0f; }
};

// a value smoothed tick by tick (one pole, 20 ms) and drawn as a straight line across each tick
struct Ramp
{
    float from = 0.0f, to = 0.0f, target = 0.0f;
    void jump (float v) { from = to = target = v; }
    void step (float k)
    {
        from = to;
        const float d = target - to;
        to = std::abs (d) < 1.0e-6f ? target : to + d * k;
    }
    float at (int f) const { return from + (to - from) * (float) (f + 1) * (1.0f / (float) tickFrames); }  // f: frame in the tick
};

// a value worked out once a tick, drawn as a straight line across the tick
struct Lerp
{
    float a = 0.0f, b = 0.0f;
    void next (float v) { a = b, b = v; }
    void jump (float v) { a = b = v; }
    float at (int f) const { return a + (b - a) * (float) (f + 1) * (1.0f / (float) tickFrames); }
};

struct OnePole
{
    float a = 0.0f, s[2] {};
    void set (double fc, double sr)
    {
        const double g = std::tan (pi * std::min (fc, 0.45 * sr) / sr);
        a = (float) (g / (1.0 + g));
    }
    float lp (int c, float x)
    {
        const float u = a * (x - s[c]), y = u + s[c];
        s[c] = y + u;
        return y;
    }
    float hp (int c, float x) { return x - lp (c, x); }
    void clear() { s[0] = s[1] = 0.0f; }
};

// the low part one way, the high part the other (a tilt around the one pole's corner)
struct Tilt
{
    OnePole split;
    float run (int c, float x, float lowGain, float highGain)
    {
        const float lp = split.lp (c, x);
        return lp * lowGain + (x - lp) * highGain;
    }
};

struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1[2] {}, z2[2] {};
    // the cookbook peaking EQ: +g and -g at the same frequency and Q are each other's exact inverse
    void peak (double fc, double q, double db, double sr)
    {
        const double A = std::pow (10.0, db / 40.0), w = 2.0 * pi * std::min (fc, 0.45 * sr) / sr;
        const double alpha = std::sin (w) / (2.0 * q), c = std::cos (w), a0 = 1.0 + alpha / A;
        b0 = (1.0 + alpha * A) / a0;
        b1 = -2.0 * c / a0;
        b2 = (1.0 - alpha * A) / a0;
        a1 = -2.0 * c / a0;
        a2 = (1.0 - alpha / A) / a0;
    }
    float run (int c, float x)
    {
        const double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return (float) y;
    }
    void clear() { z1[0] = z1[1] = z2[0] = z2[1] = 0.0; }
};

// the topology-preserving state-variable filter: low, band and high outputs from one state
struct Svf
{
    float ic1[2] {}, ic2[2] {};
    void clear() { ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0.0f; }
    // g = tan(pi fc / sr), k = 1 / Q
    void run (int c, float v0, float g, float k, float& low, float& band, float& high)
    {
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float v3 = v0 - ic2[c], v1 = a1 * ic1[c] + a2 * v3, v2 = ic2[c] + a2 * ic1[c] + a3 * v3;
        ic1[c] = 2.0f * v1 - ic1[c];
        ic2[c] = 2.0f * v2 - ic2[c];
        low = v2;
        band = v1;
        high = v0 - k * v1 - v2;
    }
    // the same with the input and the band state soft-clipped: resonance grits up instead of ringing clean
    void runRough (int c, float v0, float g, float k, float& low, float& band, float& high)
    {
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        v0 = softClip (v0);
        const float v3 = v0 - ic2[c], v1 = a1 * ic1[c] + a2 * v3, v2 = ic2[c] + a2 * ic1[c] + a3 * v3;
        ic1[c] = softClip (2.0f * v1 - ic1[c]);
        ic2[c] = 2.0f * v2 - ic2[c];
        low = v2;
        band = v1;
        high = v0 - k * v1 - v2;
    }
};

// a four-pole transistor-style ladder (24 dB low pass) with saturating stages
struct Ladder
{
    float y[2][4] {}, t[2][4] {};
    void clear() { std::memset (this, 0, sizeof *this); }
    float run (int c, float x, float G, float r4)
    {
        auto& s = y[c];
        auto& h = t[c];
        const float u = softClip (x - r4 * s[3]);
        s[0] += G * (u - h[0]);
        h[0] = softClip (s[0]);
        s[1] += G * (h[0] - h[1]);
        h[1] = softClip (s[1]);
        s[2] += G * (h[1] - h[2]);
        h[2] = softClip (s[2]);
        s[3] += G * (h[2] - h[3]);
        h[3] = softClip (s[3]);
        return s[3];
    }
};

double bessel0 (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 30; ++k)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
    }
    return sum;
}

// 2× up and down through 31-tap half-band FIRs (Kaiser window): 15 frames of latency for the round trip (at the rate
// it is fed)
struct Halfband
{
    float even[16] {};  // the taps next to the middle one (every other tap of a half-band is 0)
    void design()
    {
        constexpr double beta = 8.0;
        double c[16] {}, sum = 0.0;
        for (int j = 0; j < 16; ++j)
        {
            const int k = 2 * j - 15;  // odd: -15 .. 15
            const double t = (double) k / 16.0;
            const double w = bessel0 (beta * std::sqrt (1.0 - t * t)) / bessel0 (beta);
            c[j] = std::sin (pi * k / 2.0) / (pi * k) * w;
            sum += c[j];
        }
        for (int j = 0; j < 16; ++j)
            even[j] = (float) (c[j] * 0.5 / sum);
    }
};

template <int block>
struct OversamplerOf
{
    static constexpr int latency = 15;
    float up[2][15 + block] {};
    float down[2][30 + 2 * block] {};
    void clear() { std::memset (this, 0, sizeof *this); }
    void upsample (const Halfband& h, int c, const float* in, float* out, int n)
    {
        float* xb = up[c];
        std::memcpy (xb + 15, in, sizeof (float) * (size_t) n);
        for (int m = 0; m < n; ++m)
        {
            float acc = 0.0f;
            const float* x = xb + 15 + m;
            for (int j = 0; j < 16; ++j)
                acc += h.even[j] * x[-j];
            out[2 * m] = 2.0f * acc;
            out[2 * m + 1] = xb[8 + m];
        }
        std::memmove (xb, xb + n, sizeof (float) * 15);
    }
    void downsample (const Halfband& h, int c, const float* in, float* out, int n)
    {
        float* vb = down[c];
        std::memcpy (vb + 30, in, sizeof (float) * (size_t) (2 * n));
        for (int m = 0; m < n; ++m)
        {
            const float* v = vb + 30 + 2 * m;
            float acc = 0.5f * v[-15];
            for (int j = 0; j < 16; ++j)
                acc += h.even[j] * v[-2 * j];
            out[m] = acc;
        }
        std::memmove (vb, vb + 2 * n, sizeof (float) * 30);
    }
};

using Oversampler = OversamplerOf<tickFrames>;
// (0.6.4, 레네: fold) the fold's two inner stages, 2x to 4x and 4x to 8x, and one sample's wait on each (their round trips
// are 15 samples at 2x and at 4x: with the wait 8 and 4 frames, so the fold is 15 + 8 + 4 = 27 frames late, whole frames,
// and its dry meets it exactly)
constexpr int foldLatency = Oversampler::latency + 8 + 4;

struct DelayLine
{
    std::vector<float> buf;
    int64_t mask = 0;
    void allocate (int64_t frames)
    {
        int64_t size = 1;
        while (size < frames)
            size <<= 1;
        buf.assign ((size_t) size, 0.0f);
        mask = size - 1;
    }
    void write (int64_t t, float v) { buf[(size_t) (t & mask)] = v; }
    float at (int64_t t) const { return buf[(size_t) (t & mask)]; }
    float read (double pos) const  // linear between the frames around pos
    {
        const double f = std::floor (pos);
        const auto i = (int64_t) f;
        const float frac = (float) (pos - f), a = at (i), b = at (i + 1);
        return a + (b - a) * frac;
    }
    int64_t size() const { return mask + 1; }
};

constexpr double echoTimes[numEchoTimes] { 0.25, 1.0 / 3.0, 0.375, 0.5, 2.0 / 3.0, 0.75, 1.0, 1.5, 2.0, 4.0 };
constexpr const char* echoNames[numEchoTimes] { "1/16", "1/8t", "1/16.", "1/8", "1/4t", "1/8.", "1/4", "1/4.", "1/2", "1 bar" };
constexpr double echoMaxSeconds = 6.0;      // a bar at 40 BPM
constexpr double stutterMaxSeconds = 8.2;   // a bar at 30 BPM (0.6.3: the repeat strip's 1 bar; 4.2 before)
constexpr double ringSeconds = 8.5;         // what back and rev can reach
constexpr double predelayMaxMs = 250.0;

aw::Model distortModel (DistortType t)
{
    switch (t)
    {
        case DistortType::soft: return aw::Model::purestSaturation;
        case DistortType::tube: return aw::Model::density3;
        case DistortType::clip: return aw::Model::clipOnly3;
        case DistortType::fold: break;  // (0.6.4: Fracture2's fold curve, run in our own 8x path)
        case DistortType::fuzz: break;
    }
    return aw::Model::count;
}

aw::Model spaceModel (SpaceModel m)
{
    switch (m)
    {
        case SpaceModel::room: return aw::Model::kWoodRoom;
        case SpaceModel::rock: return aw::Model::kRockstar2;
        case SpaceModel::galaxy: return aw::Model::galactic3;
        case SpaceModel::light: return aw::Model::ultralight2;
        case SpaceModel::tiny: return aw::Model::verbTiny;
    }
    return aw::Model::kWoodRoom;
}

bool isHeadPad (Pad p) { return p >= Pad::stutter2 && p <= Pad::rev; }
} // namespace

// --- names ---------------------------------------------------------------------------------------------------

const char* slotId (Slot s)
{
    static const char* ids[] { "filter", "punch", "distort", "crush", "tape", "chorus", "noise", "echo", "space", "all" };
    return (int) s < numSlots ? ids[(size_t) s] : "";
}

double echoBeats (int t) { return echoTimes[(size_t) std::clamp (t, 0, numEchoTimes - 1)]; }

double repeatBeats (int step, bool triplet)
{
    static constexpr double beats[numRepeatSteps] { 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 0.0625 };
    return beats[(size_t) std::clamp (step, 0, numRepeatSteps - 1)] * (triplet ? 2.0 / 3.0 : 1.0);
}

const char* repeatStepName (int step, bool triplet)
{
    static constexpr const char* straight[numRepeatSteps] { "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64" };
    static constexpr const char* three[numRepeatSteps] { "1T", "1/2T", "1/4T", "1/8T", "1/16T", "1/32T", "1/64T" };
    const auto i = (size_t) std::clamp (step, 0, numRepeatSteps - 1);
    return triplet ? three[i] : straight[i];
}
const char* echoTimeName (int t) { return echoNames[(size_t) std::clamp (t, 0, numEchoTimes - 1)]; }

double tailSeconds (const Settings& s, double bpm, double sr, double cap)
{
    auto live = [&s] (Slot k) { return s.on && s.lamp[(size_t) k] && s.amount[(size_t) k] > 0.0f && s.amount[(size_t) Slot::all] > 0.0f; };
    double tail = 0.0;
    if (live (Slot::echo))
    {
        const double ms = std::isfinite (s.echoMs) ? std::clamp ((double) s.echoMs, (double) echoMsMin, (double) echoMsMax) : 375.0;
        const double T = echoPlayedSeconds (s.echoMode, s.echoSync ? echoBeats (s.echoTime) * 60.0 / std::max (20.0, bpm) : ms / 1000.0, sr);
        const double r = std::isfinite (s.echoRepeats) ? std::clamp ((double) s.echoRepeats, 0.0, 1.0) : 0.0;
        // each repeat this much of the one before: 0.9 x repeats (digital, grain); the tape's unit is fed the square
        // root of that (taken as is: the longer, never cut short)
        const double g = s.echoMode == EchoMode::tape ? std::sqrt (0.9 * r) : 0.9 * r;
        const double repeats = g > 0.0 ? (g < 0.999 ? std::log (1.0e-3) / std::log (g) : 1.0e9) : 0.0;
        tail = std::max (tail, T * (repeats + 1.0));
    }
    if (live (Slot::space))
        tail = std::max (tail, 3.0 + 15.0 * std::clamp (std::isfinite (s.spaceDecay) ? (double) s.spaceDecay : 1.0, 0.0, 1.0)
                                   + std::clamp ((double) s.spacePredelay, 0.0, 250.0) / 1000.0);
    if (live (Slot::crush) && s.crushMode != Settings::CrushMode::bit && sr > 0)
        tail += 2.0 * (double) LiveLoss::frames (sr) / sr;
    return std::min (cap, tail);
}

double echoPlayedSeconds (EchoMode mode, double T, double sr)
{
    sr = sr > 0.0 && std::isfinite (sr) ? sr : 48000.0;
    if (mode == EchoMode::tape)
    {
        // the time as TapeDelay2 counts it: 88200 cycles at `speed` (1..26), a cycle every sr / 44100 frames
        const double cycleEnd = std::clamp (std::floor (sr / 44100.0), 1.0, 4.0);
        const double maxT = 88200.0 * cycleEnd / sr, minT = maxT / 26.0;
        if (! (T > 0.0) || ! std::isfinite (T))
            return minT;
        while (T > maxT)
            T *= 0.5;  // longer than the tape: half of it, still on the grid
        while (T < minT)
            T *= 2.0;
        return T;
    }
    // (0.7.0 sweep) the time halved until it fits the line (under 40 BPM it held the tempo at 40: 1/8 at 30 BPM came
    // back after 0.75 s)
    if (! (T > 0.0) || ! std::isfinite (T))
        return 0.02;
    // (a time that fits the line's 6 s is held under its end as before: 1 bar at 40 BPM still plays 5.95 s)
    if (T <= echoMaxSeconds)
        return std::clamp (T, 0.02, echoMaxSeconds - 0.05);
    while (T > echoMaxSeconds - 0.05)
        T *= 0.5;
    return std::max (T, 0.02);
}

const char* modelName (Slot s, int v)
{
    switch (s)
    {
        case Slot::distort:
            if ((DistortType) std::clamp (v, 0, numDistortTypes - 1) == DistortType::fold)
                return aw::name (aw::Model::fracture2);  // (its curve)
            return distortModel ((DistortType) std::clamp (v, 0, numDistortTypes - 1)) == aw::Model::count
                       ? "" : aw::name (distortModel ((DistortType) std::clamp (v, 0, numDistortTypes - 1)));
        case Slot::crush: return aw::name (aw::Model::deRez5);
        case Slot::tape: return aw::name (aw::Model::toTape9);
        case Slot::chorus: return aw::name (aw::Model::chorusEnsemble);
        case Slot::noise: return v == (int) NoiseType::dust ? aw::name (aw::Model::tapeDust) : "";
        case Slot::echo: return v == (int) EchoMode::tape ? aw::name (aw::Model::tapeDelay2) : "";
        case Slot::space: return aw::name (spaceModel ((SpaceModel) std::clamp (v, 0, numSpaceModels - 1)));
        case Slot::all: return v == 0 ? aw::name (aw::Model::adClip9) : aw::name (aw::Model::sweetWide);
        case Slot::filter: case Slot::punch: break;
    }
    return "";
}

PadGroup padGroup (Pad p)
{
    if (p <= Pad::cut16)
        return PadGroup::fader;
    if (p <= Pad::stutter32)
        return PadGroup::stutter;
    if (p <= Pad::rev)
        return PadGroup::tape;
    return PadGroup::throwing;
}

const char* padId (Pad p)
{
    static const char* ids[] { "cut", "cut8", "cut16", "stutter2", "stutter4", "stutter8", "stutter16", "stutter32",
                               "stop", "back", "half", "rev", "lp", "hp", "echo", "crush" };
    return (int) p < numPads ? ids[(size_t) p] : "";
}

// --- the rack ----------------------------------------------------------------------------------------------------

struct Rack::Impl
{
    double sr = 48000.0;
    float srf = 48000.0f;
    bool ready = false;
    int64_t clock = 0;  // frames since prepare
    bool hadInput = false;  // a host may render silence before restoring the project
    Settings want;

    // the DAW's beat: anchored where it last jumped, counted on from there in frames
    double anchorBeat = 0.0, bpm = 120.0, bpf = 120.0 / 60.0 / 48000.0;  // beats per frame
    int64_t anchorFrame = 0;
    double beatAt (int64_t t) const { return anchorBeat + (double) (t - anchorFrame) * bpf; }
    double framesPerBeat() const { return 60.0 * sr / bpm; }
    int64_t frameAtBeat (double beat) const { return anchorFrame + (int64_t) std::ceil ((beat - anchorBeat) / bpf - 1.0e-7); }

    float kTick = 0.1f;     // a ramp's step per tick (20 ms)
    float fadeStep = 0.01f; // a slot's crossfade per frame (10 ms)

    std::array<aw::Unit, aw::numModels> units;
    struct Drain
    {
        bool on = false;
        int64_t quiet = 0, total = 0;
    };
    std::array<Drain, aw::numModels> drain {};
    // (0.7.0 loudness) a tape echo whose tail outlasted the drain's 30 s keeps it frozen inside: a fresh one built at
    // prepare takes its place when the echo comes back (its ghost came back at -26 dBFS)
    aw::Unit freshTape;
    bool tapeFrozen = false, freshReady = false;
    float zeros[2][2 * tickFrames] {};

    struct Run
    {
        std::atomic<bool> running { false };
        int variant = -1;
        float mix = 0.0f, target = 0.0f;
    };
    std::array<Run, numSlots> run {};
    // (0.7.0 sweep) the order the slots play in now, and their chain's mix while a new order takes over: out over 10 ms
    // in the old order, swapped, in again over 10 ms (it swapped at once: a click)
    std::array<uint8_t, numSlots - 1> slotOrder { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
    float slotOrderMix = 1.0f;
    std::array<Ramp, numSlots> amt {}, flux {};
    std::array<int, numSlots> wantVariant {};
    std::array<bool, numSlots> wanted {};
    bool anyWanted = false;

    // filter
    Svf svfA, svfB;
    Ladder ladder;
    Ramp filterReso;
    Lerp filterG, filterK, filterLadderG;
    // punch
    float punchEnv = 0.0f, punchGain = 1.0f;
    OnePole punchBass, driveTop, driveDc;
    Ramp punchSnap, punchMix;
    Lerp punchT, punchR, punchAttack, punchRelease, punchMakeup;
    // distort
    Halfband halfband;
    Oversampler os;
    OversamplerOf<2 * tickFrames> os4;
    OversamplerOf<4 * tickFrames> os8;
    float foldWait2[2] {}, foldWait4[2] {};
    float distortDry[2][foldLatency + tickFrames] {};  // (the dry, kept as long as the fold is late)
    Biquad focusIn, focusOut;
    float focusShown = -1.0f;
    Tilt distortTilt;
    OnePole fuzzHp, fuzzLp;
    Ramp distortTone, distortFocus, distortMix;
    Lerp distortPre, distortPost, distortLow, distortHigh;
    float upL[2 * tickFrames] {}, upR[2 * tickFrames] {};
    float up4L[4 * tickFrames] {}, up4R[4 * tickFrames] {}, up8L[8 * tickFrames] {}, up8R[8 * tickFrames] {};
    // crush
    Ramp crushRate, crushBits, crushMix, crushDelta;
    std::unique_ptr<LiveLoss> loss;
    static constexpr int lossyOnly = 2, stacked = 4;  // low bit selects the crusher interpolation
    // the crush pad's own clean crush (0.5.2, 레네: the pad's noise rose too much): rate held, a gentle low-pass before
    // it, bits counted against the sound's own level (no noise floor), a soft gate under -70 dB; crossfaded in 10 ms
    struct CleanCrush
    {
        float mix = 0.0f, phase = 1.0f, holdL = 0.0f, holdR = 0.0f, lpL = 0.0f, lpR = 0.0f, env = 0.0f;
    } clean;
    // tape
    Lerp tapePre, tapePost;
    Ramp tapeWow, tapeFlutter;
    DelayLine tapeL, tapeR;
    int64_t tapeFrames = 0;
    double tapeTime = 0.0;
    // the knobs the Airwindows models read, smoothed here (0.5.1: a turn of chorus range, chorus mix, space decay,
    // all input or all width clicked, as the models take a new value at once)
    Ramp chorusSpeed, chorusRange, chorusMix, spaceDecay, allInput, allWide;
    // chorus: Airwindows only
    // noise
    float noiseGate = 0.0f;
    int64_t noiseHold = 0;
    Medium medium;
    float sourcePeak = 0, peakDecay = 1;
    int64_t noiseGrid = INT64_MIN;
    float crushLpK = 0.0f, crushEnvRelease = 0.0f;
    Tilt noiseTilt;
    Ramp noiseTone;
    Lerp noiseLow, noiseHigh, dustGain;
    // echo
    DelayLine echoL, echoR;
    bool echoDirty = false;
    int64_t echoCleared = 0;
    double echoT = 0.0;
    float echoTk = 0.0f;
    OnePole echoToneA, echoToneB, echoLowA, echoLowB;
    std::array<OnePole, 2> echoWetTone;
    float echoWetToneShown = -999.0f;
    float echoToneShown = -999.0f;
    bool echoFirstShown = true;
    Ramp echoRepeats, echoTone, echoLevel;
    float echoSend = 0.0f;
    struct Grain
    {
        bool on = false;
        double rp = 0.0, speed = 1.0;
        int k = 0;
        float panL = 1.0f, panR = 1.0f;
    };
    double grainSpeed = 1.0;  // a grain's read speed (0.6.0: its pitch; negative: backwards)
    bool pingPong = true;     // (0.6.4) the digital echo's
    // (Flipper 2.0) SPC700 chip echo state: 8-tap Gaussian FIR ring + 32 kHz hold-step
    std::array<float, 8> chipFirL {}, chipFirR {};
    int chipFirPos = 0;
    double chipPhase = 0.0;
    float chipHoldL = 0.0f, chipHoldR = 0.0f;
    std::array<Grain, 2> grains {};
    int64_t nextGrain = 0;
    int grainLen = 2400, grainTurn = 0;
    Rng grainRng;
    bool throwHeld = false, throwTail = false;
    int64_t throwQuiet = 0, throwTailFrames = 0;
    float echoPeak = 0.0f;
    // space
    DelayLine preL, preR;
    double preT = 0.0;
    float preTk = 0.0f;
    Ramp spaceTone, spaceStereo;
    OnePole spaceLpA, spaceLpB, spaceHp;
    Tilt spaceTilt;
    float spaceToneShown = 0.0f;
    bool awTailSilenced = false;  // set on Panic (!) until prepare() rebuilds Airwindows echo/space delay buffers
    // (0.7.0, 레네's Q19) the hall's own room noise (its model keeps a -70 dB floor with nothing in): gated once its input
    // has been silent past its tail, eased out over half a second, back in 5 ms with sound; frames, so a bounce is the same
    int64_t hallQuiet = 0;
    float hallGate = 1.0f;
    // all
    // (0.7.0 sweep) the master's two models, each eased in and out on its own over 10 ms (input above 0: the clipper,
    // width above 100 %: the widener); they were the slot's variant, and crossing either faded the master to dry
    struct AllModel
    {
        float mix = 0.0f, target = 0.0f;
    };
    AllModel allClip, allSpread;
    Tilt allTilt;
    Ramp allTone, allOutput, allNarrow;
    Lerp allLow, allHigh, allGain;
    // the LP · HP pads
    struct PadFilter
    {
        bool on = false, held = false;
        int64_t pressed = 0;
        float pos = 0.0f, mix = 0.0f;
        Svf svf;
    };
    PadFilter padLp, padHp;
    // (0.6.3) the touch strips: the repeat strip as it plays now (held, its step), the filter strip's smoothed place and
    // its two filters' mixes
    bool repeatOn = false, repeatTripletOn = false;
    int repeatStepOn = 3;
    struct StripFilter
    {
        bool on = false;
        float pos = 0.0f, lpMix = 0.0f, hpMix = 0.0f;
        Svf lp, hp;
    } stripFilter;

    // the read head (stutter and tape pads)
    enum class Mode : uint8_t { live, stutter, stop, back, half, rev };
    struct Head
    {
        Mode mode = Mode::live;
        int64_t start = 0, len = 0;
        int fade = 0;
        double pos = 0.0;
        int cap = 0;
        bool started = false;
        bool strip = false;  // (0.6.3) the repeat strip's
    };
    Head cur, prev, pending;
    bool hasPending = false;
    float headXf = 1.0f, headXfStep = 0.0f;
    DelayLine ringL, ringR;
    std::vector<float> capL[2], capR[2];
    int64_t capSize = 0;
    int64_t capLen = 0;  // (0.7.0 sweep) the longest loop: the buffer has room for its fade after it
    static constexpr int8_t stripId = numPads;  // (0.6.3) the repeat strip in the order, as a pad of its own
    std::array<int8_t, numPads + 1> order {};  // the head pads held, oldest first
    int orderCount = 0;
    std::array<bool, numPads> engaged {};
    float gateGain = 1.0f, gateStep = 0.0f;
    std::atomic<uint32_t> lit { 0 };
    struct PadEvent
    {
        Pad pad;
        bool down;
    };
    std::array<PadEvent, 64> events {};
    int numEvents = 0;

    // --- setup ---------------------------------------------------------------------------------------------------

    Build layout = Build::full;

    static bool insertModel (aw::Model m)
    {
        using M = aw::Model;
        return m == M::purestSaturation || m == M::density3 || m == M::clipOnly3 || m == M::fracture2 || m == M::deRez5 || m == M::toTape9
               || m == M::adClip9 || m == M::sweetWide;
    }

    void prepare (double rate, int, Build build = Build::full)
    {
        layout = build;
        const bool full = build == Build::full;
        const bool echo = full || build == Build::echoReturn;
        const bool space = full || build == Build::spaceReturn;
        const auto needsModel = [build] (aw::Model m) {
            if (build == Build::full) return true;
            if (build == Build::inserts) return insertModel (m);
            if (build == Build::echoReturn) return m == aw::Model::tapeDelay2;
            for (int i = 0; i < numSpaceModels; ++i)
                if (m == spaceModel ((SpaceModel) i)) return true;
            return false;
        };
        sr = rate > 0.0 && std::isfinite (rate) ? rate : 48000.0;
        srf = (float) sr;
        loss = full ? std::make_unique<LiveLoss> (sr) : nullptr;
        if (full || build == Build::inserts)
        {
            // At most 6.4 ms of motion. Both channels share one moving read head.
            const auto length = (int64_t) std::ceil (0.007 * std::min (sr, 768000.0)) + 4;
            tapeL.allocate (length);
            tapeR.allocate (length);
        }
        clock = 0;
        hadInput = false;
        anchorBeat = 0.0;
        anchorFrame = 0;
        bpm = 120.0;
        bpf = bpm / 60.0 / sr;
        kTick = (float) (1.0 - std::exp (-(double) tickFrames / (0.02 * sr)));
        fadeStep = (float) (1.0 / (0.01 * sr));
        gateStep = (float) (1.0 / (0.001 * sr));
        headXfStep = (float) (1.0 / (0.005 * sr));
        for (int m = 0; m < aw::numModels; ++m)
        {
            if (! needsModel ((aw::Model) m))
            {
                units[(size_t) m] = aw::Unit();  // (never run: its slot stays at 0)
                drain[(size_t) m] = {};
                continue;
            }
            units[(size_t) m] = aw::Unit ((aw::Model) m);
            const auto model = (aw::Model) m;
            const bool twice = model == aw::Model::purestSaturation || model == aw::Model::density3 || model == aw::Model::clipOnly3
                               || model == aw::Model::fracture2;
            units[(size_t) m].setRate (twice ? 2.0 * sr : sr);
            drain[(size_t) m] = {};
        }
        tapeFrozen = false;
        freshTape = ! echo ? aw::Unit() : aw::Unit (aw::Model::tapeDelay2);
        if (freshTape.valid())
            freshTape.setRate (sr);
        freshReady = freshTape.valid();
        for (auto& r : run)
        {
            r.running.store (false, std::memory_order_relaxed);
            r.variant = -1;
            r.mix = r.target = 0.0f;
        }
        slotOrder = runOrder();
        slotOrderMix = 1.0f;
        halfband.design();
        const int64_t tiny = 64;
        echoL.allocate (! echo ? tiny : (int64_t) (echoMaxSeconds * sr) + 8);
        echoR.allocate (! echo ? tiny : (int64_t) (echoMaxSeconds * sr) + 8);
        preL.allocate (! space ? tiny : (int64_t) (predelayMaxMs * 0.001 * sr) + 8);
        preR.allocate (! space ? tiny : (int64_t) (predelayMaxMs * 0.001 * sr) + 8);
        ringL.allocate (! full ? tiny : (int64_t) (ringSeconds * sr));
        ringR.allocate (! full ? tiny : (int64_t) (ringSeconds * sr));
        // (0.7.0 sweep) a loop writes its length and its fade (1 ms, more than 64 frames above 64 kHz): a 1 bar strip
        // under 30 BPM at 96 or 192 kHz wrote past the end
        capLen = ! full ? 16 : (int64_t) (stutterMaxSeconds * sr);
        capSize = ! full ? tiny : capLen + (int64_t) (0.001 * sr) + 64;
        for (int i = 0; i < 2; ++i)
        {
            capL[i].assign ((size_t) capSize, 0.0f);
            capR[i].assign ((size_t) capSize, 0.0f);
        }
        echoTk = (float) (1.0 - std::exp (-1.0 / (0.06 * sr)));
        preTk = (float) (1.0 - std::exp (-1.0 / (0.05 * sr)));
        grainLen = std::max (64, (int) std::lround (0.05 * sr));
        distortTilt.split.set (1000.0, sr);
        allTilt.split.set (1000.0, sr);
        noiseTilt.split.set (2000.0, sr);
        peakDecay = (float) std::exp (-1.0 / (0.75 * sr));
        punchBass.set (82.0, sr);
        driveTop.set (6500.0, sr);
        driveDc.set (14.0, sr);
        fuzzHp.set (95.0, 2.0 * sr);
        fuzzLp.set (4500.0, 2.0 * sr);
        echoLowA.set (60.0, sr);
        echoLowB.set (60.0, sr);
        echoToneShown = echoWetToneShown = -999.0f;
        crushLpK = 1.0f - std::exp (-2.0f * pi * 1800.0f / srf);
        crushEnvRelease = 1.0f - std::exp (-1.0f / (0.05f * srf));
        resetPads (true);
        resetOwnAll();
        spaceTilt.split.set (1200.0f, sr);
        spaceLpA.set (18000.0f, sr);
        spaceLpB.set (18000.0f, sr);
        spaceHp.set (20.0f, sr);
        spaceToneShown = 0.0f;
        awTailSilenced = false;
        ready = true;
    }

    void resetOwnAll()
    {
        clean = {};
        for (int s = 0; s < numSlots; ++s)
            resetOwn ((Slot) s);
        echoL.buf.assign (echoL.buf.size(), 0.0f);
        echoR.buf.assign (echoR.buf.size(), 0.0f);
        echoDirty = false;
        preL.buf.assign (preL.buf.size(), 0.0f);
        preR.buf.assign (preR.buf.size(), 0.0f);
        ringL.buf.assign (ringL.buf.size(), 0.0f);
        ringR.buf.assign (ringR.buf.size(), 0.0f);
    }

    // our own DSP back to silence (a slot starting)
    void resetOwn (Slot s)
    {
        switch (s)
        {
            case Slot::filter:
                svfA.clear();
                svfB.clear();
                ladder.clear();
                break;
            case Slot::punch:
                punchBass.clear();
                punchEnv = 0.0f;
                punchGain = 1.0f;
                break;
            case Slot::distort:
                os.clear();
                os4.clear();
                os8.clear();
                foldWait2[0] = foldWait2[1] = foldWait4[0] = foldWait4[1] = 0.0f;
                std::memset (distortDry, 0, sizeof distortDry);
                focusIn.clear();
                focusOut.clear();
                focusShown = -1.0f;
                distortTilt.split.clear();
                driveTop.clear();
                driveDc.clear();
                fuzzHp.clear();
                fuzzLp.clear();
                break;
            case Slot::noise:
                noiseGate = 0.0f;
                noiseHold = 0;
                noiseGrid = INT64_MIN;
                medium.prepare (sr);
                sourcePeak = 0;
                noiseTilt.split.clear();
                break;
            case Slot::echo:
                if (echoDirty)
                {
                    // whatever is still in the lines would come back as echoes: clear the rest now
                    const auto from = (size_t) std::min<int64_t> (echoCleared, (int64_t) echoL.buf.size());
                    std::fill (echoL.buf.begin() + (std::ptrdiff_t) from, echoL.buf.end(), 0.0f);
                    std::fill (echoR.buf.begin() + (std::ptrdiff_t) from, echoR.buf.end(), 0.0f);
                    echoDirty = false;
                }
                echoToneA.clear();
                echoToneB.clear();
                echoLowA.clear();
                echoLowB.clear();
                for (auto& pole : echoWetTone)
                    pole.clear();
                chipFirL.fill (0.0f);
                chipFirR.fill (0.0f);
                chipFirPos = 0;
                chipPhase = 0.0;
                chipHoldL = chipHoldR = 0.0f;
                grains = {};
                nextGrain = clock;
                grainTurn = 0;
                grainRng.seed (0x9e37u);
                echoSend = 0.0f;
                echoPeak = 0.0f;
                break;
            case Slot::space:
                std::fill (preL.buf.begin(), preL.buf.end(), 0.0f);
                std::fill (preR.buf.begin(), preR.buf.end(), 0.0f);
                spaceLpA.clear();
                spaceLpB.clear();
                spaceHp.clear();
                spaceTilt.split.clear();
                spaceToneShown = 0.0f;
                hallQuiet = 0;
                hallGate = 1.0f;
                break;
            case Slot::all:
                allTilt.split.clear();
                break;
            case Slot::tape:
                tapeFrames = 0;
                tapeTime = 0.0;
                break;
            case Slot::crush:
                if (loss) loss->reset();
                break;
            case Slot::chorus: break;
        }
    }

    // --- the transport ---------------------------------------------------------------------------------------------

    void follow (const Transport& t)
    {
        const double b = std::isfinite (t.bpm) && t.bpm > 0.0 ? std::clamp (t.bpm, 20.0, 999.0) : 120.0;
        const double predicted = beatAt (clock);
        const bool goesOn = std::isfinite (t.beat) && std::abs (t.beat - predicted) < 1.0e-6;
        if (b != bpm || ! goesOn)
        {
            bpm = b;
            bpf = b / 60.0 / sr;
            anchorBeat = std::isfinite (t.beat) ? t.beat : predicted;
            anchorFrame = clock;
        }
    }

    // --- what each slot wants ----------------------------------------------------------------------------------------

    float effAmount (Slot s) const
    {
        const auto& w = want;
        if (! w.on || ! w.lamp[(size_t) s])
            return 0.0f;
        return clamp01 (w.amount[(size_t) s]) * clamp01 (w.amount[(size_t) Slot::all]);
    }

    // (0.5.1: within a hair of neutral counts as neutral. A host's parameter at its default can come back a float step
    // off it: on arm64 JUCE's snap to the 0.01 grid is fused into one multiply-add and gives 0.99999994 for width 1, so
    // the master ran at its defaults and the sound was no longer the input bit for bit, on the Mac only)
    static bool near (float x, float v) { return std::abs (x - v) < 1.0e-5f; }
    bool allNeutral() const
    {
        const auto& w = want;
        return ! (clamp01 (w.allInput) > 1.0e-5f) && near (clampTo (w.allWidth, 0.0f, 2.0f, 1.0f), 1.0f)
               && near (clampTo (w.allTone, -1.0f, 1.0f, 0.0f), 0.0f) && near (clampTo (w.allOutput, -24.0f, 12.0f, 0.0f), 0.0f);
    }

    void decide()
    {
        const auto& w = want;
        anyWanted = false;
        for (int i = 0; i < numSlots; ++i)
        {
            const auto s = (Slot) i;
            bool on = effAmount (s) > 0.0f;
            int v = 0;
            switch (s)
            {
                case Slot::filter:
                    v = (int) w.filterType * 4 + (w.filter24 ? 2 : 0) + (w.filterCircuit == Circuit::ladder ? 1 : 0) + (w.filterEnd ? 16 : 0);
                    break;
                case Slot::punch: v = (int) w.punchMode; break;
                case Slot::distort: v = (int) w.distortType; break;
                case Slot::crush:
                    v = w.crushSmooth ? 1 : 0;
                    if (loss && on)
                    {
                        if (w.crushMode == Settings::CrushMode::lossy)
                            v = engaged[(size_t) Pad::crush] ? stacked + v : lossyOnly;
                        else if (w.crushMode == Settings::CrushMode::both)
                            v += stacked;
                    }
                    on = on || engaged[(size_t) Pad::crush];
                    break;
                case Slot::noise: v = (int) w.noiseType; break;
                case Slot::echo:
                    v = (int) w.echoMode;
                    on = on || throwHeld || throwTail;
                    break;
                case Slot::space: v = (int) w.spaceModel; break;
                case Slot::all:
                    on = w.on && ! allNeutral();  // (0.7.0 sweep: one variant; its models ease in and out on their own)
                    allClip.target = clamp01 (w.allInput) > 1.0e-5f ? 1.0f : 0.0f;
                    allSpread.target = clampTo (w.allWidth, 0.0f, 2.0f, 1.0f) > 1.0f + 1.0e-5f ? 1.0f : 0.0f;
                    break;
                case Slot::tape: case Slot::chorus: break;
            }
            if ((layout == Build::echoReturn && s != Slot::echo) || (layout == Build::spaceReturn && s != Slot::space))
                on = false;
            wanted[(size_t) i] = on;
            wantVariant[(size_t) i] = v;
            anyWanted = anyWanted || on;
        }
    }

    // the Airwindows models a slot's variant plays through
    int modelsOf (Slot s, int v, aw::Model* out) const
    {
        switch (s)
        {
            case Slot::distort:
                if (const auto m = distortModel ((DistortType) v); m != aw::Model::count)
                {
                    out[0] = m;
                    return 1;
                }
                return 0;
            case Slot::crush:
                if (v == lossyOnly) return 0;
                out[0] = aw::Model::deRez5;
                return 1;
            case Slot::tape: out[0] = aw::Model::toTape9; return 1;
            case Slot::chorus: out[0] = aw::Model::chorusEnsemble; return 1;
            case Slot::noise:
                if (v == (int) NoiseType::dust)
                {
                    out[0] = aw::Model::tapeDust;
                    return 1;
                }
                return 0;
            case Slot::echo:
                if (v == (int) EchoMode::tape)
                {
                    out[0] = aw::Model::tapeDelay2;
                    return 1;
                }
                return 0;
            case Slot::space: out[0] = spaceModel ((SpaceModel) v); return 1;
            case Slot::all:
            {
                // (0.7.0 sweep) the models it plays now
                int k = 0;
                if (allClip.mix > 0.0f)
                    out[k++] = aw::Model::adClip9;
                if (allSpread.mix > 0.0f)
                    out[k++] = aw::Model::sweetWide;
                return k;
            }
            case Slot::filter: case Slot::punch: break;
        }
        return 0;
    }

    void startSlot (Slot s, int v)
    {
        auto& r = run[(size_t) s];
        r.running.store (true, std::memory_order_relaxed);
        r.variant = v;
        // With no preceding audio there is nothing to crossfade. Keep the first
        // transient out of the unprocessed path while the spectral window fills.
        r.mix = s == Slot::crush && ! hadInput ? 1.0f : 0.0f;
        r.target = 1.0f;
        resetOwn (s);
        if (s == Slot::all)
        {
            allClip.mix = allClip.target;  // (0.7.0 sweep) the slot's own fade eases them in
            allSpread.mix = allSpread.target;
        }
        aw::Model ms[2];
        const int k = modelsOf (s, v, ms);
        for (int i = 0; i < k; ++i)
        {
            drain[(size_t) ms[i]].on = false;  // a tail still draining rings on from where it is
            if (ms[i] == aw::Model::tapeDelay2 && tapeFrozen && freshReady)
            {
                std::swap (units[(size_t) ms[i]], freshTape);  // (nothing allocated or freed: the frozen one waits for the next prepare)
                freshReady = false;
                tapeFrozen = false;
            }
        }
        amt[(size_t) s].jump (amt[(size_t) s].target);
        jumpParams (s);
        setModelParams (s);
    }

    void stopSlot (Slot s)
    {
        auto& r = run[(size_t) s];
        aw::Model ms[2];
        const int k = modelsOf (s, r.variant, ms);
        for (int i = 0; i < k; ++i)
            drain[(size_t) ms[i]] = { true, 0, 0 };
        if (s == Slot::echo)
        {
            echoDirty = true;
            echoCleared = 0;
        }
        r.running.store (false, std::memory_order_relaxed);
        r.variant = -1;
        r.mix = r.target = 0.0f;
        if (s == Slot::all)
            allClip.mix = allSpread.mix = 0.0f;
    }

    // --- parameters ----------------------------------------------------------------------------------------------

    float throwLevel() const { return 0.8f; }

    void targets()
    {
        const auto& w = want;
        for (int i = 0; i < numSlots; ++i)
            amt[(size_t) i].target = effAmount ((Slot) i);
        if (engaged[(size_t) Pad::crush])
            amt[(size_t) Slot::crush].target = 1.0f;
        filterReso.target = clamp01 (w.filterReso);
        punchSnap.target = clamp01 (w.punchSnap);
        punchMix.target = clamp01 (w.punchMix);
        distortTone.target = clampTo (w.distortTone, -1.0f, 1.0f, 0.0f);
        distortFocus.target = clamp01 (w.distortFocus);
        distortMix.target = clamp01 (w.distortMix);
        const bool crushPad = engaged[(size_t) Pad::crush];
        crushRate.target = crushPad ? std::max (clamp01 (w.crushRate), 0.65f) : clamp01 (w.crushRate);
        crushBits.target = crushPad ? std::min (clampTo (w.crushBits, 1.0f, 16.0f, 8.0f), 6.0f) : clampTo (w.crushBits, 1.0f, 16.0f, 8.0f);
        crushDelta.target = w.crushDelta ? 1.0f : 0.0f;
        crushMix.target = crushPad ? 1.0f : clamp01 (w.crushMix);
        tapeWow.target = clamp01 (w.tapeWow);
        tapeFlutter.target = clamp01 (w.tapeFlutter);
        noiseTone.target = clampTo (w.noiseTone, -1.0f, 1.0f, 0.0f);
        echoRepeats.target = clamp01 (w.echoRepeats);
        echoTone.target = clampTo (w.echoTone, -1.0f, 1.0f, 0.0f);
        grainSpeed = (w.echoGrainReverse ? -1.0 : 1.0) * std::exp2 ((double) clampTo (w.echoGrainPitch, -24.0f, 24.0f, 0.0f) / 12.0);
        pingPong = w.echoPingPong;
        const float slotEcho = effAmount (Slot::echo);
        echoLevel.target = throwHeld || throwTail ? std::max (slotEcho, throwLevel()) : slotEcho;
        spaceTone.target = clampTo (w.spaceTone, -1.0f, 1.0f, 0.0f);
        spaceStereo.target = clampTo (w.spaceStereo, 0.0f, 2.0f, 1.0f);
        allTone.target = clampTo (w.allTone, -1.0f, 1.0f, 0.0f);
        allOutput.target = clampTo (w.allOutput, -24.0f, 12.0f, 0.0f);
        allNarrow.target = std::min (1.0f, clampTo (w.allWidth, 0.0f, 2.0f, 1.0f));
        chorusSpeed.target = clamp01 (w.chorusSpeed);
        chorusRange.target = clamp01 (w.chorusRange);
        chorusMix.target = clamp01 (w.chorusMix);
        spaceDecay.target = clamp01 (w.spaceDecay);
        allInput.target = clamp01 (w.allInput);
        allWide.target = std::clamp (0.5f * clampTo (w.allWidth, 0.0f, 2.0f, 1.0f), 0.5f, 1.0f);
        const double beat = beatAt (clock);
        const float fluxAmount[numSlots] { 0.0f, 0.0f, clamp01 (w.distortFlux), clamp01 (w.crushFlux), clamp01 (w.tapeFlux), 0.0f,
                                           clamp01 (w.noiseFlux), 0.0f, clamp01 (w.spaceFlux), 0.0f };
        for (int i = 0; i < numSlots; ++i)
            flux[(size_t) i].target = fluxAmount[i] > 0.0f ? fluxAmount[i] * fluxAt (beat, 0x51ed27u + 977u * (uint32_t) i) : 0.0f;
    }

    void stepRamps()
    {
        for (auto* r : { &filterReso, &punchSnap, &punchMix, &distortTone, &distortFocus, &distortMix, &crushRate, &crushBits,
                         &crushMix, &crushDelta, &noiseTone, &echoRepeats, &echoTone, &echoLevel, &spaceTone, &spaceStereo, &allTone, &allOutput, &allNarrow,
                         &tapeWow, &tapeFlutter, &chorusSpeed, &chorusRange, &chorusMix, &spaceDecay, &allInput, &allWide })
            r->step (kTick);
        for (auto& r : amt)
            r.step (kTick);
        for (auto& r : flux)
            r.step (kTick);
    }

    void jumpParams (Slot s)
    {
        auto j = [] (Ramp& r) { r.jump (r.target); };
        j (flux[(size_t) s]);
        switch (s)
        {
            case Slot::filter: j (filterReso); break;
            case Slot::punch: j (punchSnap), j (punchMix); break;
            case Slot::distort: j (distortTone), j (distortFocus), j (distortMix); break;
            case Slot::crush: j (crushRate), j (crushBits), j (crushMix), j (crushDelta); break;
            case Slot::noise: j (noiseTone); break;
            case Slot::echo:
                j (echoRepeats), j (echoTone), j (echoLevel);
                echoT = echoTargetFrames();
                break;
            case Slot::space:
                j (spaceTone), j (spaceStereo), j (spaceDecay);
                preT = clampTo (want.spacePredelay, 0.0f, (float) predelayMaxMs, 0.0f) * 0.001 * sr;
                break;
            case Slot::all: j (allTone), j (allOutput), j (allNarrow), j (allInput), j (allWide); break;
            case Slot::chorus: j (chorusSpeed), j (chorusRange), j (chorusMix); break;
            case Slot::tape: j (tapeWow), j (tapeFlutter); break;
        }
        derived (s, true);
    }

    // the filter's variant: type, 24 dB, ladder, at the end
    struct FilterKind
    {
        FilterType type = FilterType::lp;
        bool steep = false, ladder = false;
    };
    FilterKind filterKind() const
    {
        const int v = std::max (0, run[(size_t) Slot::filter].variant) & 15;
        return { (FilterType) std::clamp (v / 4, 0, 2), (v & 2) != 0, (v & 1) != 0 };
    }

    // (0.7.0 loudness) the resonance knob's top for LP and HP: as before up to 0.8, then gently on to about +12 dB at
    // the cutoff at the very top (it went on to +19 .. +24 dB, +12 dB of it in the last tenth). One place to change:
    // the identity is the curve from before
    static float resoCurve (float reso)
    {
        constexpr float knee = 0.8f, top = 0.895f;
        return reso <= knee ? reso : knee + (reso - knee) * (top - knee) / (1.0f - knee);
    }

    // the filter's cutoff for the big knob (how far it closes)
    static double filterCutoff (FilterType type, float a)
    {
        switch (type)
        {
            case FilterType::lp: return 20000.0 * std::pow (40.0 / 20000.0, (double) a);
            case FilterType::hp: return 20.0 * std::pow (10000.0 / 20.0, (double) a);
            case FilterType::bp: return 12000.0 * std::pow (80.0 / 12000.0, (double) a);
        }
        return 1000.0;
    }

    static float distortPreDb (DistortType t, float a)
    {
        switch (t)
        {
            case DistortType::clip: return 27.0f * a;
            default: break;
        }
        return 0.0f;
    }

    // levels measured on a drum loop (engine test "rack levels") and taken back off, so turning a knob up is more of
    // the effect, not only louder: at 0, 1/4, 1/2, 3/4 and all the way
    static float table5 (const float* t, float a)
    {
        a = clamp01 (a) * 4.0f;
        const int i = std::min (3, (int) a);
        return t[i] + (t[i + 1] - t[i]) * (a - (float) i);
    }
    // Gain trims measured on drums and a quieter keyboard loop. Harder
    // shapers need more attenuation once a sustained chord starts clipping.
    static constexpr float distortComp[numDistortTypes][5] { { 0.0f, -8.1f, -11.8f, -14.0f, -15.0f },    // soft
                                                            { 0.0f, -7.5f, -10.3f, -12.3f, -13.2f },    // tube
                                                            { -0.8f, -6.7f, -11.9f, -14.9f, -16.2f },  // fuzz
                                                            { 0.0f, -5.4f, -10.8f, -14.1f, -15.6f },   // clip
                                                            { 1.0f, -4.6f, -8.5f, -12.1f, -14.4f } };  // fold
    static constexpr float tapeComp[5] { -3.2f, -6.3f, -8.9f, -10.9f, -12.0f };
    static constexpr float dustComp[5] { 0.0f, 0.4f, 1.4f, 2.8f, 4.5f };
    static constexpr float chorusMakeupDb = 6.0f;
    static constexpr float spaceWetDb[numSpaceModels] { -4.2f, -0.6f, -0.4f, -8.0f, -12.3f };
    // Partial compensation leaves headroom for a drum's leading edge.
    static constexpr float punchMakeupShare = 0.43f;
    static float distortPostDb (DistortType t, float a) { return table5 (distortComp[(size_t) t], a); }

    // (0.6.3) the echo's time: on the DAW's beat, or in ms
    double echoSeconds (double tempo) const
    {
        if (! want.echoSync)
            return (double) std::clamp (std::isfinite (want.echoMs) ? want.echoMs : 375.0f, echoMsMin, echoMsMax) / 1000.0;
        return echoBeats (want.echoTime) * 60.0 / tempo;
    }

    double echoTargetFrames() const { return echoPlayedSeconds (EchoMode::digital, echoSeconds (bpm), sr) * sr; }

    // values worked out once a tick from the smoothed ones (jump: no line from the last tick)
    void derived (Slot s, bool jump)
    {
        auto put = [jump] (Lerp& l, float v) {
            if (jump)
                l.jump (v);
            else
                l.next (v);
        };
        const float a = amt[(size_t) s].to;
        switch (s)
        {
            case Slot::filter:
            {
                const auto kind = filterKind();
                const double fc = std::min (filterCutoff (kind.type, a), 0.45 * sr);
                const float reso = filterReso.to;
                put (filterG, (float) std::tan (pi * fc / sr));
                put (filterLadderG, (float) (1.0 - std::exp (-2.0 * pi * fc / sr)));
                const bool twoStage = kind.steep && ! (kind.ladder && kind.type == FilterType::lp);
                const float q = kind.type == FilterType::bp ? reso : resoCurve (reso);  // (0.7.0 loudness, LP and HP)
                put (filterK, twoStage ? 0.7654f * (1.0f - 0.92f * q) : std::max (0.06f, 2.0f - 1.96f * q));
                break;
            }
            case Slot::punch:
            {
                constexpr float knee = 6.0f;
                const float T = -8.0f - 22.0f * a, R = 2.0f + 6.0f * a;
                const float attack = 0.001f * std::pow (30.0f, punchSnap.to), release = 0.16f - 0.055f * a;
                // Estimate gain reduction on a steady -6 dBFS input.
                const float over = -6.0f - T;
                const float bent = over >= knee * 0.5f ? over : (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);
                put (punchT, T);
                put (punchR, R);
                put (punchAttack, 1.0f - std::exp (-1.0f / (attack * srf)));
                put (punchRelease, 1.0f - std::exp (-1.0f / (release * srf)));
                put (punchMakeup, dbGain (punchMakeupShare * std::min (30.0f, bent * (1.0f - 1.0f / R))));
                break;
            }
            case Slot::distort:
            {
                const auto t = (DistortType) std::max (0, run[(size_t) Slot::distort].variant);
                const float fl = flux[(size_t) s].to;
                put (distortPre, dbGain (distortPreDb (t, a) + 3.0f * fl));
                put (distortPost, dbGain (distortPostDb (t, a)));
                put (distortLow, dbGain (-6.0f * distortTone.to));
                put (distortHigh, dbGain (6.0f * distortTone.to));
                break;
            }
            case Slot::all:
                put (allLow, dbGain (-6.0f * allTone.to));
                put (allHigh, dbGain (6.0f * allTone.to));
                put (allGain, dbGain (allOutput.to));
                break;
            case Slot::tape:
            {
                const float preDb = 12.0f * std::max (0.0f, (a - 2.0f / 3.0f) * 3.0f) + 2.0f * flux[(size_t) s].to;
                put (tapePre, dbGain (preDb));
                put (tapePost, dbGain (table5 (tapeComp, a)));
                break;
            }
            case Slot::noise:
            {
                put (dustGain, dbGain (table5 (dustComp, a) + 4.0f * flux[(size_t) s].to));
                put (noiseLow, dbGain (-4.0f * noiseTone.to));
                put (noiseHigh, dbGain (4.0f * noiseTone.to));
                break;
            }
            default: break;
        }
    }

    void setModelParams (Slot s)
    {
        auto& r = run[(size_t) s];
        if (! r.running.load (std::memory_order_relaxed))
            return;
        const auto& w = want;
        const float a = amt[(size_t) s].to;
        auto u = [this] (aw::Model m) -> aw::Unit& { return units[(size_t) m]; };
        switch (s)
        {
            case Slot::distort:
                switch ((DistortType) r.variant)
                {
                    case DistortType::soft:
                        u (aw::Model::purestSaturation).set (0, 0.1f + 0.9f * a);
                        u (aw::Model::purestSaturation).set (1, 1.0f);
                        break;
                    case DistortType::tube:
                    {
                        auto& d = u (aw::Model::density3);
                        d.set (0, 0.2f + 0.8f * a), d.set (1, 0.0f), d.set (2, 1.0f), d.set (3, 1.0f);
                        break;
                    }
                    case DistortType::clip: case DistortType::fuzz: case DistortType::fold: break;
                }
                break;
            case Slot::crush:
            {
                if (r.variant == lossyOnly) break;
                auto& d = u (aw::Model::deRez5);
                const float target = 1.0f - 0.62f * crushRate.to;
                d.set (0, 1.0f - a * (1.0f - target));
                d.set (1, 0.0f), d.set (2, (r.variant & 1) ? 0.0f : 1.0f), d.set (3, 1.0f), d.set (4, 0.0f), d.set (5, 1.0f);
                break;
            }
            case Slot::tape:
            {
                auto& d = u (aw::Model::toTape9);
                d.set (0, 0.5f + 0.5f * std::min (1.0f, 1.5f * a));
                for (int i : { 1, 2, 4, 5, 6, 7, 8 })
                    d.set (i, 0.5f);
                d.set (3, 0.0f);  // motion is stereo-linked after saturation
                break;
            }
            case Slot::chorus:
            {
                auto& d = u (aw::Model::chorusEnsemble);
                // (0.7.0 loudness) the range from 0.1 up: under it the model's taps stop moving and its "air" lift rings
                // near Nyquist, +20 dB and more over the input
                d.set (0, chorusSpeed.to), d.set (1, chorusRangeAt (chorusRange.to)), d.set (2, chorusMix.to);
                break;
            }
            case Slot::noise:
                if (r.variant == (int) NoiseType::dust)
                {
                    auto& d = u (aw::Model::tapeDust);
                    d.set (0, 0.4f * a), d.set (1, 1.0f);
                }
                break;
            case Slot::echo:
                if (r.variant == (int) EchoMode::tape)
                {
                    auto& d = u (aw::Model::tapeDelay2);
                    const double cycleEnd = std::clamp (std::floor (sr / 44100.0), 1.0, 4.0);
                    const double T = echoPlayedSeconds (EchoMode::tape, echoSeconds (bpm), sr);
                    const double speed = 88200.0 / (T * sr / cycleEnd);
                    d.set (0, (float) std::pow (std::max (0.0, (speed - 1.0) / 25.0), 0.25));
                    d.set (1, std::sqrt (0.9f * echoRepeats.to));
                    d.set (2, 0.5f + 0.25f * echoTone.to);
                    d.set (3, 0.0f), d.set (4, 0.0f), d.set (5, 1.0f);
                }
                break;
            case Slot::space:
            {
                const float decay = spaceDecay.to;
                switch ((SpaceModel) r.variant)
                {
                    case SpaceModel::room:
                    {
                        auto& d = u (aw::Model::kWoodRoom);
                        d.set (0, 0.15f + 0.8f * decay), d.set (1, 0.5f), d.set (2, 0.25f), d.set (3, 0.5f), d.set (4, 0.75f), d.set (5, 1.0f);
                        break;
                    }
                    case SpaceModel::rock:
                    {
                        auto& d = u (aw::Model::kRockstar2);
                        d.set (0, 0.15f + 0.8f * decay), d.set (1, 0.75f), d.set (2, 1.0f), d.set (3, 0.25f), d.set (4, 1.0f);
                        break;
                    }
                    case SpaceModel::galaxy:
                    {
                        auto& d = u (aw::Model::galactic3);
                        d.set (0, 1.0f - 0.85f * decay), d.set (1, 0.5f), d.set (2, 0.5f), d.set (3, 1.0f), d.set (4, 1.0f), d.set (5, 1.0f);
                        break;
                    }
                    case SpaceModel::light:
                    {
                        auto& d = u (aw::Model::ultralight2);
                        d.set (0, 0.1f + 0.89f * decay), d.set (1, 0.75f), d.set (2, 0.75f), d.set (3, 0.0f), d.set (4, 1.0f), d.set (5, 0.0f);
                        break;
                    }
                    case SpaceModel::tiny:
                    {
                        auto& d = u (aw::Model::verbTiny);
                        d.set (0, 1.0f - 0.85f * decay), d.set (1, 1.0f), d.set (2, 1.0f), d.set (3, 0.0f), d.set (4, 1.0f);
                        break;
                    }
                }
                break;
            }
            case Slot::all:
                if (allClip.mix > 0.0f || allClip.target > 0.0f)
                {
                    auto& d = u (aw::Model::adClip9);
                    d.set (0, allInput.to), d.set (1, 0.0f), d.set (2, 0.7f), d.set (3, 0.75f), d.set (4, 0.0f);
                }
                if (allSpread.mix > 0.0f || allSpread.target > 0.0f)
                {
                    auto& d = u (aw::Model::sweetWide);
                    d.set (0, 0.0f), d.set (1, allWide.to);
                }
                break;
            case Slot::filter: case Slot::punch: break;
        }
    }

    // --- a tick ----------------------------------------------------------------------------------------------------

    void controlTick()
    {
        decide();
        targets();
        // (0.7.0 sweep) a new order: at once while none of the slots plays, else once their chain has faded out
        if (runOrder() != slotOrder)
        {
            bool playing = false;
            for (int i = 0; i < numSlots - 1; ++i)
                playing = playing || run[(size_t) i].running.load (std::memory_order_relaxed);
            if (! playing || slotOrderMix <= 0.0f)
                slotOrder = runOrder();
        }
        for (int i = 0; i < numSlots; ++i)
        {
            const auto s = (Slot) i;
            auto& r = run[(size_t) i];
            if (r.running.load (std::memory_order_relaxed))
            {
                r.target = wanted[(size_t) i] && wantVariant[(size_t) i] == r.variant ? 1.0f : 0.0f;
                if (r.target == 0.0f && r.mix <= 0.0f)
                    stopSlot (s);
            }
            if (! r.running.load (std::memory_order_relaxed) && wanted[(size_t) i])
                startSlot (s, wantVariant[(size_t) i]);
        }
        stepRamps();
        for (int i = 0; i < numSlots; ++i)
            if (run[(size_t) i].running.load (std::memory_order_relaxed))
            {
                derived ((Slot) i, false);
                setModelParams ((Slot) i);
            }
        // the tails of models switched off: fed silence until they are quiet, so they never come back later
        for (int m = 0; m < aw::numModels; ++m)
        {
            auto& d = drain[(size_t) m];
            if (! d.on)
                continue;
            const auto model = (aw::Model) m;
            const bool twice = model == aw::Model::purestSaturation || model == aw::Model::density3 || model == aw::Model::clipOnly3
                               || model == aw::Model::fracture2;
            const int n = twice ? 2 * tickFrames : tickFrames;
            std::memset (zeros, 0, sizeof zeros);
            units[(size_t) m].process (zeros[0], zeros[1], n);
            float peak = 0.0f;
            for (int i = 0; i < n; ++i)
                peak = std::max (peak, std::max (std::abs (zeros[0][i]), std::abs (zeros[1][i])));
            d.quiet = std::isfinite (peak) && peak < 1.0e-5f ? d.quiet + tickFrames : 0;
            d.total += tickFrames;
            if (d.quiet >= (int64_t) (0.1 * sr) || d.total >= (int64_t) (30.0 * sr))
            {
                if (d.quiet < (int64_t) (0.1 * sr) && model == aw::Model::tapeDelay2)
                    tapeFrozen = true;  // (stopped ringing, not quiet)
                d.on = false;
            }
        }
        // the echo's lines, cleared a little at a time while it is off
        if (echoDirty && ! run[(size_t) Slot::echo].running.load (std::memory_order_relaxed))
        {
            const auto n = (int64_t) echoL.buf.size();
            const int64_t step = std::min<int64_t> (16384, n - echoCleared);
            std::fill_n (echoL.buf.begin() + (std::ptrdiff_t) echoCleared, (size_t) step, 0.0f);
            std::fill_n (echoR.buf.begin() + (std::ptrdiff_t) echoCleared, (size_t) step, 0.0f);
            echoCleared += step;
            if (echoCleared >= n)
                echoDirty = false;
        }
        // a throw's tail: on until it has gone quiet
        if (throwTail && ! throwHeld)
        {
            throwTailFrames += tickFrames;
            throwQuiet = echoPeak < 1.0e-4f ? throwQuiet + tickFrames : 0;
            if (throwQuiet >= (int64_t) (0.25 * sr) || throwTailFrames >= (int64_t) (30.0 * sr))
                throwTail = false;
        }
        echoPeak = 0.0f;
    }

    bool busy() const
    {
        if (anyWanted || hasPending || cur.mode != Mode::live || headXf < 1.0f || gateGain < 1.0f || padLp.on || padHp.on || echoDirty
            || repeatOn || stripFilter.on || want.filterHeld)
            return true;
        for (auto& r : run)
            if (r.running.load (std::memory_order_relaxed))
                return true;
        for (auto& d : drain)
            if (d.on)
                return true;
        for (bool e : engaged)
            if (e)
                return true;
        return false;
    }

    // --- the slots ---------------------------------------------------------------------------------------------------

    void filterRun (float* l, float* r, int n, int phase)
    {
        const auto kind = filterKind();
        const bool ladderLp = kind.ladder && kind.type == FilterType::lp && kind.steep;
        const bool rough = kind.ladder && ! ladderLp;
        const auto type = kind.type;
        float* io[2] { l, r };
        for (int i = 0; i < n; ++i)
        {
            const int f = phase + i;
            const float g = filterG.at (f), k = filterK.at (f), reso = filterReso.at (f);
            for (int c = 0; c < 2; ++c)
            {
                const float x = io[c][i];
                float y = x;
                if (ladderLp)
                {
                    const float r4 = 3.9f * reso;
                    y = ladder.run (c, x, filterLadderG.at (f), r4) * (1.0f + 0.6f * reso);
                }
                else
                {
                    float lo = 0, bp = 0, hi = 0;
                    if (kind.steep)
                    {
                        // two stages, Butterworth for the first, the resonance in the second
                        constexpr float k1 = 1.8478f;
                        if (rough)
                        {
                            svfA.runRough (c, x * 2.5f, g, k1, lo, bp, hi);
                            lo *= 0.4f, bp *= 0.4f, hi *= 0.4f;
                        }
                        else
                            svfA.run (c, x, g, k1, lo, bp, hi);
                        const float mid = type == FilterType::lp ? lo : type == FilterType::hp ? hi : bp * k1;
                        svfB.run (c, mid, g, k, lo, bp, hi);
                    }
                    else if (rough)
                    {
                        svfA.runRough (c, x * 2.5f, g, k, lo, bp, hi);
                        lo *= 0.4f, bp *= 0.4f, hi *= 0.4f;
                    }
                    else
                        svfA.run (c, x, g, k, lo, bp, hi);
                    y = type == FilterType::lp ? lo : type == FilterType::hp ? hi : bp * k;
                    if (type == FilterType::bp)
                    {
                        const float wet = std::min (1.0f, amt[(size_t) Slot::filter].at (f) / 0.1f);  // a band pass eases in
                        y = x + (y - x) * wet;
                    }
                }
                io[c][i] = y;
            }
        }
    }

    void punchRun (float* l, float* r, int n, int phase)
    {
        const bool feedback = run[(size_t) Slot::punch].variant == (int) PunchMode::feedback;
        constexpr float knee = 6.0f;
        auto bend = [] (float over) {
            if (over <= -knee * 0.5f)
                return 0.0f;
            if (over < knee * 0.5f)
                return (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);
            return over;
        };
        const bool staticT = (punchT.a == punchT.b);
        const float threshLow = staticT ? dbGain (punchT.a - knee * 0.5f - 0.01f) : 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const int f = phase + i;
            const float T = punchT.at (f), R = punchR.at (f), aa = punchAttack.at (f), ar = punchRelease.at (f);
            const float makeup = punchMakeup.at (f), mix = punchMix.at (f);
            const float xl = l[i], xr = r[i];
            // A gentle low shelf on the stereo-linked detector keeps sub-bass
            // from pulling down the whole chord. Leave the audible bass intact.
            auto detect = [&] (float left, float right) {
                const float dl = left - 0.55f * punchBass.lp (0, left);
                const float dr = right - 0.55f * punchBass.lp (1, right);
                return std::max (std::abs (dl), std::abs (dr));
            };
            float yl, yr;
            if (feedback)
            {
                // the gain set by what came out before
                yl = xl * punchGain;
                yr = xr * punchGain;
                const float level = detect (yl, yr);
                punchEnv += (level > punchEnv ? aa : ar) * (level - punchEnv);
                if (staticT && punchEnv + 1.0e-9f < threshLow)
                    punchGain = 1.0f;
                else
                {
                    const float over = 20.0f * std::log10 (punchEnv + 1.0e-9f) - T;
                    punchGain = dbGain (-std::min (30.0f, bend (over) * (R - 1.0f)));
                }
            }
            else
            {
                const float level = detect (xl, xr);
                punchEnv += (level > punchEnv ? aa : ar) * (level - punchEnv);
                if (staticT && punchEnv + 1.0e-9f < threshLow)
                    punchGain = 1.0f;
                else
                {
                    const float over = 20.0f * std::log10 (punchEnv + 1.0e-9f) - T;
                    punchGain = dbGain (-std::min (30.0f, bend (over) * (1.0f - 1.0f / R)));
                }
                yl = xl * punchGain;
                yr = xr * punchGain;
            }
            l[i] = xl + (yl * makeup - xl) * mix;
            r[i] = xr + (yr * makeup - xr) * mix;
        }
    }

    void distortRun (float* l, float* r, int n, int phase)
    {
        const auto type = (DistortType) run[(size_t) Slot::distort].variant;
        // the dry, as late as the oversampled path (the fold's is later), for the mix: kept foldLatency frames back,
        // read from where this type's path is
        constexpr int keep = foldLatency;
        const int dryAt = keep - (type == DistortType::fold ? foldLatency : Oversampler::latency);
        for (int c = 0; c < 2; ++c)
            std::memcpy (distortDry[c] + keep, c == 0 ? l : r, sizeof (float) * (size_t) n);
        // focus: one band pushed into the distortion and taken back out after it
        const float focus = distortFocus.to;
        const bool focusing = focus > 0.0f || focusShown > 0.0f;
        if (focusing && focus != focusShown)
        {
            const double fc = 80.0 * std::pow (100.0, (double) focus), db = 12.0 * std::min (1.0, (double) focus / 0.1);
            focusIn.peak (fc, 0.9, db, sr);
            focusOut.peak (fc, 0.9, -db, sr);
            focusShown = focus;
        }
        float* io[2] { l, r };
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i)
            {
                float x = io[c][i];
                if (focusing)
                    x = focusIn.run (c, x);
                io[c][i] = x * distortPre.at (phase + i);
            }
        os.upsample (halfband, 0, l, upL, n);
        os.upsample (halfband, 1, r, upR, n);
        const int n2 = 2 * n;
        if (type == DistortType::fuzz)
        {
            const float a = amt[(size_t) Slot::distort].to;
            const float g = dbGain (3.0f + 30.0f * a);
            constexpr float bias = 0.25f;
            const float biasOut = std::tanh (bias);
            float* up[2] { upL, upR };
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n2; ++i)
                {
                    const float h = fuzzHp.hp (c, up[c][i]);
                    float y = softClip (g * h + bias) - biasOut;
                    y = softClip (1.5f * y);
                    up[c][i] = fuzzLp.lp (c, y);
                }
        }
        else if (type == DistortType::fold)
        {
            // (0.6.4, 레네: fold read harsh) Fracture2's fold, no stages: the big knob is the density alone, 1 at 0 % to
            // 16 (+24 dB) at 100 %; the threshold 0.5 to 1 with it (more of the folded sine, less of the flat top); 8x
            // (2x, then two more stages: the folds' new partials reach far up), so far less folds back down
            const int n4 = 4 * n;
            float* up2[2] { upL, upR };
            float* up4[2] { up4L, up4R };
            float* up8[2] { up8L, up8R };
            for (int c = 0; c < 2; ++c)
            {
                // one sample's wait at 2x and at 4x: whole frames of latency in all
                float w = foldWait2[c];
                for (int i = 0; i < n2; ++i)
                    std::swap (w, up2[c][i]);
                foldWait2[c] = w;
                os4.upsample (halfband, c, up2[c], up4[c], n2);
                w = foldWait4[c];
                for (int i = 0; i < n4; ++i)
                    std::swap (w, up4[c][i]);
                foldWait4[c] = w;
                os8.upsample (halfband, c, up4[c], up8[c], n4);
                constexpr float halfPi = 1.57079633f;
                for (int f = 0; f < n; ++f)
                {
                    const float a = amt[(size_t) Slot::distort].at (phase + f);
                    const float density = std::exp2 (4.0f * a), threshold = 0.5f + 0.5f * a, flat = 1.0f - threshold;
                    for (int i = 8 * f; i < 8 * f + 8; ++i)
                    {
                        const float y = density * up8[c][i];
                        const float s = std::sin (y);
                        up8[c][i] = y > halfPi ? s * threshold + flat : (y < -halfPi ? s * threshold - flat : s);
                    }
                }
                os8.downsample (halfband, c, up8[c], up4[c], n4);
                os4.downsample (halfband, c, up4[c], up2[c], n2);
            }
        }
        else
        {
            units[(size_t) distortModel (type)].process (upL, upR, n2);
            // Asymmetry in the oversampled path separates tube from soft.
            if (type == DistortType::tube)
                for (auto* channel : { upL, upR })
                    for (int i = 0; i < n2; ++i)
                    {
                        const float x = channel[i];
                        channel[i] += 0.22f * amt[(size_t) Slot::distort].at (phase + i / 2) * x * x;
                    }
        }
        os.downsample (halfband, 0, upL, l, n);
        os.downsample (halfband, 1, upR, r, n);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i)
            {
                const int f = phase + i;
                float y = io[c][i];
                if (focusing)
                    y = focusOut.run (c, y);
                y = distortTilt.run (c, y, distortLow.at (f), distortHigh.at (f)) * distortPost.at (f);
                const float dry = distortDry[c][dryAt + i], mix = distortMix.at (f);
                // Keep the onset parallel at lower drive. Round only the extra
                // harmonics, with more damping for the harder transfer curves.
                const float a = amt[(size_t) Slot::distort].at (f);
                const bool hard = type == DistortType::fuzz || type == DistortType::clip || type == DistortType::fold;
                if (type == DistortType::fuzz || type == DistortType::tube) y = driveDc.hp (c, y);
                const float extra = y - dry;
                const float rounded = extra + (hard ? 0.48f : 0.18f) * a * (driveTop.lp (c, extra) - extra);
                io[c][i] = dry + rounded * mix * (a * (2.0f - a));
            }
        for (int c = 0; c < 2; ++c)
            std::memmove (distortDry[c], distortDry[c] + n, sizeof (float) * keep);
    }

    void bitRun (float* l, float* r, int n, int phase, bool wetOnly)
    {
        float dl[tickFrames], dr[tickFrames];
        std::memcpy (dl, l, sizeof (float) * (size_t) n);
        std::memcpy (dr, r, sizeof (float) * (size_t) n);
        units[(size_t) aw::Model::deRez5].process (l, r, n);
        const float fl = flux[(size_t) Slot::crush].to;
        // the pad's clean crush: about 4 kHz and 6 bits of the sound's own level
        const bool pad = engaged[(size_t) Pad::crush];
        auto& c = clean;
        const float mixStep = 1.0f / (0.01f * srf);
        const float holdStep = 4000.0f / srf, lpK = crushLpK;
        const float envRelease = crushEnvRelease;
        const bool staticBits = (amt[(size_t) Slot::crush].from == amt[(size_t) Slot::crush].to && crushBits.from == crushBits.to);
        float qConst = 0.0f, invConst = 0.0f;
        if (staticBits)
        {
            const float bits = std::clamp (16.0f - amt[(size_t) Slot::crush].from * (16.0f - crushBits.from) + 2.0f * fl, 1.0f, 16.0f);
            qConst = std::exp2 (bits - 1.0f);
            invConst = 1.0f / qConst;
        }
        for (int i = 0; i < n; ++i)
        {
            const int f = phase + i;
            float q, inv;
            if (staticBits)
            {
                q = qConst;
                inv = invConst;
            }
            else
            {
                const float a = amt[(size_t) Slot::crush].at (f);
                const float bits = std::clamp (16.0f - a * (16.0f - crushBits.at (f)) + 2.0f * fl, 1.0f, 16.0f);
                q = std::exp2 (bits - 1.0f);
                inv = 1.0f / q;
            }
            const float mix = wetOnly ? 1.0f : std::clamp (crushMix.at (f) * (1.0f + 0.25f * fl), 0.0f, 1.0f);
            const float yl = std::round (l[i] * q) * inv, yr = std::round (r[i] * q) * inv;
            l[i] = dl[i] + (yl - dl[i]) * mix;
            r[i] = dr[i] + (yr - dr[i]) * mix;
            c.mix = pad ? std::min (1.0f, c.mix + mixStep) : std::max (0.0f, c.mix - mixStep);
            if (c.mix <= 0.0f)
                continue;
            // a gentle low-pass, the rate held, the steps of 6 bits of the sound's own level, a soft gate
            c.lpL += (dl[i] - c.lpL) * lpK;
            c.lpR += (dr[i] - c.lpR) * lpK;
            c.phase += holdStep;
            if (c.phase >= 1.0f)
            {
                c.phase -= std::floor (c.phase);
                const float peak = std::max (std::abs (c.lpL), std::abs (c.lpR));
                c.env = std::isfinite (peak) ? std::max (peak, c.env * (1.0f - envRelease / holdStep)) : 0.0f;
                const float scale = std::max (c.env, 1.0e-6f), steps = 32.0f / scale;  // 6 bits: 32 steps each way
                c.holdL = std::round (c.lpL * steps) / steps;
                c.holdR = std::round (c.lpR * steps) / steps;
            }
            const float gate = std::clamp ((c.env - 3.0e-4f) / (3.0e-3f - 3.0e-4f), 0.0f, 1.0f);
            l[i] += (c.holdL * gate - l[i]) * c.mix;
            r[i] += (c.holdR * gate - r[i]) * c.mix;
        }
    }

    void tapeRun (float* l, float* r, int n, int phase)
    {
        for (int i = 0; i < n; ++i)
        {
            const float g = tapePre.at (phase + i);
            l[i] *= g;
            r[i] *= g;
        }
        units[(size_t) aw::Model::toTape9].process (l, r, n);
        // A varying delay changes pitch. No parallel dry path, no fixed latency at zero.
        // The history stays current even while motion is off. Limit reads to this activation.
        const bool moving = tapeWow.from > 0 || tapeWow.to > 0 || tapeFlutter.from > 0 || tapeFlutter.to > 0;
        const double rate = std::min (sr, 768000.0);
        for (int i = 0; i < n; ++i)
        {
            const auto t = tapeFrames++;
            tapeL.write (t, l[i]);
            tapeR.write (t, r[i]);
            if (moving)
            {
                const double angle = 2.0 * pi * tapeTime;
                // Start both oscillators with zero displacement and zero speed error.
                const double slow = 1.0 - 0.78 * std::cos (0.57 * angle) - 0.22 * std::cos (0.91 * angle);
                const double fast = 1.0 - 0.68 * std::cos (6.7 * angle) - 0.32 * std::cos (10.3 * angle);
                const double depth = 0.003 * slow * tapeWow.at (phase + i) + 0.0002 * fast * tapeFlutter.at (phase + i);
                const double delay = std::clamp (depth * rate, 0.0, (double) t);
                l[i] = tapeL.read ((double) t - delay);
                r[i] = tapeR.read ((double) t - delay);
            }
            tapeTime += 1.0 / sr;
            if (tapeTime >= 100.0)
                tapeTime -= 100.0; // whole periods of all four oscillators
        }
        for (int i = 0; i < n; ++i)
        {
            const float g = tapePost.at (phase + i);
            l[i] *= g;
            r[i] *= g;
        }
    }

    static float chorusRangeAt (float knob) { return 0.1f + 0.9f * clamp01 (knob); }
    void chorusRun (float* l, float* r, int n, int phase)
    {
        float dl[tickFrames], dr[tickFrames];
        std::memcpy (dl, l, sizeof (float) * (size_t) n);
        std::memcpy (dr, r, sizeof (float) * (size_t) n);
        units[(size_t) aw::Model::chorusEnsemble].process (l, r, n);
        // (0.7.0 loudness) the make-up lifts the wet only (the model's own mix keeps the dry at 1 - mix: at mix 0 the dry
        // came out 6 dB up), and it grows with the range: close taps add up in phase and need none
        const float mix = clamp01 (chorusMix.to), range = clamp01 (chorusRange.to);
        const float makeup = dbGain (chorusMakeupDb * std::min (1.0f, range / 0.5f));
        for (int i = 0; i < n; ++i)
        {
            const float a = amt[(size_t) Slot::chorus].at (phase + i);
            const float wl = l[i] - dl[i] * (1.0f - mix), wr = r[i] - dr[i] * (1.0f - mix);
            const float yl = dl[i] * (1.0f - mix) + wl * makeup, yr = dr[i] * (1.0f - mix) + wr * makeup;
            l[i] = dl[i] + (yl - dl[i]) * a;
            r[i] = dr[i] + (yr - dr[i]) * a;
        }
    }

    void noiseRun (float* l, float* r, int n, int phase)
    {
        const auto type = (NoiseType) run[(size_t) Slot::noise].variant;
        float nl[tickFrames], nr[tickFrames];
        if (type == NoiseType::dust)
        {
            std::memcpy (nl, l, sizeof (float) * (size_t) n);
            std::memcpy (nr, r, sizeof (float) * (size_t) n);
            units[(size_t) aw::Model::tapeDust].process (nl, nr, n);
            for (int i = 0; i < n; ++i)
            {
                const float g = dustGain.at (phase + i);
                nl[i] = nl[i] * g - l[i];
                nr[i] = nr[i] * g - r[i];
            }
        }
        const int64_t holdFrames = (int64_t) (0.02 * sr);
        const float up = (float) (1.0 / (0.005 * sr)), down = (float) (1.0 / (0.12 * sr));
        for (int i = 0; i < n; ++i)
        {
            const int f = phase + i;
            const int64_t t = clock + i;
            // only while the sound plays: held 20 ms past the last sound, then gone over 120 ms
            if (std::max (std::abs (l[i]), std::abs (r[i])) > 1.0e-4f)
                noiseHold = holdFrames;
            else if (noiseHold > 0)
                --noiseHold;
            noiseGate = noiseHold > 0 ? std::min (1.0f, noiseGate + up) : std::max (0.0f, noiseGate - down);
            if (type != NoiseType::dust)
            {
                // new random numbers on every 16th note of the beat: the same noise at the same place in the song
                const auto grid = (int64_t) std::floor (beatAt (t) * 4.0);
                if (grid != noiseGrid)
                {
                    noiseGrid = grid;
                    medium.seed ((uint32_t) grid * 0x9e3779b1u ^ (uint32_t) ((uint64_t) grid >> 32) ^ 0xa511e9b3u);
                }
                float left = l[i], right = r[i];
                const float age = amt[(size_t) Slot::noise].at (f);
                // Follow quiet material without making the groove pump on each drum.
                sourcePeak = std::max (sourcePeak * peakDecay, std::max (std::abs (left), std::abs (right)));
                const float reference = std::min (0.115f, 0.36f * sourcePeak);
                medium.run (left, right, type == NoiseType::hiss, age, reference * (1 + 0.45f * flux[(size_t) Slot::noise].at (f)));
                const float low = noiseLow.at (f), high = noiseHigh.at (f);
                const float tl = noiseTilt.run (0, left, low, high);
                const float tr = noiseTilt.run (1, right, low, high);
                l[i] += noiseGate * (left + age * (tl - left) - l[i]);
                r[i] += noiseGate * (right + age * (tr - right) - r[i]);
                continue;
            }
            const float lowG = noiseLow.at (f), highG = noiseHigh.at (f);
            l[i] += noiseGate * noiseTilt.run (0, nl[i], lowG, highG);
            r[i] += noiseGate * noiseTilt.run (1, nr[i], lowG, highG);
        }
    }

    void echoRun (float* l, float* r, int n, int phase)
    {
        const auto mode = (EchoMode) run[(size_t) Slot::echo].variant;
        const bool sending = effAmount (Slot::echo) > 0.0f || throwHeld;
        const float sendStep = (float) (1.0 / (0.005 * sr));
        float el[tickFrames], er[tickFrames];
        for (int i = 0; i < n; ++i)
        {
            echoSend = sending ? std::min (1.0f, echoSend + sendStep) : std::max (0.0f, echoSend - sendStep);
            el[i] = l[i] * echoSend;
            er[i] = r[i] * echoSend;
        }
        if (mode == EchoMode::tape)
        {
            if (awTailSilenced)
            {
                std::fill (el, el + n, 0.0f);
                std::fill (er, er + n, 0.0f);
            }
            else
                units[(size_t) aw::Model::tapeDelay2].process (el, er, n);
        }
        else
        {
            const double target = echoTargetFrames();
            const float fbBase = 0.9f;
            // (0.7.1, 레네: the tone did nothing in digital) the tone on all that goes into the line, so the first repeat
            // has it too and each one after takes it again: down to -1 a low-pass to 1.2 kHz, up to +1 a high-pass to
            // 1 kHz, 0 open (18 kHz, the 60 Hz floor). Each filter's gain is at most 1: the loop stays under fb < 1
            const float tone = clampTo (echoTone.to, -1.0f, 1.0f, 0.0f);
            const bool first = want.echoToneFirst;
            if (tone != echoToneShown || first != echoFirstShown)
            {
                const float lowCut = ! first ? 1200.0f * std::pow (15.0f, 0.5f * (tone + 1.0f))
                                             : (tone < 0.0f ? 18000.0f * std::pow (1200.0f / 18000.0f, -tone) : 18000.0f);
                const float highCut = first && tone > 0.0f ? 60.0f * std::pow (1000.0f / 60.0f, tone) : 60.0f;
                echoToneA.set (lowCut, sr);
                echoToneB.set (lowCut, sr);
                echoLowA.set (highCut, sr);
                echoLowB.set (highCut, sr);
                echoToneShown = tone;
                echoFirstShown = first;
            }
            const double jitterFrames = 0.008 * sr;
            for (int i = 0; i < n; ++i)
            {
                const int64_t t = clock + i;
                echoT += (target - echoT) * (double) echoTk;
                const float fb = fbBase * echoRepeats.at (phase + i);
                if (mode == EchoMode::digital && ! pingPong)
                {
                    // (0.6.4) straight: each side hears its own sound and its own echo
                    const float dl = echoL.read ((double) t - echoT), dr = echoR.read ((double) t - echoT);
                    if (first)
                    {
                        echoL.write (t, cleanSample (echoLowA.hp (0, echoToneA.lp (0, el[i] + fb * dl))));
                        echoR.write (t, cleanSample (echoLowB.hp (0, echoToneB.lp (0, er[i] + fb * dr))));
                    }
                    else
                    {
                        echoL.write (t, cleanSample (el[i] + fb * echoLowA.hp (0, echoToneA.lp (0, dl))));
                        echoR.write (t, cleanSample (er[i] + fb * echoLowB.hp (0, echoToneB.lp (0, dr))));
                    }
                    el[i] = dl;
                    er[i] = dr;
                }
                else if (mode == EchoMode::digital)
                {
                    // ping-pong: the left line hears the sound and the right line's echo, the right line the left's
                    const float dl = echoL.read ((double) t - echoT), dr = echoR.read ((double) t - echoT);
                    const float in = 0.5f * (el[i] + er[i]);
                    if (first)
                    {
                        echoL.write (t, cleanSample (echoLowA.hp (0, echoToneA.lp (0, in + fb * dr))));
                        echoR.write (t, cleanSample (echoLowB.hp (0, echoToneB.lp (0, fb * dl))));
                    }
                    else
                    {
                        echoL.write (t, cleanSample (in + fb * echoLowA.hp (0, echoToneA.lp (0, dr))));
                        echoR.write (t, cleanSample (fb * echoLowB.hp (0, echoToneB.lp (0, dl))));
                    }
                    el[i] = dl;
                    er[i] = dr;
                }
                else if (mode == EchoMode::chip)
                {
                    // (Flipper 2.0) Authentic SNES SPC700 S-DSP Echo:
                    // 32 kHz hold-step shimmer + 15-bit warm truncation + 8-tap Gaussian velvet FIR feedback + subtle stereo counter-phase
                    const float dl = echoL.read ((double) t - echoT), dr = echoR.read ((double) t - echoT);
                    // 8-tap SNES velvet low-pass FIR coefficients (sum = 1.0)
                    static constexpr float fir[8] { 0.036f, 0.099f, 0.165f, 0.200f, 0.200f, 0.165f, 0.099f, 0.036f };
                    chipFirL[(size_t) chipFirPos] = dl;
                    chipFirR[(size_t) chipFirPos] = dr;
                    float fl = 0.0f, fr = 0.0f;
                    for (int k = 0; k < 8; ++k)
                    {
                        const int idx = (chipFirPos - k) & 7;
                        fl += fir[k] * chipFirL[(size_t) idx];
                        fr += fir[k] * chipFirR[(size_t) idx];
                    }
                    chipFirPos = (chipFirPos + 1) & 7;
                    // 32 kHz vintage chip sample-and-hold shimmer & 15-bit linear quantization
                    chipPhase += 32000.0 / std::max (8000.0, sr);
                    if (chipPhase >= 1.0)
                    {
                        chipPhase -= std::floor (chipPhase);
                        constexpr float q = 16384.0f;  // 15-bit signed range
                        chipHoldL = std::round (fl * q) / q;
                        chipHoldR = std::round (fr * q) / q;
                    }
                    // Gentle SPC700 stereo cross-ambiance & tone shaping inside feedback loop
                    const float outL = chipHoldL * 0.92f - chipHoldR * 0.18f;
                    const float outR = chipHoldR * 0.92f - chipHoldL * 0.18f;
                    const float chipFb = std::min (0.88f, fb * 0.95f);
                    echoL.write (t, cleanSample (echoLowA.hp (0, echoToneA.lp (0, el[i] + chipFb * chipHoldL))));
                    echoR.write (t, cleanSample (echoLowB.hp (0, echoToneB.lp (0, er[i] + chipFb * chipHoldR))));
                    el[i] = outL;
                    er[i] = outR;
                }
                else
                {
                    // grain: 50 ms grains read from the line around the echo time, two at a time, panned apart
                    if (t >= nextGrain)
                    {
                        auto& g = grains[(size_t) grainTurn];
                        g.on = true;
                        g.k = 0;
                        // (0.6.0) read at the grain's pitch, backwards when reversed; a grain read faster starts that much
                        // earlier, so it never reads past what is written
                        g.speed = grainSpeed;
                        const double reach = grainSpeed > 0.0 ? std::max (0.0, (grainSpeed - 1.0) * grainLen) : 0.0;
                        g.rp = (double) t - echoT - reach - jitterFrames * (double) grainRng.bip();
                        g.panL = grainTurn == 0 ? 1.0f : 0.55f;
                        g.panR = grainTurn == 0 ? 0.55f : 1.0f;
                        grainTurn ^= 1;
                        nextGrain = t + grainLen / 2;
                    }
                    float ol = 0.0f, orr = 0.0f;
                    for (auto& g : grains)
                        if (g.on)
                        {
                            const float s = std::sin (pif * (float) g.k / (float) grainLen);
                            const float v = echoL.read (g.rp) * s * s;
                            ol += v * g.panL;
                            orr += v * g.panR;
                            g.rp += g.speed;
                            if (++g.k >= grainLen)
                                g.on = false;
                        }
                    const float in = 0.5f * (el[i] + er[i]);
                    const float back = 0.5f * (ol + orr) * 0.8f;
                    echoL.write (t, cleanSample (first ? echoLowA.hp (0, echoToneA.lp (0, in + fb * back))
                                                       : in + fb * echoLowA.hp (0, echoToneA.lp (0, back))));
                    el[i] = ol;
                    er[i] = orr;
                }
            }
        }
        // The four algorithms keep their own feedback colour. A shared filter on the wet signal gives the
        // rack and the drum send the same audible tone range, including on the first repeat and existing tails.
        const float tone = clampTo (echoTone.to, -1.0f, 1.0f, 0.0f);
        const bool lowPass = tone <= 0.0f;
        if (tone != echoWetToneShown)
        {
            const double cutoff = lowPass ? 18000.0 * std::pow (38.0 / 18000.0, -tone)
                                          : 24.0 * std::pow (6000.0 / 24.0, tone);
            for (auto& pole : echoWetTone)
                pole.set (cutoff, sr);
            echoWetToneShown = tone;
        }
        auto shape = [&] (int channel, float wet, float mix) {
            if (mix == 0.0f)
                return wet;
            for (auto& pole : echoWetTone)
            {
                const float filtered = lowPass ? pole.lp (channel, wet) : pole.hp (channel, wet);
                wet += (filtered - wet) * mix;
            }
            return wet;
        };
        for (int i = 0; i < n; ++i)
        {
            const float level = echoLevel.at (phase + i);
            const float mix = std::min (1.0f, std::abs (echoTone.at (phase + i)) * 3.0f);
            const float dl = shape (0, el[i], mix), dr = shape (1, er[i], mix);
            echoPeak = std::max (echoPeak, std::max (std::abs (el[i]), std::abs (er[i])));
            l[i] += level * dl;
            r[i] += level * dr;
        }
    }

    void spaceRun (float* l, float* r, int n, int phase)
    {
        float wl[tickFrames], wr[tickFrames];
        const double target = clampTo (want.spacePredelay, 0.0f, (float) predelayMaxMs, 0.0f) * 0.001 * sr;
        for (int i = 0; i < n; ++i)
        {
            const int64_t t = clock + i;
            preL.write (t, l[i]);
            preR.write (t, r[i]);
            preT += (target - preT) * (double) preTk;
            if (preT < 0.5 && target < 0.5)
            {
                wl[i] = l[i];
                wr[i] = r[i];
            }
            else
            {
                wl[i] = preL.read ((double) t - preT);
                wr[i] = preR.read ((double) t - preT);
            }
        }
        const int model = run[(size_t) Slot::space].variant;
        const bool hall = (SpaceModel) model == SpaceModel::rock;
        float in = 0.0f;
        if (hall)
            for (int i = 0; i < n; ++i)
                in = std::max (in, std::max (std::abs (wl[i]), std::abs (wr[i])));
        if (awTailSilenced)
        {
            std::fill (wl, wl + n, 0.0f);
            std::fill (wr, wr + n, 0.0f);
        }
        else
            units[(size_t) spaceModel ((SpaceModel) model)].process (wl, wr, n);
        if (hall)
        {
            hallQuiet = in > 1.0e-5f ? 0 : hallQuiet + n;
            const auto rest = (int64_t) ((3.0 + 15.0 * (double) clamp01 (want.spaceDecay)) * sr);
            const float down = (float) (1.0 / (0.5 * sr)), up = (float) (1.0 / (0.005 * sr));
            for (int i = 0; i < n; ++i)
            {
                hallGate = hallQuiet > rest ? std::max (0.0f, hallGate - down) : std::min (1.0f, hallGate + up);
                wl[i] *= hallGate;
                wr[i] *= hallGate;
            }
        }
        // Space tone: bypassed bit-identically at 0.0; negative = smooth 12 dB/oct high-cut (18 kHz -> 700 Hz),
        // positive = low-cut (20 Hz -> 650 Hz) + gentle air shelf (+4 dB)
        const float tone = clampTo (spaceTone.to, -1.0f, 1.0f, 0.0f);
        if (std::abs (tone) > 1.0e-4f)
        {
            if (tone != spaceToneShown)
            {
                const float lpHz = tone < 0.0f ? 18000.0f * std::pow (700.0f / 18000.0f, -tone) : 18000.0f;
                const float hpHz = tone > 0.0f ? 20.0f * std::pow (650.0f / 20.0f, tone) : 20.0f;
                spaceLpA.set (lpHz, sr);
                spaceLpB.set (lpHz, sr);
                spaceHp.set (hpHz, sr);
                spaceToneShown = tone;
            }
            if (tone < 0.0f)
            {
                for (int i = 0; i < n; ++i)
                {
                    wl[i] = spaceLpB.lp (0, spaceLpA.lp (0, wl[i]));
                    wr[i] = spaceLpB.lp (1, spaceLpA.lp (1, wr[i]));
                }
            }
            else
            {
                const float lowG = dbGain (-2.0f * tone), highG = dbGain (4.0f * tone);
                for (int i = 0; i < n; ++i)
                {
                    wl[i] = spaceTilt.run (0, spaceHp.hp (0, wl[i]), lowG, highG);
                    wr[i] = spaceTilt.run (1, spaceHp.hp (1, wr[i]), lowG, highG);
                }
            }
        }
        else if (spaceToneShown != 0.0f)
        {
            spaceLpA.clear();
            spaceLpB.clear();
            spaceHp.clear();
            spaceTilt.split.clear();
            spaceToneShown = 0.0f;
        }
        const float wet = dbGain (spaceWetDb[(size_t) model]), fl0 = dbGain (2.0f * flux[(size_t) Slot::space].from),
                    fl1 = dbGain (2.0f * flux[(size_t) Slot::space].to);
        for (int i = 0; i < n; ++i)
        {
            const int f = phase + i;
            const float width = spaceStereo.at (f), m = 0.5f * (wl[i] + wr[i]), s = 0.5f * (wl[i] - wr[i]) * width;
            const float a = amt[(size_t) Slot::space].at (f), g = wet * (fl0 + (fl1 - fl0) * (float) (f + 1) / (float) tickFrames);
            l[i] = l[i] * (1.0f - a) + (m + s) * g * a;
            r[i] = r[i] * (1.0f - a) + (m - s) * g * a;
        }
    }

    // (0.7.0 sweep) one of the master's models, eased in and out over 10 ms; one starting from 0 starts from silence
    void allModelRun (AllModel& a, aw::Model model, float* l, float* r, int n)
    {
        if (a.mix <= 0.0f && a.target <= 0.0f)
            return;
        auto& unit = units[(size_t) model];
        if (a.mix <= 0.0f)
        {
            // its state back to silence: ADClip9's lines and clip memory are at most 33 frames long (SweetWide has none)
            drain[(size_t) model].on = false;
            float zl[64] {}, zr[64] {};
            unit.process (zl, zr, 64);
        }
        if (a.mix >= 1.0f && a.target >= 1.0f)
        {
            unit.process (l, r, n);
            return;
        }
        float dl[tickFrames], dr[tickFrames];
        std::memcpy (dl, l, sizeof (float) * (size_t) n);
        std::memcpy (dr, r, sizeof (float) * (size_t) n);
        unit.process (l, r, n);
        for (int i = 0; i < n; ++i)
        {
            a.mix = a.mix < a.target ? std::min (a.target, a.mix + fadeStep) : std::max (a.target, a.mix - fadeStep);
            l[i] = dl[i] + (l[i] - dl[i]) * a.mix;
            r[i] = dr[i] + (r[i] - dr[i]) * a.mix;
        }
    }

    void allRun (float* l, float* r, int n, int phase)
    {
        allModelRun (allClip, aw::Model::adClip9, l, r, n);
        allModelRun (allSpread, aw::Model::sweetWide, l, r, n);
        for (int i = 0; i < n; ++i)
        {
            const int f = phase + i;
            const float narrow = allNarrow.at (f), m = 0.5f * (l[i] + r[i]), s = 0.5f * (l[i] - r[i]) * narrow;
            const float g = allGain.at (f), lowG = allLow.at (f), highG = allHigh.at (f);
            l[i] = allTilt.run (0, m + s, lowG, highG) * g;
            r[i] = allTilt.run (1, m - s, lowG, highG) * g;
        }
    }

    void slot (Slot s, float* l, float* r, int n, int phase)
    {
        auto& u = run[(size_t) s];
        if (! u.running)
            return;
        float dl[tickFrames], dr[tickFrames];
        std::memcpy (dl, l, sizeof (float) * (size_t) n);
        std::memcpy (dr, r, sizeof (float) * (size_t) n);
        switch (s)
        {
            case Slot::filter: filterRun (l, r, n, phase); break;
            case Slot::punch: punchRun (l, r, n, phase); break;
            case Slot::distort: distortRun (l, r, n, phase); break;
            case Slot::crush:
            {
                const bool spectral = u.variant >= lossyOnly && loss != nullptr;
                if (u.variant != lossyOnly)
                    bitRun (l, r, n, phase, spectral);
                if (spectral)
                {
                    const auto k = (size_t) Slot::crush;
                    for (int i = 0; i < n; ++i)
                    {
                        const int f = phase + i;
                        const float depth = amt[k].at (f) * (1.0f + 0.35f * flux[k].at (f));
                        loss->next (l[i], r[i], dl[i], dr[i], depth, clamp01 (crushMix.at (f)), clamp01 (crushDelta.at (f)));
                    }
                }
                break;
            }
            case Slot::tape: tapeRun (l, r, n, phase); break;
            case Slot::chorus: chorusRun (l, r, n, phase); break;
            case Slot::noise: noiseRun (l, r, n, phase); break;
            case Slot::echo: echoRun (l, r, n, phase); break;
            case Slot::space: spaceRun (l, r, n, phase); break;
            case Slot::all: allRun (l, r, n, phase); break;
        }
        // a bad value: the dry sound for this part, our own state afresh
        bool bad = false;
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (l[i]) || ! std::isfinite (r[i]))
            {
                l[i] = dl[i];
                r[i] = dr[i];
                bad = true;
            }
        if (bad)
            resetOwn (s);
        if (u.mix >= 1.0f && u.target >= 1.0f)
            return;
        for (int i = 0; i < n; ++i)
        {
            u.mix = u.mix < u.target ? std::min (u.target, u.mix + fadeStep) : std::max (u.target, u.mix - fadeStep);
            l[i] = dl[i] + (l[i] - dl[i]) * u.mix;
            r[i] = dr[i] + (r[i] - dr[i]) * u.mix;
        }
    }

    // --- the fx pads ------------------------------------------------------------------------------------------------

    void resetPads (bool hard)
    {
        engaged = {};
        orderCount = 0;
        repeatOn = false;  // (0.6.3: still held in the settings, the strip takes the head again on the next call)
        if (hard)
            stripFilter = {};
        if (hard)
        {
            cur = prev = pending = {};
            headXf = 1.0f;
        }
        else if (cur.mode != Mode::live)
            switchHead (Head {});  // (0.7.0 sweep: a reset under a pad snapped to the sound, a step; now the head's crossfade)
        hasPending = false;
        gateGain = hard ? 1.0f : gateGain;
        if (hard)
        {
            padLp = {};
            padHp = {};
        }
        else
        {
            for (auto* p : { &padLp, &padHp })
                if (p->on)
                    p->held = false;
        }
        throwHeld = false;
        if (hard)
            throwTail = false;
        lit.store (0, std::memory_order_relaxed);
    }

    int64_t kickIn (int64_t t) const
    {
        if (want.padKicksIn <= 0)
            return t;
        const double step = want.padKicksIn == 1 ? 0.25 : 1.0;
        const double beat = beatAt (t);
        const double grid = std::ceil (beat / step - 1.0e-9) * step;
        return std::max (t, frameAtBeat (grid));
    }

    Head headFor (Pad p, int64_t start) const
    {
        Head h;
        h.start = start;
        const double fpb = framesPerBeat();
        switch (p)
        {
            case Pad::stutter2: case Pad::stutter4: case Pad::stutter8: case Pad::stutter16: case Pad::stutter32:
            {
                static constexpr double beats[] { 2.0, 1.0, 0.5, 0.25, 0.125 };
                h.mode = Mode::stutter;
                h.len = std::clamp ((int64_t) std::llround (beats[(int) p - (int) Pad::stutter2] * fpb), (int64_t) 16, capLen);
                h.fade = (int) std::min<int64_t> ((int64_t) (0.001 * sr), h.len / 4);
                h.cap = cur.mode == Mode::stutter ? 1 - cur.cap : 0;
                break;
            }
            case Pad::stop: h.mode = Mode::stop; break;
            case Pad::back: h.mode = Mode::back; break;
            case Pad::half: h.mode = Mode::half; break;
            case Pad::rev: h.mode = Mode::rev; break;
            default: break;
        }
        if (h.mode != Mode::stutter)
            h.len = std::max<int64_t> (1, std::llround (fpb));
        return h;
    }

    // (0.6.3) the repeat strip's head from `start`, at the step it plays now
    Head stripHead (int64_t start) const
    {
        Head h;
        h.start = start;
        h.mode = Mode::stutter;
        h.strip = true;
        h.len = std::clamp ((int64_t) std::llround (repeatBeats (repeatStepOn, repeatTripletOn) * framesPerBeat()), (int64_t) 16, capLen);
        h.fade = (int) std::min<int64_t> ((int64_t) (0.001 * sr), h.len / 4);
        h.cap = cur.mode == Mode::stutter ? 1 - cur.cap : 0;
        return h;
    }

    // (0.6.3) a new step while the repeat strip plays: the loop is cut again from the same anchor (what came in since
    // it, from the ring, into the other capture), so it goes on on the same grid at once; an anchor the ring no longer
    // reaches starts afresh from now
    void retimeStrip (int64_t t)
    {
        if (hasPending && pending.strip)
        {
            pending = stripHead (pending.start);
            return;
        }
        if (! (cur.mode == Mode::stutter && cur.strip) || cur.start > t)
        {
            switchHead (stripHead (t));
            return;
        }
        const int64_t anchor = cur.start;
        Head h = stripHead (anchor);
        const int64_t have = std::min<int64_t> (h.len + h.fade, t - anchor);
        if (anchor < t - (ringL.size() - (int64_t) (0.25 * sr)) || have < 0)
        {
            switchHead (stripHead (t));
            return;
        }
        auto& cl = capL[(size_t) h.cap];
        auto& cr = capR[(size_t) h.cap];
        for (int64_t k = 0; k < have; ++k)
        {
            cl[(size_t) k] = ringL.at (anchor + k);
            cr[(size_t) k] = ringR.at (anchor + k);
        }
        switchHead (h);
    }

    // (0.6.3) the strips as the settings want them, at the start of a call
    void applyStrips (int64_t t)
    {
        const bool held = want.repeatHeld;
        const int step = std::clamp (want.repeatStep, 0, numRepeatSteps - 1);
        const bool triplet = want.repeatTriplet;
        if (held != repeatOn)
        {
            repeatOn = held;
            repeatStepOn = step;
            repeatTripletOn = triplet;
            const bool top = orderCount > 0 && order[(size_t) (orderCount - 1)] == stripId;
            removeOrderId (stripId);
            if (held)
            {
                order[(size_t) orderCount++] = stripId;
                headFollowOrder (t, true);
            }
            else if (top)
                headFollowOrder (t, false);
        }
        else if (held && (step != repeatStepOn || triplet != repeatTripletOn))
        {
            repeatStepOn = step;
            repeatTripletOn = triplet;
            if (orderCount > 0 && order[(size_t) (orderCount - 1)] == stripId)
                retimeStrip (t);
        }
        if (want.filterHeld)
            stripFilter.on = true;
    }

    void switchHead (const Head& h)
    {
        prev = cur;
        cur = h;
        cur.started = false;
        headXf = 0.0f;
        hasPending = false;
    }

    // the head pad held last plays; none: the live sound
    void headFollowOrder (int64_t t, bool quantize)
    {
        if (orderCount == 0)
        {
            hasPending = false;
            if (cur.mode != Mode::live)
                switchHead (Head {});
            return;
        }
        const int top = order[(size_t) (orderCount - 1)];
        const int64_t start = quantize ? kickIn (t) : t;
        auto h = top == stripId ? stripHead (start) : headFor ((Pad) top, start);
        if (start <= t)
            switchHead (h);
        else
        {
            pending = h;
            hasPending = true;
        }
    }

    void press (Pad p, int64_t t)
    {
        if (isHeadPad (p))
        {
            removeOrder (p);
            order[(size_t) orderCount++] = (int8_t) p;
            headFollowOrder (t, true);
            return;
        }
        switch (p)
        {
            case Pad::lowpass: case Pad::highpass:
            {
                auto& pf = p == Pad::lowpass ? padLp : padHp;
                if (! pf.on)
                {
                    pf = {};
                    pf.on = true;
                }
                pf.held = true;
                pf.pressed = t - (int64_t) std::llround ((double) pf.pos * framesPerBeat());  // from where it is
                break;
            }
            case Pad::echo:
                throwHeld = true;
                throwTail = true;
                throwQuiet = throwTailFrames = 0;
                break;
            default: break;  // cuts and crush: read from engaged
        }
    }

    void release (Pad p, int64_t t)
    {
        if (isHeadPad (p))
        {
            const bool top = orderCount > 0 && order[(size_t) (orderCount - 1)] == (int8_t) p;
            removeOrder (p);
            if (top)
                headFollowOrder (t, false);
            return;
        }
        switch (p)
        {
            case Pad::lowpass: padLp.held = false; break;
            case Pad::highpass: padHp.held = false; break;
            case Pad::echo: throwHeld = false; break;
            default: break;
        }
    }

    void removeOrder (Pad p) { removeOrderId ((int8_t) p); }
    void removeOrderId (int8_t id)
    {
        int k = 0;
        for (int i = 0; i < orderCount; ++i)
            if (order[(size_t) i] != id)
                order[(size_t) k++] = order[(size_t) i];
        orderCount = k;
    }

    void applyPadEvents()
    {
        const int64_t t = clock;
        for (int i = 0; i < numEvents; ++i)
        {
            const auto& e = events[(size_t) i];
            const auto k = (size_t) e.pad;
            if (e.down)
            {
                if (want.padLatch && engaged[k])
                {
                    engaged[k] = false;
                    release (e.pad, t);
                }
                else if (! engaged[k])
                {
                    engaged[k] = true;
                    press (e.pad, t);
                }
            }
            else if (! want.padLatch && engaged[k])
            {
                engaged[k] = false;
                release (e.pad, t);
            }
        }
        numEvents = 0;
        uint32_t mask = 0;
        for (int k = 0; k < numPads; ++k)
            if (engaged[(size_t) k])
                mask |= 1u << k;
        lit.store (mask, std::memory_order_relaxed);
    }

    // one frame of a head (the input x already in the ring at t)
    float headRender (Head& h, int64_t t, float xl, float xr, float& outR)
    {
        if (h.mode == Mode::live || t < h.start)
        {
            outR = xr;
            return xl;
        }
        if (! h.started)
        {
            h.started = true;
            h.pos = (double) h.start;
        }
        const int64_t k = t - h.start;
        switch (h.mode)
        {
            case Mode::stutter:
            {
                auto& cl = capL[(size_t) h.cap];
                auto& cr = capR[(size_t) h.cap];
                if (k < h.len + h.fade)
                {
                    cl[(size_t) k] = xl;
                    cr[(size_t) k] = xr;
                }
                if (k < h.len)
                {
                    outR = xr;
                    return xl;
                }
                // the loop again and again; its end runs on into its start over the fade
                const auto phi = (size_t) (k % h.len);
                float yl = cl[phi], yr = cr[phi];
                if ((int64_t) phi < h.fade)
                {
                    const float w = (float) phi / (float) h.fade;
                    yl = yl * w + cl[phi + (size_t) h.len] * (1.0f - w);
                    yr = yr * w + cr[phi + (size_t) h.len] * (1.0f - w);
                }
                outR = yr;
                return yl;
            }
            case Mode::stop: case Mode::back:
            {
                const double done = std::min (1.0, (double) k / (double) h.len);
                const double rate = (h.mode == Mode::stop ? 1.0 : -3.0) * (1.0 - done);
                const float gain = (float) std::min (1.0, std::abs (rate) / (h.mode == Mode::stop ? 0.12 : 0.3));
                const float yl = ringL.read (h.pos) * gain, yr = ringR.read (h.pos) * gain;
                h.pos += rate;
                outR = yr;
                return yl;
            }
            case Mode::half: case Mode::rev:
            {
                const float yl = ringL.read (h.pos), yr = ringR.read (h.pos);
                h.pos += h.mode == Mode::half ? 0.5 : -1.0;
                outR = yr;
                return yl;
            }
            case Mode::live: break;
        }
        outR = xr;
        return xl;
    }

    void padsRun (float* l, float* r, int n)
    {
        const bool headIdle = cur.mode == Mode::live && headXf >= 1.0f && ! hasPending;
        const bool gates = engaged[(size_t) Pad::cut] || engaged[(size_t) Pad::cut8] || engaged[(size_t) Pad::cut16] || gateGain < 1.0f;
        if (headIdle && ! gates)
            return;
        const int64_t reach = ringL.size() - (int64_t) (0.25 * sr);
        for (int i = 0; i < n; ++i)
        {
            const int64_t t = clock + i;
            if (! headIdle)
            {
                if (hasPending && t >= pending.start)
                    switchHead (pending);
                const float xl = l[i], xr = r[i];
                float cr = xr;
                float cl = headRender (cur, t, xl, xr, cr);
                if (headXf < 1.0f)
                {
                    float pr = xr;
                    const float pl = headRender (prev, t, xl, xr, pr);
                    headXf = std::min (1.0f, headXf + headXfStep);
                    cl = pl + (cl - pl) * headXf;
                    cr = pr + (cr - pr) * headXf;
                }
                l[i] = cl;
                r[i] = cr;
                // half and rev run out of the ring: start again from now
                if ((cur.mode == Mode::half || cur.mode == Mode::rev) && cur.started && (double) t - cur.pos > (double) reach)
                {
                    Head h = cur;
                    h.start = t + 1;
                    h.started = false;
                    switchHead (h);
                }
            }
            if (gates)
            {
                float target = engaged[(size_t) Pad::cut] ? 0.0f : 1.0f;
                if (engaged[(size_t) Pad::cut8] || engaged[(size_t) Pad::cut16])
                {
                    const double beat = beatAt (t);
                    if (engaged[(size_t) Pad::cut8] && beat * 2.0 - std::floor (beat * 2.0) >= 0.5)
                        target = 0.0f;
                    if (engaged[(size_t) Pad::cut16] && beat * 4.0 - std::floor (beat * 4.0) >= 0.5)
                        target = 0.0f;
                }
                gateGain = gateGain < target ? std::min (target, gateGain + gateStep) : std::max (target, gateGain - gateStep);
                l[i] *= gateGain;
                r[i] *= gateGain;
            }
        }
    }

    void padFiltersRun (float* l, float* r, int n)
    {
        if (! padLp.on && ! padHp.on)
            return;
        const float fpb = (float) framesPerBeat(), back = (float) (1.0 / (0.05 * sr)), mixStep = (float) (1.0 / (0.005 * sr));
        for (auto* pf : { &padLp, &padHp })
        {
            if (! pf->on)
                continue;
            const bool lp = pf == &padLp;
            for (int i = 0; i < n; ++i)
            {
                const int64_t t = clock + i;
                if (pf->held)
                {
                    pf->pos = std::min (1.0f, (float) (t - pf->pressed) / fpb);
                    pf->mix = std::min (1.0f, pf->mix + mixStep);
                }
                else if (pf->pos > 0.0f)
                    pf->pos = std::max (0.0f, pf->pos - back);
                else
                    pf->mix = std::max (0.0f, pf->mix - mixStep);
                const double fc = lp ? 20000.0 * std::pow (250.0 / 20000.0, (double) pf->pos) : 20.0 * std::pow (4000.0 / 20.0, (double) pf->pos);
                const float g = (float) std::tan (pi * std::min (fc, 0.45 * sr) / sr);
                for (int c = 0; c < 2; ++c)
                {
                    float* io = c == 0 ? l : r;
                    float lo = 0, bp = 0, hi = 0;
                    pf->svf.run (c, io[i], g, 1.3f, lo, bp, hi);
                    const float y = lp ? lo : hi;
                    io[i] += (y - io[i]) * pf->mix;
                }
            }
            if (! pf->held && pf->pos <= 0.0f && pf->mix <= 0.0f)
                pf->on = false;
        }
    }

    // (0.6.3) the filter strip: its place glides to where the strip is held (the centre when let go) over at most 20 ms;
    // left of the centre the low-pass, right of it the high-pass, each faded in and out over 5 ms
    void stripFilterRun (float* l, float* r, int n)
    {
        auto& f = stripFilter;
        if (! f.on)
            return;
        const float target = want.filterHeld ? std::clamp (std::isfinite (want.filterPos) ? want.filterPos : 0.0f, -1.0f, 1.0f) : 0.0f;
        const float glide = (float) (1.0 / (0.02 * sr)), mixStep = (float) (1.0 / (0.005 * sr));
        float lastA = -1.0f, lastB = -1.0f, gl = 0.0f, gh = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            f.pos = f.pos < target ? std::min (target, f.pos + glide) : std::max (target, f.pos - glide);
            const float a = std::max (0.0f, -f.pos), b = std::max (0.0f, f.pos);
            f.lpMix = a > 0.0f ? std::min (1.0f, f.lpMix + mixStep) : std::max (0.0f, f.lpMix - mixStep);
            f.hpMix = b > 0.0f ? std::min (1.0f, f.hpMix + mixStep) : std::max (0.0f, f.hpMix - mixStep);
            if (a != lastA)
            {
                const double fl = 20000.0 * std::pow (250.0 / 20000.0, (double) a);
                gl = (float) std::tan (pi * std::min (fl, 0.45 * sr) / sr);
                lastA = a;
            }
            if (b != lastB)
            {
                const double fh = 20.0 * std::pow (4000.0 / 20.0, (double) b);
                gh = (float) std::tan (pi * std::min (fh, 0.45 * sr) / sr);
                lastB = b;
            }
            for (int c = 0; c < 2; ++c)
            {
                float* io = c == 0 ? l : r;
                float lo = 0, bp = 0, hi = 0;
                f.lp.run (c, io[i], gl, 1.3f, lo, bp, hi);
                io[i] += (lo - io[i]) * f.lpMix;
                f.hp.run (c, io[i], gh, 1.3f, lo, bp, hi);
                io[i] += (hi - io[i]) * f.hpMix;
            }
        }
        if (! want.filterHeld && f.pos == 0.0f && f.lpMix <= 0.0f && f.hpMix <= 0.0f)
            f = {};
    }

    // --- the block -------------------------------------------------------------------------------------------------

    const std::array<uint8_t, numSlots - 1>& runOrder() const
    {
        static constexpr std::array<uint8_t, numSlots - 1> plain { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
        uint32_t seen = 0;
        for (auto k : want.order)
            if (k < numSlots - 1)
                seen |= 1u << k;
        return seen == (1u << (numSlots - 1)) - 1u ? want.order : plain;
    }

    void chunk (float* l, float* r, int n, int phase)
    {
        for (int i = 0; i < n; ++i)
        {
            l[i] = cleanSample (l[i]);
            r[i] = cleanSample (r[i]);
            if (layout == Build::full)
            {
                ringL.write (clock + i, l[i]);
                ringR.write (clock + i, r[i]);
            }
        }
        padsRun (l, r, n);
        // the slots in their order (0.6.0: the screen drags them; a list that is not every slot once plays the default),
        // the filter at the end when its place says so
        const bool end = run[(size_t) Slot::filter].variant >= 16;
        const bool moving = slotOrderMix < 1.0f || runOrder() != slotOrder;
        float dl[tickFrames], dr[tickFrames];
        if (moving)
        {
            std::memcpy (dl, l, sizeof (float) * (size_t) n);
            std::memcpy (dr, r, sizeof (float) * (size_t) n);
        }
        for (auto k : slotOrder)
            if (! (end && (Slot) k == Slot::filter))
                slot ((Slot) k, l, r, n, phase);
        if (end)
            slot (Slot::filter, l, r, n, phase);
        if (moving)
        {
            const float target = runOrder() != slotOrder ? 0.0f : 1.0f;
            for (int i = 0; i < n; ++i)
            {
                slotOrderMix = slotOrderMix < target ? std::min (target, slotOrderMix + fadeStep) : std::max (target, slotOrderMix - fadeStep);
                l[i] = dl[i] + (l[i] - dl[i]) * slotOrderMix;
                r[i] = dr[i] + (r[i] - dr[i]) * slotOrderMix;
            }
        }
        slot (Slot::all, l, r, n, phase);
        padFiltersRun (l, r, n);
        stripFilterRun (l, r, n);
        for (int i = 0; i < n; ++i)
        {
            l[i] = cleanSample (l[i]);
            r[i] = cleanSample (r[i]);
        }
    }

    void process (float* l, float* r, int n, const Transport& tr)
    {
        if (! ready || l == nullptr || r == nullptr || n <= 0)
            return;
        const NoDenormals noDenormals;
        follow (tr);
        if (numEvents > 0)
        {
            applyPadEvents();
            decide();
        }
        applyStrips (clock);
        // Only scan until the first sound. A silent pre-roll can end halfway
        // through a control tick, immediately before the host restores Crush.
        auto observe = [this] (const float* a, const float* b, int count) {
            if (hadInput) return;
            for (int i = 0; i < count; ++i)
                if (std::abs (a[i]) > 1.e-12f || std::abs (b[i]) > 1.e-12f)
                {
                    hadInput = true;
                    break;
                }
        };
        if (! busy())
        {
            slotOrder = runOrder();  // (0.7.0 sweep: no slot plays, a new order needs no fade)
            slotOrderMix = 1.0f;
            // nothing to compute: the sound as it is, kept for the back and rev pads (drum cell inserts have no pads)
            if (layout == Build::full)
                for (int i = 0; i < n; ++i)
                {
                    ringL.write (clock + i, cleanSample (l[i]));
                    ringR.write (clock + i, cleanSample (r[i]));
                }
            observe (l, r, n);
            clock += n;
            return;
        }
        int done = 0;
        while (done < n)
        {
            const int phase = (int) (clock & (tickFrames - 1));
            const int len = std::min (n - done, tickFrames - phase);
            if (phase == 0 || (! hadInput && wanted[(size_t) Slot::crush] && ! run[(size_t) Slot::crush].running.load (std::memory_order_relaxed)))
                controlTick();
            observe (l + done, r + done, len);
            chunk (l + done, r + done, len, phase);
            clock += len;
            done += len;
        }
    }
};

double filterCutoffHz (FilterType t, float a) { return Rack::Impl::filterCutoff (t, std::clamp (a, 0.0f, 1.0f)); }

Rack::Rack() : impl (std::make_unique<Impl>()) {}
Rack::~Rack() = default;

void Rack::prepare (double sampleRate, int maxBlock, Build build) { impl->prepare (sampleRate, maxBlock, build); }
bool Rack::prepared() const { return impl->ready; }

void Rack::set (const Settings& s)
{
    impl->want = s;
    impl->decide();
}

const Settings& Rack::settings() const { return impl->want; }

void Rack::padDown (Pad p)
{
    auto& m = *impl;
    if (m.layout == Build::full && (int) p < numPads && m.numEvents < (int) m.events.size())
        m.events[(size_t) m.numEvents++] = { p, true };
}

void Rack::padUp (Pad p)
{
    auto& m = *impl;
    if (m.layout == Build::full && (int) p < numPads && m.numEvents < (int) m.events.size())
        m.events[(size_t) m.numEvents++] = { p, false };
}

void Rack::releasePads()
{
    auto& m = *impl;
    m.numEvents = 0;
    for (int k = 0; k < numPads; ++k)
        if (m.engaged[(size_t) k])
        {
            m.engaged[(size_t) k] = false;
            m.release ((Pad) k, m.clock);
        }
    m.lit.store (0, std::memory_order_relaxed);
}

uint32_t Rack::padsLit() const { return impl->lit.load (std::memory_order_relaxed); }

void Rack::process (float* left, float* right, int frames, const Transport& t) { impl->process (left, right, frames, t); }

void Rack::reset()
{
    auto& m = *impl;
    m.numEvents = 0;
    m.resetPads (false);
}

void Rack::silenceTails()
{
    auto& m = *impl;
    m.numEvents = 0;
    m.resetPads (false);
    m.resetOwnAll();
    m.throwHeld = false;
    m.throwTail = false;
    m.echoSend = 0.0f;
    m.echoPeak = 0.0f;
    m.awTailSilenced = true;
}

bool Rack::slotRunning (Slot s) const { return impl->run[(size_t) s].running.load (std::memory_order_relaxed); }
bool Rack::idle() const { return ! impl->busy(); }
} // namespace flipper::fx
