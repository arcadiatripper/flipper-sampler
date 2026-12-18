// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Machine.h"

#include <map>
#include <mutex>
#include <tuple>
#include "flipper/Fft.h"
#include "flipper/Interp.h"

#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace flipper::machine
{
double rateOf (Kind k)
{
    switch (k)
    {
        case Kind::black: return blackRate;
        case Kind::grey: return greyRate;
        case Kind::purple: return purpleRate;
        case Kind::cyan: return cyanRate;
        default: return 0.0;
    }
}

double storeRate (Kind k, Clarity c)
{
    if (k == Kind::cyan)
    {
        // e16 (ES5505/ES5506): 44.6 / 29.8 / 22.3 / 11.2 kHz (10 MHz clock dividers: 224, 336, 448, 896)
        switch (c)
        {
            case Clarity::clear: return cyanRate;                  // 44.64 kHz
            case Clarity::muffled: return cyanRate * 0.5;          // 22.32 kHz
            case Clarity::lofi: return cyanRate * 0.25;            // 11.16 kHz
            default: return cyanRate * (2.0 / 3.0);                // 29.76 kHz (default sweet spot)
        }
    }
    if (k != Kind::purple)
        return rateOf (k);
    // clear, normal, muffled: the console keeps the sample at its sound chip's rate, half or a quarter of it (32, 16 or
    // 8 kHz; its chip still plays at 32 040 Hz), so tune 0 reads it at the steps 4096, 2048 and 1024 exactly
    switch (c)
    {
        case Clarity::clear: return purpleRate;
        case Clarity::muffled: return purpleRate / 4.0;
        default: return purpleRate / 2.0;
    }
}

bool isBuilt (Kind k) { return k == Kind::black || k == Kind::grey || k == Kind::purple || k == Kind::cyan; }

uint8_t copyCode (Kind k, Clarity c, RecordSpeed sp)
{
    const uint8_t clarity = k == Kind::purple ? (uint8_t) (std::min<uint8_t> ((uint8_t) c, 2) << 4)
                          : k == Kind::cyan   ? (uint8_t) (std::min<uint8_t> ((uint8_t) c, 3) << 4)
                                              : (uint8_t) 0;
    const auto speed = isBuilt (k) ? (uint8_t) (std::min<uint8_t> ((uint8_t) sp, 2) << 6) : (uint8_t) 0;
    return (uint8_t) ((uint8_t) k | clarity | speed);
}

double speedUp (Kind k, RecordSpeed sp, Clarity c)
{
    if (! isBuilt (k) || sp == RecordSpeed::normal)
        return 1.0;
    if (sp == RecordSpeed::at45)
        return k == Kind::grey ? 1.35 : 4.0 / 3.0;
    // 78: what the machine's own step for 2.34 gives back exactly
    constexpr double at78 = 2.34;
    switch (k)
    {
        case Kind::black: return 128.0 / (double) black::step (-12.0 * std::log2 (at78));
        case Kind::grey: return 65536.0 / (double) grey::step (-14.7);
        case Kind::cyan:
        {
            const double perTick = storeRate (k, c) / cyanRate;
            return perTick * 2048.0 / (double) cyan::step (perTick / at78);
        }
        default:
        {
            const double perTick = storeRate (k, c) / purpleRate;  // samples a tick at normal
            return perTick * 4096.0 / (double) gauss::step (perTick / at78);
        }
    }
}

double speedBack (Kind k, RecordSpeed sp)
{
    if (sp == RecordSpeed::normal)
        return 0.0;
    const bool at78 = sp == RecordSpeed::at78;
    switch (k)
    {
        case Kind::black: return at78 ? -12.0 * std::log2 (speedUp (k, sp)) : -5.0;
        case Kind::grey: return at78 ? -14.7 : -5.2;
        default: return 0.0;
    }
}

double readStep (Kind k, RecordSpeed sp, double keptRate, double up, double p, bool exact)
{
    if (! std::isfinite (p) || p <= 0.0)
        p = 1.0;
    if (! std::isfinite (up) || up <= 0.0)
        up = 1.0;
    switch (k)
    {
        case Kind::black:
            return exact ? black::exactStep (p / up) : (double) black::step (12.0 * std::log2 (p) + speedBack (k, sp)) / 128.0;
        case Kind::grey: return (double) grey::step (12.0 * std::log2 (p) + speedBack (k, sp)) / 65536.0;
        case Kind::purple: return (double) gauss::step (p * (keptRate / purpleRate) / up) / 4096.0;
        case Kind::cyan: return (double) cyan::step (p * (keptRate / cyanRate) / up) / 2048.0;
        default: return p / up;
    }
}

double pitchCents (Kind k, Clarity c, RecordSpeed sp, double semitones, Melody m, bool bake)
{
    const bool exact = k == Kind::black && std::isfinite (semitones) && ! black::onGrid (m, semitones);
    return pitchCents (k, c, sp, semitones, exact, bake);
}

double pitchCents (Kind k, Clarity c, RecordSpeed sp, double semitones, bool exact, bool bake)
{
    if (! isBuilt (k) || ! std::isfinite (semitones))
        return 0.0;
    const double p = std::exp2 (std::clamp (semitones, -96.0, 96.0) / 12.0), kept = storeRate (k, c);
    const double perTick = kept / rateOf (k);  // samples a tick at the source's pitch, normal speed
    // a bake is recorded at (the read at normal) / (the read at its speed): the machine then plays what normal plays
    const RecordSpeed s = bake ? RecordSpeed::normal : sp;
    const double up = speedUp (k, s, c);
    const double read = readStep (k, s, kept, up, p, exact);
    return 1200.0 * std::log2 (read * up / (p * perTick));
}

double driveGain (double driveDb)
{
    const double d = std::isfinite (driveDb) ? std::clamp (driveDb, -maxDrive, maxDrive) : 0.0;
    return d == 0.0 ? 1.0 : std::pow (10.0, d / 20.0);
}

double driveBack (double driveDb)
{
    const double g = driveGain (driveDb);
    return g < 1.0 ? 1.0 / g : 1.0;
}

// --- black ---------------------------------------------------------------------------------------------------

namespace black
{
int step (double semitones)
{
    if (! std::isfinite (semitones))
        return 128;
    const double whole = std::nearbyint (semitones);
    if (std::abs (semitones - whole) < 1e-6 && whole >= -8.0 && whole <= 7.0)
        return tuneTable[(size_t) (whole + 8.0)];
    const double n = 2.0 * std::nearbyint (64.0 * std::exp2 (std::clamp (semitones, -96.0, 24.0) / 12.0));
    return (int) std::clamp (n, 2.0, 512.0);
}

double exactStep (double samplesPerTick)
{
    if (! std::isfinite (samplesPerTick))
        return 1.0;
    constexpr double one = 1 << 20;  // a 20-bit fraction (under 0.01 cent at the slowest step)
    return std::nearbyint (std::clamp (samplesPerTick, 2.0 / 128.0, 4.0) * one) / one;
}

bool onGrid (Melody m, double semitones)
{
    switch (m)
    {
        case Melody::machine: return true;
        case Melody::range:
        {
            if (! std::isfinite (semitones))
                return false;
            const double whole = std::nearbyint (semitones);
            return std::abs (semitones - whole) < 1e-6 && whole >= -8.0 && whole <= 7.0;
        }
        default: return false;
    }
}
} // namespace black

// --- grey ----------------------------------------------------------------------------------------------------

namespace grey
{
int encode (int x16)
{
    const int sign = x16 < 0 ? 1 : 0;
    const int m = std::min (std::abs (x16), 32767);
    int seg = 0;
    if (m >= 256)
    {
        int top = 0;  // floor (log2 m)
        for (int v = m; v > 1; v >>= 1)
            ++top;
        seg = std::clamp (top - 7, 0, 7);
    }
    const int shift = std::max (seg - 1, 0);
    const int base = seg == 0 ? 0 : 128 << seg;
    const int mantissa = (m - base) >> shift;
    return sign << 11 | seg << 8 | mantissa;
}

int decode (int code)
{
    const int sign = (code >> 11) & 1, seg = (code >> 8) & 7, mantissa = code & 255;
    const int shift = std::max (seg - 1, 0);
    const int base = seg == 0 ? 0 : 128 << seg;
    const int half = shift > 0 ? 1 << (shift - 1) : 0;
    const int m = base + (mantissa << shift) + half;
    return sign != 0 ? -m : m;
}

const int16_t* stored()
{
    // no heap: safe to build on any thread (the engine asks for it when it prepares)
    static const std::array<int16_t, 65536> table = [] {
        std::array<int16_t, 65536> t {};
        for (int x = -32768; x <= 32767; ++x)
            t[(size_t) (x + 32768)] = (int16_t) decode (encode (x));
        return t;
    }();
    return table.data();
}

int64_t step (double semitones)
{
    const double s = std::isfinite (semitones) ? std::clamp (semitones, -48.0, 48.0) : 0.0;
    return std::max<int64_t> (1, (int64_t) std::llround (65536.0 * std::exp2 (s / 12.0)));
}
} // namespace grey

// --- the circuits ----------------------------------------------------------------------------------------------

std::complex<double> Zpk::response (double hz) const
{
    const std::complex<double> s (0.0, 2.0 * std::numbers::pi * hz);
    std::complex<double> h (gain, 0.0);
    for (const auto& z : zeros)
        h *= s - z;
    for (const auto& p : poles)
        h /= s - p;
    return h;
}

namespace circuit
{
namespace
{
using C = std::complex<double>;
// the reference's analog roots (rad/s), from its node equations; the gain sets |H (0)| = 1
Zpk make (std::vector<C> z, std::vector<C> p, double k) { return { std::move (z), std::move (p), k }; }
} // namespace

const Zpk& blackInput()
{
    // IC101 at 0 dB: x1.10 with its feedback capacitor (pole 30.8 kHz), inverting
    static const Zpk z = make ({}, { { -193423.59767891682, 0.0 } }, -193423.59767891682);
    return z;
}

const Zpk& blackAntiAlias()
{
    // three state-variable sections and a summer: poles 5.04 kHz, 8.33 kHz Q 1.10, 11.97 kHz Q 3.25, 13.15 kHz Q 13.4,
    // notches 16.53, 19.33, 22.48 kHz
    static const Zpk z = make ({ { -71.83634834852954, -141253.68878112972 }, { -71.83634834852953, 141253.68878112975 },
                                 { 14.005991967088853, -103852.4907070164 }, { 14.005991967088853, 103852.49070701642 },
                                 { 22.08049144571563, -121482.1276607671 }, { 22.08049144571563, 121482.12766076712 } },
                               { { -31645.56962025316, 0.0 }, { -23809.523809523802, -46628.95564866986 },
                                 { -23809.523809523802, 46628.95564866986 }, { -11574.074074074073, 74291.80056198858 },
                                 { -11574.074074074071, -74291.80056198857 }, { -3086.4197530864203, 82586.97576953926 },
                                 { -3086.41975308642, -82586.97576953926 } },
                               1054.6632590612383);
    return z;
}

const Zpk& blackOutput (int number)
{
    // an RC, a third-order unity-gain follower and a second-order Sallen-Key: -3 dB at 7.94, 9.64, 11.55, 13.10 kHz
    static const std::array<Zpk, 4> outs {
        make ({}, { { -46549.557989496774, 0.0 }, { -42413.85060946124, -30520.4157699944 }, { -42413.85060946124, 30520.415769994397 },
                    { -16129.032258064477, -48387.09677419352 }, { -16129.032258064475, 48387.096774193524 } },
              3.306460275829151e+23),
        make ({}, { { -55372.9608835809, 0.0 }, { -51403.64565669285, -37527.09808864535 }, { -51403.64565669285, 37527.09808864535 },
                    { -19607.843137254873, 58823.529411764735 }, { -19607.84313725487, -58823.52941176473 } },
              8.623402741222077e+23),
        make ({}, { { -73190.09240937137, 0.0 }, { -61051.8428329678, 42379.11672586713 }, { -61051.84283296779, -42379.11672586712 },
                    { -23255.813953488447, -69767.44186046504 }, { -23255.813953488447, 69767.44186046504 } },
              2.1863282051501057e+24),
        make ({}, { { -95952.54093284445, 0.0 }, { -60667.64211118655, -48266.457975652425 }, { -60667.64211118654, 48266.457975652425 },
                    { -25641.025641025615, -76923.07692307692 }, { -25641.025641025615, 76923.07692307694 } },
              3.7915534667098806e+24),
    };
    return outs[(size_t) std::clamp (number - 3, 0, 3)];
}

const Zpk& greyPreEmphasis()
{
    // IC5: zero 2.41 kHz, pole 24.1 kHz (a +20 dB shelf), inverting
    static const Zpk z = make ({ { -15151.515151515141, 0.0 } }, { { -151515.1515151515, 0.0 } }, -10.000000000000004);
    return z;
}

const Zpk& greyLc()
{
    // estimated: Cauer lowpass, 7th order, 0.5 dB ripple, 60 dB stop, passband edge 18 kHz (three notches)
    static const Zpk z = make ({ { 0.0, -259180.318960243 }, { 0.0, -160952.0265975239 }, { 0.0, -139933.52636911056 },
                                 { 0.0, 139933.52636911056 }, { 0.0, 160952.0265975239 }, { 0.0, 259180.318960243 } },
                               { { -38313.39738975284, 0.0 }, { -28559.56288803889, -64556.40107336817 }, { -28559.56288803889, 64556.40107336817 },
                                 { -13287.95636440662, -100530.08169349909 }, { -13287.95636440662, 100530.08169349909 },
                                 { -3512.5785521110843, -113661.50752263132 }, { -3512.5785521110843, 113661.50752263132 } },
                               745.0272382661525);
    return z;
}

const Zpk& greyDeEmphasis()
{
    // IC8/9 (pole 2465 Hz, zero 19.5 kHz) and IC10/11 (pole 33.9 kHz), the stereo outputs
    static const Zpk z = make ({ { -122549.01960784313, 0.0 } }, { { -212765.95744680852, 0.0 }, { -15489.467162329616, 0.0 } },
                               26892.351498853124);
    return z;
}
const Zpk& purpleBoard()
{
    // the nodal equations of the pre-amplifier (22 k / 1000 pF to ground, 22 k / 1800 pF to the output, 22 k / 100 pF to
    // ground at the follower's input) give 1 / (22 k^3 C1 C2 C3 s^3 + ...): a real pole at 1 / (19.8 us) and a pair at
    // -45454.5 +- 90909.1 j (1 / 22 us and twice it), DC gain 1
    static const Zpk z = make ({}, { { -50505.050505050505, 0.0 }, { -45454.545454545456, -90909.09090909091 },
                                     { -45454.545454545456, 90909.09090909091 } },
                               5.217463895149844e+14);
    return z;
}
const Zpk& cyanBoard()
{
    // e16 (ES5505/ES5506 + CS4328/PCM56 output stage): 3rd-order Butterworth analog reconstruction filter at 19.5 kHz, DC gain 1
    static const Zpk z = [] {
        constexpr double wc = 2.0 * std::numbers::pi * 19500.0;
        return make ({}, { { -wc, 0.0 }, { -0.5 * wc, -0.8660254037844386 * wc }, { -0.5 * wc, 0.8660254037844386 * wc } },
                     wc * wc * wc);
    }();
    return z;
}
} // namespace circuit

// --- the record path -------------------------------------------------------------------------------------------

namespace
{
using cplx = std::complex<double>;

// a rate as a fraction (the input's is a whole number of Hz, or close to one: within a thousandth)
struct Fraction
{
    int64_t num = 1, den = 1;
};

Fraction fractionOf (double rate)
{
    // the best fraction with a denominator up to 1000 (continued fractions)
    int64_t p0 = 0, q0 = 1, p1 = 1, q1 = 0;
    double x = rate;
    for (int i = 0; i < 40; ++i)
    {
        const double a = std::floor (x);
        const int64_t p2 = (int64_t) a * p1 + p0, q2 = (int64_t) a * q1 + q0;
        if (q2 > 1000)
            break;
        p0 = p1;
        q0 = q1;
        p1 = p2;
        q1 = q2;
        if (std::abs (x - a) < 1e-12 || std::abs ((double) p1 / (double) q1 - rate) < 1e-9 * rate)
            break;
        x = 1.0 / (x - a);
    }
    return { p1, std::max<int64_t> (q1, 1) };
}

Fraction machineFraction (Kind k) { return k == Kind::black ? Fraction { 78125, 3 } : Fraction { 40000, 1 }; }

// the fraction nearest x whose denominator is at most maxDen (the continued fraction's last convergent under it)
Fraction nearestFraction (double x, int64_t maxDen)
{
    int64_t p0 = 0, q0 = 1, p1 = 1, q1 = 0;
    double y = x;
    for (int i = 0; i < 64; ++i)
    {
        const double a = std::floor (y);
        const int64_t p2 = (int64_t) a * p1 + p0, q2 = (int64_t) a * q1 + q0;
        if (q2 > maxDen)
            break;
        p0 = p1;
        q0 = q1;
        p1 = p2;
        q1 = q2;
        if (std::abs (y - a) < 1e-12 || std::abs ((double) p1 / (double) q1 - x) < 1e-13 * x)
            break;
        y = 1.0 / (y - a);
    }
    return { std::max<int64_t> (p1, 1), std::max<int64_t> (q1, 1) };
}

// how the record path is laid out for one pair of rates: blocks of inBlock input frames = machineBlock ticks
struct Blocks
{
    int64_t inBlock = 1, machineBlock = 1;
};

Blocks blocksFor (Fraction in, Fraction m)
{
    // inBlock / machineBlock = in / m reduced; whole blocks of at least 24 ms (the reference's block at 48 kHz)
    int64_t p = in.num * m.den, q = in.den * m.num;
    const int64_t g = std::gcd (p, q);
    p /= g;
    q /= g;
    const double seconds = (double) p * (double) in.den / (double) in.num;
    const auto k = std::max<int64_t> (1, (int64_t) std::ceil (0.024 / seconds - 1e-9));
    return { p * k, q * k };
}

cplx frontEnd (Kind k, double hz)
{
    if (k == Kind::black)
        return circuit::blackInput().response (hz) * circuit::blackAntiAlias().response (hz);
    return circuit::greyPreEmphasis().response (hz) * circuit::greyLc().response (hz);
}

// The spectral sampling of one stretch of the source: frames [from, from + count) as `get` gives them (stereo), zero
// after, padded with tail frames of silence to whole blocks; the ticks from the stretch's start, `keep` of them
// (fewer if the padding holds fewer). Returns false when cancelled.
template <typename Get>
bool sampleStretch (Get&& get, int64_t count, int64_t tail, const Blocks& b, double inRate, Kind kind, int64_t keep,
                    std::vector<double>& outL, std::vector<double>& outR, const std::atomic<bool>* cancel)
{
    const int64_t total = ((count + tail + b.inBlock - 1) / b.inBlock) * b.inBlock;
    const int64_t blocks = total / b.inBlock, ticks = blocks * b.machineBlock;
    std::vector<cplx> data ((size_t) total);
    for (int64_t i = 0; i < count; ++i)
    {
        double l, r;
        get (i, l, r);
        data[(size_t) i] = { std::isfinite (l) ? l : 0.0, std::isfinite (r) ? r : 0.0 };
    }
    fft::forwardLong (data.data(), (size_t) b.inBlock, (size_t) blocks, cancel);
    if (cancel != nullptr && cancel->load())
        return false;
    // the analog response at each bin (real filters: H (-f) = conj H (f)), folded onto the machine's bins. Both
    // spectra are laid out transposed (Fft.h): bin k1 + rows * k2 at k1 * blocks + k2
    std::vector<cplx> folded ((size_t) ticks);
    const auto rowsM = (size_t) b.machineBlock;
    for (int64_t k1 = 0; k1 < b.inBlock; ++k1)
    {
        if ((k1 & 31) == 0 && cancel != nullptr && cancel->load())
            return false;
        for (int64_t k2 = 0; k2 < blocks; ++k2)
        {
            const int64_t k = k1 + b.inBlock * k2;
            if (total % 2 == 0 && k == total / 2)
                continue;  // the input's half-rate bin: empty by construction (the reference's rule)
            const int64_t ks = k <= (total - 1) / 2 ? k : k - total;
            const double hz = (double) ks * inRate / (double) total;
            const cplx h = ks >= 0 ? frontEnd (kind, hz) : std::conj (frontEnd (kind, -hz));
            const int64_t kv = ((ks % ticks) + ticks) % ticks;
            folded[(size_t) (kv % b.machineBlock) * (size_t) blocks + (size_t) (kv / b.machineBlock)]
                += data[(size_t) k1 * (size_t) blocks + (size_t) k2] * h;
        }
    }
    data.clear();
    data.shrink_to_fit();
    fft::inverseLong (folded.data(), rowsM, (size_t) blocks, cancel);
    if (cancel != nullptr && cancel->load())
        return false;
    const int64_t n = std::min (keep, ticks);
    const double scale = 1.0 / (double) total;
    outL.resize ((size_t) n);
    outR.resize ((size_t) n);
    for (int64_t i = 0; i < n; ++i)
    {
        outL[(size_t) i] = folded[(size_t) i].real() * scale;
        outR[(size_t) i] = folded[(size_t) i].imag() * scale;
    }
    return true;
}

constexpr int64_t longest = int64_t (1) << 22;  // past this many padded input frames, the record goes in pieces
constexpr int64_t maxBlockTicks = int64_t (1) << 17;  // the longest block the record path lays out (5 s of black's ticks)
} // namespace

Recording record (const Audio& source, double inRate, Kind kind, bool loop, double gainDb, const std::atomic<bool>* cancel)
{
    Recording rec;
    if (kind != Kind::black && kind != Kind::grey)
        return rec;
    const double mRate = rateOf (kind);
    rec.rate = mRate;
    const int64_t n = source.frames();
    if (n <= 0 || ! (inRate > 0.0))
        return rec;
    const Fraction fm = machineFraction (kind);
    Fraction fin = fractionOf (inRate);
    Blocks b = blocksFor (fin, fm);
    if (std::abs ((double) fin.num / (double) fin.den - inRate) > 1e-9 * inRate || b.machineBlock > maxBlockTicks)
    {
        // an odd rate (a record speed's bake, a source at an unusual rate): the nearest one whose blocks stay within
        // maxBlockTicks ticks (a few seconds), off by a few millionths at most; the recording keeps the rate it used
        const Fraction r = nearestFraction (inRate * (double) fm.den / (double) fm.num, maxBlockTicks);
        fin = { fm.num * r.num, fm.den * r.den };
        b = blocksFor (fin, fm);
    }
    const double inExact = (double) fin.num / (double) fin.den;
    rec.from = inExact;
    const float* srcL = source.channel (0);
    const float* srcR = source.channels() > 1 ? source.channel (1) : srcL;
    const auto tail = (int64_t) (0.5 * inExact);
    // the ticks the recording keeps: as the reference, ceil (n * rate / inRate) and 8 more (a loop: its length and one
    // past it, the read wraps inside)
    const auto ticksOf = [&] (int64_t frames) { return (int64_t) std::ceil ((double) frames * mRate / inExact); };
    const int64_t keep = loop ? ticksOf (n) + 1 : ticksOf (n) + 8;
    std::vector<double> vl, vr;
    if (! loop && ((n + tail + b.inBlock - 1) / b.inBlock) * b.inBlock <= longest)
    {
        // the whole sample at once: the same bins as the reference, so the codes are the same
        auto get = [&] (int64_t i, double& l, double& r) {
            l = srcL[i];
            r = srcR[i];
        };
        if (! sampleStretch (get, n, tail, b, inExact, kind, keep, vl, vr, cancel))
            return {};
    }
    else
    {
        // in pieces of whole blocks with a second of the source either side, faded in and out over its outer half
        // (a loop: the source repeats). Each piece keeps the ticks of its middle.
        const int64_t margin = std::max<int64_t> (1, (int64_t) std::ceil (1.0 * inExact / (double) b.inBlock)) * b.inBlock;
        const int64_t core = std::max<int64_t> (1, (longest / 2) / b.inBlock) * b.inBlock;
        const int64_t span = loop ? n : n + tail;
        vl.reserve ((size_t) keep);
        vr.reserve ((size_t) keep);
        for (int64_t at = 0; (int64_t) vl.size() < keep && at < span + core; at += core)
        {
            const int64_t from = at - margin, count = core + 2 * margin;
            auto get = [&] (int64_t i, double& l, double& r) {
                int64_t j = from + i;
                if (loop)
                    j = ((j % n) + n) % n;
                if (j < 0 || j >= n)
                {
                    l = r = 0.0;
                    return;
                }
                // the fade over the outer half of each margin (where the piece cuts into the source)
                const double edge = (double) std::min (i, count - 1 - i) / (0.5 * (double) margin);
                const double w = edge >= 1.0 ? 1.0 : 0.5 - 0.5 * std::cos (std::numbers::pi * std::max (0.0, edge));
                l = srcL[j] * w;
                r = srcR[j] * w;
            };
            std::vector<double> pl, pr;
            const int64_t skip = margin / b.inBlock * b.machineBlock, take = core / b.inBlock * b.machineBlock;
            if (! sampleStretch (get, count, tail, b, inExact, kind, skip + take, pl, pr, cancel))
                return {};
            for (int64_t i = skip; i < (int64_t) pl.size() && (int64_t) vl.size() < keep; ++i)
            {
                vl.push_back (pl[(size_t) i]);
                vr.push_back (pr[(size_t) i]);
            }
        }
    }
    // the level into the converter: automatic (the peak at -0.5 dBFS) or as given
    double peak = 0.0;
    for (size_t i = 0; i < vl.size(); ++i)
        peak = std::max ({ peak, std::abs (vl[i]), std::abs (vr[i]) });
    const double g = std::isfinite (gainDb) ? std::pow (10.0, gainDb / 20.0) : std::pow (10.0, -0.5 / 20.0) / std::max (peak, 1e-12);
    // in converter steps, with frac bits below the point (black: 12-bit steps, grey: 16-bit steps)
    const double steps = kind == Kind::black ? 2048.0 : 32768.0;
    const double fine = kind == Kind::black ? (double) (1 << black::frac) : (double) (1 << grey::frac);
    for (int c = 0; c < 2; ++c)
    {
        const auto& v = c == 0 ? vl : vr;
        auto& out = rec.adc[(size_t) c];
        out.resize (v.size());
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double u = std::floor (v[i] * g * steps * fine);
            out[i] = (int32_t) std::clamp (u, (double) std::numeric_limits<int32_t>::min(), (double) std::numeric_limits<int32_t>::max());
        }
    }
    // the front end inverts (both machines): the level the output divides by carries the sign back
    rec.gain = g * (frontEnd (kind, 0.0).real() < 0.0 ? -1.0 : 1.0);
    return rec;
}

