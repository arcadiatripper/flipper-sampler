// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The dice chop (0.5.0): where a roll of the die puts the new slices, from the sample's hits, a chaos amount and a
// seed. It keeps what must stay (locked markers, skipped parts) and the number of slices, and puts every new start
// on a zero crossing. The same request (seed, chaos, hits, sample) always gives the same starts.
//
// How chaos chooses:
//   0 %     the strongest hits only (the clearest 1.5 times as many as the slices it needs), spread out: a hit
//           far from the starts already taken counts for much more, so the slices come out fairly even
//   50 %    every hit can win; a strong one is still likelier, and spacing matters less
//   100 %   anywhere in the range, hits or not
// In between it slides: up to 50 % the pool of hits widens and the pull of strength and of spacing fades; past
// 50 % a growing share of the starts are free picks (the best of a few random places, fewer as chaos grows: more
// even at 60 %, plain random at 100 %). A start never lands inside a skipped part, never closer than minDist to
// another start, a staying marker or the range's end. A hit snaps to the zero crossing at or just before it (its
// attack stays whole), a free pick to the nearest one (the magnet's rule: the nearest within 10 ms).
#pragma once

#include "Audio.h"
#include "Slicer.h"

#include <utility>
#include <vector>

namespace flipper::dice
{
struct Request
{
    int64_t rangeStart = 0, rangeEnd = 0;  // the part being chopped, [start, end) in sample frames
    int slices = 0;                        // the slices the chop has in the range when done (staying ones included)
    std::vector<int64_t> staying;          // markers that stay where they are (any kind: locked, a skipped part's ends)
    std::vector<std::pair<int64_t, int64_t>> skipped;  // parts that are not slices, [start, end): no start inside
    std::vector<slicer::Hit> hits;         // the sample's hits (any order; found once at sensitivity 1)
    double chaos = 0.0;                    // 0..1
    uint64_t seed = 0;
    double sampleRate = 48000.0;
    int64_t minGap = 32;                   // the chop's own smallest gap between two markers (frames)
    const Audio* audio = nullptr;          // for the zero crossings (none: no snap)
};

// The new slice starts: the range's start first (exactly there, as every chop puts slice 1) when it is not a staying
// marker's already, then the rest in the order they were chosen. Together with the staying markers they make `slices` slices, or fewer only when the range
// has no room left. Any thread; allocates (the message thread's).
std::vector<int64_t> choose (const Request&);

// the smallest distance between two starts for this request (frames): a quarter of an even slice, at most 50 ms,
// at least minGap
int64_t minDistance (const Request&);

// A small, fast generator whose numbers are the same on every platform (std's distributions are not).
struct Random
{
    uint64_t state;
    explicit Random (uint64_t seed) : state (seed) {}
    uint64_t next()  // splitmix64
    {
        uint64_t z = (state += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    double unit() { return (double) (next() >> 11) * 0x1.0p-53; }  // [0, 1)
};
} // namespace flipper::dice
