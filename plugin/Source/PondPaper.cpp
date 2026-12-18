// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// paper: paper-cut confetti stickers. A hit pops flat paper shapes (dots, puffy stars, petals, squiggles, sprinkles,
// triangles) out of its spot; they tumble (spin, a 3D flip that shows the white back), flutter, bounce on the floor,
// settle like stickers and peel away; a kick makes the stickers already lying on the floor hop. Reversed slices play
// the same recorded flight backwards: the pieces un-peel on the floor, lift off and fly back together into the spot.
// Each piece's flight is simulated once, at the hit, into a small recording; drawing only reads it back.
// A line-by-line port of the pond lab's paper.js (same numbers, same order of drawing). The lab draws on a canvas in
// device pixels (setTransform (dpr · …)); the Ctx works in points and the Graphics already scales to pixels.
#include "PondCanvas.h"
#include <array>
#include <cmath>

namespace pond
{
namespace
{
constexpr double pi = juce::MathConstants<double>::pi;
enum Kind { DOT, STAR, PETAL, SQUIG, SPRINK, TRI };

// per kind: gravity, drag (k0 + k1 · face-on), bounce, floor friction, tumble rate, spin, sway (px) and its rate,
// tilt while swaying, rest time on the floor (ms), stroked or filled, outline width, the thinnest it looks
// edge-on, and how far its hard shadow drops
struct KindSpec
{
    double g, k0, k1, e, fric, om0, om1, spin, sway, ws, tilt, rest;
    bool stroke;
    double ow, fmin, sh;
};
constexpr KindSpec KP[6] {
    { 560, 0.5, 0.0, 0.46, 6, 1, 2.6, 5, 0, 0, 0, 380, false, 0.85, 0.36, 1.2 },
    { 560, 0.7, 0.3, 0.38, 10, 1.5, 3.5, 9, 0, 0, 0, 380, false, 0.85, 0.36, 1.2 },
    { 520, 3.0, 6.0, 0.12, 16, 3, 6, 2, 4, 12, 0.6, 300, false, 0.8, 0.32, 1.1 },
    { 520, 2.6, 4.0, 0.16, 16, 9, 15, 6, 2.5, 10, 0.3, 300, true, 0.72, 0.2, 1.0 },
    { 720, 4.0, 2.0, 0.30, 14, 10, 20, 15, 0, 0, 0, 90, true, 0.55, 0.12, 0.85 },
    { 560, 2.6, 4.5, 0.18, 16, 8, 14, 8, 2.5, 11, 0.4, 280, false, 0.8, 0.26, 1.05 },
};
// the handful per kind of hit (taken in turn from a random first)
constexpr int KICK[] { DOT, STAR, DOT, STAR }, SNARE[] { PETAL, SQUIG, PETAL, PETAL, SQUIG }, PERC[] { TRI, TRI, SQUIG, TRI },
              HAT[] { SPRINK };
constexpr double FR = 1000.0 / 60;
constexpr int REC = 120, POOL = 120, CROWD = 40, ST = 5;
constexpr double PEEL = 190, REV_SPEED = 1.25, REV_FLOOR = 3.5;
constexpr double HOP = 250;

// JavaScript's (v | 0)
uint32_t int32Of (double v) { return (uint32_t) (int64_t) std::trunc (v); }
double sq (double v) { return v * v; }
double signOf (double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }
double easeOutBack (double u)
{
    const double c = 1.9;
    u -= 1;
    return 1 + (c + 1) * u * u * u + c * u * u;
}

class LookPaper final : public Look
{
public:
    LookPaper (float w, float h, const Theme& t) : W (w), H (h), T (t)
    {
        free.reserve ((size_t) POOL);
        act.reserve ((size_t) POOL);
        for (auto& p : pool)
            free.push_back (&p);
        for (size_t i = 0; i < OCT.size(); ++i)
            OCT[i] = { std::cos ((double) i * pi / 4), std::sin ((double) i * pi / 4) };
        for (size_t i = 0; i < DEC.size(); ++i)
            DEC[i] = { std::cos ((double) i * pi / 5 - pi / 2), std::sin ((double) i * pi / 5 - pi / 2) };
        setInk();
    }