// --- what a copy keeps -----------------------------------------------------------------------------------------

Audio resampleTo (const Audio& source, double sourceRate, double machineRate, const std::atomic<bool>* cancel)
{
    // the lowpass at the machine's Nyquist; (0.7.0 sweep) past 8x too (up to it the same read as interp::repitch)
    const double ratio = sourceRate / machineRate;
    const bool wide = std::isfinite (ratio) && ratio > interp::maxRate;
    const double rate = wide ? ratio : interp::clampRate (ratio);
    const int64_t n = wide ? interp::readAnyLength (source.frames(), rate) : interp::repitchLength (source.frames(), rate);
    Audio out = interp::readAny (source, rate, n, false, cancel);
    out.sampleRate = machineRate;
    return out;
}

Audio resampleLoop (const Audio& source, double sourceRate, double machineRate, const std::atomic<bool>* cancel)
{
    const double rate = sourceRate / machineRate;  // source frames per machine frame
    const int64_t n = source.frames();
    const auto m = n > 0 ? (int64_t) std::ceil ((double) n / rate - 1e-9) : 0;
    // (0.7.0 sweep) past 8x the kernel's cutoff follows the ratio (it stayed at 1 / 8 and the top folded back)
    Audio out = interp::readAny (source, rate, m, true, cancel);
    out.sampleRate = machineRate;
    return out;
}

