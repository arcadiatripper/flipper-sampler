// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#pragma once

#include "flipper/Pad.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace flipper::grain
{
struct State
{
    struct Particle
    {
        double read = 0, step = 1;
        int age = 0, length = 0;
    };
    std::array<Particle, 10> grains {};
    uint32_t seed = 0x4917a2cdu;
    int untilNext = 0;
    double scanPhase = 0; // turns, retriggered per voice
};

// Local positions are always forward, in the recording's frames. The reader
// owns direction, interpolation and every boundary check. The sink requests
// one stereo pair at a time on the host (clean) or the machine's DAC clock.
template <class Sample, class Emit>
void render (State& r, const GrainSettings& knobs, double semis, double& positionNow,
             double last, double sampleRate, double samplesPerTick, Sample sample, Emit emit)
{
    const double rate = std::exp2 (semis / 12.0) * samplesPerTick;
    const auto safe = [] (double v, double lo, double hi) { return std::isfinite (v) ? std::clamp (v, lo, hi) : lo; };
    const double size = safe (knobs.sizeMs, 12, 320) * 0.001 * sampleRate;
    const double overlap = 2.35 + 5.0 * safe (knobs.density, 0, 1);
    const double anchor = safe (knobs.position, 0, 1);
    const double depth = safe (knobs.depth, 0, 1);
    // Clip the endpoints, not the oscillator. No dwell at a trim boundary.
    const double lo = std::max (0.0, anchor - depth), hi = std::min (1.0, anchor + depth);
    const double phaseStep = safe (knobs.rateHz, 0.01, 10) / sampleRate;
    if (depth == 0) positionNow = last * anchor;
    const auto random = [&] {
        r.seed ^= r.seed << 13;
        r.seed ^= r.seed >> 17;
        r.seed ^= r.seed << 5;
        return (double) r.seed / 2147483648.0 - 1.0;
    };
    // Tap offsets depend only on a particle's launch speed. Keep this scratch
    // local to Grain so other renderers and drum voices do not grow.
    struct Kernel { int taps; double offsets[16]; };
    Kernel kernels[std::tuple_size_v<decltype (r.grains)>];
    const auto prepareKernel = [&] (const State::Particle& p) {
        auto& kernel = kernels[&p - r.grains.data()];
        const int taps = std::clamp ((int) std::ceil (p.step - 0.01), 1, 16);
        kernel.taps = taps;
        if (taps > 1)
            for (int k = 0; k < taps; ++k)
                kernel.offsets[k] = (k - 0.5 * (taps - 1)) * p.step / taps;
    };
    for (const auto& p : r.grains)
        if (p.age < p.length) prepareKernel (p);
    const auto launch = [&] (bool prime) {
        // Only newborn grains follow the sine. Live windows keep their read speed.
        if (depth > 0)
            positionNow = last * (lo + (hi - lo) * (0.5 + 0.5 * std::sin (2 * std::numbers::pi * r.scanPhase)));
        const double step = rate * (1 + 0.0018 * random());
        const double duration = std::min (size * (1 + 0.075 * random()), 0.86 * last / step);
        const int length = std::max (8, (int) std::round (duration));
        const double extent = std::min (last, (length - 1) * step);
        const double center = positionNow + random() * std::min (0.25 * last, 0.34 * size);
        const double start = std::clamp (center - 0.5 * extent, 0.0, last - extent);
        for (auto& p : r.grains)
            if (p.age >= p.length)
            {
                const int age = prime ? length / 2 : 0;
                p = { start + age * step, step, age, length };
                prepareKernel (p);
                break;
            }
        return std::max (1, (int) std::round (length * (1 + 0.08 * random()) / overlap));
    };
    if (r.grains[0].length == 0) launch (true);
    emit ([&] (int64_t, double& resultL, double& resultR) {
        if (r.untilNext <= 0) r.untilNext = launch (false);
        --r.untilNext;
        r.scanPhase += phaseStep;
        if (r.scanPhase >= 1.0) r.scanPhase -= 1.0;
        double l = 0, h = 0, sum = 0;
        for (auto& p : r.grains)
        {
            if (p.age >= p.length) continue;
            const double phase = (double) p.age / (p.length - 1);
            const double bell = 4 * phase * (1 - phase);
            const double weight = bell * bell;
            // Bounded box integration at high keys. Every tap stays in this
            // slice, even when a marker is edited or the slice is reversed.
            const auto& kernel = kernels[&p - r.grains.data()];
            const auto accumulate = [&] (double position, double scale) {
                const double at = std::clamp (position, 0.0, last);
                sample (at, scale, l, h);
            };
            if (kernel.taps == 1)
                accumulate (p.read, weight);
            else
            {
                const double scale = weight / kernel.taps;
                for (int k = 0; k < kernel.taps; ++k)
                    accumulate (p.read + kernel.offsets[k], scale);
            }
            sum += weight * weight;
            p.read += p.step;
            ++p.age;
        }
        const double norm = 0.82 / std::sqrt (std::max (0.42, sum));
        resultL = l * norm;
        resultR = h * norm;
    });
}

// A half-open slice uses the same rounding at both sides of a shared marker.
// No artificial one-frame extension into a neighbouring pad at low store rates.
struct Slice
{
    int64_t first, length;
    bool reverse;

    static Slice mapped (const machine::Copy& copy, int64_t start, int64_t frames, bool backwards)
    {
        const auto bound = [&] (int64_t i) {
            return std::clamp<int64_t> (std::llround ((double) i * copy.scale), 0, copy.kept.frames());
        };
        const auto lo = bound (start);
        return { lo, bound (start + frames) - lo, backwards };
    }

    int64_t index (int64_t i) const { return first + (reverse ? length - 1 - i : i); }
};

// Reuse the recorded data (including BRR decoding and ADC pre-emphasis).
// Apply drive at playback so automating it never rebuilds a recording.
template <machine::Kind K>
auto reader (const machine::Copy& copy, Slice slice, double drive)
{
    using namespace machine;
    constexpr bool adc = K == Kind::grey || K == Kind::black;
    const auto& rec = copy.kept.rec;
    const auto& pcm = copy.kept.audio;
    const double gain = driveGain (drive);
    const double level = K == Kind::black ? black::level / 2048.0 : K == Kind::grey ? circuit::greyLevel / 32768.0 : 1.0 / 32768.0;
    const double back = driveBack (drive) * level / (adc ? rec.gain : 1.0);
    const int16_t* table = K == Kind::grey ? grey::stored() : nullptr;
    const auto channel = [&] (int ch) {
        if constexpr (adc) return rec.adc[ch == 1 && ! rec.adc[1].empty() ? 1 : 0].data();
        else return pcm.channel (ch == 1 && pcm.channels() > 1 ? 1 : 0);
    };
    const auto left = channel (0), right = channel (1);
    return [=] (double at, double weight, double& l, double& h) {
        const auto j = (int64_t) at;
        const auto i0 = slice.index (j);
        const double mult = weight * back;
        if constexpr (K == Kind::black)
        {
            l += mult * black::code (left[i0], gain);
            h += mult * black::code (right[i0], gain);
        }
        else
        {
            const auto i1 = slice.index (std::min (j + 1, slice.length - 1));
            const double frac = at - (double) j;
            const auto read = [&] (const auto* x) {
                if constexpr (K == Kind::grey)
                {
                    const auto value = [&] (int64_t i) { return table[grey::sample16 (x[i], gain) + 32768]; };
                    return grey::between (value (i0), value (i1), (int64_t) (frac * 65536));
                }
                else if constexpr (K == Kind::cyan)
                    return cyan::between (cyan::sample16 (x[i0], gain), cyan::sample16 (x[i1], gain), (int64_t) (frac * 2048));
                else
                {
                    const auto iPrev = slice.index (std::max<int64_t> (0, j - 1));
                    const auto iNext = slice.index (std::min (j + 2, slice.length - 1));
                    const auto value = [&] (int64_t i) { return (int) (x[i] * 32768.0f); };
                    return purple::level (gauss::read ((int) (frac * 256), value (iPrev), value (i0), value (i1), value (iNext)), gain);
                }
            };
            l += mult * read (left);
            h += mult * read (right);
        }
    };
}
} // namespace flipper::grain
