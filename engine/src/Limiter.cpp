// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The safety limiter (0.6.1, Limiter.h): protect, machine, off.
#include "flipper/Limiter.h"

#include <algorithm>
#include <cmath>

namespace flipper::fx
{
namespace
{
constexpr float ceilingGain = 0.96605087898981f;  // 10^(-0.3 / 20)
// protect: the gain comes back with an 80 ms time constant, aimed a little past 1 and stopped there, so it gets back to
// 1 exactly (a quarter of a second after a deep catch) and the sound after a peak is the input bit for bit once more
constexpr double protectRelease = 0.080;
constexpr float releaseAim = 1.05f;
// machine: the detector, the knee (6 dB wide, its middle 6 dB under the ceiling), the ratio, where the saturation starts
constexpr double machineAttack = 0.0005, machineRelease = 0.060;
constexpr float kneeMiddleDb = -6.0f, kneeWidthDb = 6.0f, ratio = 4.0f;
constexpr float kneeLowGain = 0.35481339f;  // 10^((-6 - 3) / 20): under it the compressor does nothing
constexpr float saturateFrom = 0.6f;        // of the ceiling: the soft saturation's start

float coefFor (double seconds, double rate) { return (float) (1.0 - std::exp (-1.0 / std::max (1.0, seconds * rate))); }

// the soft saturation into the ceiling: the input under a of it, then a tanh curve that never reaches c
float saturate (float x, float a, float c)
{
    const float m = std::abs (x);
    if (m <= a)
        return x;
    const float y = a + (c - a) * std::tanh ((m - a) / (c - a));
    return std::copysign (y, x);
}
} // namespace

float Limiter::ceiling() { return ceilingGain; }

void Limiter::prepare (double sampleRate)
{
    rate = sampleRate > 0.0 && std::isfinite (sampleRate) ? sampleRate : 48000.0;
    releaseCoef = coefFor (protectRelease, rate);
    attackCoef = coefFor (machineAttack, rate);
    envReleaseCoef = coefFor (machineRelease, rate);
    reset();
}

void Limiter::reset()
{
    gain = 1.0f;
    env = 0.0f;
    lowest = 1.0f;
}

float Limiter::takeLowestGain()
{
    const float g = lowest;
    lowest = 1.0f;
    return g;
}

void Limiter::frame (float& left, float& right, float post)
{
    if (mode == LimitMode::off)
        return;
    if (! std::isfinite (left))
        left = 0.0f;
    if (! std::isfinite (right))
        right = 0.0f;
    // the volume after it: above 0 dB the ceiling comes down by as much, so the output after the volume stays under it
    const float c = std::isfinite (post) && post > 1.0f ? ceilingGain / post : ceilingGain;
    const float peak = std::max (std::abs (left), std::abs (right));

    if (mode == LimitMode::protect)
    {
        const float want = peak > c ? c / peak : 1.0f;
        if (want < gain)
            gain = want;  // at once, on this sample (no lookahead: no latency)
        else if (gain < 1.0f)
            gain = std::min (want, gain + (releaseAim - gain) * releaseCoef);
        if (gain < 1.0f)
        {
            left *= gain;
            right *= gain;
        }
        lowest = std::min (lowest, gain);
    }
    else
    {
        // the detector: a fast attack, a short release (stereo-linked: the louder channel)
        env += (peak - env) * (peak > env ? attackCoef : envReleaseCoef);
        if (env < 1.0e-12f)
            env = 0.0f;
        float g = 1.0f;
        if (env > c * kneeLowGain)
        {
            const float x = 20.0f * std::log10 (env / c);  // dB from the ceiling
            const float over = x - kneeMiddleDb;
            float reduce;  // dB, <= 0
            if (over <= kneeWidthDb * 0.5f)
            {
                const float k = over + kneeWidthDb * 0.5f;
                reduce = (1.0f / ratio - 1.0f) * k * k / (2.0f * kneeWidthDb);
            }
            else
                reduce = (1.0f / ratio - 1.0f) * over;
            g = std::pow (10.0f, reduce / 20.0f);
        }
        gain = g;
        if (g < 1.0f)
        {
            left *= g;
            right *= g;
        }
        // the squash: what still comes through hot is rounded into the ceiling
        const float a = saturateFrom * c, before = std::max (std::abs (left), std::abs (right));
        if (before > a)
        {
            left = saturate (left, a, c);
            right = saturate (right, a, c);
            const float after = std::max (std::abs (left), std::abs (right));
            g *= after / before;
        }
        lowest = std::min (lowest, g);
    }
    // the hard ceiling: nothing passes it (rounding included)
    left = std::clamp (left, -c, c);
    right = std::clamp (right, -c, c);
}

void Limiter::process (float* left, float* right, int frames, const float* post)
{
    for (int i = 0; i < frames; ++i)
        frame (left[i], right[i], post != nullptr ? post[i] : 1.0f);
}
} // namespace flipper::fx
