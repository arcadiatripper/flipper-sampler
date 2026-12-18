// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Offline pad renders: the sample-exact port of proto/flipper/voice.render (the reference the C++ voice is
// checked against) and the pieces the baker uses (stretch a pad's region, the drum switch's slice-by-slice
// stretch with the attack kept).
#pragma once

#include "Pad.h"
#include "Slicer.h"
#include "Stretch.h"

namespace flipper::render
{
// envelope like voice.adsr: attack from 0, decay to sustain while held for nHold samples, then release to 0
std::vector<double> adsr (int64_t nHold, double sr, const PadParams&);

// A pad usually starts on a hit and phase-vocoder stretching blurs it: play the first `seconds` of `dry` as it
// is, then crossfade (equal power, 5 ms) into `wet`.
void keepAttack (const Audio& dry, Audio& wet, double seconds, double fade = 0.005);
// the kept attack sits at the pad's key: its first few ms repitched like an old sampler
Audio attackAtKey (const Audio& seg, double semitones, double keepSeconds);

constexpr double drumKeepAttack = 0.012;

// voice.render: one note of a pad on `sample`, held for holdSeconds (< 0 = to the end of the slice), released.
struct Note
{
    int64_t start = 0, end = -1;  // -1 = end of sample
    PadParams pad;
    SampleInfo info;
    double hostBpm = 0.0;
    double transpose = 0.0;       // keys mode
    stretch::Backend backend = stretch::Backend::signalsmith;
    double keepAttack = 0.0;      // stretch path: seconds of the original attack kept (0 = off)
    bool noShortcut = true;       // the Python model has no tape-ratio shortcut
};
Audio note (const Audio& sample, const Note&, double holdSeconds = -1.0);

// The stretched body of a region (no envelope): what a baked pad plays. hitsInRegion = transient starts
// relative to the region (used when drums is on). loop = the region repeats, so the stretch sees the wrap
// and the result loops without a seam.
struct Body
{
    double speed = 1.0, semitones = 0.0;
    bool reverse = false, loop = false, drums = false;
    stretch::Backend backend = stretch::Backend::rubberband;
    double context = 0.25;  // seconds of the source around a one-shot region the stretcher hears (0 = the region alone)
};
Audio body (const Audio& sample, int64_t start, int64_t end, const Body&, const std::vector<int64_t>& hitsInRegion,
            const std::atomic<bool>* cancel = nullptr);

// render_round2.by_slices: chop at the hits and stretch each slice on its own (Signalsmith, attack kept at the
// key, 1 ms attack and 8 ms release per slice), each placed on the new grid. Output length round(n / speed).
Audio bySlices (const Audio& seg, double speed, double semitones, const std::vector<int64_t>& hits, bool wrap,
                const std::atomic<bool>* cancel = nullptr);
} // namespace flipper::render
