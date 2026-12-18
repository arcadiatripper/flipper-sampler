// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Repitch playback (varispeed) with a windowed sinc whose cutoff follows the rate (cutoff = min(1, 1/rate)),
// so pitching up does not alias. A sample-exact port of proto/flipper/interp.py ("sinc" kernel):
//   taps k = -half+1 .. half around floor(pos), half = ceil(16 / cutoff), Kaiser window (beta 8) sampled on
//   the integer grid and read linearly at each tap distance, zeros outside the sample.
#pragma once

#include "Audio.h"

#include <atomic>

namespace flipper::interp
{
constexpr int sincHalf = 16;
constexpr double kaiserBeta = 8.0;
constexpr double maxRate = 16.0;  // four octaves of melody repitch
constexpr int maxHalf = (int) (sincHalf * maxRate);

// The taps for one read position: h[t] belongs to sample floor(pos) - half + 1 + t.
struct Taps
{
    int half = sincHalf;
    double h[2 * maxHalf] {};
};

double clampRate (double rate);
int halfFor (double rate);
const double* kaiser (int half);  // 2 * half + 1 window values (cached, safe to call from any thread)
void sincTaps (double frac, double rate, Taps&);

// value of one channel (n frames) at floor(pos) = i with the taps for frac(pos)
double read (const float* x, int64_t n, int64_t i, const Taps&);         // zeros outside [0, n)
double readWrapped (const float* x, int64_t n, int64_t i, const Taps&);  // the sample repeats (loops)

int64_t repitchLength (int64_t n, double rate);  // floor ((n - 1) / rate) + 1
Audio repitch (const Audio& x, double rate);     // the whole sample at rate (2 = an octave up, half as long)
Audio resample (const Audio& x, double newSampleRate);  // any ratio (above maxRate: readAny)

// (0.7.0 sweep) nOut frames read at `rate` source frames a frame, at any rate: up to maxRate exactly repitch's read,
// above it the same kernel unclamped (cutoff 1 / rate, its taps as wide as that needs), so a copy far below the
// source's rate (192 kHz into 8 kHz) keeps its pitch and length and does not alias. wrapped: the sample repeats
// (loops). cancel is polled every few thousand frames (a cancelled read returns what it has, the rest silent).
Audio readAny (const Audio& x, double rate, int64_t nOut, bool wrapped = false, const std::atomic<bool>* cancel = nullptr);
int64_t readAnyLength (int64_t n, double rate);  // floor ((n - 1) / rate) + 1, the rate unclamped
} // namespace flipper::interp
