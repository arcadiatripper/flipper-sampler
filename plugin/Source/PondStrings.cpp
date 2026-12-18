// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// strings: three fine strings run across the well, tied to small brass pins. A hit plucks them at its x; each string
// rings with real modal (standing-wave) motion that decays. The blur of the moving string (its envelope) shows as a
// soft lens of the slice's colour that runs out from the pluck point with the wave and fades.
// A line-by-line port of the pond lab's strings.js (same numbers, same order of drawing).
#include "PondCanvas.h"
#include <array>
#include <cmath>

namespace pond
{
namespace
{
constexpr double pi = juce::MathConstants<double>::pi;
constexpr size_t NM = 18;                    // modes per string
constexpr double PULL = 0.018, SNAP = 0.05;  // s
constexpr int NSTR = 3, NSTOP = 7;
constexpr float PIN = 9.0f;

struct Spec { double dy, lw, period, tau, D, B, amp, lim, a0; };
// strings, bottom (low, kick) to top (high, hat)
constexpr Spec SPEC[NSTR] {
    { 8, 1.5, 0.48, 0.58, 7, 0.0012, 9.0, 7.5, 0.30 },
    { 0, 1.1, 0.27, 0.46, 7, 0.0008, 5.0, 5.0, 0.27 },
    { -8, 0.8, 0.13, 0.30, 5, 0.0004, 2.4, 3.0, 0.25 },
};

struct RGB { double r = 0, g = 0, b = 0; };
RGB rgbOf (juce::Colour c) { return { (double) c.getRed(), (double) c.getGreen(), (double) c.getBlue() }; }

// the lab's rgba(): channels cut to whole numbers, alpha clamped to 0..1
juce::Colour rgba (double r, double g, double b, double a)
{
    auto ch = [] (double v) { return (juce::uint8) juce::jlimit (0, 255, (int) v); };
    return juce::Colour (ch (r), ch (g), ch (b), (float) (a < 0 ? 0 : a > 1 ? 1 : a));
}

double smooth (double u) { return u <= 0 ? 0 : u >= 1 ? 1 : u * u * (3 - 2 * u); }

// JavaScript's (v | 0)
uint32_t int32Of (double v) { return (uint32_t) (int64_t) std::trunc (v); }

class LookStrings final : public Look
{
public:
    LookStrings (float w, float h, const Theme& t)
        : T (t), X0 (PIN), X1 (w - PIN), L (X1 - X0),
          NP (std::max (20, std::min (72, (int) std::floor (L / 3.0f + 0.5f))) + 1)
    {
        for (int i = 0; i < NSTR; ++i)
        {
            auto& st = S[(size_t) i];
            st.sp = SPEC[i];
            for (size_t n = 1; n <= NM; ++n)
            {
                const double N = (double) n;
                st.om[n - 1] = (float) (N * (2 * pi / st.sp.period) * std::sqrt (1 + st.sp.B * N * N));  // a touch of stiffness
                st.ga[n - 1] = (float) (1 / st.sp.tau + (N - 1) * (N - 1) / st.sp.D);                   // highs die first
            }
            st.y = h / 2 + st.sp.dy + 0.5;
            for (auto* v : { &st.Y, &st.E, &st.hf, &st.cr, &st.cg, &st.cb, &st.rw })
                v->assign ((size_t) NP, 0.0f);
            st.plucks.reserve (11);
        }
        SIN.resize ((size_t) NP * NM);  // SIN[j * NM + n] = sin ((n+1) pi u_j)
        for (size_t j = 0; j < (size_t) NP; ++j)
            for (size_t n = 0; n < NM; ++n)
                SIN[j * NM + n] = (float) std::sin ((double) (n + 1) * pi * (double) j / (NP - 1));
        XS.resize ((size_t) NP);
        for (size_t j = 0; j < (size_t) NP; ++j)
            XS[j] = (float) (X0 + (double) L * (double) j / (NP - 1));
        ink = rgbOf (T.ink);
    }

    void setTheme (const Theme& t) override
    {
        T = t;
        ink = rgbOf (T.ink);
    }

