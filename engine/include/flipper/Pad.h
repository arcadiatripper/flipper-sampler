// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// What a note does with time and pitch (port of proto/flipper/voice.py, class Pad). The engine, key, speed, sync,
// mono / poly and how a slice plays (hold / trigger) belong to the whole sample (as in a DJ sampler); a slice adds
// its own tune on top, and keys mode adds the note's distance from the base note. Two engines:
//   classic  the old sampler way, no time-stretch: one rate, so pitch and length move together. Key sets the
//            rate and the display shows the tempo it lands on (120 BPM at -5 -> 89.9 BPM). There is no sync:
//            matching the host tempo is a one-time action that sets the key (classicKeyFor), so the key knob
//            always works. A slice's tune and a keys-mode note move the rate further, as on an old sampler.
//   stretch  Key (semitones + cents) and Speed are independent. With sync on, Speed follows host / source BPM.
//            A slice's tune and a keys-mode note change the pitch only.
// A one-shot sample has no tempo, so it never syncs. The original sample is never changed.
#pragma once

#include "Machine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace flipper
{
enum class Mode : uint8_t { stretch, classic, grain };

struct GrainSettings
{
    double position = 0.35; // relative to the individual slice, after reverse
    double sizeMs = 96;
    double density = 0.5;
    double rateHz = 0.15;
    double depth = 0; // position excursion in slice units, zero preserves static playback
};
// one-shot ignores note-off (a trigger-mode slice); hold plays while held; loop repeats while held (engine only)
enum class Play : uint8_t { oneShot, hold, loop };

// One playable region of the sample (a slice; "pad" in the engine). The plugin sets tune (with cents), reverse,
// attack, release and level per slice; decay and sustain stay at their defaults (they serve the reference model).
struct PadParams
{
    double tune = 0.0;  // semitones, on top of the sample's key
    double fine = 0.0;  // cents
    bool reverse = false;
    Play play = Play::oneShot;
    double attack = 0.002, decay = 0.0, sustain = 1.0, release = 0.03;  // seconds; sustain 0..1
    double gain = 1.0;   // linear
    int scratch = -1;    // scratch mode (0.5.0 step 7): this pad's pattern (scratch::Shape), -1 = the record row's pick
    float filter = 0.0f; // per-slice 1-knob DJ filter (-1 LP .. 0 open/bypass .. +1 HP)

    double semitones() const { return tune + fine / 100.0; }
    // plays the sample exactly as the whole sample does (it can share the range's bake)
    bool plain() const { return tune == 0.0 && fine == 0.0 && ! reverse && play != Play::loop; }
};

struct SampleInfo
{
    double bpm = 0.0;    // source tempo, 0 = unknown
    bool loop = true;    // false = one-shot: no tempo shown, no sync
    bool drums = false;  // stretch by slices with the attack kept (stretch engine)
    // how every pad plays the sample
    Mode mode = Mode::stretch;
    double key = 0.0;    // semitones
    double cents = 0.0;
    double speed = 1.0;  // stretch engine with sync off: 0.5 = half as fast
    bool sync = true;    // stretch engine: speed follows the host tempo
    bool poly = false;   // mono: a new note cuts every sound (5 ms fade); poly: notes overlap
    GrainSettings grain;
    machine::Settings machine;  // the repitch engine: clean, or an old machine's way (Machine.h)

    double semitones() const { return key + cents / 100.0; }
};

struct Resolved
{
    enum class Path : uint8_t { repitch, stretch, grain };
    Path path = Path::repitch;
    double ratio = 1.0;  // playback speed against the source (2 = twice as fast)
    double semis = 0.0;  // the pitch change it makes
    bool synced = false;
};

constexpr double minRatio = 0.125, maxRatio = 8.0;
constexpr double maxSemitones = 48.0;  // stretch engine

// transpose: semitones a keys-mode note adds on top of the pad (0 in pads mode)
inline Resolved resolve (const PadParams& p, const SampleInfo& s, double hostBpm, double transpose = 0.0, bool melody = false)
{
    Resolved r;
    r.synced = s.sync && s.loop && s.bpm > 0.0 && hostBpm > 0.0;
    // a ratio within a millionth of 1 is 1 (a host at 89.9999999 BPM, a speed knob stored as 0.99999994): the pad
    // plays the sample untouched instead of going through the stretcher (drift: 29 frames in 10 minutes at 48 kHz)
    auto clampRatio = [] (double v) {
        if (! std::isfinite (v) || std::fabs (v - 1.0) < 1e-6)
            return 1.0;
        return std::fmin (maxRatio, std::fmax (minRatio, v));
    };
    const double own = p.semitones() + transpose;  // the pad and the note
    if (s.mode == Mode::grain)
    {
        r.path = Resolved::Path::grain;
        r.synced = false;
        r.semis = std::clamp (s.semitones() + own, -maxSemitones, maxSemitones);
        if (! std::isfinite (r.semis)) r.semis = 0;
        return r;
    }
    if (s.mode == Mode::classic)
    {
        r.synced = false;  // the key knob always sets the rate
        const double base = std::pow (2.0, s.semitones() / 12.0);
        const double rate = own == 0.0 ? base : base * std::pow (2.0, own / 12.0);
        const double melodyLimit = std::exp2 (maxSemitones / 12.0);
        r.ratio = melody && std::isfinite (rate) && (rate > maxRatio || rate < minRatio)
                    ? std::clamp (rate, 1.0 / melodyLimit, melodyLimit) : clampRatio (rate);
        r.semis = 12.0 * std::log2 (r.ratio);
        r.path = Resolved::Path::repitch;
        return r;
    }
    r.ratio = clampRatio (r.synced ? hostBpm / s.bpm : s.speed);
    const double semis = s.semitones() + own;
    r.semis = std::isfinite (semis) ? std::fmin (maxSemitones, std::fmax (-maxSemitones, semis)) : 0.0;
    const bool plain = r.ratio == 1.0 && r.semis == 0.0;
    // tape ratio: speed and key move together exactly like tape, so there is nothing to stretch (within 0.1 cent).
    // Not with the drum switch on: there 레네 preferred slices with the attack kept (round 2, D1 and D2).
    const bool tape = ! s.drums && std::abs (12.0 * std::log2 (r.ratio) - r.semis) < 0.001;
    r.path = plain || tape ? Resolved::Path::repitch : Resolved::Path::stretch;
    return r;
}

// the tempo a pad plays at, 0 for a one-shot or an unknown tempo
inline double resultBpm (const SampleInfo& s, const Resolved& r) { return s.loop && s.bpm > 0 ? s.bpm * r.ratio : 0.0; }

// classic engine: the tempo a loop lands on after a key change (one octave down halves it)
inline double classicBpm (double sourceBpm, double semitones) { return sourceBpm * std::pow (2.0, semitones / 12.0); }

// classic engine, the other way: the key that lands a loop on target BPM, as semitones (nearest step) and cents
// in -50..+50 (120 -> 90 BPM is -5 st +2 ct)
inline std::pair<int, int> classicKeyFor (double sourceBpm, double targetBpm)
{
    const double total = 12.0 * std::log2 (targetBpm / sourceBpm);
    const int semis = (int) std::nearbyint (total);
    return { semis, (int) std::nearbyint ((total - semis) * 100.0) };
}
} // namespace flipper
