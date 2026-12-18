// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The engine library has no JUCE in it, so the stretch, chop and tempo code can move to other projects.
// Audio here is planar float: one vector per channel, all the same length.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace flipper
{
struct Audio
{
    std::vector<std::vector<float>> data;  // [channel][frame]
    double sampleRate = 48000.0;

    Audio() = default;
    Audio (int channels, int64_t frames, double rate = 48000.0) : sampleRate (rate) { resize (channels, frames); }

    int channels() const { return (int) data.size(); }
    int64_t frames() const { return data.empty() ? 0 : (int64_t) data[0].size(); }
    bool empty() const { return frames() == 0; }
    void resize (int channels, int64_t frames)
    {
        data.assign ((size_t) std::max (0, channels), std::vector<float> ((size_t) std::max<int64_t> (0, frames), 0.0f));
    }
    float* channel (int c) { return data[(size_t) std::min (c, channels() - 1)].data(); }
    // a mono sample feeds both output channels
    const float* channel (int c) const { return data[(size_t) std::min (c, channels() - 1)].data(); }
};

// NaN / Inf -> 0 and clamp to ±1000: one bad value must not poison a stretcher's state (the mallang lesson).
inline float sanitize (float v)
{
    return std::isfinite (v) ? std::clamp (v, -1000.0f, 1000.0f) : 0.0f;
}

inline void sanitize (Audio& a)
{
    for (auto& ch : a.data)
        for (auto& v : ch)
            v = sanitize (v);
}

// frames [start, end) of every channel, optionally reversed
Audio slice (const Audio& in, int64_t start, int64_t end, bool reverse = false);
} // namespace flipper