    void hit (const Hit& e) override
    {
        const double b = e.brightness, sPos = b * (NSTR - 1);
        util::Rand rnd (int32Of (e.t * 7.3 + e.slice * 131 + 17));
        double ws[NSTR], wm = 0;
        for (int i = 0; i < NSTR; ++i)
        {
            ws[i] = std::exp (-(i - sPos) * (i - sPos) / 0.5);
            wm = std::max (wm, ws[i]);
        }
        const double p = std::min (0.95, std::max (0.05, 0.04 + e.x * 0.92));
        const double v = e.velocity;
        const RGB day = rgbOf (util::mix (e.deep, util::hex ("#3b2a24"), 0.08f)), night = rgbOf (e.colour);
        const RGB glow = rgbOf (util::mix (e.colour, util::hex ("#fffdf7"), 0.45f));  // the light core of a night glint
        for (int i = 0; i < NSTR; ++i)
        {
            const double wi = ws[i] / wm;
            if (wi < 0.15)
                continue;
            auto& st = S[(size_t) i];
            const double tau = st.sp.tau;
            // how much already rings on this string (a bound): a busy string takes new plucks more gently
            double busy = 0;
            for (const auto& q : st.plucks)
                busy += std::abs (q.h) * std::exp (-std::max (0.0, (e.t - q.t0) / 1000) / tau);
            const double sign = rnd() < 0.5 ? -1 : 1;
            const double hgt = sign * st.sp.amp * (0.35 + 0.65 * v) * wi / (1 + 0.5 * busy / st.sp.amp);
            // a triangle pluck at p, softened by the finger: a wide thumb for lows, a sharp pick for highs
            Pluck pk;
            const double k = 2 * hgt / (pi * pi * p * (1 - p)), fw = 0.085 * (1 - b);
            for (size_t n = 1; n <= NM; ++n)
            {
                const double N = (double) n;
                pk.A[n - 1] = (float) (k * std::sin (N * pi * p) / (N * N) * std::exp (-(N * fw) * (N * fw)));
            }
            const double heat = (0.45 + 0.55 * v) * wi * wi;  // sympathetic neighbours move but hardly light up
            const double TR = e.reversed ? 1.7 * tau : 0;
            pk.t0 = e.t;
            pk.h = hgt;
            pk.p = p;
            pk.heat = heat;
            pk.rev = e.reversed;
            pk.TR = TR;
            pk.life = e.reversed ? TR + SNAP + 0.14
                                 : PULL + std::max (tau * std::log (std::abs (hgt) / 0.07), 0.6 * tau * std::log (heat / 0.006));
            pk.day = day;
            pk.night = night;
            pk.glow = glow;
            pk.gd = wi > 0.6 ? 0.14 + 0.24 * (1 - b) : 0;  // the glint where the finger let go
            pk.gr = 1.6 + 1.3 * (1 - b);
            pk.gv = 0.55 + 0.45 * v;
            st.plucks.push_back (pk);
            if (st.plucks.size() > 10)
                st.plucks.erase (st.plucks.begin());
        }
    }

