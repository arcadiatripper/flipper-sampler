// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Scratch.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace flipper::scratch
{
namespace
{
constexpr float turn = 0.12f;  // an even move's turns: the share of it spent speeding up (and as much slowing down)

constexpr Move push (float from, float to, float x0 = 0.0f, float x1 = 1.0f, Ease e = Ease::smooth) { return { from, to, x0, x1, e }; }

// The eight shapes as the plan's figure has them (기획 04, 09: one cycle, the hand's line and the fader's red bars),
// checked against how DJs play them:
//   baby         push and pull, the fader open: both ways heard
//   forward      the fader open on the push only: the pull goes back in silence
//   chirp        the fader closes near the end of the push and opens near the end of the pull: the turn at the far
//                end is cut, each stroke a short "chirp"
//   tear         the push split in two with a stop between (heard twice), one pull back
//   transformer  a slow, even push and pull while the fader clicks open on every 16th: the robot sound
//   flare        the fader open, one quick click shut in the middle of each stroke: two sounds a stroke
//   2-click flare  two clicks a stroke: three sounds
//   crab         four very fast taps open (four fingers) on the push, the pull silent
std::array<Def, numShapes> makeDefs()
{
    std::array<Def, numShapes> d {};
    auto stroke = [] (Def& x) {
        x.moves[0] = push (0.0f, 0.5f, 0.0f, 1.0f);
        x.moves[1] = push (0.5f, 1.0f, 1.0f, 0.0f);
        x.numMoves = 2;
    };
    auto spans = [] (Def& x, std::initializer_list<Span> s) {
        x.numOpen = 0;
        for (const Span& p : s)
            x.open[(size_t) x.numOpen++] = p;
    };
    {
        Def& x = d[(size_t) Shape::baby];
        x.name = "baby";
        stroke (x);
        x.alwaysOpen = true;
    }
    {
        Def& x = d[(size_t) Shape::forward];
        x.name = "forward";
        stroke (x);
        spans (x, { { 0.0f, 0.5f } });
    }
    {
        Def& x = d[(size_t) Shape::chirp];
        x.name = "chirp";
        stroke (x);
        spans (x, { { -0.36f, 0.36f } });
    }
    {
        Def& x = d[(size_t) Shape::tear];
        x.name = "tear";
        x.moves[0] = push (0.0f, 0.18f, 0.0f, 0.5f);
        x.moves[1] = push (0.3f, 0.5f, 0.5f, 1.0f);  // (held still from 0.18 to 0.3)
        x.moves[2] = push (0.5f, 1.0f, 1.0f, 0.0f);
        x.numMoves = 3;
        x.alwaysOpen = true;
    }
    {
        Def& x = d[(size_t) Shape::transformer];
        x.name = "transformer";
        x.moves[0] = push (0.0f, 0.5f, 0.0f, 1.0f, Ease::even);
        x.moves[1] = push (0.5f, 1.0f, 1.0f, 0.0f, Ease::even);
        x.numMoves = 2;
        x.gateBeats = 0.25f;
        x.gateFrom = 0.05f;
        x.gateTo = 0.5f;
        x.reach = 0.6f;  // slow
    }
    {
        Def& x = d[(size_t) Shape::flare];
        x.name = "flare";
        stroke (x);
        spans (x, { { -0.22f, 0.22f }, { 0.28f, 0.72f } });
    }
    {
        Def& x = d[(size_t) Shape::twoClickFlare];
        x.name = "2-click flare";
        stroke (x);
        spans (x, { { -0.15f, 0.15f }, { 0.19f, 0.31f }, { 0.35f, 0.65f }, { 0.69f, 0.81f } });
    }
    {
        Def& x = d[(size_t) Shape::crab];
        x.name = "crab";
        stroke (x);
        spans (x, { { 0.04f, 0.09f }, { 0.145f, 0.195f }, { 0.25f, 0.3f }, { 0.355f, 0.405f } });
    }
    return d;
}

const std::array<Def, numShapes>& defs()
{
    static const std::array<Def, numShapes> all = makeDefs();  // no heap: safe on any thread
    return all;
}

double frac (double u)
{
    if (! std::isfinite (u))
        return 0.0;
    return u - std::floor (u);
}

double ease (Ease e, double t)
{
    t = std::clamp (t, 0.0, 1.0);
    if (e == Ease::smooth)
        return 0.5 - 0.5 * std::cos (std::numbers::pi * t);
    // even: one speed, reached over the first `turn` of the move and left over its last
    const double a = turn, top = 1.0 / (1.0 - a);
    if (t < a)
        return top * t * t / (2.0 * a);
    if (t > 1.0 - a)
        return 1.0 - top * (1.0 - t) * (1.0 - t) / (2.0 * a);
    return top * (t - 0.5 * a);
}

// a fader span's openness at x: up over w centred on a, down over w centred on b
double trapezoid (double x, double a, double b, double w)
{
    if (w <= 1e-12)
        return x >= a && x < b ? 1.0 : 0.0;
    return std::clamp (std::min ((x - (a - 0.5 * w)) / w, ((b + 0.5 * w) - x) / w), 0.0, 1.0);
}

// the shortest open span and the shortest closed gap (the travel is never longer: a click still shuts)
double shortest (const Def& d)
{
    double m = 1.0;
    std::array<double, 5> from {}, to {};
    const int n = d.numOpen;
    for (int i = 0; i < n; ++i)
    {
        from[(size_t) i] = d.open[(size_t) i].from;
        to[(size_t) i] = d.open[(size_t) i].to;
        m = std::min (m, to[(size_t) i] - from[(size_t) i]);
    }
    for (int i = 0; i < n; ++i)
    {
        // the gap after span i: to the next span's start (around the cycle)
        double gap = 1.0;
        for (int j = 0; j < n; ++j)
            for (double shift : { 0.0, 1.0 })
            {
                const double g = from[(size_t) j] + shift - to[(size_t) i];
                if (g > 1e-9)
                    gap = std::min (gap, g);
            }
        m = std::min (m, gap);
    }
    return std::max (0.0, m);
}
} // namespace

const Def& shapeDef (Shape s)
{
    const int i = (int) s;
    return defs()[(size_t) (i >= 0 && i < numShapes ? i : 0)];
}

double hand (const Def& d, double u)
{
    u = frac (u);
    double x = d.numMoves > 0 ? d.moves[0].x0 : 0.0;
    for (int i = 0; i < d.numMoves; ++i)
    {
        const Move& m = d.moves[(size_t) i];
        if (u >= m.to)
        {
            x = m.x1;
            continue;
        }
        if (u >= m.from)
            return m.x0 + (m.x1 - m.x0) * ease (m.ease, (u - m.from) / std::max (1e-9, (double) (m.to - m.from)));
        break;
    }
    return x;
}

double steepest (const Def& d)
{
    double s = 0.0;
    for (int i = 0; i < d.numMoves; ++i)
    {
        const Move& m = d.moves[(size_t) i];
        const double span = std::max (1e-9, (double) (m.to - m.from)), dx = std::abs ((double) (m.x1 - m.x0));
        s = std::max (s, m.ease == Ease::smooth ? 0.5 * std::numbers::pi * dx / span : dx / span / (1.0 - turn));
    }
    return s;
}

double fader (const Def& d, double u, double cycleBeats, double travel)
{
    if (d.alwaysOpen)
        return 1.0;
    u = frac (u);
    travel = std::isfinite (travel) ? std::max (0.0, travel) : 0.0;
    if (d.gateBeats > 0.0f)
    {
        const double g = (double) d.gateBeats / (std::isfinite (cycleBeats) && cycleBeats > 0.0 ? cycleBeats : 1.0);  // a gate, in cycles
        const double pos = u / g, f = pos - std::floor (pos);
        const double a = d.gateFrom, b = d.gateTo;
        const double w = std::min ({ travel / g, b - a, 1.0 - (b - a) });
        return std::max ({ trapezoid (f, a, b, w), trapezoid (f, a - 1.0, b - 1.0, w), trapezoid (f, a + 1.0, b + 1.0, w) });
    }
    const double w = std::min (travel, shortest (d));
    double open = 0.0;
    for (int i = 0; i < d.numOpen; ++i)
        for (double shift : { -1.0, 0.0, 1.0 })
            open = std::max (open, trapezoid (u, d.open[(size_t) i].from + shift, d.open[(size_t) i].to + shift, w));
    return open;
}

int edges (const Def& d, double cycleBeats, std::array<double, 40>& at, std::array<bool, 40>& up)
{
    int n = 0;
    auto add = [&] (double x, bool opening) {
        if (n < (int) at.size())
        {
            at[(size_t) n] = frac (x);
            up[(size_t) n] = opening;
            ++n;
        }
    };
    if (d.alwaysOpen)
        return 0;
    if (d.gateBeats > 0.0f)
    {
        const double g = (double) d.gateBeats / (cycleBeats > 0.0 ? cycleBeats : 1.0);
        const int gates = std::max (1, (int) std::lround (1.0 / g));
        for (int k = 0; k < gates; ++k)
        {
            add ((k + (double) d.gateFrom) * g, true);
            add ((k + (double) d.gateTo) * g, false);
        }
    }
    else
        for (int i = 0; i < d.numOpen; ++i)
        {
            add (d.open[(size_t) i].from, true);
            add (d.open[(size_t) i].to, false);
        }
    // in order around the cycle
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && at[(size_t) j] < at[(size_t) j - 1]; --j)
        {
            std::swap (at[(size_t) j], at[(size_t) j - 1]);
            const bool t = up[(size_t) j];
            up[(size_t) j] = up[(size_t) j - 1];
            up[(size_t) j - 1] = t;
        }
    return n;
}

double stroke (const Def& d, double sliceSeconds, double cycleSeconds, double strength)
{
    if (! std::isfinite (cycleSeconds) || cycleSeconds <= 0.0)
        cycleSeconds = 0.5;
    if (! std::isfinite (sliceSeconds) || sliceSeconds < 0.0)
        sliceSeconds = 0.0;
    strength = std::isfinite (strength) ? std::clamp (strength, 0.0, 1.0) : 1.0;
    const double full = std::clamp (sliceSeconds, minStroke * cycleSeconds, maxStroke * cycleSeconds);
    const double s = full * (double) d.reach * (softest + (1.0 - softest) * strength);
    const double steep = steepest (d);
    return steep > 0.0 ? std::min (s, maxSpeed * cycleSeconds / steep) : s;
}

Start startAt (double beat)
{
    Start s;
    if (! std::isfinite (beat))
        return s;
    const double line = std::round (beat / gridBeats) * gridBeats;
    if (std::abs (line - beat) < 1e-6)
        return s;  // on the line (a DAW's beat a hair either side of it)
    if (line > beat)
        s.wait = line - beat;
    else
        s.into = beat - line;
    return s;
}
} // namespace flipper::scratch