Kept keep (const Audio& source, double sourceRate, Kind k, Clarity c, bool loop, const std::atomic<bool>* cancel, double recordDb)
{
    Kept out;
    if (k == Kind::black || k == Kind::grey)
    {
        out.rec = record (source, sourceRate, k, loop, recordDb, cancel);
        return out;
    }
    const double rate = storeRate (k, c);
    out.audio = loop ? resampleLoop (source, sourceRate, rate, cancel) : resampleTo (source, sourceRate, rate, cancel);
    if (k == Kind::purple)
        for (auto& ch : out.audio.data)
            brr::roundTrip (ch.data(), (int64_t) ch.size(), loop, cancel);
    else if (k == Kind::cyan)
    {
        // Authentic 16-bit signed linear RAM quantization (ES5505/ES5506 sample memory)
        for (auto& ch : out.audio.data)
            for (float& v : ch)
                v = (float) std::clamp ((int) std::llround (std::clamp ((double) v, -1.0, 1.0) * 32767.0), -32768, 32767) / 32768.0f;
    }
    return out;
}

// --- the DAC and the analog stage after it ----------------------------------------------------------------

namespace
{
double besselI0 (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 64; ++k)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < sum * 1e-17)
            break;
    }
    return sum;
}

// h (t) = sum of A e^(p t) over the poles: each pole (one of a pair) and its residue
struct Mode
{
    cplx pole, residue;
    double weight = 1.0;
};