    bool draw (Ctx& ctx, double t) override
    {
        const bool night = T.night;
        bool anyLive = false;
        // --- 1. modal state per string --------------------------------------------------------------------------
        for (auto& st : S)
        {
            if (st.plucks.empty()) { st.live = false; continue; }
            const double stTau = st.sp.tau, period = st.sp.period;
            std::fill (st.re.begin(), st.re.end(), 0.0f);
            std::fill (st.im.begin(), st.im.end(), 0.0f);
            for (auto* a : { &st.hf, &st.cr, &st.cg, &st.cb, &st.rw })
                std::fill (a->begin(), a->end(), 0.0f);
            double wsum = 0, fH = 0, fR = 0, fG = 0, fB = 0, fA = 0;  // sums of plucks that already fill the string
            for (int q = (int) st.plucks.size() - 1; q >= 0; --q)
            {
                const auto& pk = st.plucks[(size_t) q];
                const double age = (t - pk.t0) / 1000;
                if (age > pk.life) { st.plucks.erase (st.plucks.begin() + q); continue; }
                if (age < 0)
                    continue;
                double tau, k = 1, heat, lens = 1;
                bool still = false;
                if (! pk.rev)
                {
                    if (age < PULL) { const double u = age / PULL; k = 1 - (1 - u) * (1 - u); still = true; tau = 0; }  // the finger pulls
                    else tau = age - PULL;
                    heat = pk.heat * std::exp (-tau / (stTau * 0.6));
                    lens = smooth (tau / (period * 0.3));  // the blur appears once the string moves
                }
                else if (age < pk.TR)
                {
                    // time runs backwards: the ring swells, the highs come last
                    tau = pk.TR - age;
                    k = smooth (age / (pk.TR * 0.45));
                    heat = pk.heat * std::exp (-tau / (stTau * 0.6)) * k;
                }
                else
                {
                    // ...and it ends in the pluck shape, let go of all at once
                    const double u = (age - pk.TR) / SNAP;
                    k = 1 - smooth (u);
                    still = true;
                    tau = 0;
                    const double hu = std::min (1.0, (age - pk.TR) / 0.14);
                    heat = pk.heat * (1 - hu) * (1 - hu);
                }
                const double amp = std::abs (pk.h) * k * std::exp (-tau / stTau);
                if (still)
                {
                    for (size_t n = 0; n < NM; ++n)
                        st.re[n] = (float) (st.re[n] + pk.A[n] * k);
                }
                else
                {
                    for (size_t n = 0; n < NM; ++n)
                    {
                        const double dec = std::exp (-(double) st.ga[n] * tau);
                        if (dec < 1e-3)
                            break;  // the highs are gone
                        const double a = pk.A[n] * k * dec, ph = (double) st.om[n] * tau;
                        st.re[n] = (float) (st.re[n] + a * std::cos (ph));
                        st.im[n] = (float) (st.im[n] + a * std::sin (ph));
                    }
                }
                // the colour (and the blur) run out from the pluck point with the wave
                const RGB col = night ? pk.night : pk.day;
                const double reach = pk.rev ? 2 : 2 * age / period + 0.04;
                const double p = pk.p;
                wsum += amp;
                if (reach - 0.16 >= std::max (p, 1 - p))
                {
                    fA += amp * lens; fH += heat; fR += col.r * heat; fG += col.g * heat; fB += col.b * heat;
                    continue;
                }
                for (size_t j = 0; j < (size_t) NP; ++j)
                {
                    const double d = std::abs ((double) j / (NP - 1) - p);
                    const double win = d <= reach ? 1 : 1 - smooth ((d - reach) / 0.16);
                    if (win <= 0)
                        continue;
                    st.rw[j] = (float) (st.rw[j] + amp * win * lens);
                    const double hh = heat * win;
                    st.hf[j] = (float) (st.hf[j] + hh);
                    st.cr[j] = (float) (st.cr[j] + col.r * hh);
                    st.cg[j] = (float) (st.cg[j] + col.g * hh);
                    st.cb[j] = (float) (st.cb[j] + col.b * hh);
                }
            }
            st.live = ! st.plucks.empty();
            if (! st.live)
                continue;
            anyLive = true;
            // synthesis: displacement and envelope at each sample (soft-limited so a string never leaves its lane)
            size_t nmax = 0;
            for (size_t n = 0; n < NM; ++n)
            {
                st.m2[n] = (float) ((double) st.re[n] * st.re[n] + (double) st.im[n] * st.im[n]);
                if (st.m2[n] > 1e-5)
                    nmax = n + 1;
            }
            double emax = 0, hmax = 0;
            const double iw = wsum > 1e-6 ? 1 / wsum : 0, lim = st.sp.lim;
            for (size_t j = 0; j < (size_t) NP; ++j)
            {
                double y = 0, e2 = 0;
                const size_t o = j * NM;
                for (size_t n = 0; n < nmax; ++n)
                {
                    const double s = SIN[o + n];
                    y += st.re[n] * s;
                    e2 += st.m2[n] * s * s;
                }
                st.Y[j] = (float) (lim * std::tanh (y / lim));
                st.hf[j] = (float) (st.hf[j] + fH);
                st.cr[j] = (float) (st.cr[j] + fR);
                st.cg[j] = (float) (st.cg[j] + fG);
                st.cb[j] = (float) (st.cb[j] + fB);
                const double e = lim * std::tanh (std::sqrt (e2) / lim) * std::min (1.0, (st.rw[j] + fA) * iw);
                st.E[j] = (float) e;
                if (e > emax) emax = e;
                if (st.hf[j] > hmax) hmax = st.hf[j];
            }
            st.emax = emax;
            st.hmax = hmax;
        }

        // --- 2. the strings: the lens of the blur, then the string itself ---------------------------------------
        ctx.lineJoin = Join::round;
        ctx.lineCap = Cap::round;
        const float LA = night ? 0.26f : 0.22f, EA = night ? 0.34f : 0.3f, SHY = 2;
        const juce::Colour shadowCol = night ? rgba (10, 7, 5, 0.32) : rgba (ink.r, ink.g, ink.b, 0.09);
        for (auto& st : S)
        {
            const double a0 = night ? st.sp.a0 * 0.85 : st.sp.a0;
            const auto y0 = (float) st.y, lw = (float) st.sp.lw;
            ctx.lineWidth = lw;
            if (! st.live)
            {
                ctx.beginPath(); ctx.moveTo (X0, y0); ctx.lineTo (X1, y0);
                ctx.strokeStyle = shadowCol; ctx.translate (0, SHY); ctx.stroke(); ctx.translate (0, -SHY);
                ctx.strokeStyle = rgba (ink.r, ink.g, ink.b, a0);
                ctx.stroke();
                continue;
            }
            const double em = st.emax + 1e-4;
            // gradients along the string: the lens colour (alpha = heat) and the string colour (ink -> slice colour)
            auto gl = Ctx::createLinearGradient (X0, 0, X1, 0), gs = Ctx::createLinearGradient (X0, 0, X1, 0);
            for (int s = 0; s <= NSTOP; ++s)
            {
                const auto j = (size_t) std::floor ((double) s * (NP - 1) / NSTOP + 0.5);
                const double hv = st.hf[j];
                const double R = hv > 1e-5 ? st.cr[j] / hv : ink.r, Gc = hv > 1e-5 ? st.cg[j] / hv : ink.g,
                             Bc = hv > 1e-5 ? st.cb[j] / hv : ink.b;
                const double m = std::min (1.0, hv * 1.5), ms = m * std::min (1.0, std::sqrt (st.E[j] / em) * 1.4), mc = std::sqrt (ms);
                const auto at = (float) s / NSTOP;
                gl.addColorStop (at, rgba (R, Gc, Bc, m));
                gs.addColorStop (at, rgba (ink.r + (R - ink.r) * mc, ink.g + (Gc - ink.g) * mc, ink.b + (Bc - ink.b) * mc,
                                           a0 + (1 - a0) * ms));
            }
            if (em > 0.25 && st.hmax > 0.01)
            {
                // the lens: where the string sweeps, with firmer edges (a string lingers at its turning points)
                ctx.beginPath(); ctx.moveTo (X0, y0);
                for (int j = 2; j < NP - 1; j += 2) ctx.lineTo (XS[(size_t) j], (float) (st.y - st.E[(size_t) j]));
                ctx.lineTo (X1, y0);
                for (int j = (NP - 2) & ~1; j > 0; j -= 2) ctx.lineTo (XS[(size_t) j], (float) (st.y + st.E[(size_t) j]));
                ctx.closePath();
                ctx.fillStyle = gl; ctx.globalAlpha = LA; ctx.fill();
                ctx.strokeStyle = gl; ctx.lineWidth = 0.9f; ctx.globalAlpha = EA; ctx.stroke();
                ctx.globalAlpha = 1; ctx.lineWidth = lw;
            }
            ctx.beginPath(); ctx.moveTo (X0, (float) (st.y + st.Y[0]));
            for (size_t j = 1; j < (size_t) NP; ++j) ctx.lineTo (XS[j], (float) (st.y + st.Y[j]));
            ctx.strokeStyle = shadowCol; ctx.translate (0, SHY); ctx.stroke(); ctx.translate (0, -SHY);  // its shadow on the floor
            if (night && st.hmax > 0.01)
            {
                // at night, a soft halo of light around the lit string
                ctx.strokeStyle = gl; ctx.lineWidth = lw + 2.8f; ctx.globalAlpha = 0.22f; ctx.stroke();
                ctx.globalAlpha = 1; ctx.lineWidth = lw;
            }
            ctx.strokeStyle = gs; ctx.stroke();
        }

        // --- 3. glints: a bead of light where the finger let go, riding the string ------------------------------
        for (auto& st : S)
        {
            if (! st.live)
                continue;
            for (const auto& pk : st.plucks)
            {
                if (pk.gd == 0)
                    continue;
                const double age = (t - pk.t0) / 1000;
                double a, pop = 1;
                if (! pk.rev)
                {
                    // a quick flash that settles into a bead and fades
                    const double u = age / pk.gd;
                    if (u >= 1 || u < 0)
                        continue;
                    a = (1 - u) * (1 - u) * smooth (age / 0.012);
                    pop = 1 + 0.25 * (1 - smooth (u / 0.3));
                }
                else
                {
                    // reversed: the bead gathers as the ring swells, and vanishes with the cut
                    const double u = (age - (pk.TR - 0.3)) / 0.3;
                    if (u <= 0 || age > pk.TR + SNAP)
                        continue;
                    a = u < 1 ? u * u : 1 - (age - pk.TR) / SNAP;
                    pop = 0.7 + 0.3 * std::min (1.0, u);
                }
                a *= pk.gv;
                const double jf = pk.p * (NP - 1);
                const auto j = (size_t) std::min (NP - 2, (int) jf);
                const double f = jf - (double) j;
                const double x = X0 + pk.p * L, y = st.y + st.Y[j] + (st.Y[j + 1] - st.Y[j]) * f, r = pk.gr * pop;
                const RGB c = night ? pk.night : pk.day, g = pk.glow;
                const double R = night ? r * 2.2 : r * 1.45;
                auto rg = Ctx::createRadialGradient ((float) x, (float) y, 0, (float) x, (float) y, (float) R);
                if (night)
                {
                    rg.addColorStop (0, rgba (g.r, g.g, g.b, a));
                    rg.addColorStop (0.25f, rgba (c.r, c.g, c.b, a * 0.75));
                }
                else
                {
                    rg.addColorStop (0, rgba (c.r, c.g, c.b, a));
                    rg.addColorStop (0.38f, rgba (c.r, c.g, c.b, a * 0.85));
                    rg.addColorStop (0.5f, rgba (c.r, c.g, c.b, a * 0.3));
                }
                rg.addColorStop (1, rgba (c.r, c.g, c.b, 0));
                ctx.fillStyle = rg;
                ctx.beginPath(); ctx.arc ((float) x, (float) y, (float) R, 0, (float) (pi * 2)); ctx.fill();
            }
        }

        // --- 4. pins: small brass knots where the strings are tied ----------------------------------------------
        ctx.fillStyle = util::hex (night ? "#c9a25e" : "#b88a3e");
        ctx.globalAlpha = night ? 0.75f : 0.8f;
        ctx.beginPath();
        for (const auto& st : S)
        {
            const auto y = (float) st.y, r = (float) (0.55 + st.sp.lw * 0.45);
            ctx.moveTo (X0 + r, y); ctx.arc (X0, y, r, 0, (float) (pi * 2));
            ctx.moveTo (X1 + r, y); ctx.arc (X1, y, r, 0, (float) (pi * 2));
        }
        ctx.fill();
        ctx.globalAlpha = 1;
        return anyLive;
    }

private:
    struct Pluck
    {
        double t0 = 0;
        std::array<float, NM> A {};
        double h = 0, p = 0.5, heat = 0;
        bool rev = false;
        double TR = 0, life = 0;
        RGB day, night, glow;
        double gd = 0, gr = 0, gv = 0;
    };
    struct Str
    {
        Spec sp {};
        double y = 0;
        std::array<float, NM> om {}, ga {}, re {}, im {}, m2 {};
        std::vector<float> Y, E, hf, cr, cg, cb, rw;
        bool live = false;
        double emax = 0, hmax = 0;
        std::vector<Pluck> plucks;
    };

    Theme T;
    const float X0, X1, L;
    const int NP;  // samples along a string
    std::array<Str, NSTR> S;
    std::vector<float> SIN, XS;
    RGB ink;
};
} // namespace

std::unique_ptr<Look> makeStrings (float w, float h, float, const Theme& t) { return std::make_unique<LookStrings> (w, h, t); }
} // namespace pond
