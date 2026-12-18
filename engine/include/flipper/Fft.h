// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// A complex FFT of any length, for the machines' record paths (done when a sample loads, off the audio thread).
// Plan: mixed radix (4, 2, 3 and 5 by hand, other small primes directly, a prime factor past 64 through Bluestein's
// chirp on power-of-two transforms). Long transforms (a minute of audio is millions of points) go through
// `forwardLong` / `inverseLong`: rows x cols in place (the four-step method), so the only full-length memory is the
// data itself. Forward is sum x[j] e^(-2 pi i jk / n), inverse the same with +i; neither scales.
#pragma once

#include <atomic>
#include <complex>
#include <cstddef>
#include <memory>
#include <vector>

namespace flipper::fft
{
using cplx = std::complex<double>;

class Plan
{
public:
    explicit Plan (size_t n);
    ~Plan();
    size_t size() const { return n; }
    // in place; a plan is used by one thread at a time (it keeps its scratch)
    void forward (cplx* data);
    void inverse (cplx* data);

    // the length's prime factors, in the order the recursion takes them
    static std::vector<size_t> factor (size_t n);

private:
    struct Chirp;  // Bluestein's pieces for one large prime factor
    void work (cplx* out, const cplx* in, size_t stride, size_t f, size_t len);
    void butterfly (cplx* out, size_t twStride, size_t m, size_t p);
    Chirp* chirpFor (size_t p);

    size_t n = 0;
    std::vector<size_t> factors;
    std::vector<cplx> tw;            // e^(-2 pi i k / n)
    std::vector<cplx> scratch, buf;  // a butterfly's p values; the out-of-place pass
    std::vector<std::unique_ptr<Chirp>> chirps;
};

// rows * cols points in place. forwardLong: data in natural order -> the spectrum transposed: X[k1 + rows * k2] at
// data[k1 * cols + k2] (k1 < rows, k2 < cols). inverseLong undoes it: the spectrum laid out that way -> natural order.
// cancel: give up (the data is then unspecified)
void forwardLong (cplx* data, size_t rows, size_t cols, const std::atomic<bool>* cancel = nullptr);
void inverseLong (cplx* data, size_t rows, size_t cols, const std::atomic<bool>* cancel = nullptr);
} // namespace flipper::fft