std::vector<Mode> modesOf (const Zpk& z)
{
    std::vector<Mode> out;
    for (size_t k = 0; k < z.poles.size(); ++k)
    {
        const cplx p = z.poles[k];
        if (p.imag() < 0.0)
            continue;  // its pair's state carries it
        cplx a (z.gain, 0.0);
        for (const auto& zero : z.zeros)
            a *= p - zero;
        for (size_t j = 0; j < z.poles.size(); ++j)
            if (j != k)
                a /= p - z.poles[j];
        out.push_back ({ p, a, p.imag() > 0.0 ? 2.0 : 1.0 });
    }
    return out;
}

Zpk cascade (const Zpk& a, const Zpk& b)
{
    Zpk z = a;
    z.zeros.insert (z.zeros.end(), b.zeros.begin(), b.zeros.end());
    z.poles.insert (z.poles.end(), b.poles.begin(), b.poles.end());
    z.gain *= b.gain;
    return z;
}
} // namespace

void Output::prepare (double rate, double machineRate, Shape shape, double bandHz)
{
    // (0.7.5) the same output at the same rates is the same tables: made once in the process, copied after that (each
    // drum cell's engine made all of them anew: 450 ms of a project with a kit opening, the host's thread waiting)
    using Key = std::tuple<double, double, int, double>;
    static std::mutex cacheMutex;
    static std::map<Key, Output> cache;
    const Key key { rate, machineRate, (int) shape, bandHz };
    {
        std::lock_guard lk (cacheMutex);
        if (auto it = cache.find (key); it != cache.end())
        {
            *this = it->second;
            return;
        }
    }
    make (rate, machineRate, shape, bandHz);
    std::lock_guard lk (cacheMutex);
    if (cache.size() < 64)
        cache.emplace (key, *this);
}

