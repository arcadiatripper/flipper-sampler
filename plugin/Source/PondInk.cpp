// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// ink: suminagashi (floating ink). Every hit drops ink into still water: it blooms into rings that push the older
// ink aside (area-preserving, so colours never overlap and never turn to mud), the water curls them into marbled
// swirls, then a drop of clear water opens each bloom into thin rings that fade away. Ink boundaries are closed
// curves moved by closed-form flows (the maths of marbling), drawn back to front as smooth filled paths. A reversed
// slice starts with its rings already there, faint and curled: they unwind and gather into one bead that lifts off.
// A line-by-line port of the pond lab's ink.js (same numbers, same order of drawing and of random numbers). The look
// draws in points, as the lab's does on the canvas the lab has already scaled to device pixels; its one transform,
// scale (1, 1 / K), is the view's tilt and stays as it is. The lab's curves are Float64Arrays: doubles here.
// The lab's objects point at each other (a curve at its drop and at the curve it was born on, which may have left the
// list already; a flow at the one drop it turns): shared_ptrs here. The walk down a curve's parents skips finished
// ink once for all (a finished drop never comes back, so it answers the same), so a long busy beat does not keep every
// curve it ever drew alive through their children.
#include "PondCanvas.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace pond
{
namespace
{
constexpr double PI = juce::MathConstants<double>::pi;
constexpr double K = 1.35;  // the pond is seen a little from the side (plan y = screen y * K)
constexpr int STEPS = 24;   // fade ramp steps (precomputed colours, no per-frame allocation)
constexpr double MAX2 = 3.8 * 3.8, MIN2 = 1.2 * 1.2;
constexpr int MAXN = 220;
constexpr double SHEAR = 0.12;  // the water drifts: a slow shear along the strip (1/s)
constexpr int BUDGET = 1500;    // most live curve points before the oldest ink is cleared early

double jsRound (double v) { return std::floor (v + 0.5); }  // JavaScript's Math.round

// JavaScript's (v >>> 0) for a whole number
uint32_t uint32Of (double v) { return (uint32_t) (int64_t) std::trunc (v); }

// the lab's util.mix on hex colours: channel by channel, rounded to whole numbers (t a double, as in the lab)
juce::Colour mix (juce::Colour a, juce::Colour b, double t)
{
    auto ch = [t] (juce::uint8 x, juce::uint8 y) {
        const double v = (double) x + ((double) y - (double) x) * t;
        return (juce::uint8) juce::jlimit (0.0, 255.0, jsRound (v));
    };
    return juce::Colour (ch (a.getRed(), b.getRed()), ch (a.getGreen(), b.getGreen()), ch (a.getBlue(), b.getBlue()));
}

// ring patterns, by radius from the rim inwards: [radius fraction where the band starts, colour, hairline]
// colour 0 deep, 1 light, 3 between; hairline = a thin line of clear water drawn on the band's rim, as in suminagashi
struct Band
{
    double rho;
    int ci, e;
};
struct Rings
{
    int n;
    Band b[5];
};
constexpr Rings RINGS[4][2] {
    { { 5, { { 1, 0, 0 }, { 0.84, 1, 1 }, { 0.67, 3, 1 }, { 0.49, 1, 1 }, { 0.3, 0, 1 } } },  // low (kick)
      { 5, { { 1, 0, 0 }, { 0.82, 3, 1 }, { 0.64, 1, 1 }, { 0.47, 0, 1 }, { 0.33, 1, 1 } } } },
    { { 3, { { 1, 0, 0 }, { 0.77, 1, 1 }, { 0.46, 0, 1 } } },  // mid (snare)
      { 3, { { 1, 1, 0 }, { 0.8, 0, 1 }, { 0.5, 1, 1 } } } },
    { { 2, { { 1, 0, 0 }, { 0.45, 1, 0 } } }, { 1, { { 1, 0, 0 } } } },                 // high (hat)
    { { 2, { { 1, 1, 0 }, { 0.62, 0, 0 } } }, { 2, { { 1, 0, 0 }, { 0.55, 1, 0 } } } },  // open hat
};

// one band of a drop: the emitted-area fraction where it starts, its colour, its hairline
struct Ring
{
    double f = 0;
    int ci = 0, e = 0;
};

using Ramp = std::array<juce::Colour, STEPS + 1>;

struct Drop
{
    double x = 0, y = 0, born = 0, A = 0, a = 0, dur = 0, life = 0;
    std::array<Ring, 5> pat {};
    int npat = 0, next = 0, nc = 0;
    bool rev = false;
    juce::Colour colour, deep;
    std::array<Ramp, 4> ramps {};
    Ramp halo {};
    double k = 1;
    int kind = 0;
    double R = 0;
    bool clear = false;  // (the lab keeps its clear-water curve here; only whether there is one is read)
    double ca = 0;
    bool end = false;
    double room = 0;
    double cut = 0;  // when the budget cleared it early (0: not, as the lab's undefined)
};

// a closed polyline, drawn as a smooth quadratic path
struct Curve
{
    std::vector<double> p, q;
    int cap = 0, n = 0;
    std::shared_ptr<Drop> drop;
    int ci = 0;
    double f = 0;
    int edge = 0;
    std::shared_ptr<Curve> parent;
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;
};

struct Flow
{
    double x = 0, y = 0, r = 0, w = 0, st = 0, co = 1, si = 0, born = 0, rise = 0, tau = 0;
    std::shared_ptr<Drop> only;
    double L = 0, iL = 0;
};

class LookInk final : public Look
{
public:
    LookInk (float w, float h, const Theme& t) : W (w), H (h), PH (H * K), YM (PH / 2), T (t)
    {
        drops.reserve (64);
        curves.reserve (256);
        flows.reserve (64);
    }

    void setTheme (const Theme& t) override
    {
        T = t;
        for (auto& d : drops)
            paint (*d);
    }

    void hit (const Hit& e) override
    {
        util::Rand rnd (uint32Of ((e.slice + 1) * 7919 + jsRound (e.t * 13)));
        const double b = e.brightness, v = e.velocity;
        const int kind = b < 0.3 ? 0 : b < 0.7 ? 1 : 2, pk = kind == 2 && b < 0.86 ? 3 : kind;
        const double R = (kind == 2 ? (3.8 + 10.5 * (1 - b)) * (0.72 + 0.32 * v) : (5.2 + 28.0 * std::pow (1 - b, 1.35)) * (0.68 + 0.36 * v))
                         * juce::jlimit (0.85, 1.25, std::pow (W / 210.0, 0.30));
        const double jx = kind == 2 ? 14 : 4, jy = kind == 0 ? 2 : kind == 1 ? 5 : 14;
        auto dp = std::make_shared<Drop>();
        auto& d = *dp;
        d.x = 12 + e.x * (W - 24) + (rnd() - 0.5) * jx;
        d.y = (H / 2 + (rnd() - 0.5) * jy) * K;
        d.born = e.t; d.A = R * R; d.a = 0; d.dur = 110 + 820 * std::pow (1 - b, 1.45); d.life = 1550 + 1750 * (1 - b);
        pattern (d, pk, rnd);
        d.next = 0; d.nc = 0; d.rev = e.reversed; d.colour = e.colour; d.deep = e.deep; d.k = 1; d.kind = kind; d.R = R;
        paint (d);
        drops.push_back (dp);

        const double dir = rnd() < 0.5 ? 1 : -1;
        const double wob = (rnd() - 0.5) * 0.8;
        const double th = rnd() * PI * 2;
        if (d.rev)
        {
            // reversed: the rings are already there (faint, curled); they unwind and gather into one bead
            d.dur = 300 + 650 * std::pow (1 - b, 1.3);
            for (int i = 0; i < d.npat; ++i)
            {
                const auto rg = d.pat[(size_t) i];
                addCircle (dp, d.x, d.y, std::sqrt (d.A * (1 - rg.f)), rg.ci, rg.f).edge = rg.e;
            }
            d.next = d.npat; d.a = d.A;
            // the rings start stretched and twisted (as if they had been swirling); the twist unwinds as they gather
            const double a = wob * 0.6;
            Flow o;
            o.x = d.x; o.y = d.y; o.r = R * 2.4; o.w = dir * 2.4; o.st = 1.1; o.co = std::cos (a); o.si = std::sin (a); o.only = dp;
            auto& fl = addFlow (o);
            for (int i = 0; i < 24; ++i)
            {
                eddy (fl, fl.w * 0.03, fl.st * 0.03);
                for (auto& c : curves)
                    if (c->drop == dp)
                        refine (*c, 0);
            }
            fl.w = -fl.w * 1.1; fl.st = 0; fl.born = e.t; fl.rise = d.dur * 0.25; fl.tau = d.dur * 0.4;
            return;
        }
        // the water's answer: low = a slow wide turn (the rings lean into a soft curl), mid = a tighter turn
        // (a spiral), high = strain with a little turn (the speck pulls into a fine curved thread)
        Flow o;
        if (kind == 0)
        {
            o.x = d.x + std::cos (th) * R * 0.5; o.y = d.y + std::sin (th) * R * 0.5; o.r = R * 2.8; o.w = dir * 2.2;
            o.born = e.t + d.dur * 0.14; o.rise = d.dur * 0.75; o.tau = 1050;
        }
        else if (kind == 1)
        {
            o.x = d.x + std::cos (th) * R * 0.55; o.y = d.y + std::sin (th) * R * 0.55; o.r = R * 2.4; o.w = dir * 3.4;
            o.born = e.t + d.dur * 0.18; o.rise = d.dur * 0.9; o.tau = 780;
        }
        else
        {
            const double a = wob * 0.7;
            o.x = d.x; o.y = d.y; o.r = R * 6.5; o.w = dir * 2.1; o.st = 3.1; o.co = std::cos (a); o.si = std::sin (a);
            o.born = e.t + d.dur * 0.25; o.rise = 90; o.tau = 460;
        }
        addFlow (o);
    }

    bool draw (Ctx& ctx, double t) override
    {
        const double dt = ! hasLastT ? 16 : std::max (0.0, std::min (50.0, t - lastT));
        lastT = t;
        hasLastT = true;
        for (size_t kd = 0; kd < drops.size(); ++kd)
        {
            const auto& dp = drops[kd];
            auto& d = *dp;
            const double age = t - d.born;
            if (d.rev)
            {
                if (d.room < d.A)
                {
                    const double u = std::min (1.0, age / 160), A = d.A * (1 - (1 - u) * (1 - u));
                    pushAll (d.x, d.y, A - d.room, &d, true);
                    d.room = A;
                }
                // gather: the area falls (slow, then fast) down to a small bead, then the bead lifts off
                const double bead = 2.4 * 2.4, u = std::min (1.0, std::max (0.0, age / d.dur));
                double A = bead + (d.A - bead) * (1 - u * u * u);
                if (age > d.dur + 90)
                {
                    const double v = std::min (1.0, (age - d.dur - 90) / 110);
                    A = bead * (1 - v * v);
                    if (v >= 1) d.end = true;
                }
                const double dA = A - d.a;
                if (dA < -1e-6) { pushAll (d.x, d.y, dA, &d, false); d.a = A; }
                const double wr = 0.04 + 0.3 * u * u;  // the rings round up as they gather, so the bead is a true drop
                for (auto i = (long) curves.size() - 1; i >= 0; --i)
                {
                    auto& c = *curves[(size_t) i];
                    if (c.drop != dp) continue;
                    const double r2 = A - c.f * d.A;
                    if (r2 < 0.05 || d.end) { d.nc--; curves.erase (curves.begin() + i); continue; }
                    const double r = std::sqrt (r2);
                    double* p = c.p.data();
                    for (int j = 0; j < c.n; ++j)
                    {
                        const double dx = p[2 * j] - d.x, dy = p[2 * j + 1] - d.y, k = 1 + wr * (r / (std::sqrt (dx * dx + dy * dy) + 1e-9) - 1);
                        p[2 * j] = d.x + dx * k; p[2 * j + 1] = d.y + dy * k;
                    }
                }
                d.k = strength (d, t);
                continue;
            }
            const double u = std::min (1.0, std::max (0.0, age / d.dur));
            const double A = d.A * (1 - (1 - u) * (1 - u));
            const double dA = A - d.a;
            if (dA > 1e-6) { pushAll (d.x, d.y, dA, &d, false); d.a = A; }
            while (d.next < d.npat && d.pat[(size_t) d.next].f * d.A <= A + 1e-9)
            {
                const auto rg = d.pat[(size_t) d.next++];
                addCircle (dp, d.x, d.y, std::sqrt (std::max (0.02, A - rg.f * d.A)), rg.ci, rg.f).edge = rg.e;
            }
            // later, a drop of clear water opens the bloom: its rings thin out while they fade
            if (d.kind < 2)
            {
                const double c0 = age - d.life * 0.36;
                if (c0 > 0)
                {
                    const double v = std::min (1.0, c0 / (d.life * 0.5)), Ac = d.A * 0.55 * (1 - (1 - v) * (1 - v) * (1 - v));
                    if (! d.clear) { addCircle (dp, d.x, d.y, 0.3, -1, 1); d.clear = true; d.ca = 0.09; }
                    if (Ac - d.ca > 1e-6) { pushAll (d.x, d.y, Ac - d.ca, &d, false); d.ca = Ac; }
                }
            }
            d.k = strength (d, t);
            if (d.k <= 0) d.end = true;
        }
        flow (t, dt);
        const double sh = SHEAR * dt / 1000;
        for (auto& c : curves)
            refine (*c, sh);

        // tidy: a finished curve can go once nothing older and alive lies under it (else it stays as clear water)
        for (long i = 0; i < (long) curves.size(); ++i)
        {
            auto& c = *curves[(size_t) i];
            auto p = c.parent;
            while (p != nullptr && p->drop->end) p = p->parent;
            c.parent = p;  // (C++: the finished ones skipped for good, see the top)
            if (! c.drop->end) continue;
            if (p == nullptr) { c.drop->nc--; curves.erase (curves.begin() + i--); }
        }
        for (auto i = (long) drops.size() - 1; i >= 0; --i)
            if (drops[(size_t) i]->end && drops[(size_t) i]->nc <= 0) drops.erase (drops.begin() + i);
        for (auto i = (long) flows.size() - 1; i >= 0; --i)
        {
            const auto& f = flows[(size_t) i];
            if (t - f.born > f.rise + f.tau * 3.2) flows.erase (flows.begin() + i);
        }

        // budget: when the pond gets very busy, the oldest ink clears early (keeps a frame near 0.3 ms)
        int np = 0;
        for (auto& c : curves)
            if (c->drop->cut == 0 && ! c->drop->end) np += c->n;
        if (np > BUDGET && t - lastCut > 120)
            for (auto& d : drops)
                if (! d->end && d->cut == 0 && ! d->rev) { d->cut = lastCut = t; break; }
        const auto well = T.well;
        ctx.save();
        ctx.scale (1, (float) (1 / K));
        ctx.lineWidth = 0.85f;
        for (auto& cp : curves)
        {
            const auto& c = *cp;
            if (c.x1 < -2 || c.x0 > W + 2 || c.y1 < -2 || c.y0 > PH + 2) continue;
            const auto& d = *c.drop;
            const int n = c.n;
            const double* p = c.p.data();
            // (C++: held in the ramp, should a clock ever run backwards; the lab would read past it)
            const auto step = (size_t) juce::jlimit (0.0, (double) STEPS, jsRound ((1 - d.k) * STEPS));
            ctx.fillStyle = c.ci < 0 || d.end ? well : d.ramps[(size_t) c.ci][step];
            const bool halo = c.f == 0 && d.kind < 2 && ! d.end;
            ctx.beginPath();
            ctx.moveTo ((float) ((p[2 * n - 2] + p[0]) / 2), (float) ((p[2 * n - 1] + p[1]) / 2));
            for (int i = 0; i < n; ++i)
            {
                const double x = p[2 * i], y = p[2 * i + 1];
                const int j = i + 1 < n ? i + 1 : 0;
                ctx.quadraticCurveTo ((float) x, (float) y, (float) ((x + p[2 * j]) / 2), (float) ((y + p[2 * j + 1]) / 2));
            }
            if (halo) { ctx.lineWidth = 3.8f; ctx.strokeStyle = d.halo[step]; ctx.stroke(); ctx.lineWidth = 0.9f; }
            ctx.fill();
            if (c.edge != 0 && ! d.end) { ctx.strokeStyle = d.ramps[2][step]; ctx.stroke(); }
        }
        ctx.restore();
        return ! curves.empty();
    }

private:
    // ---- curves: closed polylines, drawn as smooth quadratic paths ----------------------------------------------
    static bool inside (const Curve& c, double x, double y)
    {
        const double* p = c.p.data();
        const int n = c.n;
        bool s = false;
        for (int i = 0, j = n - 1; i < n; j = i++)
        {
            const double yi = p[2 * i + 1], yj = p[2 * j + 1];
            if ((yi > y) != (yj > y) && x < (p[2 * j] - p[2 * i]) * (y - yi) / (yj - yi) + p[2 * i]) s = ! s;
        }
        return s;
    }

    Curve& addCircle (const std::shared_ptr<Drop>& drop, double cx, double cy, double r, int ci, double f)
    {
        const int n = (int) std::max (10.0, std::min (120.0, std::ceil (2 * PI * r / 1.6)));
        const int cap = std::max (48, n * 2);
        auto cp = std::make_shared<Curve>();
        auto& c = *cp;
        c.p.assign ((size_t) cap * 2, 0.0);
        c.q.assign ((size_t) cap * 2, 0.0);
        c.cap = cap; c.n = n; c.drop = drop; c.ci = ci; c.f = f;
        drop->nc++;
        double* p = c.p.data();
        for (int i = 0; i < n; ++i)
        {
            const double a = (double) i / n * PI * 2;
            p[2 * i] = cx + std::cos (a) * r;
            p[2 * i + 1] = cy + std::sin (a) * r;
        }
        for (auto i = (long) curves.size() - 1; i >= 0; --i)
            if (inside (*curves[(size_t) i], cx, cy)) { c.parent = curves[(size_t) i]; break; }
        bbox (c);
        curves.push_back (cp);
        return c;
    }

    static void bbox (Curve& c)
    {
        const double* p = c.p.data();
        double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (int i = 0; i < c.n; ++i)
        {
            const double x = p[2 * i], y = p[2 * i + 1];
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
        c.x0 = x0; c.x1 = x1; c.y0 = y0; c.y1 = y1;
    }

    static double far2 (const Curve& c, double x, double y)  // squared distance from a point to a curve's box
    {
        const double dx = x < c.x0 ? c.x0 - x : x > c.x1 ? x - c.x1 : 0, dy = y < c.y0 ? c.y0 - y : y > c.y1 ? y - c.y1 : 0;
        return dx * dx + dy * dy;
    }

    // keep segments between MIN and MAX: the 4-point interpolating subdivision keeps the curve smooth
    void refine (Curve& c, double sh) const
    {
        const int n = c.n;
        if (sh != 0)
        {
            double* p = c.p.data();
            for (int i = 0; i < n; ++i) p[2 * i] += sh * (p[2 * i + 1] - YM);
        }
        if (c.cap < std::min (MAXN, n * 2))
        {
            const int cap = std::min (MAXN + 4, n * 2 + 16);
            c.p.resize ((size_t) cap * 2);
            c.q.assign ((size_t) cap * 2, 0.0);
            c.cap = cap;
        }
        const double* p = c.p.data();
        double* q = c.q.data();
        int m = 0, gone = 0;
        for (int i = 0; i < n; ++i)
        {
            const int i1 = i + 1 < n ? i + 1 : 0;
            const double x1 = p[2 * i], y1 = p[2 * i + 1], x2 = p[2 * i1], y2 = p[2 * i1 + 1];
            q[2 * m] = x1; q[2 * m + 1] = y1; m++;
            const double dx = x2 - x1, dy = y2 - y1, L2 = dx * dx + dy * dy;
            if (L2 > MAX2 && m < c.cap - 1 && n + m - i < MAXN)
            {
                const int i0 = i > 0 ? i - 1 : n - 1, i2 = i1 + 1 < n ? i1 + 1 : 0;
                q[2 * m] = (9 * (x1 + x2) - p[2 * i0] - p[2 * i2]) / 16; q[2 * m + 1] = (9 * (y1 + y2) - p[2 * i0 + 1] - p[2 * i2 + 1]) / 16; m++;
            }
            else if (L2 < MIN2 && n - gone > 10 && i1 != 0)
            {
                const int i2 = i1 + 1 < n ? i1 + 1 : 0;
                const double ex = p[2 * i2] - x1, ey = p[2 * i2 + 1] - y1;
                if (ex * ex + ey * ey < MAX2) { i++; gone++; }
            }
        }
        std::swap (c.p, c.q);
        c.n = m;
        bbox (c);
    }

    // ---- flows (plan coordinates) ------------------------------------------------------------------------------
    // a drop of area dA at (cx, cy): every point moves out so that |p-c|^2 grows by dA (negative = a sink)
    static void movePt (double& ox, double& oy, double cx, double cy, double dA)
    {
        const double dx = ox - cx, dy = oy - cy, d2 = dx * dx + dy * dy;
        if (d2 < 1e-6) return;
        const double k = d2 + dA > 0 ? std::sqrt ((d2 + dA) / d2) : 0;
        ox = cx + dx * k; oy = cy + dy * k;
    }

    void pushAll (double cx, double cy, double dA, const Drop* self, bool skipSelf)
    {
        const double lim = dA * dA * 2.5e5, rl2 = std::sqrt (lim);
        for (auto& cp : curves)
        {
            auto& c = *cp;
            if (skipSelf && c.drop.get() == self) continue;
            if (far2 (c, cx, cy) > rl2) continue;
            double* p = c.p.data();
            const int n = c.n;
            for (int i = 0; i < n; ++i)
            {
                const double dx = p[2 * i] - cx, dy = p[2 * i + 1] - cy, d2 = dx * dx + dy * dy;
                if (d2 * d2 > lim) continue;
                const double k = d2 + dA > 0 ? std::sqrt ((d2 + dA) / (d2 + 1e-9)) : 0;
                p[2 * i] = cx + dx * k; p[2 * i + 1] = cy + dy * k;
            }
        }
        for (auto& d : drops)
            if (d.get() != self) movePt (d->x, d->y, cx, cy, dA);
        for (auto& f : flows)
            movePt (f.x, f.y, cx, cy, dA);
    }

    static double env (const Flow& o, double t)  // smooth rise, then exponential decay
    {
        const double a = t - o.born;
        if (a <= 0) return 0;
        const double r = a < o.rise ? (a / o.rise) * (a / o.rise) * (3 - 2 * a / o.rise) : 1;
        return r * std::exp (-std::max (0.0, a - o.rise) / o.tau);
    }

    // one local eddy: a turn (angle a at the centre) plus a strain (s), both fading as (1 - r^2/L)^3 to nothing at
    // sqrt(L). The turn is an exact rotation, the strain comes from psi = s u v (1 - r^2/L)^3: both keep area.
    // (the lab returns the moved point in MV; here in mx, my)
    static bool eddyAt (double x, double y, const Flow& f, double a, double s, double& mx, double& my)
    {
        const double dx = x - f.x, dy = y - f.y, q = 1 - (dx * dx + dy * dy) * f.iL;
        if (q <= 0) return false;
        const double q2 = q * q, th = 0.5 * a * q2 * q, k = 1 / (1 + th * th), co = (1 - th * th) * k, si = 2 * th * k;
        double nx = dx * co - dy * si, ny = dx * si + dy * co;
        if (s != 0)
        {
            const double u = dx * f.co + dy * f.si, v = -dx * f.si + dy * f.co, iL6 = 6 * f.iL;
            const double du = s * u * q2 * (q - iL6 * v * v), dv = -s * v * q2 * (q - iL6 * u * u);
            nx += du * f.co - dv * f.si; ny += du * f.si + dv * f.co;
        }
        mx = f.x + nx; my = f.y + ny;
        return true;
    }

    void eddy (const Flow& f, double a, double s)
    {
        const double L = f.L;
        double mx = 0, my = 0;
        for (auto& cp : curves)
        {
            auto& c = *cp;
            if (f.only != nullptr && c.drop != f.only) continue;
            if (far2 (c, f.x, f.y) > L) continue;
            double* p = c.p.data();
            const int n = c.n;
            for (int i = 0; i < n; ++i)
                if (eddyAt (p[2 * i], p[2 * i + 1], f, a, s, mx, my)) { p[2 * i] = mx; p[2 * i + 1] = my; }
        }
        if (f.only != nullptr) return;
        for (auto& dp : drops)
        {
            auto& d = *dp;
            if (d.next < d.npat || d.kind < 2)
                if (eddyAt (d.x, d.y, f, a, s, mx, my)) { d.x = mx; d.y = my; }
        }
    }

    void flow (double t, double dt)
    {
        const double sec = dt / 1000, sh = SHEAR * sec;  // (the curves get the shear in refine)
        for (auto& d : drops) d->x += sh * (d->y - YM);
        for (auto& f : flows) f.x += sh * (f.y - YM);
        for (auto& f : flows)
        {
            const double e = env (f, t) * sec;
            if (e < 2e-4) continue;
            eddy (f, f.w * e, f.st * e);
        }
    }

    Flow& addFlow (Flow o)
    {
        o.L = o.r * o.r;
        o.iL = 1 / o.L;
        flows.push_back (std::move (o));
        return flows.back();
    }

    // ---- colours -----------------------------------------------------------------------------------------------
    Ramp ramp (juce::Colour c) const
    {
        Ramp a;
        for (size_t i = 0; i <= (size_t) STEPS; ++i) a[i] = mix (c, T.well, (double) i / STEPS);
        return a;
    }

    void paint (Drop& d) const
    {
        const bool night = T.night;
        const auto deep = night ? mix (d.deep, d.colour, 0.48) : d.deep;
        const auto light = night ? mix (d.colour, juce::Colours::white, 0.22) : mix (d.colour, d.deep, 0.12);
        // 0 deep, 1 light, 2 the clear-water hairline (crisp dark rift by night), 3 between deep and light
        d.ramps = { ramp (deep), ramp (light), ramp (night ? mix (T.well, T.shadow, 0.45) : mix (T.well, T.card, 0.8)), ramp (mix (deep, light, 0.5)) };
        // luminous ink bleed into the dark water around the drop's rim
        for (size_t i = 0; i <= (size_t) STEPS; ++i) d.halo[i] = util::rgba (light, (float) ((night ? 0.38 : 0.22) * (1 - (double) i / STEPS)));
    }

    static void pattern (Drop& d, int pk, util::Rand& rnd)  // as emitted-area fractions, with a little play in every band
    {
        const auto& rings = RINGS[pk][rnd() < 0.5 ? 0 : 1];
        d.npat = rings.n;
        for (int i = 0; i < rings.n; ++i)
        {
            const auto& band = rings.b[i];
            const double r = i != 0 ? band.rho + (rnd() - 0.5) * 0.05 : 1;
            d.pat[(size_t) i] = { 1 - r * r, band.ci, band.e };
        }
    }

    static double strength (const Drop& d, double t)  // 0..1: how much ink colour is left (1 = full)
    {
        const double a = t - d.born;
        if (d.cut != 0 && t > d.cut)
        {
            const double k = std::min (1.0, (t - d.cut) / 350);
            if (k >= 1) return 0;
            return std::min (1 - k * k * (3 - 2 * k), d.rev ? 1 : strength0 (d, a));
        }
        return d.rev ? strengthRev (d, a) : strength0 (d, a);
    }
    static double strength0 (const Drop& d, double a)
    {
        const double k = std::max (0.0, (a / d.life - 0.55) / 0.45);
        return k >= 1 ? 0 : 1 - k * k * (3 - 2 * k);
    }
    static double strengthRev (const Drop& d, double a)
    {
        if (a < d.dur)
        {
            const double u = a / d.dur;
            return 0.3 + 0.7 * u * u;
        }
        return 1;
    }

    const double W, H, PH, YM;
    Theme T;
    std::vector<std::shared_ptr<Drop>> drops;
    std::vector<std::shared_ptr<Curve>> curves;
    std::vector<Flow> flows;
    double lastT = 0, lastCut = -1e9;
    bool hasLastT = false;  // (the lab's lastT === null)
};
} // namespace

std::unique_ptr<Look> makeInk (float w, float h, float, const Theme& t) { return std::make_unique<LookInk> (w, h, t); }
} // namespace pond
