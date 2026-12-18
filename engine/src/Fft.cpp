// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Fft.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace flipper::fft
{
namespace
{
constexpr size_t largePrime = 64;  // a factor past this goes through Bluestein's chirp

size_t nextPow2 (size_t v)
{
    size_t p = 1;
    while (p < v)
        p <<= 1;
    return p;
}

// e^(-2 pi i k / n), the angle reduced first (k mod n) so a long transform's twiddles are as exact as a short one's
cplx root (size_t k, size_t n)
{
    k %= n;
    return std::polar (1.0, -2.0 * std::numbers::pi * (double) k / (double) n);
}
} // namespace

// Bluestein: a p-point DFT as a circular convolution with a chirp, done with power-of-two FFTs of length m >= 2p - 1
struct Plan::Chirp
{
    size_t p = 0, m = 0;
    std::vector<cplx> a, bHat, work;
    std::unique_ptr<Plan> plan;

    explicit Chirp (size_t prime) : p (prime), m (nextPow2 (2 * prime - 1)), a (prime), bHat (m), work (m)
    {
        plan = std::make_unique<Plan> (m);
        for (size_t j = 0; j < p; ++j)
        {
            // j^2 mod 2p keeps the angle small (the chirp's period is 2p)
            const auto k = (unsigned long long) j * j % (2 * p);
            const double angle = std::numbers::pi * (double) k / (double) p;
            a[j] = std::polar (1.0, -angle);
            bHat[j] = std::polar (1.0, angle);
            if (j > 0)
                bHat[m - j] = bHat[j];
        }
        plan->forward (bHat.data());
    }

    void dft (cplx* x)
    {
        for (size_t j = 0; j < m; ++j)
            work[j] = j < p ? x[j] * a[j] : cplx {};
        plan->forward (work.data());
        for (size_t j = 0; j < m; ++j)
            work[j] *= bHat[j];
        plan->inverse (work.data());
        const double scale = 1.0 / (double) m;
        for (size_t r = 0; r < p; ++r)
            x[r] = a[r] * work[r] * scale;
    }
};

std::vector<size_t> Plan::factor (size_t v)
{
    std::vector<size_t> f;
    while (v > 1 && v % 4 == 0)
    {
        f.push_back (4);
        v /= 4;
    }
    while (v > 1 && v % 2 == 0)
    {
        f.push_back (2);
        v /= 2;
    }
    for (size_t p = 3; v > 1;)
    {
        if (p * p > v)
            p = v;
        if (v % p == 0)
        {
            f.push_back (p);
            v /= p;
        }
        else
            p += 2;
    }
    return f;
}

Plan::Plan (size_t length) : n (std::max<size_t> (1, length))
{
    factors = factor (n);
    tw.resize (n);
    for (size_t k = 0; k < n; ++k)
        tw[k] = root (k, n);
    size_t widest = 4;
    for (size_t p : factors)
        widest = std::max (widest, p);
    scratch.resize (widest);
    buf.resize (n);
    for (size_t p : factors)
        if (p > largePrime && chirpFor (p) == nullptr)
            chirps.push_back (std::make_unique<Chirp> (p));
}

Plan::~Plan() = default;

Plan::Chirp* Plan::chirpFor (size_t p)
{
    for (auto& c : chirps)
        if (c->p == p)
            return c.get();
    return nullptr;
}

void Plan::forward (cplx* data)
{
    if (n == 1)
        return;
    work (buf.data(), data, 1, 0, n);
    std::copy (buf.begin(), buf.end(), data);
}

void Plan::inverse (cplx* data)
{
    for (size_t i = 0; i < n; ++i)
        data[i] = std::conj (data[i]);
    forward (data);
    for (size_t i = 0; i < n; ++i)
        data[i] = std::conj (data[i]);
}

void Plan::work (cplx* out, const cplx* in, size_t stride, size_t f, size_t len)
{
    const size_t p = factors[f], m = len / p;
    if (m == 1)
        for (size_t q = 0; q < p; ++q)
            out[q] = in[q * stride];
    else
        for (size_t q = 0; q < p; ++q)
            work (out + q * m, in + q * stride, stride * p, f + 1, m);
    butterfly (out, n / len, m, p);
}

void Plan::butterfly (cplx* out, size_t s, size_t m, size_t p)
{
    const cplx* t = tw.data();
    switch (p)
    {
        case 2:
            for (size_t k = 0; k < m; ++k)
            {
                const cplx a = out[k], b = out[k + m] * t[k * s];
                out[k] = a + b;
                out[k + m] = a - b;
            }
            return;
        case 4:
            for (size_t k = 0; k < m; ++k)
            {
                const cplx x0 = out[k], x1 = out[k + m] * t[k * s], x2 = out[k + 2 * m] * t[2 * k * s], x3 = out[k + 3 * m] * t[3 * k * s];
                const cplx t0 = x0 + x2, t1 = x0 - x2, t2 = x1 + x3, t3 = x1 - x3;
                const cplx jt3 { -t3.imag(), t3.real() };  // i * t3
                out[k] = t0 + t2;
                out[k + m] = t1 - jt3;
                out[k + 2 * m] = t0 - t2;
                out[k + 3 * m] = t1 + jt3;
            }
            return;
        case 3:
        {
            const double h = std::sqrt (3.0) / 2.0;
            for (size_t k = 0; k < m; ++k)
            {
                const cplx x0 = out[k], x1 = out[k + m] * t[k * s], x2 = out[k + 2 * m] * t[2 * k * s];
                const cplx sum = x1 + x2, d = x1 - x2;
                const cplx r = x0 - 0.5 * sum, jd { -d.imag() * h, d.real() * h };  // i (sqrt 3 / 2) d
                out[k] = x0 + sum;
                out[k + m] = r - jd;
                out[k + 2 * m] = r + jd;
            }
            return;
        }
        case 5:
        {
            const double c1 = std::cos (2.0 * std::numbers::pi / 5.0), c2 = std::cos (4.0 * std::numbers::pi / 5.0);
            const double s1 = std::sin (2.0 * std::numbers::pi / 5.0), s2 = std::sin (4.0 * std::numbers::pi / 5.0);
            for (size_t k = 0; k < m; ++k)
            {
                const cplx x0 = out[k], x1 = out[k + m] * t[k * s], x2 = out[k + 2 * m] * t[2 * k * s], x3 = out[k + 3 * m] * t[3 * k * s],
                           x4 = out[k + 4 * m] * t[4 * k * s];
                const cplx a1 = x1 + x4, b1 = x1 - x4, a2 = x2 + x3, b2 = x2 - x3;
                const cplx r1 = x0 + c1 * a1 + c2 * a2, r2 = x0 + c2 * a1 + c1 * a2;
                const cplx i1 = s1 * b1 + s2 * b2, i2 = s2 * b1 - s1 * b2;
                const cplx j1 { -i1.imag(), i1.real() }, j2 { -i2.imag(), i2.real() };
                out[k] = x0 + a1 + a2;
                out[k + m] = r1 - j1;
                out[k + 4 * m] = r1 + j1;
                out[k + 2 * m] = r2 - j2;
                out[k + 3 * m] = r2 + j2;
            }
            return;
        }
        default: break;
    }
    // any other prime: Bluestein's chirp (large) or directly (small)
    cplx* x = scratch.data();
    Chirp* chirp = p > largePrime ? chirpFor (p) : nullptr;
    const size_t step = n / p;  // e^(-2 pi i / p) = tw[step]
    for (size_t k = 0; k < m; ++k)
    {
        for (size_t q = 0; q < p; ++q)
            x[q] = q == 0 ? out[k] : out[k + q * m] * t[(q * k * s) % n];
        if (chirp != nullptr)
        {
            chirp->dft (x);
            for (size_t r = 0; r < p; ++r)
                out[k + r * m] = x[r];
            continue;
        }
        for (size_t r = 0; r < p; ++r)
        {
            cplx sum = x[0];
            for (size_t q = 1; q < p; ++q)
                sum += x[q] * t[((q * r) % p) * step];
            out[k + r * m] = sum;
        }
    }
}

// --- long transforms -----------------------------------------------------------------------------------------

namespace
{
// X[k1 + R k2] = sum over n2 of w_C^(n2 k2) w_N^(n2 k1) [sum over n1 of x[n1 C + n2] w_R^(n1 k1)]
void longTransform (cplx* data, size_t rows, size_t cols, bool inverse, const std::atomic<bool>* cancel)
{
    const size_t n = rows * cols;
    if (n <= 1)
        return;
    auto stop = [cancel] { return cancel != nullptr && cancel->load (std::memory_order_relaxed); };
    if (inverse)
        for (size_t i = 0; i < n; ++i)
            data[i] = std::conj (data[i]);
    Plan rowPlan (rows), colPlan (cols);
    std::vector<cplx> column (rows);
    if (! inverse)
    {
        // columns: the rows-point transforms, then the twiddles, the result transposed in place of the column
        for (size_t n2 = 0; n2 < cols; ++n2)
        {
            if ((n2 & 63) == 0 && stop())
                return;
            for (size_t n1 = 0; n1 < rows; ++n1)
                column[n1] = data[n1 * cols + n2];
            rowPlan.forward (column.data());
            for (size_t k1 = 0; k1 < rows; ++k1)
                data[k1 * cols + n2] = column[k1] * root (n2 * k1, n);
        }
        for (size_t k1 = 0; k1 < rows; ++k1)
        {
            if ((k1 & 63) == 0 && stop())
                return;
            colPlan.forward (data + k1 * cols);
        }
    }
    else
    {
        // the forward steps undone in reverse order (conjugated: the same transforms)
        for (size_t k1 = 0; k1 < rows; ++k1)
        {
            if ((k1 & 63) == 0 && stop())
                return;
            colPlan.forward (data + k1 * cols);
        }
        for (size_t n2 = 0; n2 < cols; ++n2)
        {
            if ((n2 & 63) == 0 && stop())
                return;
            for (size_t k1 = 0; k1 < rows; ++k1)
                column[k1] = data[k1 * cols + n2] * root (n2 * k1, n);
            rowPlan.forward (column.data());
            for (size_t n1 = 0; n1 < rows; ++n1)
                data[n1 * cols + n2] = column[n1];
        }
    }
    if (inverse)
        for (size_t i = 0; i < n; ++i)
            data[i] = std::conj (data[i]);
}
} // namespace

void forwardLong (cplx* data, size_t rows, size_t cols, const std::atomic<bool>* cancel)
{
    longTransform (data, rows, cols, false, cancel);
}

void inverseLong (cplx* data, size_t rows, size_t cols, const std::atomic<bool>* cancel)
{
    longTransform (data, rows, cols, true, cancel);
}
} // namespace flipper::fft