void Output::make (double rate, double machineRate, Shape shape, double bandHz)
{
    kind = shape;
    fpt = rate / machineRate;
    pulses = shape == Shape::grey;
    modes = 0;
    span = 0;
    table.clear();
    slope.clear();
    for (auto& t : modeTable)
        t.clear();
    std::vector<Mode> ms;
    switch (shape)
    {
        case Shape::out3: ms = modesOf (circuit::blackOutput (3)); break;
        case Shape::out4: ms = modesOf (circuit::blackOutput (4)); break;
        case Shape::out5: ms = modesOf (circuit::blackOutput (5)); break;
        case Shape::out6: ms = modesOf (circuit::blackOutput (6)); break;
        case Shape::grey: ms = modesOf (cascade (circuit::greyLc(), circuit::greyDeEmphasis())); break;
        case Shape::purple: ms = modesOf (circuit::purpleBoard()); break;
        case Shape::cyan: ms = modesOf (circuit::cyanBoard()); break;
        default: break;
    }
    modes = (int) std::min<size_t> (ms.size(), maxModes);
    // each mode's amplitude where its table starts (black: half frames after the step, grey: at the pulse)
    std::array<cplx, maxModes> start {};
    if (pulses)
    {
        // a pulse of width w and area T (the tick) per unit: past its end, T A e^(p t) (1 - e^(-p w)) / (p w)
        half = 0;
        const double w = circuit::greyPulse, T = 1.0 / machineRate;
        for (int k = 0; k < modes; ++k)
        {
            const cplx p = ms[(size_t) k].pole;
            start[(size_t) k] = T * ms[(size_t) k].residue * (1.0 - std::exp (-p * w)) / (p * w) * circuit::greyLevel;
        }
    }
    else
    {
        // the step through a Kaiser-windowed sinc (band-limited, 0.25 ms each side) and then the output filter:
        // S (x) = I (x) + sum of R Re M (x), I the window's running integral, R = A / p (the filter's step response is
        // 1 + sum of R e^(p t)), M (x) = the integral up to x of k (u) e^(p (x - u)), carried forward exactly
        half = std::max (1, (int) std::lround (0.00025 * rate));
        const double fc = std::min (0.5, (bandHz > 0.0 ? bandHz : 0.5 * rate) / rate);  // cycles per frame
        constexpr double beta = 7.0;
        const double i0 = besselI0 (beta);
        auto kernel = [&] (double u) {
            const double t = u / half;
            if (std::abs (t) >= 1.0)
                return 0.0;
            const double a = 2.0 * std::numbers::pi * fc * u;
            const double sinc = std::abs (a) < 1e-12 ? 1.0 : std::sin (a) / a;
            return 2.0 * fc * sinc * besselI0 (beta * std::sqrt (1.0 - t * t)) / i0;
        };
        constexpr int sub = 16;
        const int points = 2 * half * resolution;
        const double h = 1.0 / (resolution * sub);
        std::array<cplx, maxModes> q {}, stepGrow {}, M {};
        for (int k = 0; k < modes; ++k)
        {
            q[(size_t) k] = ms[(size_t) k].pole / rate;
            stepGrow[(size_t) k] = std::exp (q[(size_t) k] * h);
        }
        std::vector<double> integral ((size_t) points + 1, 0.0);
        std::vector<double> filtered ((size_t) points + 1, 0.0);
        double acc = 0.0, prev = kernel (-half);
        for (int i = 1; i <= points; ++i)
        {
            for (int s = 1; s <= sub; ++s)
            {
                const double u = -half + ((double) (i - 1) + (double) s / sub) / resolution;
                const double cur = kernel (u);
                acc += 0.5 * (prev + cur) * h;
                for (int k = 0; k < modes; ++k)
                    M[(size_t) k] = M[(size_t) k] * stepGrow[(size_t) k] + 0.5 * h * (prev * stepGrow[(size_t) k] + cur);
                prev = cur;
            }
            integral[(size_t) i] = acc;
            double f = 0.0;
            for (int k = 0; k < modes; ++k)
                f += ms[(size_t) k].weight * (ms[(size_t) k].residue / ms[(size_t) k].pole * M[(size_t) k]).real();
            filtered[(size_t) i] = f;
        }
        span = points;
        table.assign ((size_t) points + 2, 0.0f);
        slope.assign ((size_t) points + 2, 0.0f);
        for (int i = 0; i <= points; ++i)
            table[(size_t) i] = (float) ((integral[(size_t) i] + filtered[(size_t) i]) / acc);
        table[(size_t) points + 1] = table[(size_t) points];
        for (int i = 0; i <= points; ++i)
            slope[(size_t) i] = table[(size_t) i + 1] - table[(size_t) i];
        for (int k = 0; k < modes; ++k)
            start[(size_t) k] = ms[(size_t) k].residue / ms[(size_t) k].pole * M[(size_t) k] / acc;
    }
    // the modes' weights over a frame, and how long they take to die away (below -120 dB)
    double longest = 0.0;
    for (int k = 0; k < modes; ++k)
    {
        const cplx qk = ms[(size_t) k].pole / rate, dk = std::exp (qk);
        decayRe[(size_t) k] = dk.real();
        decayIm[(size_t) k] = dk.imag();
        startRe[(size_t) k] = start[(size_t) k].real();
        startIm[(size_t) k] = start[(size_t) k].imag();
        poleRe[(size_t) k] = qk.real();
        poleIm[(size_t) k] = qk.imag();
        weight[(size_t) k] = ms[(size_t) k].weight;
        auto& t = modeTable[(size_t) k];
        t.resize (2 * ((size_t) modeResolution + 1));
        for (int i = 0; i <= modeResolution; ++i)
        {
            const cplx w = start[(size_t) k] * std::exp (qk * ((double) i / modeResolution));
            t[2 * (size_t) i] = w.real();
            t[2 * (size_t) i + 1] = w.imag();
        }
        const double amp = std::abs (start[(size_t) k]) * weight[(size_t) k] * modes;
        if (amp > 1e-6 && qk.real() < 0.0)
            longest = std::max (longest, std::log (amp / 1e-6) / -qk.real());
    }
    tail = half + (int) std::ceil (longest) + 1;
}

// --- a fixed output's modes after the voices ------------------------------------------------------------------

void ModeBus::prepare (const Output& shape)
{
    out = &shape;
    modes = shape.modeCount();
    stride = 4 * (size_t) modes;
    acc.assign ((size_t) window * stride, 0.0);
    rows.assign (((size_t) Output::tableSteps + 1) * 2 * (size_t) modes, 0.0);
    for (int k = 0; k < modes; ++k)
    {
        const double* t = shape.modeTableOf (k);
        for (int i = 0; i <= Output::tableSteps; ++i)
        {
            rows[((size_t) i * (size_t) modes + (size_t) k) * 2] = t[2 * i];
            rows[((size_t) i * (size_t) modes + (size_t) k) * 2 + 1] = t[2 * i + 1];
        }
        dr[(size_t) k] = shape.decayReOf (k);
        di[(size_t) k] = shape.decayImOf (k);
        w[(size_t) k] = shape.modeWeightOf (k);
    }
    live = true;  // (a new shape: cleared whatever it held)
    reset();
}

void ModeBus::reset()
{
    // (0.7.4) idle, it is all zeros already: run () leaves live off only when every mode died away and the window it
    // ran is cleared, and only add () writes (it sets live). The deck at rest reset its six every block (0.16 MB)
    if (! live)
        return;
    std::fill (acc.begin(), acc.end(), 0.0);
    for (int k = 0; k < Output::maxModes; ++k)
        for (int c = 0; c < 2; ++c)
            re[k][c] = im[k][c] = 0.0;
    live = false;
    top = 0;
}

void ModeBus::addOld (int i, double a, double b, double d)
{
    double* x = acc.data() + (size_t) i * stride;
    for (int k = 0; k < modes; ++k)
    {
        double wr, wi;
        out->weightAt (k, d, wr, wi);
        x[4 * k] += a * wr;
        x[4 * k + 1] += a * wi;
        x[4 * k + 2] += b * wr;
        x[4 * k + 3] += b * wi;
    }
    top = std::max (top, i + 1);
    live = true;
}

void ModeBus::run (float* l, float* r, int n)
{
    if (! live)
        return;
    n = std::clamp (n, 0, window);
    bool any = false;
    for (int i = 0; i < n; ++i)
    {
        double* x = acc.data() + (size_t) i * stride;
        double y0 = 0.0, y1 = 0.0;
        for (int k = 0; k < modes; ++k, x += 4)
        {
            const double cr = dr[(size_t) k], ci = di[(size_t) k];
            for (int c = 0; c < 2; ++c)
            {
                const double a = re[k][c], b = im[k][c];
                double u = a * cr - b * ci + x[2 * c], v = a * ci + b * cr + x[2 * c + 1];
                if (std::abs (u) + std::abs (v) < 1e-30)
                    u = v = 0.0;  // died away (no denormals)
                else
                    any = true;
                re[k][c] = u;
                im[k][c] = v;
                x[2 * c] = x[2 * c + 1] = 0.0;
            }
            y0 += w[(size_t) k] * re[k][0];
            y1 += w[(size_t) k] * re[k][1];
        }
        l[i] += (float) y0;
        r[i] += (float) y1;
    }
    // anything added past n (none: the engine runs every frame it rendered) goes with the window
    for (size_t j = (size_t) n * stride; j < (size_t) top * stride; ++j)
        acc[j] = 0.0;
    top = 0;
    live = any;
}

