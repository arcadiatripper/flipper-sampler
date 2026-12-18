// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Offline time-stretch / pitch-shift of a whole buffer: speed 0.5 = half as fast (twice as long), semitones =
// key change, the two independent. Output length = round(n / speed).
//   signalsmith  Signalsmith Stretch (MIT), default preset, aligned the way python-stretch renders
//                (the reference the listening rounds used)
//   rubberband   Rubber Band R3 "finer" (GPL-2+), offline mode: the cleanest attacks, ~8x real time
#pragma once

#include "Audio.h"

#include <atomic>

namespace flipper::stretch
{
enum class Backend : uint8_t { signalsmith, rubberband };

int64_t outputLength (int64_t n, double speed);
Audio signalsmith (const Audio& x, double speed, double semitones, const std::atomic<bool>* cancel = nullptr);  // cancelled: empty
bool haveRubberBand();
// cancel is polled between chunks; a cancelled render returns an empty buffer
Audio rubberband (const Audio& x, double speed, double semitones, const std::atomic<bool>* cancel = nullptr);
Audio render (const Audio& x, double speed, double semitones, Backend, const std::atomic<bool>* cancel = nullptr);
} // namespace flipper::stretch