    void setTheme (const Theme& t) override
    {
        T = t;
        setInk();
    }

    void hit (const Hit& e) override
    {
        const double b = e.brightness, v = e.velocity;
        util::Rand rnd (int32Of (e.t * 7.13 + e.slice * 977 + 13));
        for (int k = 0; k < 6; ++k)
            rnd();
        const double x0 = std::max (14.0, std::min (W - 14, e.x * W)), y0 = H * 0.6;
        const int* kinds;
        int nk, n;
        double spd, fan;
        if (b < 0.3) { kinds = KICK; nk = (int) std::size (KICK); n = 3 + (v > 0.8 ? 1 : 0); spd = 130; fan = 0.95; }
        else if (b < 0.6) { kinds = SNARE; nk = (int) std::size (SNARE); n = 4 + (v > 0.8 ? 1 : 0); spd = 225; fan = 1.3; }
        else if (b < 0.78) { kinds = PERC; nk = (int) std::size (PERC); n = 3 + (v > 0.8 ? 1 : 0); spd = 200; fan = 1.25; }
        else { kinds = HAT; nk = (int) std::size (HAT); n = 2 + (v > 0.62 ? 1 : 0) + (b < 0.85 ? 1 : 0); spd = 160; fan = 0.75; }
        const double sz = 0.85 + 0.25 * v, hue = 20 + b * 290;
        const auto third = util::oklch (0.78f, 0.15f, (float) (hue + 26));  // a neighbouring hue, for a livelier handful
        const bool night = T.night;
        const auto paperBack = util::hex (night ? "#e9dcc6" : "#fffdf7");
        if (W < 160 && n > 2)
            n--;  // a narrow well gets a smaller handful
        const int crowd = (int) act.size() + n - (int) std::floor (CROWD * std::min (1.0, W / 230) + 0.5);
        for (int i = 0; i < crowd && i < (int) act.size(); ++i)
            act[(size_t) i]->endBy = std::min (act[(size_t) i]->endBy, e.t + 40 + i * 10);
        const int first = (int) (rnd() * nk);
        // near the ends of the well the handful leans toward the middle
        const double lean = x0 < 50 ? (50 - x0) / 36 * 0.75 : x0 > W - 50 ? -(x0 - W + 50) / 36 * 0.75 : 0;
        for (int i = 0; i < n; ++i)
        {
            auto& p = *take();
            p.kind = kinds[(i + first) % nk];
            for (size_t j = 0; j < 9; ++j)
                p.jit[j] = (float) (rnd() * 2 - 1);
            const auto& K = KP[p.kind];
            p.jit[9] = (p.kind == DOT || p.kind == STAR) ? 0.0f : (float) ((rnd() - 0.5) * 0.3);
            switch (p.kind)
            {
                case DOT: p.size = (3.8 + rnd() * 1.3) * sz; p.hx = p.hy = p.size; break;
                case STAR: p.size = (5.0 + rnd() * 1.1) * sz; p.hx = p.hy = p.size * 0.85; break;
                case PETAL: p.size = (7.2 + rnd() * 1.6) * sz; p.hx = p.size * 0.5; p.hy = p.size * 0.25; break;
                case SQUIG: p.size = (7.5 + rnd() * 1.5) * sz; p.wd = 1.5; p.hx = p.size * 0.5; p.hy = 1.3; break;
                case SPRINK: p.size = (3.4 + rnd() * 1.3) * sz; p.wd = 1.5; p.hx = p.size * 0.5; p.hy = 0.2; break;
                case TRI: p.size = (3.5 + rnd() * 0.8) * sz; p.hx = p.hy = p.size * 0.8; break;
                default: break;
            }
            const double pick = rnd();
            p.face = pick < 0.5 ? e.colour : pick < 0.8 ? e.deep : third;
            p.fo = (rnd() - 0.7) * 1.6;
            // the back of the paper is white-ish; a sprinkle is a little rod, the same colour all round
            p.back = p.kind == SPRINK ? p.face : util::mix (e.colour, paperBack, night ? 0.5f : 0.62f);
            const double fu = (n > 1 ? (double) i / (n - 1) : 0.5) - 0.5;
            const double a = -pi / 2 + lean + fan * (1 - std::abs (lean) * 0.3) * fu * 2 + (rnd() - 0.5) * 0.3;
            double sp = spd * (0.8 + 0.28 * v) * (0.82 + rnd() * 0.32);
            double ca = std::cos (a), sa = std::sin (a), delay = i * 10;
            if (b < 0.3)
            {
                // heavy dots and stars: there is little room above, so they spread sideways — a sideways speed by place
                // in the fan, and an upward one from a chosen hop height
                const double wl = std::min (1.0, std::abs (lean) / 0.75), side = signOf (lean);
                const double vx = (fu * 2 * 125 * (1 - wl * 0.55) + side * wl * 80 + (rnd() - 0.5) * 30) * (0.8 + 0.3 * v);
                const double vy = -std::sqrt (2 * K.g * (5 + rnd() * 6) * (0.8 + 0.3 * v));
                sp = std::hypot (vx, vy); ca = vx / sp; sa = vy / sp;
                delay = std::max (0.0, 1 - std::abs (vx) / 150) * 50;  // the fastest leave first, so none catch up
            }
            const double seed = rnd() * 1e9;
            double kx = 0.55 + 0.45 * std::min (1.0, W / 230);  // a narrow well gets a narrower throw
            // fly it; if it would sail out under the rim, throw it a little softer (the same seed, so the same tumble)
            for (int k = 0; k < 4; ++k)
            {
                util::Rand r2 (int32Of (seed));
                simulate (p, x0 + ca * 3.5, y0 + sa * 3.5, ca * sp * kx, sa * sp, r2);
                double top = 99;
                for (int f = 0; f < p.n; ++f)
                    top = std::min (top, (double) p.rec[(size_t) (f * ST + 1)] - p.hy);
                if (top > 3)
                    break;
                sp *= 0.86; kx /= 0.86;  // softer upward only: keep the sideways throw
            }
            p.born = e.t + delay + rnd() * 6; p.rev = e.reversed;
            p.hold = K.rest * (0.8 + rnd() * 0.45); p.endBy = 1e12;
            act.push_back (&p);
        }
        if (b < 0.3 && ! e.reversed)
        {
            auto& th = thumps[(size_t) (thumpI++ % 3)];
            th.t = e.t; th.x = x0; th.k = 2.2 + 2.2 * v;
        }
        if (b >= 0.78 && ! e.reversed)
            return;  // hats are fine enough without a pop dot (no blinking in a roll)
        auto& s = spotFree();
        s.on = true; s.x = x0; s.y = y0; s.colour = e.deep; s.rev = e.reversed;
        if (e.reversed)
        {
            // reversed: the stickers un-peel where the forward flight would have left them, then fly the recorded path
            // backwards (a bit quicker), every flight ending at the same moment in the spot
            double maxF = 0;
            // the time to play one piece backwards: its floor part (roll, flop) quickly, its flight at REV_SPEED
            auto revDur = [] (const Piece& p) { return (p.restAt - p.landAt) * FR / REV_FLOOR + p.landAt * FR / REV_SPEED; };
            const size_t from = act.size() - (size_t) n;
            for (size_t i = from; i < act.size(); ++i)
                maxF = std::max (maxF, revDur (*act[i]));
            for (size_t i = from; i < act.size(); ++i)
            {
                auto& p = *act[i];
                const double k = (double) (i - from);
                p.born = e.t + k * 16; p.flightStart = e.t + PEEL + 60 + maxF - revDur (p);
            }
            s.t0 = e.t + PEEL + 60 + maxF; s.r = 2.4 + (1 - b) * 1.8;
        }
        else
        {
            s.t0 = e.t; s.r = 2.0 + (1 - b) * 2.4;
        }
    }

