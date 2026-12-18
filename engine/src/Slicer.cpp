// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Slicer.h"

#include "dsp/fft.h"

#include <complex>
#include <map>
#include <numbers>

namespace flipper::slicer
{
std::vector<int64_t> equal (int64_t frames, int count)
{
    std::vector<int64_t> out;
    for (int i = 0; i < count; ++i)
        out.push_back ((int64_t) std::llround ((double) i * (double) frames / (double) count));
    return out;
}

std::vector<double> mono (const Audio& x)
{
    std::vector<double> m ((size_t) x.frames(), 0.0);
    const int ch = std::max (1, x.channels());
    for (int64_t i = 0; i < x.frames(); ++i)
    {
        double s = 0.0;
        for (int c = 0; c < x.channels(); ++c)
            s += (double) x.data[(size_t) c][(size_t) i];
        m[(size_t) i] = s / ch;
    }
    return m;
}

std::vector<double> novelty (const std::vector<double>& m, const std::function<bool()>& cancelled)
{
    // zero-pad fftSize on both sides, hann frames every hop, log1p(1000 |X|), positive change summed
    const int64_t padded = (int64_t) m.size() + 2 * fftSize;
    const int64_t frames = 1 + (padded - fftSize) / hop;
    std::vector<double> window ((size_t) fftSize);
    for (int i = 0; i < fftSize; ++i)  // numpy.hanning (symmetric)
        window[(size_t) i] = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / (fftSize - 1));

    signalsmith::fft::RealFFT<double> fft (fftSize);
    std::vector<double> frame ((size_t) fftSize);
    std::vector<std::complex<double>> spec ((size_t) fftSize / 2);
    std::vector<double> prev ((size_t) fftSize / 2 + 1), cur ((size_t) fftSize / 2 + 1);
    std::vector<double> flux ((size_t) std::max<int64_t> (frames, 0), 0.0);
    for (int64_t f = 0; f < frames; ++f)
    {
        if ((f & 63) == 0 && cancelled && cancelled()) return {};
        for (int i = 0; i < fftSize; ++i)
        {
            const int64_t j = f * hop + i - fftSize;  // index into m
            frame[(size_t) i] = (j >= 0 && j < (int64_t) m.size() ? m[(size_t) j] : 0.0) * window[(size_t) i];
        }
        fft.fft (frame, spec);
        cur[0] = std::log1p (1000.0 * std::abs (spec[0].real()));
        cur[(size_t) fftSize / 2] = std::log1p (1000.0 * std::abs (spec[0].imag()));
        for (int b = 1; b < fftSize / 2; ++b)
            cur[(size_t) b] = std::log1p (1000.0 * std::abs (spec[(size_t) b]));
        if (f > 0)
        {
            double s = 0.0;
            for (size_t b = 0; b < cur.size(); ++b)
                s += std::max (cur[b] - prev[b], 0.0);
            flux[(size_t) f] = s;
        }
        std::swap (prev, cur);
    }
    return flux;
}

