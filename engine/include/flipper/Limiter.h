// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The safety limiter (0.6.1): the very last thing before the volume, after the rack and its master slot, always
// running, whether the rack (or its master tile) is on or not. It keeps what leaves the plugin at or under -0.3 dBFS.
//
//   protect  transparent: nothing changes until a peak would pass the ceiling (the sound stays the input, bit for bit);
//            then the gain drops at once, on that very sample, and comes back smoothly (80 ms), a hard ceiling after it
//   machine  a character compressor-limiter in front of the same ceiling: a fast attack (0.5 ms), a short release
//            (60 ms) and a soft knee 6 dB under the ceiling (4:1), then a soft saturation into the ceiling, so a master
//            pushed hard (its input) squashes musically. Under the knee (about -9 dBFS) the sound is the input, bit for bit
//   off      the limiter does nothing (0.6.0's sound)
//
// No lookahead and no latency: an instrument played live must not answer later. Both channels get the same gain
// (stereo-linked). Every frame's result depends only on the frames before it, so any block size gives the same bits.
// A sample that is not a number (NaN, Inf) leaves as silence in protect and machine.
//
// The ceiling under a volume above 0 dB: the plugin's volume comes after the limiter, so the limiter's ceiling is
// -0.3 dBFS minus the volume's gain over 0 dB (post > 1 lowers it); what leaves after the volume stays under -0.3 dBFS.
//
// Threads: prepare and reset where it is not processing; frame, process and takeLowestGain on the audio thread (no
// allocation, no locks).
#pragma once

#include <cstdint>

namespace flipper::fx
{
enum class LimitMode : uint8_t { protect, machine, off };  // the parameter's order (limit_mode)
constexpr int numLimitModes = 3;

class Limiter
{
public:
    static constexpr float ceilingDb = -0.3f;
    static float ceiling();  // -0.3 dBFS as a gain (0.966)

    void prepare (double sampleRate);  // the time constants for this rate; starts afresh
    void reset();                      // gain back to 1, no level held

    // another mode starts at rest (0.6.1 review: off froze the gain, so a mode coming back ducked the sound with the old
    // catch; protect to machine jumped from one gain to the other)
    void setMode (LimitMode m)
    {
        if (m != mode)
        {
            mode = m;
            reset();
        }
    }
    LimitMode getMode() const { return mode; }

    // one stereo frame in place; post = the gain that follows the limiter (the volume): above 1 it lowers the ceiling
    void frame (float& left, float& right, float post = 1.0f);
    // a run of frames in place; post may be null (1 for every frame)
    void process (float* left, float* right, int frames, const float* post = nullptr);

    // the lowest gain the limiter applied since the last call (1 = it did nothing), for the meter
    float takeLowestGain();
    float gainNow() const { return gain; }
    // (0.7.4) at rest: silence in leaves it as it is and comes out as silence (both modes)
    bool atRest() const { return gain == 1.0f && env == 0.0f; }

private:
    LimitMode mode = LimitMode::protect;
    double rate = 48000.0;
    float releaseCoef = 0.0f;                    // protect's release
    float attackCoef = 0.0f, envReleaseCoef = 0.0f;  // machine's detector
    float gain = 1.0f;   // protect: the gain now; machine: the compressor's gain now
    float env = 0.0f;    // machine: the detector's level
    float lowest = 1.0f;
};
} // namespace flipper::fx
