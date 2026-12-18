// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// koi: a little pond seen from above. A few koi drift lazily; a hit drops something on the water at the slice's x
// (kick: a blossom petal, snare/perc: a pinch of food, hat: a glint of light) and the nearest fish dart to it with a
// flick of the tail, then slow down and nibble. Reversed slices run the drop backwards and the fish scatter away.
// Four koi (three in a narrow pond): tancho (white, red crown), ogon (orange), kohaku (white with two red patches) and
// yamabuki (gold). Each is one smooth outline, a closed Catmull-Rom spline around a bending spine, with a two-tone
// body, patches built from the same spine, a butterfly tail fan, two pectoral fins and two tiny eyes, over a hard
// little shadow on the pond floor. A fish's depth sets its shadow offset and how much water veils its colours. Lily
// pads (one with a lotus) float over the fish in the corners. While only the glide is left, the physics steps at
// 20 fps and isIdle says so: the pond then repaints at 20 Hz (at 60 Hz for a while after a hit).
// A line-by-line port of the pond lab's koi.js (same numbers, same order of drawing and of random numbers). The look
// draws in points, as the lab's does on the canvas the lab has already scaled to device pixels; only the lily pads
// are painted once (and again on a theme change) into an offscreen canvas in device pixels (setTransform (dpr, …)).
// Here that is a juce::Image of the pond's size in pixels, painted through a Ctx whose transform is the dpr scale and
// drawn back with drawImage (…, W, H).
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
constexpr double PI = juce::MathConstants<double>::pi, TAU = PI * 2;

double clamp (double v, double a, double b) { return v < a ? a : v > b ? b : v; }
double jsRound (double v) { return std::floor (v + 0.5); }  // JavaScript's Math.round
double wrap (double a) { return a - TAU * jsRound (a / TAU); }
double ex (double dt, double tau) { return 1 - std::exp (-dt / tau); }
double signOf (double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }
double orElse (double len, double alt) { return len > 0 ? len : alt; }  // JavaScript's (len || alt) for a length
double easeOut3 (double u) { return 1 - (1 - u) * (1 - u) * (1 - u); }

// JavaScript's (v | 0)
uint32_t int32Of (double v) { return (uint32_t) (int64_t) std::trunc (v); }

// the lab's rgba(): channels cut to whole numbers, alpha clamped to 0..1
juce::Colour rgba (double r, double g, double b, double a)
{
    auto ch = [] (double v) { return (juce::uint8) juce::jlimit (0, 255, (int) v); };
    return juce::Colour (ch (r), ch (g), ch (b), (float) (a < 0 ? 0 : a > 1 ? 1 : a));
}

// ---- the fish's shape -----------------------------------------------------------------------------------------------
constexpr int N = 6;            // spine points, head → tail root
constexpr double K = 4.2;       // body wave: phase lag (rad) from head to tail root
constexpr double TAILF = 0.52;  // tail fin length / body length
constexpr double MAXB = 0.42;   // max bend per spine joint (rad)
// half width along the body (s = 0 head point, 1 tail root; the nose sits a little ahead)
constexpr double PS[9] { -0.08, 0.0, 0.12, 0.26, 0.42, 0.58, 0.74, 0.88, 1.0 };
constexpr double PW[9] { 0, 0.128, 0.176, 0.19, 0.172, 0.134, 0.09, 0.056, 0.033 };
double prof (double s)
{
    if (s <= PS[0]) return 0;
    if (s >= 1) return PW[8];
    int i = 1;
    while (PS[i] < s) i++;
    const double u = (s - PS[i - 1]) / (PS[i] - PS[i - 1]);
    return PW[i - 1] + (PW[i] - PW[i - 1]) * u;
}

// ---- colours --------------------------------------------------------------------------------------------------------
struct Tones
{
    const char *edge, *main, *hi, *fin;
    double finA;
    const char* spot;
};
struct Variety
{
    Tones day, night;
    bool crown, gloss;
    int patches;  // how many of PATCHES it wears
};
// koi varieties: white with a red crown (tancho), orange (ogon), white with red (kohaku), gold (yamabuki)
constexpr Variety KINDS[4] {
    { { "#e6d6c2", "#fffaf1", "#ffffff", "#fffaf1", 0.82, "#ee4b35" },
      { "#d9c9b4", "#f8eedf", "#fffaf1", "#f8eedf", 0.8, "#f0553f" }, true, false, 0 },
    { { "#ec7330", "#ff9a4c", "#ffc48c", "#ff9650", 0.62, "#ff9a4c" },
      { "#e86f2e", "#ff9a4c", "#ffc48c", "#ff9650", 0.8, "#ff9a4c" }, false, true, 0 },
    { { "#e6d6c2", "#fffaf1", "#ffffff", "#fffaf1", 0.82, "#f0573c" },
      { "#d9c9b4", "#f8eedf", "#fffaf1", "#f8eedf", 0.8, "#f25d42" }, false, false, 2 },
    { { "#e39d22", "#ffc443", "#ffe7a3", "#ffc450", 0.62, "#ffc443" },
      { "#e39d22", "#ffc443", "#ffe7a3", "#ffc450", 0.8, "#ffc443" }, false, true, 0 },
};
constexpr double PATCHES[2][4] { { 0.06, 0.44, 0.92, 0.12 }, { 0.56, 0.84, 0.78, -0.18 } };  // s0, s1, width, offset
// a deep fish is seen through more water: its colours, mixed toward the water, in LV steps (made once per theme)
constexpr int LV = 9;
struct Shade
{
    juce::Colour edge, main, hi, spot, fin, eye;
};

// ---- fish -----------------------------------------------------------------------------------------------------------
enum State { CRUISE, DART, NIBBLE, FLEE };
constexpr double SIZES[4] { 12, 13.5, 14.5, 11.5 };
constexpr double DBASE[4] { 0.3, 0.55, 0.42, 0.62 };

// ---- surface things: items (petal, pellet, glint) and rings ---------------------------------------------------------
enum ItemKind { PETAL, PELLET, GLINT };
constexpr double PADX = 18;

struct Item
{
    uint64_t id = 0;  // which one (a fish remembers the last thing it ate from)
    int kind = PETAL;
    bool rev = false;
    double x = 0, y = 0, x0 = 0, y0 = 0, r0 = 0, r1 = 0;
    double born = 0, land = -1e300, end = 0;  // (a forward glint never lands: it is light, not a drop)
    double size = 0, rot = 0, vr = 0, vx = 0;
    juce::Colour col, deep, hi;
    int claims = 0, bites = 0;
    double ang = 0;
    bool eaten = false, gone = false;
    double goneAt = 0;  // when an uneaten one began to sink (the lab's it.gone)
};

struct Ring
{
    double x, y, born, dur, r0, r1;
    juce::Colour crest, trough;
    double lw, peak;
    bool rev;
};

struct Fish
{
    int i = 0;
    const Variety* kind = nullptr;
    Shade lv[LV];
    double L = 0, seg = 0;
    double px[N] {}, py[N] {}, rx[N] {}, ry[N] {}, nx[N] {}, ny[N] {};
    double qx[3] {}, qy[3] {}, tx[3] {}, ty[3] {}, tnx[3] {}, tny[3] {};
    double x = 0, y = 0, a = 0, v = 3, vc = 0, w = 0, ph = 0, amp = 0.5, flick = 0, glance = 0, ga = 0;
    double depth = 0.5, dbase = 0, home = 0, bob = 0;
    int state = CRUISE;
    bool calm = false, follow = false;
    Item* food = nullptr;
    uint64_t lastFood = 0;  // the id of the last thing it ate from (0: none)
    double ox = 0, oy = 0, gx = 0, gy = 0, timer = 0;
};

void follow (double* xs, double* ys, int i, double seg, double bx, double by)
{
    // point i trails point i-1 at distance seg; (bx, by) is the direction of the segment before
    double dx = xs[i] - xs[i - 1], dy = ys[i] - ys[i - 1];
    const double l = orElse (std::hypot (dx, dy), 1e-6);
    dx /= l; dy /= l;
    const double sn = bx * dy - by * dx, cs = bx * dx + by * dy, ang = std::atan2 (sn, cs);
    if (ang > MAXB || ang < -MAXB)
    {
        const double aa = ang > 0 ? MAXB : -MAXB, c = std::cos (aa), s = std::sin (aa);
        dx = bx * c - by * s; dy = bx * s + by * c;
    }
    xs[i] = xs[i - 1] + dx * seg; ys[i] = ys[i - 1] + dy * seg;
}