    bool draw (Ctx& ctx, double t) override
    {
        ctx.lineCap = Cap::round; ctx.lineJoin = Join::round;
        bool any = false;
        for (auto& s : spots)
            if (s.on)
                any = drawSpot (ctx, s, t) || any;
        size_t j = 0;
        for (size_t i = 0; i < act.size(); ++i)
        {
            auto& p = *act[i];
            const double life = t - p.born;
            if (life < 0) { act[j++] = &p; continue; }
            double fi, sc = 1, pu = 0;
            bool live = true;
            if (! p.rev)
            {
                fi = life / FR;
                if (life < 110) sc = 0.12 + 0.88 * easeOutBack (life / 110);
                pu = (t - std::min (p.born + p.restAt * FR + p.hold, p.endBy)) / PEEL;
                if (pu >= 1) live = false;
            }
            else
            {
                const double fl = t - p.flightStart;
                const double d1 = (p.restAt - p.landAt) * FR / REV_FLOOR;
                fi = fl <= 0 ? p.restAt : fl < d1 ? p.restAt - fl * REV_FLOOR / FR : p.landAt - (fl - d1) * REV_SPEED / FR;
                if (life < PEEL) pu = 1 - life / PEEL;  // un-peel: the peel, backwards
                if (fi <= 0) live = false;
                else if (fi * FR < 70) sc = std::max (0.0, fi * FR / 70);
            }
            if (! live) { free.push_back (&p); continue; }
            act[j++] = &p;
            const bool resting = fi >= p.restAt;
            if (resting) fi = p.restAt;
            const int i0 = (int) std::floor (fi), i1 = std::min (p.n - 1, i0 + 1);
            const double u = fi - i0;
            const size_t o0 = (size_t) (i0 * ST), o1 = (size_t) (i1 * ST);
            auto at = [&p, o0, o1, u] (size_t k) { return (double) p.rec[o0 + k] + ((double) p.rec[o1 + k] - (double) p.rec[o0 + k]) * u; };
            double x = at (0), y = at (1);
            double rot = at (2);
            double fl = at (3), air = at (4);
            if (resting)
                for (const auto& th : thumps)
                {
                    const double hu = (t - th.t) / HOP;
                    if (hu <= 0 || hu >= 1 || th.t < p.born + p.restAt * FR) continue;
                    const double hg = th.k * std::exp (-std::abs (x - th.x) / 85) * (0.75 + 0.25 * p.jit[3]), arc = 4 * hu * (1 - hu);
                    y -= hg * arc; air = std::max (air, hg * arc / 4); rot += hg * 0.07 * p.jit[4] * std::sin (hu * 6.2832);
                }
            if (pu > 0)
            {
                // peel: the sticker swells a hair, lifts off the page (its shadow drops away), tips and shrinks to nothing
                const double q = pu * pu;
                sc *= (1 + 0.16 * std::sin (std::min (1.0, pu * 2.4) * pi)) * (1 - q * pu);
                fl *= std::cos (pu * 0.7); y -= 1.8 * pu; air = std::max (air, pu * 1.2);
            }
            if (sc > 0.02) drawPiece (ctx, p, x, y, rot, fl, sc, air);
        }
        act.resize (j);
        any = any || j > 0;
        ctx.setTransform (1, 0, 0, 1, 0, 0);
        return any;
    }

private:
    struct Piece
    {
        std::array<float, (size_t) (REC * ST)> rec {};  // 60 Hz frames: x, y, rot, flip, air
        std::array<float, 10> jit {};
        int n = 0, restAt = 0, kind = 0;
        double born = 0;
        bool rev = false;
        double hx = 1, hy = 1, size = 1, wd = 1;
        juce::Colour face { juce::Colours::black }, back { juce::Colours::white };
        double hold = 0, endBy = 1e12, flightStart = 0, fo = 0;
        int landAt = 0;
    };
    // the pop at the hit point (forward: bursts open; reversed: the pieces merge into it)
    struct Spot
    {
        bool on = false;
        double x = 0, y = 0, r = 3, t0 = 0;
        bool rev = false;
        juce::Colour colour { juce::Colours::black };
    };
    // a kick thumps the table: stickers already lying on the floor hop (a little ballistic hop, higher when close)
    struct Thump
    {
        double t = -1e9, x = 0, k = 0;
    };