// --- black's moving filter ---------------------------------------------------------------------------------

void Moving::prepare (double hostRate, double machineRate)
{
    over = hostRate <= 50000.0 ? 4 : (hostRate <= 100000.0 ? 2 : 1);
    fast = hostRate * over;
    out.prepare (fast, machineRate, Output::Shape::none, 0.5 * hostRate);
    ka = std::exp (-1.0 / (fast * circuit::movingAttack));
    kd = std::exp (-1.0 / (fast * circuit::movingDecay));
    pulse = std::llround (circuit::movingPulse * fast);
    const double guard = 0.45 * fast;
    g1.assign ((size_t) gainPoints, 0.0f);
    g4.assign ((size_t) gainPoints, 0.0f);
    for (int i = 0; i < gainPoints; ++i)
    {
        const double e = (double) i / (gainPoints - 1);
        const double fc = circuit::movingClosedHz * std::exp2 (circuit::movingDepth * e);
        const double a = std::tan (std::numbers::pi * std::min (fc, guard) / fast);
        const double b = std::tan (std::numbers::pi * std::min (fc * circuit::movingPole4, guard) / fast);
        g1[(size_t) i] = (float) (a / (1.0 + a));
        g4[(size_t) i] = (float) (b / (1.0 + b));
    }
}

double Moving::envelopeAt (double e0, double frames) const
{
    const double n = std::max (0.0, frames) * over;
    const double held = std::min (n, (double) pulse);
    double e = 1.0 + (std::clamp (e0, 0.0, 1.0) - 1.0) * std::pow (ka, held);
    return e * std::pow (kd, n - held);
}

void Moving::State::reset (double e0, double framesSinceHit, int64_t firstTick, int64_t firstFrame, const Moving& m)
{
    steps.reset (firstTick, firstFrame * m.over);
    for (auto& c : s)
        for (double& v : c)
            v = 0.0;
    e = m.envelopeAt (e0, framesSinceHit);
    hitAt = -1;
    pulseLeft = std::max<int64_t> (0, m.pulse - (int64_t) std::llround (std::max (0.0, framesSinceHit) * m.over));
}

// --- black's and grey's hiss -------------------------------------------------------------------------------

namespace
{
using Section = std::array<double, 5>;  // b0 b1 b2 a1 a2

// an analog first-order section (1 + s / wz) / (1 + s / wp) by the bilinear transform (wz = 0: no zero)
Section firstOrder (double zeroHz, double poleHz, double sr)
{
    const double k = 2.0 * sr;
    const double wp = 2.0 * std::numbers::pi * poleHz;
    const double a0 = 1.0 + k / wp, a1 = 1.0 - k / wp;
    double b0, b1;
    if (zeroHz > 0.0)
    {
        const double wz = 2.0 * std::numbers::pi * zeroHz;
        b0 = 1.0 + k / wz;
        b1 = 1.0 - k / wz;
    }
    else
        b0 = b1 = 1.0;
    return { b0 / a0, b1 / a0, 0.0, a1 / a0, 0.0 };
}

Section butterworth (double hz, double sr, bool high, double q)
{
    const double w = 2.0 * std::numbers::pi * hz / sr, c = std::cos (w), alpha = std::sin (w) / (2.0 * q);
    const double a0 = 1.0 + alpha;
    if (high)
        return { (1.0 + c) / 2.0 / a0, -(1.0 + c) / a0, (1.0 + c) / 2.0 / a0, -2.0 * c / a0, (1.0 - alpha) / a0 };
    return { (1.0 - c) / 2.0 / a0, (1.0 - c) / a0, (1.0 - c) / 2.0 / a0, -2.0 * c / a0, (1.0 - alpha) / a0 };
}
} // namespace

void Hiss::prepare (double sampleRate)
{
    // (0.7.5) as Output::prepare: one rate's shape and level made once in the process (each engine weighed 2 s of noise)
    static std::mutex cacheMutex;
    static std::map<double, Hiss> cache;
    {
        std::lock_guard lk (cacheMutex);
        if (auto it = cache.find (sampleRate); it != cache.end())
        {
            *this = it->second;
            return;
        }
    }
    make (sampleRate);
    std::lock_guard lk (cacheMutex);
    if (cache.size() < 16)
        cache.emplace (sampleRate, *this);
}

void Hiss::make (double sampleRate)
{
    sr = sampleRate;
    quietMax = (int64_t) (0.05 * sr);
    fade = 1.0 / (0.02 * sr);
    const double top = std::min (20000.0, 0.45 * sr);
    for (int which = 0; which < 2; ++which)
    {
        std::vector<Section> secs;
        if (which == 0)
        {
            // -1.5 dB an octave: a pole every two octaves from 10 Hz, its zero 0.498 octaves above (-3 dB a pair)
            const double ratio = std::pow (4.0, 0.249);
            for (int k = 0; k < 7; ++k)
            {
                const double p = 10.0 * std::pow (4.0, k);
                if (p * ratio >= 0.45 * sr)
                    break;
                secs.push_back (firstOrder (p * ratio, p, sr));
            }
        }
        else
        {
            // the de-emphasis (its poles and zero, DC gain 1)
            const auto& de = circuit::greyDeEmphasis();
            secs.push_back (firstOrder (-de.zeros[0].real() / (2.0 * std::numbers::pi), -de.poles[1].real() / (2.0 * std::numbers::pi), sr));
            secs.push_back (firstOrder (0.0, -de.poles[0].real() / (2.0 * std::numbers::pi), sr));
        }
        secs.push_back (butterworth (20.0, sr, true, std::sqrt (0.5)));
        secs.push_back (butterworth (top, sr, false, 0.5411961));
        secs.push_back (butterworth (top, sr, false, 1.3065630));
        sections[(size_t) which] = (int) std::min<size_t> (secs.size(), maxSections);
        for (int i = 0; i < sections[(size_t) which]; ++i)
        {
            const auto& s = secs[(size_t) i];
            shape[(size_t) which][(size_t) i] = { s[0], s[1], s[2], s[3], s[4] };
        }
        // the level: white noise, uniform in -1 .. 1 (power 1/3), through the shape -> the target rms
        double energy = 0.0, zz[maxSections][2] {};
        const auto len = (int64_t) (2.0 * sr);
        for (int64_t i = 0; i < len; ++i)
        {
            double x = i == 0 ? 1.0 : 0.0;
            for (int k = 0; k < sections[(size_t) which]; ++k)
            {
                const auto& b = shape[(size_t) which][(size_t) k];
                const double y = b.b0 * x + zz[k][0];
                zz[k][0] = b.b1 * x - b.a1 * y + zz[k][1];
                zz[k][1] = b.b2 * x - b.a2 * y;
                x = y;
            }
            energy += x * x;
        }
        const double target = std::pow (10.0, (which == 0 ? -80.0 : -86.0) / 20.0);
        level[(size_t) which] = target / std::sqrt (std::max (energy, 1e-30) / 3.0);
    }
    reset();
    amount = 0.0;
}

void Hiss::reset()
{
    quiet = quietMax;
    for (auto& ch : z)
        for (auto& s : ch)
            s[0] = s[1] = 0.0;
}