namespace
{
double sign (double v) { return v > 0 ? 1.0 : (v < 0 ? -1.0 : 0.0); }

// Spectral flux finds a hit to within a hop or two. Look around it on a 2.5 ms envelope for where the level
// starts to climb, then step back to a zero crossing, so the slice begins just before the attack.
int64_t refine (const std::vector<double>& m, int64_t pos, double sr)
{
    const int64_t len = (int64_t) m.size();
    const int64_t a = std::max<int64_t> (0, pos - (int64_t) (0.025 * sr));
    const int64_t b = std::min<int64_t> (len, pos + (int64_t) (0.02 * sr));
    if (b - a < 16)
        return std::clamp<int64_t> (pos, 0, len - 1);
    const int64_t w = std::max<int64_t> (1, (int64_t) (0.0025 * sr));
    const int64_t M = b - a;
    // hp = diff (seg, prepend=seg[0]); env = sqrt (convolve (hp^2, ones(w)/w, "same"))
    std::vector<double> hp2 ((size_t) M, 0.0);
    for (int64_t i = 1; i < M; ++i)
    {
        const double d = m[(size_t) (a + i)] - m[(size_t) (a + i - 1)];
        hp2[(size_t) i] = d * d;
    }
    const int64_t S = std::max (M, w), off = (std::min (M, w) - 1) / 2;
    std::vector<double> prefix ((size_t) M + 1, 0.0);
    for (int64_t i = 0; i < M; ++i)
        prefix[(size_t) i + 1] = prefix[(size_t) i] + hp2[(size_t) i];
    std::vector<double> env ((size_t) S);
    for (int64_t i = 0; i < S; ++i)
    {
        const int64_t k = i + off;  // index into the full convolution
        const int64_t lo = std::max<int64_t> (0, k - w + 1), hi = std::min<int64_t> (M - 1, k);
        const double sum = hi >= lo ? prefix[(size_t) hi + 1] - prefix[(size_t) lo] : 0.0;
        env[(size_t) i] = std::sqrt (std::max (0.0, sum / (double) w));
    }
    int64_t top = 0;
    for (int64_t i = 1; i < S; ++i)
        if (env[(size_t) i] > env[(size_t) top])
            top = i;
    double floor = env[0];
    for (int64_t i = 1; i <= top; ++i)
        floor = std::min (floor, env[(size_t) i]);
    const double thr = floor + 0.15 * (env[(size_t) top] - floor);
    int64_t i = top;
    while (i > 0 && env[(size_t) i - 1] > thr)
        --i;
    const int64_t onset = std::max<int64_t> (0, a + i - w / 4);
    int64_t z = onset;
    const int64_t limit = std::max<int64_t> (0, onset - (int64_t) (0.001 * sr));
    while (z > limit && z < len && m[(size_t) z] != 0.0 && sign (m[(size_t) z]) == sign (m[(size_t) z - 1]))
        --z;
    return z;
}
} // namespace

std::vector<Hit> transients (const Audio& x, double sensitivity, double minGap)
{
    const auto m = mono (x);
    return transientsFrom (m, x.sampleRate, novelty (m), sensitivity, minGap);
}

std::vector<Hit> transientsFrom (const std::vector<double>& m, double sr, std::vector<double> flux, double sensitivity, double minGap)
{
    double peak = 0.0;
    for (double v : flux)
        peak = std::max (peak, v);
    if (flux.empty() || peak <= 0.0)
        return { { 0, 1.0 } };
    for (auto& v : flux)
        v /= peak;

    const int n = (int) flux.size();
    const int w = std::max (3, (int) (0.25 * sr / hop)) | 1;  // ~250 ms median window
    std::vector<double> med ((size_t) n), win ((size_t) w);
    for (int i = 0; i < n; ++i)
    {
        for (int k = 0; k < w; ++k)  // edge padding
            win[(size_t) k] = flux[(size_t) std::clamp (i + k - w / 2, 0, n - 1)];
        std::nth_element (win.begin(), win.begin() + w / 2, win.end());
        med[(size_t) i] = win[(size_t) w / 2];
    }
    const double margin = marginFor (sensitivity);
    std::vector<int> peaks;
    for (int i = 1; i < n - 1; ++i)
        if (flux[(size_t) i] > med[(size_t) i] + margin && flux[(size_t) i] >= flux[(size_t) i - 1] && flux[(size_t) i] > flux[(size_t) i + 1])
            peaks.push_back (i);
    const int gap = (int) (minGap * sr / hop);
    std::vector<int> kept;
    for (int p : peaks)  // strongest wins inside the gap
    {
        if (! kept.empty() && p - kept.back() < gap)
        {
            if (flux[(size_t) p] > flux[(size_t) kept.back()])
                kept.back() = p;
            continue;
        }
        kept.push_back (p);
    }
    const int64_t tail = (int64_t) m.size() - (int64_t) (0.03 * sr);  // a hard cut at the loop end is not a hit
    std::map<int64_t, std::pair<double, double>> found;  // start -> strength, margin
    for (int p : kept)
    {
        const int64_t pos = (int64_t) p * hop - fftSize / 2;
        if (pos < tail)
        {
            const int64_t s = refine (m, pos, sr);
            auto& f = found[s];
            f.first = std::max (f.first, flux[(size_t) p]);
            f.second = std::max (f.second, flux[(size_t) p] - med[(size_t) p]);
        }
    }
    std::vector<Hit> out;
    if (found.empty() || found.begin()->first > (int64_t) (0.01 * sr))
        out.push_back ({ 0, 1.0, 1.0 });
    for (auto& [s, f] : found)
        out.push_back ({ s, f.first, f.second });
    return out;
}