    double floorY (double x) const
    {
        const double R = 12, inset = 2.6 + FO;
        double lift = 0;
        if (x < R) lift = R - std::sqrt (std::max (0.0, R * R - (R - x) * (R - x)));
        else if (x > W - R) lift = R - std::sqrt (std::max (0.0, R * R - (x - W + R) * (x - W + R)));
        return H - inset - lift;
    }

    double ext (const Piece& p, double rot, double f) const  // half height of the piece (an ellipse of hx·f × hy, rotated)
    {
        const double s = std::sin (rot), c = std::cos (rot), a = p.hx * f * s, b = p.hy * c;
        return std::sqrt (a * a + b * b) + (KP[p.kind].stroke ? p.wd * 0.5 : 0);
    }

    static double restAngle (const Piece& p, double rot)
    {
        if (p.kind == DOT) return rot;
        const double step = p.kind == STAR ? pi * 2 / 5 : p.kind == TRI ? pi * 2 / 3 : pi;
        return std::floor ((rot - p.jit[9]) / step + 0.5) * step + p.jit[9];
    }

    // run the flight once at the hit (fixed 240 Hz steps) and record 60 Hz frames: x, y, rot, flip, air
    void simulate (Piece& p, double x, double y, double vx, double vy, util::Rand& rnd)
    {
        const auto& K = KP[p.kind];
        const double dt = 1.0 / 240;
        double rot = rnd() * 6.283, spin = (rnd() - 0.5) * 2 * K.spin, ph = (rnd() - 0.5) * 2.4;
        const double omRate = K.om0 + rnd() * (K.om1 - K.om0);
        const double om = omRate * (rnd() < 0.5 ? -1 : 1);
        double psi = rnd() * 6.283, omv = om;
        bool onFloor = false;
        int settled = 0, restAt = -1, n = 0, landAt = -1;
        FO = p.fo;
        const double ws = K.ws, swayA = K.sway * ws * std::sqrt (ws * ws + sq (K.k0 + K.k1 * 0.6));
        for (int step = 0; n < REC; ++step)
        {
            const double f = std::cos (ph), af = std::abs (f);
            double ff = 0;
            if (! onFloor)
            {
                const double k = K.k0 + K.k1 * af;
                ff = std::max (0.0, std::min (1.0, vy / 30));
                vy += K.g * dt; vx += swayA * std::sin (psi) * ff * dt;
                vx -= vx * k * dt; vy -= vy * k * dt;
                x += vx * dt; y += vy * dt; rot += spin * dt; ph += omv * dt; psi += ws * dt;
                const double e0 = ext (p, rot, std::max (K.fmin, af)), xl = 4 + p.hx, xr = W - 4 - p.hx;
                if (x < xl) { x = xl; vx = std::abs (vx) * 0.5; }
                if (x > xr) { x = xr; vx = -std::abs (vx) * 0.5; }
                const double fy = floorY (x);
                if (y + e0 >= fy && vy > 0)
                {
                    y = fy - e0;
                    if (landAt < 0) landAt = n;
                    vy = -vy * K.e; vx *= 0.55; spin *= 0.5; omv *= 0.4;
                    if (p.kind == DOT) spin = vx / p.hx;
                    if (std::abs (vy) < 26) { vy = 0; onFloor = true; }
                }
            }
            else
            {
                // on the floor: slide or roll to a stop, flop face up, turn to a resting angle
                const double sl = floorY (x + 0.5) - floorY (x - 0.5);
                vx += sl * 300 * dt; vx *= std::exp (-K.fric * dt); x += vx * dt;
                const double xl = 4 + p.hx, xr = W - 4 - p.hx;
                if (x < xl) { x = xl; vx = 0; }
                if (x > xr) { x = xr; vx = 0; }
                if (p.kind == DOT) rot += vx / p.hx * dt;
                const double tr = restAngle (p, rot), tp = std::floor (ph / 6.2832 + 0.5) * 6.2832;
                const double ease = 1 - std::exp (-20 * dt);
                rot += (tr - rot) * ease; ph += (tp - ph) * ease;
                y = floorY (x) - ext (p, rot, std::max (K.fmin, std::abs (std::cos (ph))));
                if (std::abs (vx) < 2 && std::abs (tr - rot) < 0.04 && std::abs (tp - ph) < 0.06) settled++;
            }
            if ((step & 3) == 0)
            {
                const size_t o = (size_t) (n * ST);
                const double tl = K.tilt * std::cos (psi) * ff;
                p.rec[o] = (float) x; p.rec[o + 1] = (float) y; p.rec[o + 2] = (float) (rot + tl); p.rec[o + 3] = (float) std::cos (ph);
                p.rec[o + 4] = onFloor ? 0.0f : (float) std::min (1.0, std::max (0.0, (floorY (x) - y - p.hy) / 5));
                n++;
                if (settled > 0 && restAt < 0) restAt = n - 1;
                if (restAt >= 0 && n > restAt) break;
            }
        }
        p.n = n; p.restAt = restAt < 0 ? n - 1 : restAt; p.landAt = landAt < 0 ? p.restAt : std::min (p.restAt, landAt + 4);
        FO = 0;
    }