void Hiss::process (float* l, float* r, int n, int64_t frame0, Kind kind, bool on)
{
    if (amount > 0.0 && kind != shapeNow && (kind == Kind::black || kind == Kind::grey))
        reset();  // another machine: its own shape from silence
    if (kind == Kind::black || kind == Kind::grey)
        shapeNow = kind;
    const bool machine = on && (kind == Kind::black || kind == Kind::grey);
    float* io[2] { l, r };
    for (int i = 0; i < n; ++i)
    {
        quiet = std::abs (io[0][i]) + std::abs (io[1][i]) > 1e-7f ? 0 : std::min (quiet + 1, quietMax);
        const bool sounding = machine && quiet < quietMax;
        if (! sounding && amount <= 0.0)
        {
            if (z[0][0][0] != 0.0 || z[1][0][0] != 0.0)
                for (auto& ch : z)
                    for (auto& s : ch)
                        s[0] = s[1] = 0.0;
            continue;
        }
        amount = std::clamp (amount + (sounding ? fade : -fade), 0.0, 1.0);
        const int w = shapeNow == Kind::grey ? 1 : 0;
        uint64_t key = (uint64_t) (frame0 + i) * 2u;
        for (int ch = 0; ch < 2; ++ch, ++key)
        {
            uint64_t h = key + 0x9e3779b97f4a7c15ull;
            h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ull;
            h = (h ^ (h >> 27)) * 0x94d049bb133111ebull;
            h ^= h >> 31;
            double x = ((double) (h >> 11) * (1.0 / 9007199254740992.0)) * 2.0 - 1.0;
            for (int k = 0; k < sections[(size_t) w]; ++k)
            {
                const auto& b = shape[(size_t) w][(size_t) k];
                const double y = b.b0 * x + z[ch][k][0];
                z[ch][k][0] = b.b1 * x - b.a1 * y + z[ch][k][1];
                z[ch][k][1] = b.b2 * x - b.a2 * y;
                x = y;
            }
            io[ch][i] += (float) (x * level[(size_t) w] * amount);
        }
    }
}

// --- purple's BRR -------------------------------------------------------------------------------------------

namespace brr
{
int decodeOne (int nibble, int shift, int filter, int s1, int s2)
{
    // the nibble shifted (a shift past 12 leaves only its sign, as the chip does), in 15-bit steps
    int s = shift <= 12 ? (nibble * (1 << shift)) >> 1 : (nibble < 0 ? -2048 : 0);
    // the filter on the last two samples (s1 doubled, s2 halved back to 15 bits), the chip's shifts
    const int p1 = s1, p2 = s2 >> 1;
    switch (filter)
    {
        case 1:  // + 15/16 s1
            s += p1 >> 1;
            s += (-p1) >> 5;
            break;
        case 2:  // + 61/32 s1 - 15/16 s2
            s += p1;
            s -= p2;
            s += p2 >> 4;
            s += (p1 * -3) >> 6;
            break;
        case 3:  // + 115/64 s1 - 13/16 s2
            s += p1;
            s -= p2;
            s += (p1 * -13) >> 7;
            s += (p2 * 3) >> 4;
            break;
        default: break;
    }
    // clamped to 16 bits, then doubled into 16 bits: a sum past the 15-bit range wraps
    s = std::clamp (s, -32768, 32767);
    return (int16_t) (s * 2);
}

namespace
{
// one block of 16 targets (16-bit values) from the history h1, h2: the filter and shift with the least squared error
// (the reference encoder's search, step for step: a nibble from the three around the ideal one, rounded half away from
// zero, the error summed until it is no better than the best so far; ties keep the first). flags: the end and loop bits
Block encodeBlock (const int16_t* x, int& h1, int& h2, int flags, bool plainOnly)
{
    double best = 1e300;
    Block out;
    int bh1 = 0, bh2 = 0;
    for (int filter = 0; filter < 4; ++filter)
    {
        if (filter != 0 && plainOnly)
            continue;
        for (int shift = 0; shift <= 12; ++shift)
        {
            int a = h1, c = h2;
            double err = 0.0;
            Block b;
            const double step = shift != 0 ? (double) (1 << shift) : 1.0;  // the output's step per nibble step
            for (int i = 0; i < blockSamples && err < best; ++i)
            {
                const int base = decodeOne (0, shift, filter, a, c);  // the prediction with a zero nibble
                const auto ideal = (int) ((x[i] - base) / step + (x[i] >= base ? 0.5 : -0.5));
                int bn = 0, bs = 0;
                double be = 1e300;
                for (int k = ideal - 1; k <= ideal + 1; ++k)
                {
                    const int n = std::clamp (k, -8, 7);
                    const int v = decodeOne (n, shift, filter, a, c);
                    const double e = (double) (v - x[i]) * (double) (v - x[i]);
                    if (e < be)
                    {
                        be = e;
                        bn = n;
                        bs = v;
                    }
                }
                err += be;
                b.nibble[i] = (int8_t) bn;
                c = a;
                a = bs;
            }
            if (err < best)
            {
                best = err;
                b.header = (uint8_t) (shift << 4 | filter << 2 | flags);
                out = b;
                bh1 = a;
                bh2 = c;
            }
        }
    }
    h1 = bh1;
    h2 = bh2;
    return out;
}
} // namespace

std::vector<Block> encode (const int16_t* x, int64_t n, int loopBlock, const std::atomic<bool>* cancel)
{
    std::vector<Block> blocks;
    if (n <= 0)
        return blocks;
    const int64_t nb = (n + blockSamples - 1) / blockSamples;
    blocks.reserve ((size_t) nb);
    std::array<int16_t, blockSamples> t {};
    auto targets = [&] (int64_t b) {
        for (int j = 0; j < blockSamples; ++j)
            t[(size_t) j] = b * blockSamples + j < n ? x[b * blockSamples + j] : (int16_t) 0;
        return t.data();
    };
    const bool loop = loopBlock >= 0 && loopBlock < nb;
    int h1 = 0, h2 = 0;
    for (int64_t b = 0; b < nb; ++b)
    {
        if (cancel != nullptr && (b & 0xfff) == 0 && cancel->load())
            return blocks;
        const int flags = b == nb - 1 ? (loop ? 3 : 1) : 0;
        blocks.push_back (encodeBlock (targets (b), h1, h2, flags, b == 0));
    }
    // a loop: encoded twice more from where its end leaves the history, so its seam decodes as the chip plays it round
    if (loop)
        for (int pass = 0; pass < 2; ++pass)
            for (int64_t b = loopBlock; b < nb; ++b)
            {
                if (cancel != nullptr && (b & 0xfff) == 0 && cancel->load())
                    return blocks;
                blocks[(size_t) b] = encodeBlock (targets (b), h1, h2, b == nb - 1 ? 3 : 0, false);
            }
    return blocks;
}

std::vector<Block> encode (const float* x, int64_t n, int loopBlock, const std::atomic<bool>* cancel)
{
    std::vector<int16_t> v ((size_t) std::max<int64_t> (n, 0));
    for (int64_t i = 0; i < n; ++i)
    {
        const double q = std::nearbyint ((double) x[i] * 32768.0);
        v[(size_t) i] = std::isfinite (q) ? (int16_t) std::clamp (q, -32768.0, 32767.0) : (int16_t) 0;
    }
    return encode (v.data(), n, loopBlock, cancel);
}

std::vector<uint8_t> bytes (const std::vector<Block>& blocks)
{
    std::vector<uint8_t> out (blocks.size() * (size_t) blockBytes);
    for (size_t b = 0; b < blocks.size(); ++b)
    {
        out[b * blockBytes] = blocks[b].header;
        for (int i = 0; i < blockSamples; i += 2)
            out[b * blockBytes + 1 + (size_t) (i / 2)]
                = (uint8_t) ((blocks[b].nibble[i] & 0x0f) << 4 | (blocks[b].nibble[i + 1] & 0x0f));
    }
    return out;
}

void decode (const std::vector<Block>& blocks, int16_t* out, int64_t n, int& s1, int& s2)
{
    int64_t at = 0;
    for (const auto& b : blocks)
        for (int j = 0; j < blockSamples && at < n; ++j, ++at)
        {
            const int v = decodeOne (b.nibble[j], b.shift(), b.filter(), s1, s2);
            s2 = s1;
            s1 = v;
            out[at] = (int16_t) v;
        }
    for (; at < n; ++at)
        out[at] = 0;  // (blocks given up on)
}

void decode (const std::vector<Block>& blocks, float* out, int64_t n, int& s1, int& s2)
{
    std::vector<int16_t> v ((size_t) std::max<int64_t> (n, 0));
    decode (blocks, v.data(), n, s1, s2);
    for (int64_t i = 0; i < n; ++i)
        out[i] = (float) v[(size_t) i] * (1.0f / 32768.0f);
}

void roundTrip (float* x, int64_t n, bool loop, const std::atomic<bool>* cancel)
{
    if (n <= 0)
        return;
    const auto blocks = encode (x, n, loop ? 0 : -1, cancel);
    int s1 = 0, s2 = 0;
    if (loop)
    {
        // the history at the loop's start is what its end leaves: the whole blocks decoded once from silence
        const int64_t all = (int64_t) blocks.size() * blockSamples;
        std::vector<int16_t> first ((size_t) all);
        decode (blocks, first.data(), all, s1, s2);
    }
    decode (blocks, x, n, s1, s2);
}
} // namespace brr