// lily pads at the two ends (floating above the fish), painted once into an image
struct Pad
{
    double x, y, r, notch;
    bool lotus;
};

class LookKoi final : public Look
{
public:
    LookKoi (float w, float h, float scale, const Theme& theme)
        : W (w), H (h), dpr (scale), T (theme), count (W >= 220 ? 5 : (W >= 160 ? 4 : 3)),
          PADS { { { 2.5, 4.5, 10, 0.75, false }, { 15, 31.5, 5.4, -1.75, false }, { W - 3.5, 27, 10.5, 3.75, true },
                   { W - 21, 3, 5, 2.35, false } } },
          padImage (juce::Image::ARGB, std::max (1, (int) std::ceil (W * dpr)), std::max (1, (int) std::ceil (H * dpr)), true)
    {
        items.reserve (64);
        spare.reserve (64);
        store.reserve (64);
        rings.reserve (64);
        fish.reserve (5);
        for (int i = 0; i < count; ++i)
        {
            fish.emplace_back();
            auto& f = fish.back();
            const double L = SIZES[i % 4] * 1.22 * clamp (H / 34, 0.85, 1.35) * (W < 150 ? 0.88 : 1);
            const double hx = 26 + (i + 0.5) / count * (W - 52);
            f.i = i; f.kind = &KINDS[i % 4]; f.L = L; f.seg = L / (N - 1);
            f.x = hx + (R() - 0.5) * 20;
            f.y = H * (0.34 + 0.32 * std::fmod (i * 0.618, 1.0));
            f.a = (i % 2 != 0 ? PI : 0) + (R() - 0.5) * 0.4;
            f.v = 3;
            f.vc = 2.6 + R() * 1.6;
            f.w = 0;
            f.ph = R() * TAU;
            f.amp = 0.5; f.flick = 0; f.glance = 0; f.ga = 0;
            f.depth = 0.5; f.dbase = DBASE[i % 4]; f.home = hx; f.bob = 0;
            f.state = CRUISE;
            const double ca = std::cos (f.a), sa = std::sin (f.a);
            for (int k = 0; k < N; ++k) { f.px[k] = f.x - ca * f.seg * k; f.py[k] = f.y - sa * f.seg * k; }
            for (int k = 0; k < 3; ++k) { f.qx[k] = f.px[N - 1] - ca * L * TAILF * 0.5 * k; f.qy[k] = f.py[N - 1] - sa * L * TAILF * 0.5 * k; }
            wander (f, true);
        }
        for (auto& f : fish)
        {
            order.push_back (&f);
            layer.push_back (&f);
        }
        // warm up: let the fish swim a while, so the first picture already has natural curves
        for (int k = 0; k < 90; ++k) step (1.0 / 20, -1e6);
        palette();
    }

    void setTheme (const Theme& theme) override
    {
        T = theme;
        palette();
    }

    void hit (const Hit& e) override
    {
        util::Rand r ((int32Of (e.t * 13) ^ (uint32_t) (e.slice * 7919)) + 11u);
        const double x = PADX + e.x * (W - 2 * PADX);
        const double y = H * 0.5 + (r() - 0.5) * 9;
        lastHit = e.t;
        if (e.reversed) undrop (e, x, y, r);
        else drop (e, x, y, r);
    }

    bool draw (Ctx& ctx, double t) override
    {
        if (! started) { started = true; last = t; }
        double dt = (t - last) / 1000;
        last = t;
        if (dt > 0.1) dt = 0.1;
        if (dt < 0) dt = 0;
        if (busy (t))
        {
            acc = 0;
            while (dt > 1e-6)
            {
                const double d = std::min (dt, 1.0 / 60);
                step (d, t);
                dt -= d;
            }
        }
        else
        {
            // idle: a slow glide, stepped at 20 fps
            acc += dt;
            if (acc >= 0.05) { step (acc, t); acc = 0; }
        }
        for (auto& f : fish) pose (f);
        // deepest fish first, the ones up at the surface last; each casts its hard little shadow on the floor (and on
        // any fish below it) and a deep fish's colours are veiled by the water over it (see palette)
        for (size_t i = 1; i < layer.size(); ++i)
        {
            auto* f = layer[i];
            size_t j = i;
            while (j > 0 && layer[j - 1]->depth < f->depth) { layer[j] = layer[j - 1]; j--; }
            layer[j] = f;
        }
        if (T.display == Theme::Display::spc || T.display == Theme::Display::sfc)
        {
            drawSprites (ctx, t);
            return true;
        }
        for (auto* fp : layer)
        {
            auto& f = *fp;
            const double k = 1 - f.depth, sx = 0.55 + 0.95 * k, sy = 1.0 + 1.7 * k;
            ctx.fillStyle = P.shadow; ctx.beginPath(); bodyPath (ctx, f, sx, sy, 1); tailPath (ctx, f, sx, sy); ctx.fill();
            drawFish (ctx, f);
        }
        drawRings (ctx, t);
        drawItems (ctx, t);
        ctx.drawImage (padImage, 0, 0, (float) W, (float) H);
        return true;  // the fish always glide; see isIdle for the frame rate
    }

    // true when only the lazy glide is left: the host may then repaint at 20 fps (the physics steps at 20 fps anyway)
    bool isIdle() const override { return started && ! busy (last); }

private:
    // ---- colours ----------------------------------------------------------------------------------------------------
    void drawSprites (Ctx& ctx, double t)
    {
        // Keep the same shoal, food and reverse-hit behaviour. Facing, fins and tail follow each fish.
        auto& g = ctx.graphics();
        const bool japan = T.display == Theme::Display::sfc;
        g.setGradientFill (juce::ColourGradient (juce::Colour (japan ? 0xff152951 : 0xff29184d), 0, 0,
                                                 juce::Colour (0xff090f24), 0, (float) H, false));
        g.fillRect (0.0f, 0.0f, (float) W, (float) H);
        for (int i = 0; i < 11; ++i)
        {
            const int x = 6 + (i * 37) % std::max (1, (int) W - 12);
            const int y = (int) H - (int) std::fmod (t * (0.004 + (i % 3) * 0.002) + i * 17, H);
            g.setColour (juce::Colour (0x665acafa));
            g.drawRect (x, y, 2 + i % 2, 2 + i % 2);
        }
        drawRings (ctx, t);
        static constexpr const char* sprite[] {
            "      pp     ",
            "     wwwpp   ",
            "    wwhhwwp  ",
            "p  wwppwwwwe ",
            "wpwwppwwweeww",
            "ppsswwwwweewp",
            "p  ssppwwrrw ",
            "    sssppss  ",
            "      pp     "
        };
        constexpr uint32_t us[] { 0xffff6476, 0xffffae42, 0xffbf89ff, 0xff4fe8ed };
        constexpr uint32_t jp[] { 0xffff505e, 0xffffcb3f, 0xff41de97, 0xff5baaff };
        for (auto* fp : layer)
        {
            const auto& f = *fp;
            const float size = 1.5f;
            const float dir = std::cos (f.a) >= 0 ? 1.0f : -1.0f;
            const float x = std::round ((float) f.x - 2.0f * dir);
            const float y = std::round (juce::jlimit (8.0f, (float) H - 8.0f, (float) f.y));
            const float tail = std::round ((float) std::sin (f.ph * 1.7));
            const auto patch = juce::Colour ((japan ? jp : us)[f.i % 4]);
            const float alpha = (float) (1.0 - f.depth * 0.34);
            const bool blink = std::fmod (t + f.i * 674.0, 3580.0) < 105.0;
            for (int row = 0; row < 9; ++row)
                for (int col = 0; col < 13; ++col)
                {
                    const char ch = sprite[row][col];
                    if (ch == ' ') continue;
                    auto c = ch == 'p' ? patch : ch == 's' ? juce::Colour (0xffafb9ed) : ch == 'r' ? juce::Colour (0xffff92a5)
                           : ch == 'e' ? (blink && row != 5 ? white : juce::Colour (0xff120d30)) : white;
                    if (ch == 'h') c = patch.interpolatedWith (white, 0.52f);
                    const float px = x + (col - 9) * dir * size;
                    const float py = y + (row - 4 + (col < 3 ? tail : 0.0f)) * size;
                    g.setColour (c.withAlpha (alpha));
                    g.fillRect (px, py, size, size);
                }
        }
        drawItems (ctx, t);
    }

