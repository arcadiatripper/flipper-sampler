// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/KeyDetect.h"

#include "dsp/fft.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>

namespace flipper::keydetect
{
namespace
{
constexpr double twoPi = 2.0 * std::numbers::pi;

struct Peak
{
    double freq, mag;
};

// the first bin at or above hz (numpy's searchsorted on rfftfreq: bin k is k * (1 / (n / rate)) Hz)
int binAtOrAbove (double hz, double binHz, int last)
{
    int k = std::max (0, (int) std::floor (hz / binHz) - 1);
    while (k <= last && (double) k * binHz < hz)
        ++k;
    return k;
}

double median (std::vector<double>& v)
{
    if (v.empty())
        return 0.0;
    const size_t mid = v.size() / 2;
    std::nth_element (v.begin(), v.begin() + (std::ptrdiff_t) mid, v.end());
    const double hi = v[mid];
    if (v.size() % 2 == 1)
        return hi;
    const double lo = *std::max_element (v.begin(), v.begin() + (std::ptrdiff_t) mid);
    return 0.5 * (lo + hi);
}

Result unknown (Result r)
{
    r.known = false;
    r.top = {};
    r.confidence = 0.0;
    if (! std::isfinite (r.tuningCents))
        r.tuningCents = 0.0;
    return r;
}

Result analyse (std::vector<double> x, double sampleRate, const Stop& stop)
{
    Result r;
    if (! (sampleRate > 0.0) || ! std::isfinite (sampleRate) || x.empty())
        return r;
    const int n = fftSizeFor (sampleRate), hop = n / 4, half = n / 2;
    r.fftSize = n;
    if ((int64_t) x.size() < n)
        x.resize ((size_t) n, 0.0);  // one frame, padded with silence
    const double binHz = 1.0 / ((double) n * (1.0 / sampleRate));
    const int b0 = std::max (1, binAtOrAbove (peakLow, binHz, half)), b1 = std::min (half, binAtOrAbove (peakHigh, binHz, half));
    const int c0 = binAtOrAbove (chromaLow, binHz, half), c1 = std::min (half + 1, binAtOrAbove (chromaHigh, binHz, half));

    std::vector<double> window ((size_t) n);
    for (int i = 0; i < n; ++i)  // numpy.hanning (symmetric)
        window[(size_t) i] = 0.5 - 0.5 * std::cos (twoPi * i / (n - 1));
    signalsmith::fft::RealFFT<double> fft ((size_t) n);
    std::vector<double> frame ((size_t) n), mag ((size_t) half + 1), band;
    std::vector<std::complex<double>> spec ((size_t) half);
    std::vector<Peak> counted;  // the chroma's peaks (it needs the tuning first)
    std::complex<double> turn { 0.0, 0.0 };
    double contrastLog = 0.0, contrastWeight = 0.0;

    for (int64_t s = 0; s + n <= (int64_t) x.size(); s += hop)
    {
        if (stop && stop())
            return unknown (r);
        for (int i = 0; i < n; ++i)
            frame[(size_t) i] = x[(size_t) (s + i)] * window[(size_t) i];
        fft.fft (frame, spec);
        mag[0] = std::abs (spec[0].real());
        mag[(size_t) half] = std::abs (spec[0].imag());
        for (int k = 1; k < half; ++k)
            mag[(size_t) k] = std::abs (spec[(size_t) k]);
        ++r.frames;
        const double top = *std::max_element (mag.begin(), mag.end());
        if (! (top > 0.0) || ! std::isfinite (top))
            continue;
        const double floor = top * peakFloor;
        for (int k = b0; k < b1; ++k)
        {
            const double m = mag[(size_t) k];
            if (! (m > mag[(size_t) k - 1] && m >= mag[(size_t) k + 1] && m > floor))
                continue;
            const double a = std::log (mag[(size_t) k - 1] + 1e-9), b = std::log (m + 1e-9), c = std::log (mag[(size_t) k + 1] + 1e-9);
            const double d = 0.5 * (a - c) / (a - 2.0 * b + c + 1e-12);
            const double f = ((double) k + d) * binHz;
            if (! (f > 0.0) || ! std::isfinite (f))
                continue;
            ++r.peaks;
            const double cents = 1200.0 * std::log2 (f / 440.0);
            turn += m * std::polar (1.0, cents / 100.0 * twoPi);
            if (f >= chromaLow && f < chromaHigh)
                counted.push_back ({ f, m });
        }
        // how tonal: the strongest bin over the median bin in the chroma's band, weighted by the band's energy
        if (c1 - c0 >= 3)
        {
            band.assign (mag.begin() + c0, mag.begin() + c1);
            double energy = 0.0, most = 0.0;
            for (double v : band)
            {
                energy += v * v;
                most = std::max (most, v);
            }
            if (most > 0.0 && std::isfinite (energy))
            {
                const double ratio = most / (median (band) + 1e-12 * most + 1e-30);
                contrastLog += energy * std::log (ratio);
                contrastWeight += energy;
            }
        }
    }
    r.contrast = contrastWeight > 0.0 ? std::exp (contrastLog / contrastWeight) : 0.0;
    if (r.peaks == 0)
        return unknown (r);
    r.tuningCents = std::abs (turn) > 0.0 ? std::arg (turn) / twoPi * 100.0 : 0.0;
    if (! std::isfinite (r.tuningCents))
        return unknown (r);

    std::array<double, 12> chroma {};
    for (const auto& p : counted)
    {
        const double midi = 69.0 + 12.0 * std::log2 (p.freq / 440.0) - r.tuningCents / 100.0;
        const double nearest = std::nearbyint (midi);  // half to even, as numpy rounds
        const int pc = (int) (((int64_t) nearest % 12 + 12) % 12);
        const double dev = std::abs (midi - nearest), w = std::cos (std::numbers::pi * dev);
        chroma[(size_t) pc] += std::sqrt (p.mag) * w * w;
    }
    double sum = 0.0;
    for (double v : chroma)
        sum += v;
    if (! (sum > 0.0) || ! std::isfinite (sum))
        return unknown (r);
    for (auto& v : chroma)
        v /= sum + 1e-12;
    r.chroma = chroma;
    if (r.contrast < minContrast)
        return unknown (r);

    const auto all = scores (chroma);
    struct Scored
    {
        double score;
        int tonic;
        bool minor;
    };
    std::vector<Scored> ranked;
    for (int i = 0; i < 24; ++i)
    {
        if (! std::isfinite (all[(size_t) i]))
            return unknown (r);
        ranked.push_back ({ all[(size_t) i], i % 12, i >= 12 });
    }
    // as python sorts its (score, tonic, minor) tuples, highest first
    std::sort (ranked.begin(), ranked.end(), [] (const Scored& a, const Scored& b) {
        if (a.score != b.score)
            return a.score > b.score;
        if (a.tonic != b.tonic)
            return a.tonic > b.tonic;
        return a.minor && ! b.minor;
    });
    for (size_t i = 0; i < r.top.size(); ++i)
        r.top[i] = { ranked[i].tonic, ranked[i].minor, ranked[i].score };
    r.confidence = r.top[0].score - r.top[1].score;
    r.known = true;
    return r;
}
} // namespace

int fftSizeFor (double sampleRate)
{
    if (! (sampleRate > 0.0) || ! std::isfinite (sampleRate))
        return 8192;
    const int p = (int) std::lround (std::log2 (windowSeconds * sampleRate));
    return 1 << std::clamp (p, 8, 18);
}

std::array<double, 24> scores (const std::array<double, 12>& chroma)
{
    std::array<double, 24> out {};
    double mc = 0.0;
    for (double v : chroma)
        mc += v;
    mc /= 12.0;
    for (int minor = 0; minor < 2; ++minor)
    {
        const auto& profile = minor ? minorProfile : majorProfile;
        double mp = 0.0;
        for (double v : profile)
            mp += v;
        mp /= 12.0;
        for (int t = 0; t < 12; ++t)
        {
            // numpy.roll (profile, t): the profile's tonic lands on pitch class t
            double sxy = 0.0, sxx = 0.0, syy = 0.0;
            for (int i = 0; i < 12; ++i)
            {
                const double a = chroma[(size_t) i] - mc, b = profile[(size_t) ((i - t + 12) % 12)] - mp;
                sxy += a * b;
                sxx += a * a;
                syy += b * b;
            }
            const double den = std::sqrt (sxx * syy);
            out[(size_t) (minor * 12 + t)] = (den > 0.0 ? sxy / den : std::numeric_limits<double>::quiet_NaN()) + (minor ? minorBias : 0.0);
        }
    }
    return out;
}

Result detect (const float* mono, int64_t frames, double sampleRate, const Stop& stop)
{
    if (mono == nullptr || frames <= 0 || ! (sampleRate > 0.0) || ! std::isfinite (sampleRate))
        return {};
    const auto n = std::min<int64_t> (frames, (int64_t) std::floor (maxSeconds * sampleRate));
    std::vector<double> x ((size_t) std::max<int64_t> (0, n));
    for (int64_t i = 0; i < n; ++i)
        x[(size_t) i] = (double) sanitize (mono[i]);
    return analyse (std::move (x), sampleRate, stop);
}

Result detect (const Audio& a, int64_t start, int64_t end, const Stop& stop)
{
    start = std::clamp<int64_t> (start, 0, a.frames());
    end = std::clamp<int64_t> (end, start, a.frames());
    if (end <= start || a.channels() == 0 || ! (a.sampleRate > 0.0) || ! std::isfinite (a.sampleRate))
        return {};
    end = std::min<int64_t> (end, start + (int64_t) std::floor (maxSeconds * a.sampleRate));
    std::vector<double> x ((size_t) (end - start), 0.0);
    const int ch = a.channels();
    for (int c = 0; c < ch; ++c)
    {
        const float* d = a.channel (c);
        for (int64_t i = start; i < end; ++i)
            x[(size_t) (i - start)] += (double) sanitize (d[i]);
    }
    if (ch > 1)
        for (auto& v : x)
            v /= (double) ch;
    return analyse (std::move (x), a.sampleRate, stop);
}

Sounding soundsIn (int tonic, bool minor, double tuningCents, double semitones)
{
    Sounding s;
    if (tonic < 0 || tonic >= 12)
        return s;
    if (! std::isfinite (tuningCents))
        tuningCents = 0.0;
    if (! std::isfinite (semitones))
        semitones = 0.0;
    const double total = tuningCents + 100.0 * semitones;
    // the nearest semitone, a tie towards the recording (0): -50 cents stays, -50.1 goes down
    const double q = total / 100.0;
    const double steps = q >= 0.0 ? std::ceil (q - 0.5) : std::floor (q + 0.5);
    s.steps = (int) std::clamp (steps, -1000.0, 1000.0);
    s.tonic = ((tonic + s.steps) % 12 + 12) % 12;
    s.minor = minor;
    s.cents = total - 100.0 * (double) s.steps;
    return s;
}

const char* tonicName (int tonic)
{
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return tonic >= 0 && tonic < 12 ? names[tonic] : "";
}

std::string keyName (int tonic, bool minor)
{
    if (tonic < 0 || tonic >= 12)
        return {};
    return std::string (tonicName (tonic)) + (minor ? "m" : "");
}
} // namespace flipper::keydetect