    Piece* take()  // pool exhausted: recycle the oldest
    {
        if (! free.empty())
        {
            auto* p = free.back();
            free.pop_back();
            return p;
        }
        auto* p = act.front();
        act.erase (act.begin());
        return p;
    }

    Spot& spotFree()
    {
        for (auto& s : spots)
            if (! s.on) return s;
        return spots[0];
    }

    // the shape's path in local coordinates (the caller has set the piece's transform)
    void shape (Ctx& ctx, const Piece& p)
    {
        const double s = p.size;
        const auto& j = p.jit;
        ctx.beginPath();
        switch (p.kind)
        {
            case DOT:
            case STAR:
            {
                // a hand-cut circle (8 slightly uneven points) or a puffy star (10 points), smoothed through midpoints
                const size_t m = p.kind == DOT ? 8 : 10;
                const auto* tab = p.kind == DOT ? OCT.data() : DEC.data();
                for (size_t i = 0; i < m; ++i)
                {
                    const double rr = (p.kind == DOT ? s * 1.06 : ((i & 1) != 0 ? s * 0.5 : s)) * (1 + j[i % 9] * (p.kind == DOT ? 0.065 : 0.05));
                    SX[i] = (float) (tab[i][0] * rr); SY[i] = (float) (tab[i][1] * rr);
                }
                auto mid = [] (float a, float b) { return (float) (((double) a + (double) b) / 2); };
                ctx.moveTo (mid (SX[m - 1], SX[0]), mid (SY[m - 1], SY[0]));
                for (size_t i = 0; i < m; ++i)
                {
                    const size_t k = (i + 1) % m;
                    ctx.quadraticCurveTo (SX[i], SY[i], mid (SX[i], SX[k]), mid (SY[i], SY[k]));
                }
                break;
            }
            case PETAL:
            {
                const double L = s / 2, Wd = s * 0.3;
                ctx.moveTo ((float) L, 0);
                ctx.bezierCurveTo ((float) (L * 0.25), (float) (-Wd * 1.25), (float) -L, (float) (-Wd * 1.05), (float) -L, 0);
                ctx.bezierCurveTo ((float) -L, (float) (Wd * 1.05), (float) (L * 0.25), (float) (Wd * 1.25), (float) L, 0);
                break;
            }
            case SQUIG:
            {
                const double L = s / 2, A = 1.25 + j[2] * 0.2, d = s / 3;
                ctx.moveTo ((float) -L, 0);
                ctx.quadraticCurveTo ((float) (-L + d / 2), (float) (-2 * A), (float) (-L + d), 0);
                ctx.quadraticCurveTo ((float) (-L + d * 1.5), (float) (2 * A), (float) (-L + d * 2), 0);
                ctx.quadraticCurveTo ((float) (-L + d * 2.5), (float) (-2 * A), (float) L, 0);
                break;
            }
            case SPRINK:
            {
                const double L = s / 2;
                ctx.moveTo ((float) -L, 0); ctx.lineTo ((float) L, 0);
                break;
            }
            case TRI:
            {
                const double R = s;
                ctx.moveTo (0, (float) -R); ctx.lineTo ((float) (R * 0.866), (float) (R * 0.5)); ctx.lineTo ((float) (-R * 0.866), (float) (R * 0.5));
                ctx.closePath();
                break;
            }
            default: break;
        }
    }