    void palette()
    {
        const bool n = T.night;
        P.n = n;
        P.shadow = n ? rgba (10, 7, 5, 0.42) : util::rgba (T.ink, 0.15f);
        P.pad = n ? util::oklch (0.46f, 0.05f, 128) : util::oklch (0.82f, 0.07f, 124);
        P.padEdge = n ? util::oklch (0.39f, 0.045f, 130) : util::oklch (0.72f, 0.075f, 130);
        P.padHi = n ? util::oklch (0.54f, 0.055f, 120) : util::oklch (0.89f, 0.065f, 112);
        P.vein = n ? util::oklch (0.41f, 0.045f, 130) : util::oklch (0.75f, 0.075f, 130);
        P.padShadow = n ? rgba (10, 7, 5, 0.35) : util::rgba (T.ink, 0.10f);
        P.lotus = util::hex (n ? "#e88e86" : "#ffa99c"); P.lotusIn = util::hex (n ? "#f7b3a8" : "#ffd2c8"); P.lotusC = util::hex ("#ffd23f");
        P.under = util::hex (n ? "#0a0705" : "#3b2a24");  // the shade under a petal or a pellet
        const double veil = n ? 0.18 : 0.34;
        for (auto& f : fish)
        {
            const auto& k = n ? f.kind->night : f.kind->day;
            for (int i = 0; i < LV; ++i)
            {
                const double m = (double) i / (LV - 1) * veil;
                auto mx = [this, m] (juce::Colour c) { return util::mix (c, T.well, (float) m); };
                auto& s = f.lv[i];
                s.edge = mx (util::hex (k.edge)); s.main = mx (util::hex (k.main)); s.hi = mx (util::hex (k.hi)); s.spot = mx (util::hex (k.spot));
                s.fin = util::rgba (mx (util::hex (k.fin)), (float) k.finA);
                s.eye = util::rgba (mx (n ? util::hex ("#1a120e") : T.ink), n ? 0.8f : 0.72f);
            }
        }
        paintPads();
    }

    // ---- fish -------------------------------------------------------------------------------------------------------
    void wander (Fish& f, bool ahead)
    {
        // a lazy goal in the fish's own stretch of the pond, mostly sideways
        // (to and fro around its home spot, so the long runs are level and the turns are few)
        const double span = W / count * 0.8;
        const int face = std::cos (f.a) > 0 ? 1 : -1;
        int side = f.x < f.home ? 1 : -1;
        if (ahead && (f.home + face * span - f.x) * face > 14) side = face;  // carry on the way it faces
        f.gx = clamp (f.home + side * span * (0.45 + 0.55 * R()), 20, W - 20);
        f.gy = 11 + R() * (H - 22);
        if (ahead && side == face && (f.gx - f.x) * face < 14) f.gx = clamp (f.x + face * 14, 20, W - 20);
    }

    void homes()
    {
        // the fish keep their order along the pond (the i-th from the left lives in the i-th stretch): no tangles
        // (homes swap only when two fish have clearly passed each other, so nobody turns round for nothing)
        std::stable_sort (order.begin(), order.end(), [] (const Fish* a, const Fish* b) { return a->home < b->home; });
        for (int pass = 0; pass < count; ++pass)
        {
            bool swapped = false;
            for (size_t i = 0; i + 1 < order.size(); ++i)
            {
                auto* a = order[i];
                auto* b = order[i + 1];
                if (a->x - b->x > 10)
                {
                    const double hm = a->home;
                    a->home = b->home; b->home = hm; order[i] = b; order[i + 1] = a; swapped = true;
                    for (auto* f : { a, b })
                        if (f->state == CRUISE && std::abs (f->gx - f->home) > W / count * 1.2) wander (*f, true);
                }
            }
            if (! swapped) break;
        }
    }

    Item& addItem()
    {
        Item* it;
        if (! spare.empty())
        {
            it = spare.back();
            spare.pop_back();
        }
        else
        {
            store.push_back (std::make_unique<Item>());
            it = store.back().get();
        }
        *it = Item {};
        it->id = ++serial;
        items.push_back (it);
        return *it;
    }

    void ring (double x, double y, double born, double dur, double r0, double r1, juce::Colour crest, juce::Colour trough, double lw,
               double peak, bool rev)
    {
        rings.push_back ({ x, y, born, dur, r0, r1, crest, trough, lw, peak, rev });
    }

    // the k fish nearest to (x, y) that pass the filter, nearest first (into out; returns how many)
    template <typename Filter>
    int nearest (double x, double y, int k, Filter&& filter, std::array<Fish*, 5>& out)
    {
        int n = 0;
        for (auto& f : fish)
        {
            if (! filter (f)) continue;
            if (n < 5)
                out[(size_t) n++] = &f;
        }
        std::stable_sort (out.begin(), out.begin() + n,
                          [x, y] (const Fish* a, const Fish* b) { return std::hypot (a->x - x, a->y - y) < std::hypot (b->x - x, b->y - y); });
        return std::min (n, k);
    }

    void sendTo (Fish& f, Item& it, bool calm, bool follow)
    {
        if (f.food != nullptr && f.food != &it) f.food->claims--;
        f.follow = follow;
        if (follow)
        {
            // a look from a little way off, beside the one that eats
            f.ox = (f.x > it.x ? 1 : -1) * 10; f.oy = (it.y > H / 2 ? -1 : 1) * 6;
            f.food = &it; f.flick = 0.7; f.state = DART; f.timer = 0; f.calm = false; it.claims++;
            return;
        }
        // come at it from the fish's own side, level (the pond is only 34 px from bank to bank); a second fish from
        // the same side noses in next to the first, a little above or below
        double a = std::atan2 (clamp (f.y - it.y, -0.5 * std::abs (f.x - it.x) - 1, 0.5 * std::abs (f.x - it.x) + 1), f.x - it.x);
        if (it.claims > 0 && std::cos (a) * std::cos (it.ang) > 0)
        {
            const double a1 = it.ang + 0.6, a2 = it.ang - 0.6;
            a = (std::sin (a1) > 0) == (f.y > it.y + std::sin (it.ang) * 3) ? a1 : a2;
        }
        else if (it.claims == 0) it.ang = a;
        const double rr = it.kind == PETAL ? 3.3 : 1.2;
        f.ox = std::cos (a) * rr; f.oy = std::sin (a) * rr * 0.8;
        f.food = &it; it.claims++;
        if (f.state != DART) f.flick = calm ? 0.4 : 1;
        f.state = DART; f.timer = 0; f.calm = calm;
    }

    bool edible (const Item& it, const Fish& f) const
    {
        if (it.rev || it.eaten || it.gone || it.kind == GLINT || last < it.land || it.id == f.lastFood) return false;
        return it.kind == PELLET ? it.claims == 0 : it.bites + it.claims < 2;
    }

    Item* hungry (const Fish& f, double range)
    {
        Item* best = nullptr;
        double bd = range;
        for (auto* o : items)
            if (edible (*o, f))
            {
                const double d = std::hypot (o->x - f.x, o->y - f.y);
                if (d < bd) { bd = d; best = o; }
            }
        return best;
    }

    static bool isFree (const Fish& f) { return f.state != NIBBLE || f.timer > 0.25; }

    static auto freeFor (double x, double y)
    {
        // free to come: not in the middle of a bite, and not already on its way to something nearer
        return [x, y] (const Fish& f) {
            return isFree (f)
                   && ! (f.state == DART && ! f.calm && f.food != nullptr
                         && std::hypot (f.food->x - f.x, f.food->y - f.y) < std::hypot (x - f.x, y - f.y));
        };
    }