// --- purple's gaussian read ----------------------------------------------------------------------------------

namespace gauss
{
namespace
{
// the console's interpolation table as published (512 entries, the right half of a gaussian-shaped impulse)
constexpr int16_t values[512] = {
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   2,   2,   2,   2,   2,
    2,   2,   3,   3,   3,   3,   3,   4,   4,   4,   4,   4,   5,   5,   5,   5,
    6,   6,   6,   6,   7,   7,   7,   8,   8,   8,   9,   9,   9,  10,  10,  10,
    11,  11,  11,  12,  12,  13,  13,  14,  14,  15,  15,  15,  16,  16,  17,  17,
    18,  19,  19,  20,  20,  21,  21,  22,  23,  23,  24,  24,  25,  26,  27,  27,
    28,  29,  29,  30,  31,  32,  32,  33,  34,  35,  36,  36,  37,  38,  39,  40,
    41,  42,  43,  44,  45,  46,  47,  48,  49,  50,  51,  52,  53,  54,  55,  56,
    58,  59,  60,  61,  62,  64,  65,  66,  67,  69,  70,  71,  73,  74,  76,  77,
    78,  80,  81,  83,  84,  86,  87,  89,  90,  92,  94,  95,  97,  99, 100, 102,
    104, 106, 107, 109, 111, 113, 115, 117, 118, 120, 122, 124, 126, 128, 130, 132,
    134, 137, 139, 141, 143, 145, 147, 150, 152, 154, 156, 159, 161, 163, 166, 168,
    171, 173, 175, 178, 180, 183, 186, 188, 191, 193, 196, 199, 201, 204, 207, 210,
    212, 215, 218, 221, 224, 227, 230, 233, 236, 239, 242, 245, 248, 251, 254, 257,
    260, 263, 267, 270, 273, 276, 280, 283, 286, 290, 293, 297, 300, 304, 307, 311,
    314, 318, 321, 325, 328, 332, 336, 339, 343, 347, 351, 354, 358, 362, 366, 370,
    374, 378, 381, 385, 389, 393, 397, 401, 405, 410, 414, 418, 422, 426, 430, 434,
    439, 443, 447, 451, 456, 460, 464, 469, 473, 477, 482, 486, 491, 495, 499, 504,
    508, 513, 517, 522, 527, 531, 536, 540, 545, 550, 554, 559, 563, 568, 573, 577,
    582, 587, 592, 596, 601, 606, 611, 615, 620, 625, 630, 635, 640, 644, 649, 654,
    659, 664, 669, 674, 678, 683, 688, 693, 698, 703, 708, 713, 718, 723, 728, 732,
    737, 742, 747, 752, 757, 762, 767, 772, 777, 782, 787, 792, 797, 802, 806, 811,
    816, 821, 826, 831, 836, 841, 846, 851, 855, 860, 865, 870, 875, 880, 884, 889,
    894, 899, 904, 908, 913, 918, 923, 927, 932, 937, 941, 946, 951, 955, 960, 965,
    969, 974, 978, 983, 988, 992, 997,1001,1005,1010,1014,1019,1023,1027,1032,1036,
    1040,1045,1049,1053,1057,1061,1066,1070,1074,1078,1082,1086,1090,1094,1098,1102,
    1106,1109,1113,1117,1121,1125,1128,1132,1136,1139,1143,1146,1150,1153,1157,1160,
    1164,1167,1170,1174,1177,1180,1183,1186,1190,1193,1196,1199,1202,1205,1207,1210,
    1213,1216,1219,1221,1224,1227,1229,1232,1234,1237,1239,1241,1244,1246,1248,1251,
    1253,1255,1257,1259,1261,1263,1265,1267,1269,1270,1272,1274,1275,1277,1279,1280,
    1282,1283,1284,1286,1287,1288,1290,1291,1292,1293,1294,1295,1296,1297,1297,1298,
    1299,1300,1300,1301,1302,1302,1303,1303,1303,1304,1304,1304,1304,1304,1305,1305
};
} // namespace

const int16_t* table() { return values; }

int read (int phase, int a, int b, int c, int d)
{
    // at phase 0 the weights are 370, 1305, 374, 0 (on b), at 255 0, 374, 1305, 370 (on c); 2048 is unity. The chip
    // wraps the first three's sum to 16 bits before it adds the fourth (three loud samples of one sign in a row pop)
    phase = std::clamp (phase, 0, 255);
    const int16_t* fwd = values + 255 - phase;
    const int16_t* rev = values + phase;
    int out = (fwd[0] * a) >> 11;
    out += (fwd[256] * b) >> 11;
    out += (rev[256] * c) >> 11;
    out = (int16_t) out;
    out += (rev[0] * d) >> 11;
    return std::clamp (out, -32768, 32767) & ~1;
}

int step (double samplesPerTick)
{
    if (! std::isfinite (samplesPerTick) || samplesPerTick <= 0.0)
        return 1;
    return (int) std::clamp (std::nearbyint (samplesPerTick * 4096.0), 1.0, (double) maxStep);
}
} // namespace gauss

// --- purple's voice ---------------------------------------------------------------------------------------

namespace purple
{
int level (int g, double gain)
{
    // the envelope (GAIN direct 0x7f), its lowest bit cleared; the voice volume (the drive's gain on it); the mix's
    // 16-bit clamp; the master volume (the chip's last clamp adds nothing here: the echo is off)
    const int e = ((g * envelope) >> 11) & ~1;
    int amp;
    if (gain == 1.0)
        amp = (e * volume) >> 7;
    else
    {
        const double v = std::floor ((double) e * (double) volume * (std::isfinite (gain) ? gain : 1.0) / 128.0);
        amp = (int) std::clamp (v, -65536.0, 65535.0);
    }
    const int mix = std::clamp (amp, -32768, 32767);
    return (int16_t) ((mix * masterVolume) >> 7);
}
} // namespace purple

// --- purple's board after the voices ------------------------------------------------------------------------

void Board::prepare (double sampleRate)
{
    // the analog highpass s / (s + w) by the bilinear transform, prewarped at its corner
    const double k = std::tan (std::numbers::pi * circuit::purpleHighpassHz / sampleRate);
    b0 = 1.0 / (1.0 + k);
    a1 = (k - 1.0) / (k + 1.0);
    wetStep = 1.0 / (0.005 * sampleRate);
    reset();
    wet = 0.0;
}

void Board::reset()
{
    for (int ch = 0; ch < 2; ++ch)
        x1[ch] = y1[ch] = 0.0;
}

void Board::process (float* l, float* r, int n, bool on)
{
    float* io[2] { l, r };
    for (int i = 0; i < n; ++i)
    {
        if (! on && wet <= 0.0)
        {
            reset();  // out: the next switch in starts fresh
            return;
        }
        wet = std::clamp (wet + (on ? wetStep : -wetStep), 0.0, 1.0);
        for (int ch = 0; ch < 2; ++ch)
        {
            const double x = std::isfinite (io[ch][i]) ? (double) io[ch][i] : 0.0;
            double y = b0 * (x - x1[ch]) - a1 * y1[ch];
            if (std::abs (y) < 1e-30)
                y = 0.0;  // (no denormals)
            x1[ch] = x;
            y1[ch] = y;
            io[ch][i] = (float) (x + wet * (y - x));
        }
    }
}
} // namespace flipper::machine