    void setInk()
    {
        // night: the keys' cream outline, a touch softer and thinner so tiny pieces keep their colour
        ink = T.night ? util::mix (T.ink, T.well, 0.22f) : T.ink;
        shadow = T.shadow;
        owK = T.night ? 0.85 : 1;
    }

    void drawPiece (Ctx& ctx, const Piece& p, double x, double y, double rot, double flip, double sc, double air)
    {
        const auto& K = KP[p.kind];
        const double af = std::max (K.fmin, std::abs (flip));
        const double fx = af * sc * (flip < 0 ? -1 : 1), fy = sc;
        const double c = std::cos (rot), s = std::sin (rot), a = c * fx, b = s * fx, cc = -s * fy, d = c * fy;
        const double sk = 0.45 + 0.55 * std::min (1.0, sc), ow = K.ow * owK * (0.35 + 0.65 * std::min (1.0, sc)),
                     oy = (K.sh + air * 0.9) * sk, ox = (0.2 + air * 0.5) * sk;
        // hard little shadow, straight down like the keys' (a touch further while the piece is up in the air)
        ctx.setTransform ((float) a, (float) b, (float) cc, (float) d, (float) (x + ox), (float) (y + oy));
        shape (ctx, p);
        ctx.setTransform (1, 0, 0, 1, 0, 0);
        ctx.fillStyle = shadow; ctx.strokeStyle = shadow;
        if (K.stroke) { ctx.lineWidth = (float) (p.wd + ow * 2); ctx.stroke(); }
        else { ctx.lineWidth = (float) (ow * 2); ctx.fill(); ctx.stroke(); }
        // the paper: flat colour (the white-ish back when it flips over), a thin ink outline
        ctx.setTransform ((float) a, (float) b, (float) cc, (float) d, (float) x, (float) y);
        shape (ctx, p);
        ctx.setTransform (1, 0, 0, 1, 0, 0);
        const auto col = flip < 0 ? p.back : p.face;
        if (K.stroke)
        {
            ctx.strokeStyle = ink; ctx.lineWidth = (float) (p.wd + ow * 2); ctx.stroke();
            ctx.strokeStyle = col; ctx.lineWidth = (float) p.wd; ctx.stroke();
        }
        else
        {
            ctx.fillStyle = col; ctx.fill();
            ctx.strokeStyle = ink; ctx.lineWidth = (float) ow; ctx.stroke();
        }
    }