    void drop (const Hit& e, double x, double y, util::Rand& r)
    {
        const double b = e.brightness, v = e.velocity;
        const auto hi = util::mix (e.colour, util::hex ("#ffffff"), 0.5f);
        std::array<Fish*, 5> closest {};
        if (b < 0.3)
        {
            // kick: a blossom petal lands with a wide, luminous ring; the two nearest fish dart right to it
            auto& it = addItem();
            it.kind = PETAL; it.x = x; it.y = y; it.x0 = x; it.y0 = y; it.born = e.t; it.land = e.t + 75; it.end = e.t + 2600;
            it.size = 3.0 + 1.3 * v;
            it.rot = r() * TAU;
            it.vr = (r() - 0.5) * 0.5;
            it.vx = (r() - 0.5) * 2;
            it.col = e.colour; it.deep = e.deep; it.hi = hi;
            ring (x, y, e.t + 75, 1350, 3, 16 + 8 * v, hi, e.deep, 1.25, 0.68, false);
            ring (x, y, e.t + 280, 1100, 2, 10 + 4 * v, hi, e.deep, 0.95, 0.48, false);
            // the nearest fish darts in to nibble it; the next two come for an energetic look
            const int n = nearest (x, y, 3, freeFor (x, y), closest);
            if (n > 0) sendTo (*closest[0], it, false, false);
            if (n > 1) sendTo (*closest[1], it, false, true);
            if (n > 2) { closest[2]->glance = 1; closest[2]->ga = std::atan2 (y - closest[2]->y, x - closest[2]->x); closest[2]->flick = 0.7; }
        }
        else if (b < 0.72)
        {
            // snare / perc: a pinch of food scatters; fish dart and gulp the pellets one by one
            const int n = b < 0.6 ? 3 : 2;
            std::array<Item*, 3> list {};
            for (int k = 0; k < n; ++k)
            {
                const double a = ((double) k / n) * TAU + r() * 1.2;
                const double d = 3.2 + r() * 2.6;
                auto& it = addItem();
                it.kind = PELLET;
                it.x = clamp (x + std::cos (a) * d * 1.3, 8, W - 8); it.y = clamp (y + std::sin (a) * d, 8, H - 8); it.x0 = x; it.y0 = y;
                it.born = e.t; it.land = e.t + 55 + k * 34; it.end = e.t + 1700; it.size = 1.0 + 0.35 * v;
                it.col = e.colour; it.deep = e.deep; it.hi = hi;
                list[(size_t) k] = &it;
                ring (it.x, it.y, it.land, 420, 0.8, 5.0 + 1.8 * v, hi, e.deep, 0.75, 0.56, false);
            }
            const int hunters = nearest (x, y, 2, freeFor (x, y), closest);
            for (int h = 0; h < hunters; ++h)
            {
                auto& f = *closest[(size_t) h];
                Item* best = nullptr;
                double bd = 1e9;
                for (int k = 0; k < n; ++k)
                {
                    auto* it = list[(size_t) k];
                    const double d = std::hypot (it->x - f.x, it->y - f.y) + it->claims * 40;
                    if (d < bd) { bd = d; best = it; }
                }
                if (best != nullptr) sendTo (f, *best, false, false);
            }
        }
        else
        {
            // hats / bright melodic hits: luminous glint + ripple AND nearest koi darts over to investigate!
            const bool open = b < 0.85;
            const int n = open ? 3 : 2;
            const double gx = x + (r() - 0.5) * 6;
            const double gy = clamp (y + (r() - 0.5) * 10, 8, H - 8);
            Item* lead = nullptr;
            for (int k = 0; k < n; ++k)
            {
                const double a = r() * TAU;
                const double d = k != 0 ? 3.2 + r() * 1.5 : 0, life = (open ? 700 : 480) * (k != 0 ? 0.75 : 1);
                auto& it = addItem();
                it.kind = GLINT; it.x = gx + std::cos (a) * d * 1.3; it.y = clamp (gy + std::sin (a) * d, 5, H - 5); it.born = e.t + k * 45;
                it.end = e.t + k * 45 + life; it.size = (2.6 + 1.2 * v) * (k != 0 ? 0.5 : 1) * (open ? 1.15 : 1);
                it.rot = r() * 0.5 - 0.25;
                it.col = e.colour; it.deep = e.deep; it.hi = hi;
                if (k == 0) lead = &it;
            }
            ring (gx, gy, e.t, 560, 1.2, 8.0 + 3.0 * v, hi, e.deep, 0.8, 0.48, false);
            const int found = nearest (gx, gy, 2, freeFor (gx, gy), closest);
            if (found > 0 && lead != nullptr)
                sendTo (*closest[0], *lead, false, true);
            if (found > 1)
            {
                auto& f = *closest[1];
                f.glance = 1; f.ga = std::atan2 (gy - f.y, gx - f.x); f.flick = std::max (f.flick, 0.55);
            }
        }
    }

    void undrop (const Hit& e, double x, double y, util::Rand& r)
    {
        // reversed: the drop runs backwards — rings close in on the spot, the thing lifts off the water,
        // and every fish nearby scatters away from it
        const double v = e.velocity, b = e.brightness;
        const auto hi = util::mix (e.colour, util::hex ("#ffffff"), 0.5f);
        const double dur = 640;
        ring (x, y, e.t, dur, 2, 13 + 5 * v, hi, e.deep, 1.0, 0.5, true);
        ring (x, y, e.t - 160, dur, 2, 8 + 3 * v, hi, e.deep, 0.8, 0.34, true);
        // the things ride the closing ring in, like beads on a string, and lift off where it closes
        const int n = b < 0.3 ? 1 : b < 0.72 ? 3 : 2;
        for (int k = 0; k < n; ++k)
        {
            const double a = ((double) k / n) * TAU + r() * 0.8;
            auto& it = addItem();
            it.kind = b < 0.3 ? PETAL : b < 0.72 ? PELLET : GLINT; it.rev = true; it.x = x; it.y = y; it.x0 = std::cos (a); it.y0 = std::sin (a);
            it.r0 = n > 1 ? 1.2 : 0; it.r1 = n > 1 ? (13 + 5 * v) * 0.8 : 0;
            it.born = e.t; it.land = e.t + dur; it.end = e.t + dur + 170; it.size = b < 0.3 ? 2.7 + v : b < 0.72 ? 1.0 + 0.3 * v : 2.2;
            it.rot = r() * TAU; it.vr = 0; it.vx = 0;
            it.col = e.colour; it.deep = e.deep; it.hi = hi;
        }
        for (auto& f : fish)
        {
            double dx = f.x - x, dy = f.y - y;
            const double d = std::hypot (dx, dy);
            if (d > 90) continue;
            if (d < 1) { dx = std::cos (f.a); dy = std::sin (f.a); }
            else { dx /= d; dy /= d; }
            const double push = 34 + (90 - d) * 0.45;
            if (f.food != nullptr) { f.food->claims--; f.food = nullptr; }
            // (each fish keeps its own lane and its own stop near a bank, so they scatter instead of piling up)
            const double lo = 22 + f.i * 7, up = W - 22 - f.i * 7;
            f.gx = clamp (f.x + dx * push, lo, up);
            if (std::abs (f.gx - f.x) < 14) f.gx = clamp (f.x + (f.x > x ? 1 : -1) * 30, lo, up);
            if (std::abs (f.gx - f.x) < 14) f.gx = clamp (f.x - (f.x > x ? 1 : -1) * 30, lo, up);
            f.gy = clamp (f.y + dy * push * 0.5, 10, H - 10) * 0.5 + (10 + (double) f.i / std::max (1, count - 1) * (H - 20)) * 0.5;
            f.state = FLEE; f.timer = 0; f.flick = 1;
        }
    }