double marginFor (double sensitivity)
{
    const double s = std::clamp (sensitivity, 0.0, 1.0);
    return 0.02 + 0.5 * (1.0 - s) * (1.0 - s);
}

std::vector<Hit> atSensitivity (const std::vector<Hit>& all, double sensitivity)
{
    const double m = marginFor (sensitivity);
    std::vector<Hit> out;
    for (auto& h : all)
        if (h.margin > m || (h.start == 0 && h.margin >= 1.0))
            out.push_back (h);
    return out;
}

std::vector<int64_t> starts (const std::vector<Hit>& hits)
{
    std::vector<int64_t> out;
    for (auto& h : hits)
        out.push_back (h.start);
    return out;
}

std::vector<int64_t> strongest (const std::vector<Hit>& hits, int count)
{
    std::vector<Hit> sorted = hits;
    std::stable_sort (sorted.begin(), sorted.end(), [] (const Hit& a, const Hit& b) { return a.strength > b.strength; });
    if ((int) sorted.size() > count)
        sorted.resize ((size_t) count);
    std::vector<int64_t> out;
    for (auto& h : sorted)
        out.push_back (h.start);
    std::sort (out.begin(), out.end());
    return out;
}

std::vector<std::pair<int64_t, int64_t>> bounds (std::vector<int64_t> s, int64_t frames)
{
    s.erase (std::remove_if (s.begin(), s.end(), [frames] (int64_t v) { return v < 0 || v >= frames; }), s.end());
    std::sort (s.begin(), s.end());
    s.erase (std::unique (s.begin(), s.end()), s.end());
    std::vector<std::pair<int64_t, int64_t>> out;
    for (size_t i = 0; i < s.size(); ++i)
        out.emplace_back (s[i], i + 1 < s.size() ? s[i + 1] : frames);
    return out;
}

int64_t zeroCrossing (const float* const* channels, int numChannels, int64_t frames, int64_t pos, int64_t window, int direction)
{
    if (channels == nullptr || numChannels <= 0 || frames < 2 || pos < 0 || pos >= frames)
        return pos;
    const auto at = [&] (int64_t i) {
        float v = 0.0f;
        for (int c = 0; c < numChannels; ++c)
            v += channels[c][i];
        return std::isfinite (v) ? v : 0.0f;
    };
    // outwards from pos, the later side first (at d = 0 both are pos: once)
    for (int64_t d = 0; d <= window; ++d)
        for (int side = 0; side < 2; ++side)
        {
            if ((side == 0 && direction < 0) || (side == 1 && d == 0 && direction >= 0))
                continue;
            const int64_t i = side == 0 ? pos + d : pos - d;
            if (i < 1 || i >= frames)
                continue;
            const float a = at (i - 1), b = at (i);
            if ((a <= 0.0f && b >= 0.0f) || (a >= 0.0f && b <= 0.0f))
            {
                const int64_t quiet = std::abs (a) < std::abs (b) ? i - 1 : i;  // the quieter side of the crossing
                return direction < 0 ? std::min (quiet, pos) : quiet;
            }
        }
    return pos;
}
} // namespace flipper::slicer