    bool drawSpot (Ctx& ctx, Spot& s, double t)
    {
        double sc;
        if (! s.rev)
        {
            const double u = (t - s.t0) / 120;
            if (u >= 1) { s.on = false; return false; }
            if (u < 0) return true;
            sc = u < 0.3 ? 0.6 + u / 0.3 * 0.55 : 1.15 * (1 - sq ((u - 0.3) / 0.7));
        }
        else
        {
            const double u = (t - s.t0) / 280;
            if (u >= 1) { s.on = false; return false; }
            if (u < -0.1) return true;
            sc = u < 0 ? (1 + u / 0.1) * 1.3 : u < 0.25 ? 1.3 - u / 0.25 * 0.3 : 1 - sq ((u - 0.25) / 0.75);
        }
        if (sc <= 0.02) return true;
        const double r = s.r * sc;
        ctx.setTransform (1, 0, 0, 1, 0, 0);
        ctx.beginPath(); ctx.arc ((float) (s.x + 0.2), (float) (s.y + 1.15), (float) (r + 0.42), 0, 6.2832f); ctx.fillStyle = shadow; ctx.fill();
        ctx.beginPath(); ctx.arc ((float) s.x, (float) s.y, (float) r, 0, 6.2832f); ctx.fillStyle = s.colour; ctx.fill();
        ctx.strokeStyle = ink; ctx.lineWidth = (float) (0.85 * owK); ctx.stroke();
        return true;
    }

    const double W, H;
    Theme T;
    std::array<Piece, (size_t) POOL> pool;
    std::vector<Piece*> free, act;
    std::array<Spot, 10> spots;
    std::array<Thump, 3> thumps;
    int thumpI = 0;
    double FO = 0;  // the piece being simulated sits a hair higher or lower (a handmade, uneven floor)
    std::array<std::array<double, 2>, 8> OCT {};
    std::array<std::array<double, 2>, 10> DEC {};
    std::array<float, 10> SX {}, SY {};
    juce::Colour ink, shadow;
    double owK = 1;
};
} // namespace

std::unique_ptr<Look> makePaper (float w, float h, float, const Theme& t) { return std::make_unique<LookPaper> (w, h, t); }
} // namespace pond