    // ---- the simulation ---------------------------------------------------------------------------------------------
    void stepFish (Fish& f, double dt)
    {
        double gx, gy, vd, turnMax, gain, wt;
        const bool fast = f.state == DART || f.state == FLEE;
        if (f.state == CRUISE)
        {
            if (std::abs (f.gx - f.x) < 6) wander (f, false);
            gx = f.gx; gy = f.gy;
            // cruising fish stay level: never steeper than about 27 degrees
            const double ax = std::abs (gx - f.x);
            if (std::abs (gy - f.y) * 2 > ax) gy = f.y + signOf (gy - f.y) * ax * 0.5;
            // a lazy glide, a little quicker when far from home
            vd = f.vc + std::min (20.0, std::max (0.0, std::abs (f.x - f.home) - W / count * 0.5) * 0.3);
            turnMax = (0.75 + f.v * 0.1) * (std::abs (wrap (std::atan2 (gy - f.y, gx - f.x) - f.a)) > 1.2 ? 1.6 : 1);
            gain = 1.6 + f.v * 0.12;
            wt = f.v > 12 ? 0.12 : 0.35;
        }
        else if (f.state == DART)
        {
            auto* it = f.food;
            if (it == nullptr || it->eaten || it->gone) { toCruise (f); stepFish (f, dt); return; }
            gx = it->x + f.ox; gy = clamp (it->y + f.oy, 8, H - 8);
            const double d = std::hypot (gx - f.x, gy - f.y);
            if (f.follow && d < 4) { f.lastFood = it->id; toCruise (f); stepFish (f, dt); return; }  // just had a look
            if (d < 2.4) { f.state = NIBBLE; f.timer = 0; }
            vd = clamp (std::sqrt (d) * 26, 6, f.calm ? 40 : f.follow ? 70 : 160);  // brake late, glide in
            turnMax = f.calm ? 8 : 22; gain = 18; wt = 0.03;
        }
        else if (f.state == FLEE)
        {
            f.timer += dt;
            const double d = std::hypot (f.gx - f.x, f.gy - f.y);
            if (d < 6 || f.timer > 1.4) { toCruise (f); stepFish (f, dt); return; }
            gx = f.gx; gy = f.gy; vd = clamp (d * 3.6, 9, 130); turnMax = 12; gain = 14; wt = 0.045;
        }
        else
        {
            // NIBBLE: hold the mouth at the food, little bites
            auto* it = f.food;
            f.timer += dt;
            if (it != nullptr && ! it->gone)
            {
                f.x += (it->x + f.ox * 0.5 - f.x) * ex (dt, 0.12); f.y += (it->y + f.oy * 0.5 - f.y) * ex (dt, 0.12);
                // face the food, but stay fairly level
                const double want = std::atan2 (-f.oy * 0.3, -f.ox);
                f.a = wrap (f.a + wrap (want - f.a) * ex (dt, 0.25));
            }
            f.v += (0 - f.v) * ex (dt, 0.09);
            f.bob = f.timer < 0.5 ? std::sin (f.timer * TAU * 6.5) * (1 - f.timer / 0.5) : 0;
            const double done = it != nullptr && it->kind == PELLET ? 0.22 : 0.7;
            if (f.timer > done)
            {
                if (it != nullptr)
                {
                    it->claims--;
                    if (it->kind == PELLET && ! it->eaten)
                    {
                        it->eaten = true;
                        ring (it->x, it->y, last, 300, 0.8, 4, it->hi, it->deep, 0.7, 0.5, false);
                    }
                    else if (it->kind == PETAL)
                    {
                        it->bites++; it->size *= 0.86;
                        ring (it->x + f.ox, it->y + f.oy, last, 260, 0.6, 3, it->hi, it->deep, 0.6, 0.4, false);
                    }
                }
                f.lastFood = it != nullptr ? it->id : 0; f.food = nullptr;
                // another bite close by? go on eating
                auto* next = hungry (f, 34);
                if (next != nullptr) { sendTo (f, *next, true, false); f.flick = 0.5; }
                else toCruise (f);
            }
            tail (f, dt, 0); moveSpine (f);
            return;
        }
        // where to head: the goal, pushed away from the walls and from the other fish
        double dx = gx - f.x, dy = gy - f.y;
        const double dl = orElse (std::hypot (dx, dy), 1);
        dx /= dl; dy /= dl;
        // the other fish: keep a little room (capped, so it never outweighs the goal)
        double sx = 0, sy = 0;
        for (const auto& o : fish)
        {
            if (&o == &f) continue;
            for (int j = 0; j < N; j += 2)
            {
                const double ox = f.x - o.px[j], oy = f.y - o.py[j], d = std::hypot (ox, oy);
                if (d < 14 && d > 0.01) { const double k = (14 - d) / 14; sx += ox / d * k; sy += oy / d * k; }
            }
        }
        const double sl = std::hypot (sx, sy);
        if (sl > 0.001) { const double m = std::min (sl, 1.0) * (fast ? 0.3 : 0.8) / sl; dx += sx * m; dy += sy * m; }
        // the banks: steer back in, by where the fish is and where it is heading
        const double lx = f.x + std::cos (f.a) * 8, ly = f.y + std::sin (f.a) * 8, wall = fast ? 0.8 * std::min (1.0, dl / 25) : 1, m = 9;
        if (ly < m) dy += (m - ly) / m * 1.6 * wall;
        if (ly > H - m) dy -= (ly - H + m) / m * 1.6 * wall;
        if (f.y < m) dy += (m - f.y) / m * 1.5 * wall;
        if (f.y > H - m) dy -= (f.y - H + m) / m * 1.5 * wall;
        if (lx < 10) dx += (10 - lx) / 10 * 1.6 * wall;
        if (lx > W - 10) dx -= (lx - W + 10) / 10 * 1.6 * wall;
        if (f.glance > 0.02) { dx += std::cos (f.ga) * f.glance * 0.5; dy += std::sin (f.ga) * f.glance * 0.1; }
        const double want = std::atan2 (dy, dx);
        double diff = wrap (want - f.a);
        // turning right round: go by the side with more water
        if (std::abs (diff) > 2.4) diff = std::abs (diff) * (f.y < H / 2 ? 1 : -1) * (std::cos (f.a) > 0 ? 1 : -1);
        const double align = std::cos (diff);
        vd *= fast ? clamp (0.3 + 0.7 * align, 0.22, 1) : clamp (0.55 + 0.45 * align, 0.35, 1);
        f.w += (clamp (diff * gain, -turnMax, turnMax) - f.w) * ex (dt, wt);
        f.a = wrap (f.a + f.w * dt);
        const double v0 = f.v;
        f.v += (vd - f.v) * ex (dt, vd > f.v ? (fast ? 0.06 : 0.9) : (fast ? 0.17 : 0.42));
        tail (f, dt, (f.v - v0) / dt);
        f.x = clamp (f.x + std::cos (f.a) * f.v * dt, 3, W - 3);
        f.y = clamp (f.y + std::sin (f.a) * f.v * dt, 4.5, H - 4.5);
        f.bob *= 1 - ex (dt, 0.08);
        moveSpine (f);
    }

    void toCruise (Fish& f)
    {
        if (f.food != nullptr) { f.food->claims--; f.food = nullptr; }
        f.state = CRUISE; f.timer = 0;
        homes();
        // still something to eat nearby (say, after a scare)? go back for it, a little calmer
        auto* next = hungry (f, 70);
        if (next != nullptr) sendTo (f, *next, true, false);
        else wander (f, true);
    }

    static void tail (Fish& f, double dt, double accel)
    {
        f.flick *= 1 - ex (dt, 0.22);
        f.glance *= 1 - ex (dt, 0.35);
        const double freq = 0.55 + f.v * 0.042 + f.flick * 4.5;
        double at = 0.42 + std::min (1.2, f.v * 0.013) + f.flick * 1.5 + std::min (0.5, std::abs (f.w) * 0.12);
        if (accel < 0) at -= std::min (0.35, -accel * 0.004);  // gliding: the tail rests
        f.amp += (at - f.amp) * ex (dt, at > f.amp ? 0.06 : 0.35);
        f.ph += TAU * freq * dt;
    }

    static void moveSpine (Fish& f)
    {
        double* px = f.px;
        double* py = f.py;
        double* qx = f.qx;
        double* qy = f.qy;
        const double seg = f.seg, ca = std::cos (f.a), sa = std::sin (f.a);
        px[0] = f.x; py[0] = f.y; px[1] = f.x - ca * seg; py[1] = f.y - sa * seg;
        for (int i = 2; i < N; ++i)
        {
            const double bx = px[i - 1] - px[i - 2], by = py[i - 1] - py[i - 2], bl = orElse (std::hypot (bx, by), 1e-6);
            follow (px, py, i, seg, bx / bl, by / bl);
        }
        qx[0] = px[N - 1]; qy[0] = py[N - 1];
        const double ts = f.L * TAILF * 0.5;
        double bx = px[N - 1] - px[N - 2], by = py[N - 1] - py[N - 2], bl = orElse (std::hypot (bx, by), 1e-6);
        follow (qx, qy, 1, ts, bx / bl, by / bl);
        bx = qx[1] - qx[0]; by = qy[1] - qy[0]; bl = orElse (std::hypot (bx, by), 1e-6);
        follow (qx, qy, 2, ts, bx / bl, by / bl);
    }

