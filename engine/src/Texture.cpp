// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include <flipper/Texture.h>
#include "Medium.h"
#include <flipper/Fft.h>
#include <array>
#include <numbers>

namespace flipper
{
namespace
{
constexpr double pi = std::numbers::pi;
struct Random
{
    uint32_t state = 0x82f83a57;
    double next()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state / 4294967296.0;
    }
};

// Seed the surface from the working sample. Every play of a printed slice
// then carries the same marks, including reverse and pitched playback.
bool imprint (Audio& a, bool tape, int depth, const std::function<bool()>& stop)
{
    uint32_t seed = 0x82f83a57;
    double power = 0;
    for (int64_t i = 0; i < a.frames(); ++i)
    {
        if (i % 16384 == 0 && stop && stop()) return false;
        double level = 0;
        for (auto& ch : a.data) level = std::max (level, std::abs ((double) ch[(size_t) i]));
        power += level * level;
        if (i % 113 == 0)
            seed = (seed * 16777619u ^ (uint32_t) (std::min (level, 1024.0) * 1048576.0)) | 1u;
    }
    Medium head;
    head.prepare (a.sampleRate, seed);
    const float reference = (float) std::min (0.20, std::sqrt (power / (double) a.frames()));
    const float strength = std::array { 0.34f, 0.65f, 1.0f }[(size_t) depth];
    for (int64_t i = 0; i < a.frames(); ++i)
    {
        if (i % 16384 == 0 && stop && stop()) return false;
        float l = a.channel (0)[i], r = a.channel (1)[i];
        head.run (l, r, tape, strength, reference);
        if (a.channels() == 1)
            a.channel (0)[i] = (l + r) * 0.5f;
        else
            a.channel (0)[i] = l, a.channel (1)[i] = r;
    }
    return true;
}

// Original spectral degradation effect. Quantise the joint magnitude, retaining the stereo
// phase relationship. A moving masking threshold leaves little islands of treble.
// Sine analysis/synthesis windows at half hops add to unity, including the two ends.
bool spectral (Audio& a, int depth, bool delta, const std::function<bool()>& stop)
{
    const int n = a.sampleRate > 96000 ? 4096 : a.sampleRate > 50000 ? 2048 : 1024;
    const int hop = n / 2;
    fft::Plan plan ((size_t) n);
    std::vector<double> window ((size_t) n);
    for (int j = 0; j < n; ++j) window[(size_t) j] = std::sin (pi * (j + 0.5) / n);
    std::vector<std::vector<fft::cplx>> bins ((size_t) a.channels(), std::vector<fft::cplx> ((size_t) n));
    std::vector<double> mag ((size_t) hop + 1);
    Audio tail (a.channels(), hop);
    Random rng;
    const auto strength = std::array { 0.009, 0.034, 0.095 }[(size_t) depth];
    const auto ceiling = std::array { 15700., 10600., 6700. }[(size_t) depth];
    for (int64_t base = -hop; base < a.frames(); base += hop)
    {
        if (stop && stop()) return false;
        for (int c = 0; c < a.channels(); ++c)
        {
            auto& b = bins[(size_t) c];
            for (int j = 0; j < n; ++j)
                b[(size_t) j] = base + j >= 0 && base + j < a.frames() ? a.channel (c)[base + j] * window[(size_t) j] : 0;
            plan.forward (b.data());
        }
        double energy = 0;
        for (size_t k = 0; k < mag.size(); ++k)
        {
            mag[k] = std::sqrt (std::max (std::norm (bins.front()[k]), std::norm (bins.back()[k])));
            energy += mag[k] * mag[k];
        }
        const double floor = strength * std::sqrt (energy);
        for (size_t k = 0; k < mag.size(); ++k)
        {
            const double hz = (double) k * a.sampleRate / n;
            const double q = floor * (0.09 + 1.65 * hz / (hz + 2700)) * (0.52 + rng.next());
            double scale = 0;
            if (hz < ceiling && q > 0 && mag[k] > 0.62 * q)
                scale = std::round (mag[k] / q) * q / mag[k];
            for (auto& b : bins)
            {
                b[k] *= scale;
                if (k > 0 && k < (size_t) hop) b[(size_t) n - k] = std::conj (b[k]);
            }
        }
        for (int c = 0; c < a.channels(); ++c)
        {
            auto& b = bins[(size_t) c];
            plan.inverse (b.data());
            for (int j = 0; j < hop; ++j)
            {
                if (base >= 0 && base + j < a.frames())
                {
                    auto& x = a.channel (c)[base + j];
                    const float y = tail.channel (c)[j] + (float) (b[(size_t) j].real() * window[(size_t) j] / n);
                    x = delta ? x - y : y;
                }
                tail.channel (c)[j] = (float) (b[(size_t) (hop + j)].real() * window[(size_t) (hop + j)] / n);
            }
        }
    }
    return true;
}
}

bool printTexture (Audio& a, Texture kind, int depth, const std::function<bool()>& cancelled)
{
    if (a.empty() || a.channels() > 2 || ! std::isfinite (a.sampleRate) || a.sampleRate < 1 || a.sampleRate > 768000
        || depth < 0 || depth > 2) return false;
    if (kind == Texture::vinyl || kind == Texture::cassette)
        return imprint (a, kind == Texture::cassette, depth, cancelled);
    return spectral (a, depth, kind == Texture::delta, cancelled);
}
}
