// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Dice.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace flipper::dice
{
namespace
{
bool inSkipped (const Request& r, int64_t p)
{
    for (auto& [a, b] : r.skipped)
        if (p >= a && p < b)
            return true;
    return false;
}

// the range less its skipped parts
int64_t freeLength (const Request& r)
{
    int64_t len = r.rangeEnd - r.rangeStart;
    for (auto& [a, b] : r.skipped)
        len -= std::max<int64_t> (0, std::min (b, r.rangeEnd) - std::max (a, r.rangeStart));
    return std::max<int64_t> (0, len);
}

double rateOf (const Request& r) { return r.sampleRate > 0.0 && std::isfinite (r.sampleRate) ? r.sampleRate : 48000.0; }

struct Chooser
{
    const Request& r;
    int64_t minDist, gap, near;
    double ideal;
    Random rng;
    std::vector<int64_t> taken;  // in the range: the staying markers and the starts chosen so far

    Chooser (const Request& req)
        : r (req), minDist (minDistance (req)), gap (std::max<int64_t> (1, req.minGap)),
          near ((int64_t) std::llround (0.01 * rateOf (req))),
          ideal (std::max (1.0, (double) freeLength (req) / (double) std::max (1, req.slices))), rng (req.seed)
    {
        for (auto p : r.staying)
            if (p >= r.rangeStart && p < r.rangeEnd)
                taken.push_back (p);
    }

    // a start can go here: in the range, not in a skipped part, `dist` from every start and from the range's end
    bool fits (int64_t p, int64_t dist) const
    {
        if (p < r.rangeStart || p >= r.rangeEnd || r.rangeEnd - p < dist || inSkipped (r, p))
            return false;
        for (auto t : taken)
            if (std::abs (t - p) < dist)
                return false;
        return true;
    }

    // how far the nearest start (or the range's edge) is
    int64_t room (int64_t p) const
    {
        int64_t d = std::min (p - r.rangeStart, r.rangeEnd - p);
        for (auto t : taken)
            d = std::min (d, std::abs (t - p));
        return std::max<int64_t> (0, d);
    }

    // the magnet's zero crossing (direction 0) or the one at or before (-1, then the nearest when there is none)
    int64_t snap (int64_t p, bool hit) const
    {
        const auto* a = r.audio;
        if (a == nullptr || a->channels() <= 0 || a->frames() < 2)
            return p;
        const float* ch[2] { a->channel (0), a->channel (1) };
        const int n = std::min (2, a->channels());
        auto z = slicer::zeroCrossing (ch, n, a->frames(), p, near, hit ? -1 : 0);
        if (hit && z == p)  // none before it (or one right at it): the nearest, as the magnet
            z = slicer::zeroCrossing (ch, n, a->frames(), p, near, 0);
        return z;
    }

    // a place drawn evenly over every frame a start fits (-1 = none left)
    int64_t uniformPlace()
    {
        const int64_t lo = r.rangeStart, hi = r.rangeEnd - minDist;  // [lo, hi]
        if (hi < lo)
            return -1;
        std::vector<std::pair<int64_t, int64_t>> blocked;  // [a, b]
        for (auto t : taken)
            blocked.emplace_back (t - minDist + 1, t + minDist - 1);
        for (auto& [a, b] : r.skipped)
            if (b > a)
                blocked.emplace_back (a, b - 1);
        std::sort (blocked.begin(), blocked.end());
        std::vector<std::pair<int64_t, int64_t>> open;
        int64_t at = lo;
        for (auto& [a, b] : blocked)
        {
            if (b < at)
                continue;
            if (a > hi)
                break;
            if (a > at)
                open.emplace_back (at, std::min (a - 1, hi));
            at = std::max (at, b + 1);
            if (at > hi)
                break;
        }
        if (at <= hi)
            open.emplace_back (at, hi);
        int64_t total = 0;
        for (auto& [a, b] : open)
            total += b - a + 1;
        if (total <= 0)
            return -1;
        auto k = std::min (total - 1, (int64_t) (rng.unit() * (double) total));
        for (auto& [a, b] : open)
        {
            if (k <= b - a)
                return a + k;
            k -= b - a + 1;
        }
        return open.back().second;
    }

    // a free pick: the best of `tries` places (the one with the most room), on its zero crossing
    int64_t freePick (int tries)
    {
        int64_t best = -1;
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            best = -1;
            int64_t bestRoom = -1;
            for (int t = 0; t < tries; ++t)
            {
                const auto p = uniformPlace();
                if (p < 0)
                    return -1;
                if (const auto d = room (p); d > bestRoom)
                {
                    best = p;
                    bestRoom = d;
                }
            }
            const auto z = snap (best, false);
            if (fits (z, gap))
                return z;
        }
        return best;  // no crossing that fits: where it was drawn
    }
};
} // namespace