    void stepItems (double dt, double t)
    {
        for (int i = (int) items.size() - 1; i >= 0; --i)
        {
            auto* it = items[(size_t) i];
            bool remove = it->eaten;
            if (! remove && t >= it->end)
            {
                if (it->kind != GLINT && ! it->rev && ! it->gone) { it->gone = true; it->goneAt = t; it->end = t + 420; }  // uneaten: sinks away
                else remove = true;
            }
            if (remove)
            {
                items.erase (items.begin() + i);
                for (auto& f : fish)
                    if (f.food == it) toCruise (f);
                spare.push_back (it);
                continue;
            }
            if (it->kind == PETAL && ! it->rev && t > it->land) { it->rot += it->vr * dt; it->x = clamp (it->x + it->vx * dt, 8, W - 8); }
        }
        for (int i = (int) rings.size() - 1; i >= 0; --i)
            if (t > rings[(size_t) i].born + rings[(size_t) i].dur) rings.erase (rings.begin() + i);
    }

    bool busy (double t) const
    {
        if (! items.empty() || ! rings.empty() || t - lastHit < 2500) return true;
        for (const auto& f : fish)
            if (f.state != CRUISE || f.flick > 0.02 || f.v > f.vc * 1.6) return true;
        return false;
    }

    void step (double dt, double t)
    {
        for (auto& f : fish)
        {
            stepFish (f, dt);
            // depth: up to the surface to eat, down to the bottom when scared, in between when cruising
            const double d = f.state == DART || f.state == NIBBLE ? 0 : f.state == FLEE ? 1 : f.dbase;
            f.depth += (d - f.depth) * ex (dt, f.state == CRUISE ? 1.4 : f.state == FLEE ? 0.22 : 0.3);
        }
        stepItems (dt, t);
    }

    // ---- drawing ----------------------------------------------------------------------------------------------------
    void crLoop (Ctx& ctx, int n, double ox, double oy)
    {
        // closed Catmull-Rom spline through (LX, LY)[0..n), as cubic beziers
        ctx.moveTo ((float) (LX[0] + ox), (float) (LY[0] + oy));
        for (int i = 0; i < n; ++i)
        {
            const int a = (i + n - 1) % n, b = (i + 1) % n, c = (i + 2) % n;
            ctx.bezierCurveTo ((float) (LX[i] + (LX[b] - LX[a]) / 6 + ox), (float) (LY[i] + (LY[b] - LY[a]) / 6 + oy),
                               (float) (LX[b] - (LX[c] - LX[i]) / 6 + ox), (float) (LY[b] - (LY[c] - LY[i]) / 6 + oy),
                               (float) (LX[b] + ox), (float) (LY[b] + oy));
        }
        ctx.closePath();
    }

    static void pose (Fish& f)
    {
        const double* px = f.px;
        const double* py = f.py;
        const double* qx = f.qx;
        const double* qy = f.qy;
        double* rx = f.rx;
        double* ry = f.ry;
        double* tx = f.tx;
        double* ty = f.ty;
        const double bx = std::cos (f.a) * f.bob * 0.45, by = std::sin (f.a) * f.bob * 0.45;
        for (int i = 0; i < N; ++i)
        {
            const int a = i == 0 ? 0 : i - 1, b = i == N - 1 ? N - 1 : i + 1;
            double fx = px[a] - px[b], fy = py[a] - py[b];
            const double l = orElse (std::hypot (fx, fy), 1);
            fx /= l; fy /= l;
            const double s = (double) i / (N - 1), lat = f.amp * (0.1 + 0.9 * s * s) * std::sin (f.ph - s * K);
            rx[i] = px[i] - fy * lat + bx; ry[i] = py[i] + fx * lat + by;
        }
        for (int j = 0; j < 3; ++j)
        {
            const int a = j == 0 ? 0 : j - 1, b = j == 2 ? 2 : j + 1;
            double fx = qx[a] - qx[b], fy = qy[a] - qy[b];
            const double l = orElse (std::hypot (fx, fy), 1);
            fx /= l; fy /= l;
            if (j == 0)
            {
                fx = px[N - 2] - qx[1]; fy = py[N - 2] - qy[1];
                const double l2 = orElse (std::hypot (fx, fy), 1);
                fx /= l2; fy /= l2;
            }
            const double s = 1 + j * TAILF * 0.5, lat = f.amp * (0.1 + 0.9 * s * s) * std::sin (f.ph - s * K - j * 0.35);
            tx[j] = qx[j] - fy * lat + bx; ty[j] = qy[j] + fx * lat + by;
        }
        tx[0] = rx[N - 1]; ty[0] = ry[N - 1];
        for (int i = 0; i < N; ++i)
        {
            const int a = i == 0 ? 0 : i - 1, b = i == N - 1 ? N - 1 : i + 1;
            const double fx = rx[a] - rx[b], fy = ry[a] - ry[b], l = orElse (std::hypot (fx, fy), 1);
            f.nx[i] = -fy / l; f.ny[i] = fx / l;
        }
        for (int j = 0; j < 3; ++j)
        {
            const int a = j == 0 ? 0 : j - 1, b = j == 2 ? 2 : j + 1;
            const double fx = tx[a] - tx[b], fy = ty[a] - ty[b], l = orElse (std::hypot (fx, fy), 1);
            f.tnx[j] = -fy / l; f.tny[j] = fx / l;
        }
    }

    void at (const Fish& f, double s)
    {
        const double* rx = f.rx;
        const double* ry = f.ry;
        const double* nx = f.nx;
        const double* ny = f.ny;
        if (s <= 0)
        {
            const double fx = rx[0] - rx[1], fy = ry[0] - ry[1], l = orElse (std::hypot (fx, fy), 1);
            SX = rx[0] + fx / l * (-s) * f.L; SY = ry[0] + fy / l * (-s) * f.L; SNX = nx[0]; SNY = ny[0];
            return;
        }
        const double q = s * (N - 1);
        int i = (int) q;
        if (i > N - 2) i = N - 2;
        const double u = q - i;
        SX = rx[i] + (rx[i + 1] - rx[i]) * u; SY = ry[i] + (ry[i + 1] - ry[i]) * u;
        const double mx = nx[i] + (nx[i + 1] - nx[i]) * u, my = ny[i] + (ny[i + 1] - ny[i]) * u, l = orElse (std::hypot (mx, my), 1);
        SNX = mx / l; SNY = my / l;
    }

    void bodyPath (Ctx& ctx, const Fish& f, double ox, double oy, double wf)
    {
        // nose, then down the left side, then back up the right side
        at (f, PS[0]); LX[0] = SX; LY[0] = SY;
        for (int k = 1; k < 9; ++k)
        {
            at (f, PS[k]);
            const double hw = PW[k] * f.L * wf;
            LX[k] = SX + SNX * hw; LY[k] = SY + SNY * hw;
            LX[17 - k] = SX - SNX * hw; LY[17 - k] = SY - SNY * hw;
        }
        crLoop (ctx, 17, ox, oy);
    }

    void subPath (Ctx& ctx, const Fish& f, double s0, double s1, double wf, double off, double ox, double oy)
    {
        // a patch inside the body between s0 and s1, its width a fraction wf, shifted sideways by off
        const int M = 4;
        at (f, s0);
        double o = off * prof (s0) * f.L;
        LX[0] = SX + SNX * o; LY[0] = SY + SNY * o;
        at (f, s1);
        o = off * prof (s1) * f.L;
        LX[M + 1] = SX + SNX * o; LY[M + 1] = SY + SNY * o;
        for (int j = 1; j <= M; ++j)
        {
            const double u = (double) j / (M + 1), s = s0 + (s1 - s0) * u;
            at (f, s);
            const double p = prof (s) * f.L, hw = p * wf * std::sqrt (std::sin (PI * u)), c = off * p;
            LX[j] = SX + SNX * (c + hw); LY[j] = SY + SNY * (c + hw);
            LX[2 * M + 2 - j] = SX + SNX * (c - hw); LY[2 * M + 2 - j] = SY + SNY * (c - hw);
        }
        crLoop (ctx, 2 * M + 2, ox, oy);
    }

