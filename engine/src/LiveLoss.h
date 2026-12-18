// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#pragma once
#include <flipper/Fft.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace flipper::fx
{
// Short, stereo-linked version of the print effect. A sine window at half hops;
// output, reference for delta, and the dry mix all refer to the same input frame.
// All storage, including FFT scratch, belongs to prepare(). The clock counts
// samples, not host calls or rack ticks.
class LiveLoss
{
public:
    static size_t frames (double sr) { return sr > 96000 ? 1024 : sr > 50000 ? 512 : 256; }

    explicit LiveLoss (double sr)
        : rate (sr), n (frames (sr)), hop (n / 2), plan (n), window (n), magnitude (hop + 1)
    {
        for (size_t j = 0; j < n; ++j)
            window[j] = std::sin (std::numbers::pi * ((double) j + 0.5) / (double) n);
        for (auto& c : stereo)
        {
            c.dry.resize (n);
            c.in.resize (n);
            c.out.resize (hop);
            c.overlap.resize (hop);
            c.bins.resize (n);
        }
    }

    void reset()
    {
        cursor = 0;
        rng = 0x82f83a57;
        for (auto& c : stereo)
            for (auto* b : { &c.dry, &c.in, &c.out, &c.overlap })
                std::fill (b->begin(), b->end(), 0.0f);
    }

    void next (float& left, float& right, float dryL, float dryR, float depth, float mix, float delta)
    {
        const size_t pos = cursor % hop;
        auto step = [&] (Channel& c, float& x, float dry) {
            const float ref = c.in[cursor], original = c.dry[cursor], wet = c.out[pos];
            c.in[cursor] = x;
            c.dry[cursor] = dry;
            const float result = wet + delta * (ref - wet - wet);
            x = (1.0f - mix) * original + mix * result;
        };
        step (stereo[0], left, dryL);
        step (stereo[1], right, dryR);
        cursor = (cursor + 1) % n;
        if (pos + 1 == hop)
            transform (std::clamp ((double) depth, 0., 1.));
    }

private:
    struct Channel
    {
        std::vector<float> dry, in, out, overlap;
        std::vector<fft::cplx> bins;
    };
    double rate;
    size_t n, hop, cursor = 0;
    fft::Plan plan;
    std::vector<double> window, magnitude;
    std::array<Channel, 2> stereo;
    uint32_t rng = 0x82f83a57;

    void transform (double depth)
    {
        for (auto& c : stereo)
        {
            for (size_t j = 0; j < n; ++j)
                c.bins[j] = c.in[(cursor + j) % n] * window[j];
            plan.forward (c.bins.data());
        }
        double power = 0;
        for (size_t k = 0; k <= hop; ++k)
        {
            const double p = std::max (std::norm (stereo[0].bins[k]), std::norm (stereo[1].bins[k]));
            magnitude[k] = std::sqrt (p);
            power += p;
        }
        // Interpolate the three print strengths at 1/3, 2/3 and full drive.
        auto curve = [depth] (double a, double b, double c, double d) {
            const double x = 3 * depth;
            return x < 1 ? a + (b - a) * x : x < 2 ? b + (c - b) * (x - 1) : c + (d - c) * (x - 2);
        };
        const double threshold = curve (0, 0.009, 0.034, 0.095) * std::sqrt (power);
        const double ceiling = curve (std::max (15700., rate / 2), 15700., 10600., 6700.);
        for (size_t k = 0; k <= hop; ++k)
        {
            const double hz = (double) k * rate / (double) n;
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            const double q = threshold * (0.09 + 1.65 * hz / (hz + 2700)) * (0.52 + rng / 4294967296.0);
            double gain = 0;
            if (hz <= ceiling && magnitude[k] > 0.62 * q)
                gain = q > 0 ? std::round (magnitude[k] / q) * q / magnitude[k] : 1;
            for (auto& c : stereo)
            {
                c.bins[k] *= gain;
                if (k > 0 && k < hop) c.bins[n - k] = std::conj (c.bins[k]);
            }
        }
        for (auto& c : stereo)
        {
            plan.inverse (c.bins.data());
            for (size_t j = 0; j < hop; ++j)
            {
                c.out[j] = c.overlap[j] + (float) (window[j] * c.bins[j].real() / (double) n);
                c.overlap[j] = (float) (window[j + hop] * c.bins[j + hop].real() / (double) n);
            }
        }
    }
};
}