int64_t minDistance (const Request& r)
{
    const double ideal = (double) freeLength (r) / (double) std::max (1, r.slices);
    const double most = 0.05 * rateOf (r);
    return std::max<int64_t> (std::max<int64_t> (1, r.minGap), (int64_t) std::llround (std::min (most, ideal * 0.25)));
}

std::vector<int64_t> choose (const Request& r)
{
    std::vector<int64_t> out;
    if (r.rangeEnd <= r.rangeStart || r.slices <= 0)
        return out;
    const double chaos = std::isfinite (r.chaos) ? std::clamp (r.chaos, 0.0, 1.0) : 0.0;
    Chooser c (r);

    // slice 1 starts at the range's start (as every chop), unless a staying marker is there already or it is skipped
    int have = 0;
    for (auto p : c.taken)
        have += inSkipped (r, p) ? 0 : 1;
    bool startTaken = inSkipped (r, r.rangeStart);
    for (auto p : r.staying)
        startTaken = startTaken || std::abs (p - r.rangeStart) < c.gap;
    if (! startTaken)
    {
        out.push_back (r.rangeStart);
        c.taken.push_back (r.rangeStart);
        ++have;
    }
    int need = r.slices - have;
    if (need <= 0)
        return out;

    // the hits that can be starts, the clearest first (a hit in the range's first 10 ms is its start)
    struct Candidate
    {
        int64_t pos;
        double margin;
        bool used = false;
    };
    std::vector<Candidate> hits;
    for (auto& h : r.hits)
        if (h.start >= r.rangeStart + c.near && std::isfinite (h.margin) && c.fits (h.start, c.minDist))
            hits.push_back ({ h.start, h.margin });
    std::sort (hits.begin(), hits.end(), [] (const Candidate& a, const Candidate& b) {
        return a.margin != b.margin ? a.margin > b.margin : a.pos < b.pos;
    });
    const int n = (int) hits.size();
    const int base = std::min (n, std::max (need, (int) std::ceil (1.5 * need)));
    const int pool = chaos >= 0.5 ? n : std::min (n, base + (int) std::llround ((double) (n - base) * chaos / 0.5));
    const double pFree = std::max (0.0, 2.0 * chaos - 1.0);
    const double strengthPow = 2.0 * (1.0 - chaos), spacingPow = 6.0 * (1.0 - chaos);
    const int tries = 1 + (int) std::llround (6.0 * (1.0 - chaos));

    // a hit from the pool (none fits any more: the next ones down the list), weighted by its rank and its room
    auto hitPick = [&]() -> int64_t {
        std::vector<std::pair<int, double>> weights;
        for (int limit : { pool, n })
        {
            double total = 0.0;
            weights.clear();
            for (int i = 0; i < limit; ++i)
            {
                auto& h = hits[(size_t) i];
                if (h.used || ! c.fits (h.pos, c.minDist))
                    continue;
                const double strength = (double) (limit - i) / (double) limit;
                const double spacing = std::min (1.0, (double) c.room (h.pos) / c.ideal);
                const double w = std::pow (strength, strengthPow) * std::pow (spacing, spacingPow);
                weights.emplace_back (i, std::isfinite (w) ? w : 0.0);
                total += weights.back().second;
            }
            if (weights.empty())
                continue;
            int chosen = weights.front().first;
            if (total > 0.0)
            {
                double u = c.rng.unit() * total;
                for (auto& [i, w] : weights)
                {
                    chosen = i;
                    if (u < w)
                        break;
                    u -= w;
                }
            }
            auto& h = hits[(size_t) chosen];
            h.used = true;
            const auto z = c.snap (h.pos, true);
            return c.fits (z, c.gap) ? z : h.pos;
        }
        return -1;
    };

    while (need > 0)
    {
        const bool free = c.rng.unit() < pFree;
        int64_t pos = free ? c.freePick (tries) : hitPick();
        if (pos < 0 && ! free)
            pos = c.freePick (tries);  // no hit fits any more: anywhere that does
        if (pos < 0)
            break;  // no room left
        out.push_back (pos);
        c.taken.push_back (pos);
        --need;
    }
    return out;
}
} // namespace flipper::dice