    void tailPath (Ctx& ctx, const Fish& f, double ox, double oy)
    {
        const double* tx = f.tx;
        const double* ty = f.ty;
        const double* tnx = f.tnx;
        const double* tny = f.tny;
        const double L = f.L, hp = 0.045 * L, sp = 0.17 * L;
        double dx = tx[2] - tx[1], dy = ty[2] - ty[1];
        const double dl = orElse (std::hypot (dx, dy), 1);
        dx /= dl; dy /= dl;
        // a butterfly fan: two soft lobes and a shallow notch
        const double e = 0.12 * L, b = 0.03 * L;
        LX[0] = tx[0] + tnx[0] * hp; LY[0] = ty[0] + tny[0] * hp;
        LX[1] = tx[1] + tnx[1] * sp * 0.55; LY[1] = ty[1] + tny[1] * sp * 0.55;
        LX[2] = tx[2] + tnx[2] * sp - dx * b; LY[2] = ty[2] + tny[2] * sp - dy * b;
        LX[3] = tx[2] + tnx[2] * sp * 0.5 + dx * e; LY[3] = ty[2] + tny[2] * sp * 0.5 + dy * e;
        LX[4] = tx[2] + dx * e * 0.15; LY[4] = ty[2] + dy * e * 0.15;
        LX[5] = tx[2] - tnx[2] * sp * 0.5 + dx * e; LY[5] = ty[2] - tny[2] * sp * 0.5 + dy * e;
        LX[6] = tx[2] - tnx[2] * sp - dx * b; LY[6] = ty[2] - tny[2] * sp - dy * b;
        LX[7] = tx[1] - tnx[1] * sp * 0.55; LY[7] = ty[1] - tny[1] * sp * 0.55;
        LX[8] = tx[0] - tnx[0] * hp; LY[8] = ty[0] - tny[0] * hp;
        crLoop (ctx, 9, ox, oy);
    }

    void finPath (Ctx& ctx, const Fish& f)
    {
        at (f, 0.2);
        const double cx = SX, cy = SY, nx = SNX, ny = SNY, fx = ny, fy = -nx;  // forward = normal turned back a quarter
        const double len = 0.27 * f.L, p = prof (0.2) * f.L * 0.8;
        for (int side = -1; side <= 1; side += 2)
        {
            const double beta = 0.8 + 0.18 * std::sin (f.ph * 0.5 + side) + std::min (0.5, f.flick * 0.4);
            const double dx = -fx * std::cos (beta) + nx * side * std::sin (beta), dy = -fy * std::cos (beta) + ny * side * std::sin (beta);
            const double bx = cx + nx * side * p, by = cy + ny * side * p;
            ctx.moveTo ((float) (bx + dx * len), (float) (by + dy * len));
            ctx.ellipse ((float) (bx + dx * len * 0.5), (float) (by + dy * len * 0.5), (float) (len * 0.5), (float) (len * 0.2),
                         (float) std::atan2 (dy, dx), 0, (float) TAU);
        }
    }

    void drawFish (Ctx& ctx, const Fish& f)
    {
        const auto& c = f.lv[(int) jsRound (clamp (f.depth, 0, 1) * (LV - 1))];
        ctx.fillStyle = c.fin; ctx.beginPath(); tailPath (ctx, f, 0, 0); finPath (ctx, f); ctx.fill();
        ctx.fillStyle = c.edge; ctx.beginPath(); bodyPath (ctx, f, 0, 0, 1); ctx.fill();
        ctx.fillStyle = c.main; ctx.beginPath(); subPath (ctx, f, -0.06, 0.97, 0.8, 0.12, -0.12, -0.28); ctx.fill();
        if (f.kind->patches > 0)
        {
            ctx.fillStyle = c.spot; ctx.beginPath();
            for (int k = 0; k < f.kind->patches; ++k) subPath (ctx, f, PATCHES[k][0], PATCHES[k][1], PATCHES[k][2], PATCHES[k][3], 0, 0);
            ctx.fill();
        }
        if (f.kind->crown)
        {
            at (f, 0.11);
            ctx.fillStyle = c.spot; ctx.beginPath(); ctx.arc ((float) SX, (float) SY, (float) (prof (0.11) * f.L * 0.62), 0, (float) TAU); ctx.fill();
        }
        if (f.kind->gloss)
        {
            ctx.fillStyle = c.hi; ctx.globalAlpha = 0.7f; ctx.beginPath(); subPath (ctx, f, 0.02, 0.6, 0.34, 0.3, -0.25, -0.4); ctx.fill();
            ctx.globalAlpha = 1;
        }
        at (f, 0.035);
        const double p = prof (0.035) * f.L * 0.74, er = 0.36 * f.L / 13;
        ctx.fillStyle = c.eye; ctx.beginPath();
        ctx.moveTo ((float) (SX + SNX * p + er), (float) (SY + SNY * p));
        ctx.arc ((float) (SX + SNX * p), (float) (SY + SNY * p), (float) er, 0, (float) TAU);
        ctx.moveTo ((float) (SX - SNX * p + er), (float) (SY - SNY * p));
        ctx.arc ((float) (SX - SNX * p), (float) (SY - SNY * p), (float) er, 0, (float) TAU);
        ctx.fill();
    }

    static void petalPath (Ctx& ctx, double s)
    {
        ctx.moveTo ((float) -s, 0);
        ctx.bezierCurveTo ((float) (-s * 0.45), (float) (-s * 0.78), (float) (s * 0.5), (float) (-s * 0.9), (float) s, (float) (-s * 0.3));
        ctx.quadraticCurveTo ((float) (s * 0.7), 0, (float) s, (float) (s * 0.3));
        ctx.bezierCurveTo ((float) (s * 0.5), (float) (s * 0.9), (float) (-s * 0.45), (float) (s * 0.78), (float) -s, 0);
        ctx.closePath();
    }

    static void starPath (Ctx& ctx, double x, double y, double r, double rot)
    {
        const double k = r * 0.16;
        for (int i = 0; i < 4; ++i)
        {
            const double a = rot + i * PI / 2, b = a + PI / 2, m = a + PI / 4;
            if (i == 0) ctx.moveTo ((float) (x + std::cos (a) * r), (float) (y + std::sin (a) * r));
            ctx.quadraticCurveTo ((float) (x + std::cos (m) * k), (float) (y + std::sin (m) * k), (float) (x + std::cos (b) * r),
                                  (float) (y + std::sin (b) * r));
        }
        ctx.closePath();
    }

    void drawRings (Ctx& ctx, double t)
    {
        for (const auto& g : rings)
        {
            double u = (t - g.born) / g.dur;
            if (u < 0 || u >= 1) continue;
            if (g.rev) u = 1 - u;  // a reversed ring is the same ring, played backwards
            const double r = g.r0 + (g.r1 - g.r0) * easeOut3 (u);
            const double a = g.peak * std::pow (1 - u, 1.5) * (g.rev ? 1 : std::min (1.0, u * 14));
            const double lw = g.lw * (1 - 0.45 * u);
            ctx.lineWidth = (float) lw;
            ctx.globalAlpha = (float) a; ctx.strokeStyle = g.trough;
            ctx.beginPath(); ctx.arc ((float) g.x, (float) g.y, (float) r, 0, (float) TAU); ctx.stroke();
            if (r > lw * 1.2)
            {
                ctx.globalAlpha = (float) (a * (P.n ? 0.9 : 1)); ctx.strokeStyle = g.crest;
                ctx.beginPath(); ctx.arc ((float) g.x, (float) g.y, (float) (r - lw * 0.95), 0, (float) TAU); ctx.stroke();
            }
        }
        ctx.globalAlpha = 1;
    }

