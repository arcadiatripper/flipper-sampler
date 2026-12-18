// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Chop points (port of proto/flipper/slicer.py): equal slices, and transient slices from log-compressed
// spectral flux with a median-adaptive threshold, a minimum gap, and a refinement to just before each attack.
#pragma once

#include "Audio.h"

#include <functional>
#include <utility>

namespace flipper::slicer
{
constexpr int hop = 256;
constexpr int fftSize = 1024;

std::vector<int64_t> equal (int64_t frames, int count);
std::vector<double> mono (const Audio&);
std::vector<double> novelty (const std::vector<double>& mono, const std::function<bool()>& cancelled = {});  // onset strength per hop

struct Hit
{
    int64_t start = 0;
    double strength = 0.0;  // normalised flux of the peak (0..1); the start-of-sample slice counts as 1
    double margin = 1.0;    // how far the peak rose over the median around it (the start-of-sample slice: 1)
};
// sensitivity 0..1: higher finds quieter hits
std::vector<Hit> transients (const Audio&, double sensitivity = 0.5, double minGap = 0.05);
// same as transients(), reusing precomputed mono + novelty flux (avoids running STFT twice with tempo::estimate)
std::vector<Hit> transientsFrom (const std::vector<double>& mono, double sr, std::vector<double> flux, double sensitivity = 0.5, double minGap = 0.05);
// the margin a peak must clear at a sensitivity (transients keeps the peaks above it)
double marginFor (double sensitivity);
// A sensitivity slider without detecting again: find the hits once at sensitivity 1, then keep the ones whose
// margin clears marginFor (sensitivity). Close to transients (x, sensitivity), not always equal (at a lower
// sensitivity a weak peak no longer takes part in the minimum-gap choice).
std::vector<Hit> atSensitivity (const std::vector<Hit>& allHits, double sensitivity);
std::vector<int64_t> starts (const std::vector<Hit>&);
// the strongest `count` hits, in time order
std::vector<int64_t> strongest (const std::vector<Hit>&, int count);
std::vector<std::pair<int64_t, int64_t>> bounds (std::vector<int64_t> starts, int64_t frames);
// The nearest zero crossing of the channels summed, within `window` frames of pos, on its quieter side (none: pos).
// direction 0: either side (the magnet); -1: at or before pos only (a hit's attack stays whole). No allocation: the
// audio thread's magnet uses it too.
int64_t zeroCrossing (const float* const* channels, int numChannels, int64_t frames, int64_t pos, int64_t window,
                      int direction = 0);
} // namespace flipper::slicer
