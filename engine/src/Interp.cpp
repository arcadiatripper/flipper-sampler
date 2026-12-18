// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Interp.h"

#include <array>
#include <numbers>
#include <optional>

namespace flipper
{
Audio slice (const Audio& in, int64_t start, int64_t end, bool reverse)
{
    start = std::clamp<int64_t> (start, 0, in.frames());
    end = std::clamp<int64_t> (end, start, in.frames());
    Audio out (in.channels(), end - start, in.sampleRate);
    for (int c = 0; c < in.channels(); ++c)
    {
        const float* src = in.data[(size_t) c].data();
        float* dst = out.data[(size_t) c].data();
        for (int64_t i = 0; i < end - start; ++i)
            dst[i] = reverse ? src[end - 1 - i] : src[start + i];
    }
    return out;
}
} // namespace flipper

namespace flipper::interp
{
namespace
{
double besselI0 (double x)
{
    double sum = 1.0, term = 1.0;
    const double q = 0.25 * x * x;
    for (int k = 1; k < 500; ++k)
    {
        term *= q / ((double) k * (double) k);
        sum += term;
        if (term < sum * 1e-17)
            break;
    }
    return sum;
}

struct KaiserTables
{
    std::array<std::vector<double>, maxHalf + 1> w;
    KaiserTables()
    {
        const double norm = besselI0 (kaiserBeta);
        for (int half = 1; half <= maxHalf; ++half)
        {
            auto& t = w[(size_t) half];
            t.resize ((size_t) (2 * half + 1));
            for (int n = 0; n <= 2 * half; ++n)  // numpy.kaiser (2 * half + 1, beta)
            {
                const double r = (double) (n - half) / (double) half;
                t[(size_t) n] = besselI0 (kaiserBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / norm;
            }
        }
    }
};
} // namespace

double clampRate (double rate)
{
    return std::isfinite (rate) ? std::clamp (rate, 1.0 / 256.0, maxRate) : 1.0;
}

int halfFor (double rate)
{
    const double fc = std::min (1.0, 1.0 / clampRate (rate));
    return std::clamp ((int) std::ceil (sincHalf / fc), sincHalf, maxHalf);
}

const double* kaiser (int half)
{
    static const KaiserTables tables;
    return tables.w[(size_t) std::clamp (half, 1, maxHalf)].data();
}

void sincTaps (double frac, double rate, Taps& taps)
{
    rate = clampRate (rate);
    const double fc = std::min (1.0, 1.0 / rate);
    const int half = halfFor (rate);
    const double* w = kaiser (half);
    taps.half = half;

    // theta_k = pi * fc * (frac - k) for k = -half+1 .. half; sin by rotation, the angle itself directly
    const double step = std::numbers::pi * fc;
    const double first = step * (frac + (double) (half - 1));
    double s = std::sin (first), c = std::cos (first);
    const double cs = std::cos (step), sn = std::sin (step);
    for (int t = 0; t < 2 * half; ++t)
    {
        const int k = t - half + 1;
        const double theta = step * (frac - (double) k);
        const double sinc = std::abs (theta) < 1e-12 ? 1.0 : s / theta;
        const double win = w[half - k] * (1.0 - frac) + w[half - k + 1] * frac;
        taps.h[t] = fc * sinc * win;
        const double s2 = s * cs - c * sn;
        c = c * cs + s * sn;
        s = s2;
    }
}

double read (const float* x, int64_t n, int64_t i, const Taps& taps)
{
    const int64_t first = i - taps.half + 1;
    const int count = 2 * taps.half;
    double acc = 0.0;
    if (first >= 0 && first + count <= n)
    {
        const float* p = x + first;
        for (int t = 0; t < count; ++t)
            acc += taps.h[t] * (double) p[t];
        return acc;
    }
    for (int t = 0; t < count; ++t)
    {
        const int64_t j = first + t;
        if (j >= 0 && j < n)
            acc += taps.h[t] * (double) x[j];
    }
    return acc;
}

double readWrapped (const float* x, int64_t n, int64_t i, const Taps& taps)
{
    if (n <= 0)
        return 0.0;
    const int64_t first = i - taps.half + 1;
    const int count = 2 * taps.half;
    if (first >= 0 && first + count <= n)
        return read (x, n, i, taps);
    double acc = 0.0;
    int64_t j = ((first % n) + n) % n;
    for (int t = 0; t < count; ++t)
    {
        acc += taps.h[t] * (double) x[j];
        if (++j == n)
            j = 0;
    }
    return acc;
}

int64_t repitchLength (int64_t n, double rate)
{
    if (n <= 0)
        return 0;
    return std::max<int64_t> (0, (int64_t) std::floor ((double) (n - 1) / clampRate (rate)) + 1);
}

namespace
{
Audio readAt (const Audio& x, double rate, int64_t nOut)
{
    Audio out (x.channels(), nOut, x.sampleRate);
    Taps taps;
    const int64_t n = x.frames();
    for (int64_t j = 0; j < nOut; ++j)
    {
        const double pos = rate * (double) j;
        const double fl = std::floor (pos);
        sincTaps (pos - fl, rate, taps);
        for (int c = 0; c < x.channels(); ++c)
            out.data[(size_t) c][(size_t) j] = (float) read (x.data[(size_t) c].data(), n, (int64_t) fl, taps);
    }
    return out;
}

// (0.7.0 sweep) sincTaps' kernel above maxRate: the same formula with any half (the window built for it here)
struct WideTaps
{
    int half = 0;
    double fc = 1.0;
    std::vector<double> w, h;
    explicit WideTaps (double rate)
    {
        fc = 1.0 / rate;
        half = (int) std::ceil (sincHalf / fc);
        w.resize ((size_t) (2 * half + 1));
        h.resize ((size_t) (2 * half));
        const double norm = besselI0 (kaiserBeta);
        for (int n = 0; n <= 2 * half; ++n)
        {
            const double r = (double) (n - half) / (double) half;
            w[(size_t) n] = besselI0 (kaiserBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / norm;
        }
    }
    void at (double frac)
    {
        const double step = std::numbers::pi * fc;
        const double first = step * (frac + (double) (half - 1));
        double s = std::sin (first), c = std::cos (first);
        const double cs = std::cos (step), sn = std::sin (step);
        for (int t = 0; t < 2 * half; ++t)
        {
            const int k = t - half + 1;
            const double theta = step * (frac - (double) k);
            const double sinc = std::abs (theta) < 1e-12 ? 1.0 : s / theta;
            const double win = w[(size_t) (half - k)] * (1.0 - frac) + w[(size_t) (half - k + 1)] * frac;
            h[(size_t) t] = fc * sinc * win;
            const double s2 = s * cs - c * sn;
            c = c * cs + s * sn;
            s = s2;
        }
    }
    double read (const float* x, int64_t n, int64_t i, bool wrapped) const
    {
        const int64_t first = i - half + 1;
        const int count = 2 * half;
        double acc = 0.0;
        if (first >= 0 && first + count <= n)
        {
            for (int t = 0; t < count; ++t)
                acc += h[(size_t) t] * (double) x[first + t];
            return acc;
        }
        if (wrapped)
        {
            int64_t j = ((first % n) + n) % n;
            for (int t = 0; t < count; ++t)
            {
                acc += h[(size_t) t] * (double) x[j];
                if (++j == n)
                    j = 0;
            }
            return acc;
        }
        for (int t = 0; t < count; ++t)
            if (const int64_t j = first + t; j >= 0 && j < n)
                acc += h[(size_t) t] * (double) x[j];
        return acc;
    }
};
} // namespace

Audio repitch (const Audio& x, double rate)
{
    rate = clampRate (rate);
    return readAt (x, rate, repitchLength (x.frames(), rate));
}

int64_t readAnyLength (int64_t n, double rate)
{
    if (n <= 0 || ! std::isfinite (rate) || rate <= 0.0)
        return 0;
    return std::max<int64_t> (0, (int64_t) std::floor ((double) (n - 1) / rate) + 1);
}

Audio readAny (const Audio& x, double rate, int64_t nOut, bool wrapped, const std::atomic<bool>* cancel)
{
    rate = std::isfinite (rate) && rate > 0.0 ? rate : 1.0;
    Audio out (x.channels(), std::max<int64_t> (0, nOut), x.sampleRate);
    const int64_t n = x.frames();
    if (n <= 0)
        return out;
    const bool wide = rate > maxRate;
    std::optional<WideTaps> big;
    if (wide)
        big.emplace (rate);
    Taps taps;
    for (int64_t j = 0; j < out.frames(); ++j)
    {
        if ((j & 4095) == 0 && cancel != nullptr && cancel->load (std::memory_order_relaxed))
            break;
        const double pos = rate * (double) j;
        const double fl = std::floor (pos);
        if (wide)
            big->at (pos - fl);
        else
            sincTaps (pos - fl, rate, taps);
        for (int c = 0; c < x.channels(); ++c)
        {
            const float* src = x.data[(size_t) c].data();
            const double v = wide ? big->read (src, n, (int64_t) fl, wrapped)
                                  : (wrapped ? readWrapped (src, n, (int64_t) fl, taps) : read (src, n, (int64_t) fl, taps));
            out.data[(size_t) c][(size_t) j] = (float) v;
        }
    }
    return out;
}

Audio resample (const Audio& x, double newSampleRate)
{
    if (x.empty() || std::abs (newSampleRate - x.sampleRate) < 1e-9 || newSampleRate <= 0)
    {
        Audio copy = x;
        copy.sampleRate = newSampleRate > 0 ? newSampleRate : x.sampleRate;
        return copy;
    }
    const double rate = x.sampleRate / newSampleRate;
    // (0.7.0 sweep) a file far above the engine's rate (768 kHz into 48): the kernel's cutoff follows the ratio past
    // 8x (it stayed at 1 / 8 and the top folded back) and the length is the ratio's (it was 1 / 8's, a silent tail)
    Audio out = rate > maxRate ? readAny (x, rate, readAnyLength (x.frames(), rate)) : readAt (x, rate, repitchLength (x.frames(), rate));
    out.sampleRate = newSampleRate;
    return out;
}
} // namespace flipper::interp