    void drawItems (Ctx& ctx, double t)
    {
        for (const auto* itp : items)
        {
            const auto& it = *itp;
            if (t < it.born) continue;
            double x = it.x, y = it.y, sc = 1, al = 1;
            if (it.rev)
            {
                // ride the closing ring in, then lift off the water (grow and fade, as if rising toward us)
                const double u = clamp ((t - it.born) / (it.land - it.born), 0, 1), rr = it.r0 + (it.r1 - it.r0) * easeOut3 (1 - u);
                x = it.x + it.x0 * rr; y = it.y + it.y0 * rr * 0.9; al = std::min (1.0, u * 2.5);
                if (t > it.land) { const double v = (t - it.land) / (it.end - it.land); sc = 1 + v * 1.1; al = 1 - v * v; }
            }
            else if (t < it.land)
            {
                const double u = (t - it.born) / (it.land - it.born), e = easeOut3 (u);
                x = it.x0 + (it.x - it.x0) * e; y = it.y0 + (it.y - it.y0) * e; sc = 1.7 - 0.7 * u; al = 0.35 + 0.65 * u;
            }
            if (it.gone) { const double v = clamp ((t - it.goneAt) / (it.end - it.goneAt), 0, 1); sc *= 1 - 0.35 * v; al *= 1 - v; }
            if (it.eaten) continue;
            if (al <= 0.01) continue;
            if (it.kind == PETAL)
            {
                double jig = 0;
                for (const auto& f : fish)
                    if (f.food == itp && f.state == NIBBLE) jig += f.bob * 0.35;
                ctx.save();
                ctx.translate ((float) (x + jig), (float) y); ctx.rotate ((float) (it.rot + jig * 0.2)); ctx.scale ((float) sc, (float) sc);
                ctx.globalAlpha = (float) (al * (P.n ? 0.4 : 0.14)); ctx.fillStyle = P.under;
                ctx.beginPath(); ctx.translate (0.5f, 0.9f); petalPath (ctx, it.size); ctx.fill(); ctx.translate (-0.5f, -0.9f);
                ctx.globalAlpha = (float) al; ctx.fillStyle = it.col; ctx.beginPath(); petalPath (ctx, it.size); ctx.fill();
                ctx.fillStyle = it.hi; ctx.globalAlpha = (float) (al * 0.75); ctx.beginPath();
                ctx.translate ((float) (it.size * 0.15), (float) (-it.size * 0.12)); petalPath (ctx, it.size * 0.55); ctx.fill();
                ctx.restore();
            }
            else if (it.kind == PELLET)
            {
                const double r = it.size * sc;
                ctx.globalAlpha = (float) (al * (P.n ? 0.45 : 0.16)); ctx.fillStyle = P.under;
                ctx.beginPath(); ctx.arc ((float) (x + 0.4), (float) (y + 0.7), (float) r, 0, (float) TAU); ctx.fill();
                ctx.globalAlpha = (float) al; ctx.fillStyle = it.deep;
                ctx.beginPath(); ctx.arc ((float) x, (float) y, (float) r, 0, (float) TAU); ctx.fill();
                ctx.fillStyle = it.hi;
                ctx.beginPath(); ctx.arc ((float) (x - r * 0.3), (float) (y - r * 0.32), (float) (r * 0.42), 0, (float) TAU); ctx.fill();
            }
            else
            {
                const double u = clamp ((t - it.born) / (it.end - it.born), 0, 1);
                // a twinkle: pops open in a few frames, then closes slowly while turning a little
                const double k = it.rev ? sc * (1 - u * 0.2) : (u < 0.12 ? easeOut3 (u / 0.12) : std::pow ((1 - u) / 0.88, 1.3));
                const double r = it.size * (0.35 + 0.65 * k);
                if (r < 0.3) continue;
                ctx.globalAlpha = (float) (al * std::min (1.0, k * 1.4) * 0.95); ctx.fillStyle = P.n ? it.col : it.deep;
                ctx.beginPath(); starPath (ctx, x, y, r, it.rot + u * 0.6); ctx.fill();
                ctx.globalAlpha = (float) (al * std::min (1.0, k * 1.6)); ctx.fillStyle = white;
                ctx.beginPath(); starPath (ctx, x, y, r * 0.52, it.rot + u * 0.6); ctx.fill();
            }
        }
        ctx.globalAlpha = 1;
    }

    // ---- the lily pads, painted once (and on a theme change) into an image in device pixels -------------------------
    static void padShape (Ctx& c, const Pad& p, double ox, double oy, double r)
    {
        const double half = 0.17;
        c.moveTo ((float) (p.x + ox), (float) (p.y + oy));
        c.arc ((float) (p.x + ox), (float) (p.y + oy), (float) r, (float) (p.notch + half), (float) (p.notch - half + TAU));
        c.closePath();
    }

    void paintPads()
    {
        padImage.clear (padImage.getBounds());
        juce::Graphics g (padImage);
        Ctx c (g);
        c.setTransform ((float) dpr, 0, 0, (float) dpr, 0, 0);
        for (const auto& p : PADS) { c.fillStyle = P.padShadow; c.beginPath(); padShape (c, p, 0.9, 1.6, p.r); c.fill(); }
        for (const auto& p : PADS)
        {
            c.fillStyle = P.padEdge; c.beginPath(); padShape (c, p, 0, 0, p.r); c.fill();
            c.fillStyle = P.pad; c.beginPath(); padShape (c, p, -0.2, -0.3, p.r - 0.75); c.fill();
            c.strokeStyle = P.vein; c.lineWidth = 0.45f; c.globalAlpha = 0.55f; c.beginPath();
            for (int k = 0; k < 9; ++k)
            {
                const double a = p.notch + 0.5 + k * (TAU - 1.0) / 8;
                c.moveTo ((float) (p.x + std::cos (a) * p.r * 0.1), (float) (p.y + std::sin (a) * p.r * 0.1));
                c.lineTo ((float) (p.x + std::cos (a) * p.r * 0.8), (float) (p.y + std::sin (a) * p.r * 0.8));
            }
            c.stroke();
            c.strokeStyle = P.padHi; c.lineWidth = 0.7f; c.globalAlpha = 0.9f; c.beginPath();
            c.arc ((float) (p.x - 0.2), (float) (p.y - 0.3), (float) (p.r - 1.5), (float) (PI * 0.95), (float) (PI * 1.55)); c.stroke();
            c.globalAlpha = 1;
            if (p.lotus)
            {
                const double lx = p.x - p.r * 0.42, ly = p.y - p.r * 0.38;
                c.fillStyle = P.padShadow; c.beginPath(); c.arc ((float) (lx + 0.6), (float) (ly + 1.1), 2.9f, 0, (float) TAU); c.fill();
                for (int k = 0; k < 6; ++k)
                {
                    const double a = k * TAU / 6 + 0.3;
                    c.fillStyle = P.lotus; c.beginPath();
                    c.ellipse ((float) (lx + std::cos (a) * 1.55), (float) (ly + std::sin (a) * 1.55), 1.85f, 1.0f, (float) a, 0, (float) TAU);
                    c.fill();
                }
                for (int k = 0; k < 5; ++k)
                {
                    const double a = k * TAU / 5 + 0.9;
                    c.fillStyle = P.lotusIn; c.beginPath();
                    c.ellipse ((float) (lx + std::cos (a) * 0.85), (float) (ly + std::sin (a) * 0.85), 1.15f, 0.68f, (float) a, 0, (float) TAU);
                    c.fill();
                }
                c.fillStyle = P.lotusC; c.beginPath(); c.arc ((float) lx, (float) ly, 0.7f, 0, (float) TAU); c.fill();
            }
        }
    }

    const double W, H, dpr;
    Theme T;
    const int count;
    struct Colours
    {
        bool n = false;
        juce::Colour shadow, pad, padEdge, padHi, vein, padShadow, lotus, lotusIn, lotusC, under;
    } P;
    const juce::Colour white = util::hex ("#ffffff");
    util::Rand R { 0x6b6f69 };
    std::vector<Fish> fish;
    std::vector<Fish*> order, layer;
    std::vector<Item*> items, spare;           // the things on the water, in order; spare ones to use again
    std::vector<std::unique_ptr<Item>> store;  // every item made so far (the pool behind items and spare)
    uint64_t serial = 0;
    std::vector<Ring> rings;
    bool started = false;  // the lab's last !== null
    double last = 0, acc = 0, lastHit = -1e9;
    double LX[24] {}, LY[24] {};
    double SX = 0, SY = 0, SNX = 0, SNY = 0;
    const std::array<Pad, 4> PADS;
    juce::Image padImage;
};
} // namespace

std::unique_ptr<Look> makeKoi (float w, float h, float dpr, const Theme& t) { return std::make_unique<LookKoi> (w, h, dpr, t); }
} // namespace pond
