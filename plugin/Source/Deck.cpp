// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Deck.h"

#include "FxSlots.h"
#include "Theme.h"
#include "Icons.h"

namespace deck
{
namespace
{
using juce::Colour;
using juce::Path;
using juce::Rectangle;
inline Colour hex (uint32_t rgb) { return Colour (0xff000000u | rgb); }
Colour rgba (int r, int g, int b, float a) { return Colour ((juce::uint8) r, (juce::uint8) g, (juce::uint8) b, a); }
Colour withA (Colour c, float a) { return c.withAlpha (juce::jlimit (0.0f, 1.0f, a)); }
const Colour ink = hex (0x3b2a24);

// (0.7.2, #25) the deck by night. It kept its day colours under a night window (the sampler's palette turns at night,
// the deck had no night at all). Its faces and words now turn the way the skin's own sampler palette does: the
// lightness of every neutral colour goes through the curve the palette's pairs draw (paper, card, ink, soft, well,
// track, the keys' faces, edge and print: day -> night), its hue kept. The vivid ones (LEDs, the pick, the families'
// colours, grey's orange) stay, and the hard drops take the skin's night shadow (they must stay darker than a face).
struct Oklch
{
    float l, c, h;
};

Oklch toOklch (Colour c)
{
    auto lin = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
    const double r = lin (c.getFloatRed()), g = lin (c.getFloatGreen()), b = lin (c.getFloatBlue());
    const double l = std::cbrt (0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt (0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt (0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    const double L = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
    const double A = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
    const double B = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
    return { (float) L, (float) std::sqrt (A * A + B * B), (float) (std::atan2 (B, A) * 180.0 / juce::MathConstants<double>::pi) };
}

constexpr float vivid = 0.10f;  // OKLCH chroma over which a colour is an accent and stays

// the skin's curve: (day lightness, night lightness), sorted by the day's
const std::vector<std::pair<float, float>>& nightCurve (theme::Skin skin)
{
    static std::array<std::vector<std::pair<float, float>>, 4> curves;
    auto& out = curves[(size_t) skin];
    if (! out.empty())
        return out;
    const auto& d = theme::paletteOf (skin, false);
    const auto& n = theme::paletteOf (skin, true);
    const auto& dx = theme::extraOf (skin, false);
    const auto& nx = theme::extraOf (skin, true);
    std::vector<std::pair<Colour, Colour>> pairs { { d.paper, n.paper }, { d.card, n.card }, { d.ink, n.ink }, { d.soft, n.soft },
                                                   { d.well, n.well },   { d.track, n.track } };
    for (auto [a, b] : { std::pair { dx.keyHi, nx.keyHi }, { dx.keyLo, nx.keyLo }, { dx.keyEdge, nx.keyEdge }, { dx.keyInk, nx.keyInk } })
        if (a != 0 && b != 0)
            pairs.emplace_back (Colour (a), Colour (b));
    for (auto [a, b] : pairs)
    {
        const auto da = toOklch (a), nb = toOklch (b);
        if (a.getAlpha() > 200 && b.getAlpha() > 200 && da.c < vivid && nb.c < vivid)
            out.emplace_back (da.l, nb.l);
    }
    std::sort (out.begin(), out.end());
    if (out.empty())
        out.emplace_back (0.5f, 0.5f);
    return out;
}

// a part that keeps its day colours by night (a picked item on its pick, a pad's coloured face: as the sampler's)
int keepingDay = 0;
struct DayColours
{
    DayColours() { ++keepingDay; }
    ~DayColours() { --keepingDay; }
};

Colour dn (Colour day)
{
    if (! theme::night || keepingDay > 0)
        return day;
    // Small thread-local cache avoids repeated sRGB <-> OKLCH pow/cbrt/atan2 on every night-mode paint
    struct Entry
    {
        uint64_t key = 0;
        uint32_t out = 0;
    };
    static thread_local std::array<Entry, 256> cache {};
    const uint64_t key = ((uint64_t) day.getARGB() + 1ull) | ((uint64_t) ((int) theme::skin + 1) << 33);
    const size_t slot = (size_t) ((key ^ (key >> 16) ^ (key >> 33)) * 2654435761ull) & 255u;
    if (cache[slot].key == key)
        return Colour (cache[slot].out);
    auto finish = [&] (Colour res) {
        cache[slot] = { key, res.getARGB() };
        return res;
    };
    const auto o = toOklch (day);
    if (o.c >= vivid)
        return finish (day);
    // The unified studio deck is dark with light words already: by night its dark faces go slightly deeper
    // while its light words and keys stay bright and readable.
    return finish (o.l < 0.62f ? theme::oklch (o.l * 0.78f, o.c, o.h, day.getFloatAlpha()) : day);
    const auto& curve = nightCurve (theme::skin);
    float l = curve.front().second;
    if (o.l >= curve.back().first)
        l = curve.back().second;
    else
        for (size_t i = 1; i < curve.size(); ++i)
            if (o.l <= curve[i].first)
            {
                const auto [x0, y0] = curve[i - 1];
                const auto [x1, y1] = curve[i];
                l = o.l <= x0 ? y0 : y0 + (y1 - y0) * (o.l - x0) / std::max (1.0e-4f, x1 - x0);
                break;
            }
    return finish (theme::oklch (l, o.c, o.h, day.getFloatAlpha()));
}
Colour dn (uint32_t rgb) { return dn (hex (rgb)); }

Path rounded (Rectangle<float> r, float radius)
{
    Path p;
    p.addPath (theme::faceShape (r, std::min (radius, std::min (r.getWidth(), r.getHeight()) * 0.5f)));  // (0.7.2: purple's cut corners)
    return p;
}

void fillAt (juce::Graphics& g, const Path& p, float dx, float dy, Colour c)
{
    // (a hard drop: by night the skin's shadow, darker than the face over it)
    g.setColour (theme::night ? theme::shadow.withMultipliedAlpha (c.getFloatAlpha()) : c);
    g.fillPath (p, juce::AffineTransform::translation (dx, dy));
}

// a blurred shadow (the chrome repaints only on a change, so a blur is allowed here)
void softShadow (juce::Graphics& g, const Path& p, float dx, float dy, float blur, Colour c)
{
    juce::DropShadow (c, std::max (1, juce::roundToInt (blur)), { juce::roundToInt (dx), juce::roundToInt (dy) }).drawForPath (g, p);
}

// a line inside the top (or bottom) edge of a shape
void innerEdge (juce::Graphics& g, const Path& shape, Rectangle<float> r, float h, bool top, Colour c)
{
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (shape);
    g.setColour (c);
    g.fillRect (top ? r.withHeight (h) : r.withTop (r.getBottom() - h));
}

// an inner shadow: the shape's outside, offset, blurred, seen through the shape
void innerShadow (juce::Graphics& g, const Path& shape, float dx, float dy, float blur, Colour c)
{
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (shape);
    Path outside;
    outside.addRectangle (shape.getBounds().expanded (blur * 2.0f + 8.0f));
    outside.addPath (shape);
    outside.setUsingNonZeroWinding (false);
    juce::DropShadow (c, std::max (1, juce::roundToInt (blur)), { juce::roundToInt (dx), juce::roundToInt (dy) }).drawForPath (g, outside);
    g.setColour (c);
    g.strokePath (shape, juce::PathStrokeType (0.6f), juce::AffineTransform::translation (dx * 0.5f, dy * 0.5f));
}

void glow (juce::Graphics& g, const Path& p, float blur, Colour c) { softShadow (g, p, 0.0f, 0.0f, blur, c); }

void text (juce::Graphics& g, const juce::String& t, const juce::Font& f, Colour c, Rectangle<float> box, juce::Justification j)
{
    g.setFont (f);
    g.setColour (c);
    g.drawText (t, box, j, false);
}

// Flipper brand identity: crisp all-lowercase everywhere (Hangul has no case; units kept as written)
juce::String upper (const juce::String& s) { return s; }
bool latinOnly (const juce::String& s)
{
    for (auto ch : s)
        if (! (juce::CharacterFunctions::isLetterOrDigit (ch) && ch < 0x80) && ch != '/' && ch != ' ' && ch != '-')
            return false;
    return true;
}
} // namespace

Kind kind() { return Kind::black; }

bool flat() { return false; }

juce::Font uiFont (float px, W w) { return flipperfonts::get (flipperfonts::Family::grey, px, w); }

juce::Font numFont (float px, W w) { return uiFont (px, w); }

juce::Font lcdFont (float px) { return uiFont (px); }

// --- tokens ------------------------------------------------------------------------------------------------------

const Look& look()
{
    static const Look clean {
        Kind::clean, Shadow::hard, Sheen::lines, false, false, Arm::sticker, Edge::ink, false, false, Mat::print, Badge::tag, ink,
        hex (0xead7af), {}, {}, hex (0xfffaf0), hex (0xfffaf0), ink, hex (0xff4b3e), 0.30f,
        hex (0xff4b3e), hex (0xfffaf0), hex (0xfffaf0), hex (0xe2cc98), hex (0x3b2a24), ink, hex (0xff4b3e),
        hex (0x271d19), hex (0xfff0d6), 1.0f, hex (0x140e0c), hex (0xfff6e6), 1.45f, 1.0f,
        theme::cleanGold, theme::cleanGold, hex (0x8fdcd3), ink, ink, hex (0xefe2c4), ink, theme::cleanGold, ink,
        hex (0xfffaf0), {}, {}, {}, {}, {}, {}, hex (0xfffaf0), ink, hex (0x3b2a24), {}, hex (0xfff7e6), theme::cleanGold, {},
        hex (0xff4b3e), ink, hex (0xfffaf0),
        hex (0xfffaf0), ink, ink, ink, hex (0xff4b3e), hex (0xe6d5b8) };
    static const Look black {
        Kind::black, Shadow::soft, Sheen::soft, true, false, Arm::chrome, Edge::shade, false, true, Mat::felt, Badge::led, ink,
        hex (0x3b434c), rgba (205, 218, 232, 0.30f), rgba (0, 0, 0, 0.55f), hex (0xeef1f4), hex (0x858d97), hex (0x1c2026), hex (0xff6a5e), 0.34f,
        hex (0xff3b30), hex (0x1b1e22), hex (0xa3abb4), hex (0x2a2e34), hex (0xcdd4de), rgba (205, 212, 222, 0.6f), hex (0xff3b30),
        hex (0x0d0f12), hex (0xe2ecff), 1.0f, hex (0x050505), hex (0xecf2ff), 1.65f, 1.1f,
        hex (0xc8291f), hex (0xa61f17), hex (0xc8291f), hex (0xf7f1e8), hex (0xf7f1e8), hex (0xe7ddc6), hex (0x2a2622), theme::plateGold, hex (0x8a6a00),
        {}, hex (0x5a616a), hex (0xc3c9d0), hex (0xffffff), {}, {}, {}, hex (0x1b1e22), hex (0xa3abb4), hex (0x1a1c20), hex (0x5b626b), hex (0xc9cfd6),
        hex (0x1d2024), hex (0x4a5058), hex (0xd42a20), hex (0xc9cfd6), hex (0xc9cfd6),
        hex (0x14171b), hex (0xff4a3d), hex (0x2b3138), {}, hex (0xff3b30), hex (0x4a2422) };
    static const Look grey {
        Kind::grey, Shadow::soft, Sheen::soft, false, false, Arm::satin, Edge::shade, false, false, Mat::ribs, Badge::lcd, ink,
        hex (0xaaa497), rgba (255, 255, 255, 0.55f), rgba (60, 50, 35, 0.42f), hex (0xd8d3c8), hex (0xb1ab9e), hex (0x3a3936), hex (0xff8a3d), 0.30f,
        hex (0xff7a2a), hex (0xd9d4c8), hex (0x8f897e), hex (0x3a3936), hex (0xe6e0d2), rgba (230, 224, 210, 0.62f), hex (0xff7a2a),
        hex (0x111111), hex (0xfff8ec), 0.9f, hex (0x060505), hex (0xfffaf0), 1.5f, 0.76f,
        hex (0xece6d6), hex (0xece6d6), hex (0x3a3935), hex (0x2f2e2b), hex (0xece6d6), hex (0xe9dfc8), hex (0x2f2e2b), theme::plateGold, hex (0x8a6a00),
        {}, hex (0x8a877f), hex (0xcfcbc2), hex (0xf4f2ec), {}, {}, {}, hex (0xdcd7cb), hex (0x8f897e), hex (0x3a3936), hex (0x6a6862), hex (0xcfc9bc),
        hex (0x34332f), hex (0x5b5953), hex (0xe8742c), hex (0xd8d4cb), hex (0xd8d4cb),
        hex (0xa3ae95), hex (0x253020), hex (0x5f6a56), {}, hex (0xff7a2a), hex (0x6f7a64) };
    static const Look purple {
        Kind::purple, Shadow::pixel, Sheen::step, false, true, Arm::plastic, Edge::bevel, true, false, Mat::pixel, Badge::crt, hex (0x2a2838),
        hex (0xb2b2bc), hex (0xececf0), hex (0x8d8c99), hex (0xc4c3cd), hex (0xc4c3cd), hex (0x2a2640), hex (0xb8a6ff), 0.32f,
        hex (0x9678ff), hex (0xbdbdc8), hex (0x5646a6), hex (0x2e2a45), hex (0xc6beed), rgba (198, 190, 237, 0.85f), hex (0xff8fb1),
        hex (0x0f0d16), hex (0xdad0ff), 1.0f, hex (0x07060b), hex (0xe6e0ff), 1.45f, 1.0f,
        hex (0x5646a6), hex (0x4a3b93), hex (0xc6beed), hex (0xffffff), hex (0x2a2838), hex (0xe6dfcc), hex (0x2a2838), theme::plateGold, hex (0x7a5c00),
        hex (0xe6e6ec), {}, {}, {}, hex (0xffffff), hex (0xb4b4c0), hex (0x55545e), hex (0xc9c9d2), hex (0x5646a6), hex (0x55545e), {}, hex (0xc6beed),
        hex (0x47464f), {}, hex (0x5646a6), hex (0xc6beed), hex (0xe6e6ec),
        hex (0x100f1e), hex (0xc6beed), hex (0x8d8c99), hex (0xb4b4bd), hex (0xa48cff), hex (0x3a3550) };
    static const Look studioClean = [&] {
        Look l = black;
        l.label33 = hex (0xdfa72e);
        l.label33b = hex (0xc48f20);
        l.label45 = hex (0xdfa72e);
        l.labelInk = hex (0x16120a);
        l.labelInk45 = hex (0x16120a);
        l.adapterFill = hex (0xf0b93a);
        l.cart = hex (0xd93a2b);
        return l;
    }();
    static const Look studioGrey = [&] {
        Look l = black;
        l.label33 = hex (0xd9732e);
        l.label33b = hex (0xb85c1f);
        l.label45 = hex (0xd9732e);
        l.adapterFill = hex (0xe5833e);
        l.cart = hex (0xe57028);
        l.badgeBg = hex (0x0e1611);
        l.badgeFg = hex (0xa8ce88);
        return l;
    }();
    static const Look studioPurple = [&] {
        Look l = black;
        l.label33 = hex (0x725ce0);
        l.label33b = hex (0x5a46bf);
        l.label45 = hex (0x725ce0);
        l.adapterFill = hex (0x8470f6);
        l.cart = hex (0x8470f6);
        l.badgeBg = hex (0x0c0b1a);
        l.badgeFg = hex (0xd6ceff);
        return l;
    }();
    switch (theme::skin)
    {
        case theme::Skin::black: return black;
        case theme::Skin::cyan: return black;
        case theme::Skin::grey: return studioGrey;
        case theme::Skin::purple: return studioPurple;
        case theme::Skin::clean: break;
    }
    return studioClean;
}

// --- background ----------------------------------------------------------------------------------------------------

juce::Colour atNight (juce::Colour day) { return dn (day); }

void paintBackground (juce::Graphics& g, Rectangle<float> d)
{
    // Match each engine's futuristic dark deck recess (harmonized with Cyber Blue / SP-1200 / MPC60 / SPC)
    Colour topCol, botCol;
    switch (theme::skin)
    {
        case theme::Skin::black:
            topCol = theme::night ? hex (0x12161f) : hex (0x363e4a);
            botCol = theme::night ? hex (0x0a0c11) : hex (0x29303a);
            break;
        case theme::Skin::cyan:
            topCol = theme::night ? hex (0x0c1620) : hex (0x232d38);
            botCol = theme::night ? hex (0x060b10) : hex (0x182029);
            break;
        case theme::Skin::grey:
            topCol = theme::night ? hex (0x181b1f) : hex (0x2c2b27);
            botCol = theme::night ? hex (0x0e1013) : hex (0x1f1e1b);
            break;
        case theme::Skin::purple:
            topCol = theme::sfcVariant ? (theme::night ? hex (0x1a1e28) : hex (0x252b38)) : (theme::night ? hex (0x150e30) : hex (0x241e3d));
            botCol = theme::sfcVariant ? (theme::night ? hex (0x0f1218) : hex (0x191d26)) : (theme::night ? hex (0x0b071b) : hex (0x18132b));
            break;
        case theme::Skin::clean:
        default:
            topCol = theme::night ? hex (0x0e1230) : hex (0x161d42);
            botCol = theme::night ? hex (0x07091b) : hex (0x0d122c);
            break;
    }
    g.setGradientFill (juce::ColourGradient (topCol, 0.0f, d.getY(), botCol, 0.0f, d.getBottom(), false));
    g.fillRect (d);
    g.setColour (theme::pick.withAlpha (0.28f));
    g.fillRect (d.withHeight (1.0f));
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRect (d.withY (d.getY() + 1.0f).withHeight (1.0f));
}

void paintRules (juce::Graphics& g, Rectangle<float> d)
{
    for (float x : { 370.0f, 715.0f })  // (0.7.2, #53: the second in the middle of the side column's gap, 708 .. 722)
    {
        const Rectangle<float> r (d.getX() + x, d.getY() + 14.0f, 1.0f, (float) bottom - 14.0f);  // (0.7.2: to the controls' end, off the footer)
        switch (kind())
        {
            case Kind::clean:
                g.setColour (dn (0xe0cba2));
                g.fillRect (r);
                break;
            case Kind::black:
            {
                juce::ColourGradient grad (dn (0x76828f).withAlpha (0.0f), 0.0f, r.getY(), dn (0x76828f).withAlpha (0.0f), 0.0f, r.getBottom(), false);
                grad.addColour (0.15, dn (0x76828f));
                grad.addColour (0.85, dn (0x76828f));
                g.setGradientFill (grad);
                g.fillRect (r);
                break;
            }
            case Kind::grey:
                g.setColour (dn (0xb6b0a4));
                g.fillRect (r);
                g.setColour (dn (0xe6e2d9));
                g.fillRect (r.translated (1.0f, 0.0f));
                break;
            case Kind::purple:
                g.setColour (dn (0xb4b4bd));
                g.fillRect (r);
                g.setColour (dn (0xececf0));
                g.fillRect (r.translated (1.0f, 0.0f));
                break;
        }
    }
}

// --- icons ---------------------------------------------------------------------------------------------------------

const Path& keyIcon (Icon i)
{
    // (0.7.2, #71) the hand as ▶ and ■ are drawn: a filled shape in a square box (80 x 80 units, drawn 14 px), three
    // fingers and the thumb, its weight near theirs (it was four fingers in 17 x 19, the row's one heavy shape)
    static const Path hand = [] {
        Path p;
        p.addRoundedRectangle (-17.0f, -4.0f, 36.0f, 30.0f, 12.0f);
        p.addRoundedRectangle (-16.0f, -26.0f, 9.0f, 28.0f, 4.5f);
        p.addRoundedRectangle (-4.5f, -32.0f, 9.0f, 34.0f, 4.5f);
        p.addRoundedRectangle (7.0f, -27.0f, 9.0f, 29.0f, 4.5f);
        Path thumb;
        thumb.addRoundedRectangle (-28.0f, -6.0f, 9.0f, 24.0f, 4.5f);
        thumb.applyTransform (juce::AffineTransform::rotation (juce::degreesToRadians (-35.0f), -22.0f, 10.0f));
        p.addPath (thumb);
        p.setUsingNonZeroWinding (true);
        p.applyTransform (juce::AffineTransform::translation (0.0f, 3.0f));  // (its middle on the box's)
        return p;
    }();
    static const Path none;
    switch (i)
    {
        case Icon::play: return icons::get (icons::Id::play).fill;  // (0.7.2, #55: the one table's)
        case Icon::stop: return icons::get (icons::Id::stop).fill;
        case Icon::cueSet: return icons::get (icons::Id::cueSet).stroke;
        case Icon::cueBack: return icons::get (icons::Id::cueBack).stroke;
        case Icon::hand: return hand;
        case Icon::none: break;
    }
    return none;
}

const Path& padGlyph (int glyph)
{
    // (0.7.2, #55) the one table's (icons::Id::fxCut on): its strokes; echo's dots are its fill
    return icons::get ((icons::Id) ((int) icons::Id::fxCut + juce::jlimit (0, 11, glyph))).stroke;
}

// --- keys ----------------------------------------------------------------------------------------------------------

namespace
{
juce::Font keyFont (const KeyState& k)
{
    switch (kind())
    {
        case Kind::black: return k.hold || k.cue ? uiFont (k.hold ? 15.0f : 13.5f, W::medium) : uiFont (13.5f, W::semibold).withExtraKerningFactor (0.04f);
        case Kind::grey: return k.hold || k.cue ? uiFont (k.hold ? 14.0f : 12.5f, W::bold) : uiFont (13.0f, W::semibold).withExtraKerningFactor (0.03f);
        case Kind::purple: return k.hold || k.cue ? uiFont (12.0f, W::bold) : uiFont (16.0f, W::medium);
        case Kind::clean: break;
    }
    return uiFont (k.cue ? 12.5f : 14.0f, W::bold);
}
float iconWidth (Icon i) { return i == Icon::hand ? 14.0f : (i == Icon::cueSet || i == Icon::cueBack ? 12.0f : (i == Icon::none ? 0.0f : 13.0f)); }
} // namespace

int keyIdealWidth (const KeyState& k)
{
    const auto words = (kind() == Kind::black || kind() == Kind::grey) && ! k.hold && ! k.cue ? upper (k.text) : k.text;
    const float tw = words.isEmpty() ? 0.0f : theme::textWidth (keyFont (k), words);
    const float iw = iconWidth (k.icon);
    return (int) std::ceil (iw + (iw > 0.0f && tw > 0.0f ? 6.0f : 0.0f) + tw + 12.0f);  // (6 px each side: the cue keys are 106 wide)
}

void paintKey (juce::Graphics& g, Rectangle<float> r, const KeyState& k)
{
    const Kind kd = kind();
    const bool pressed = k.down;
    const bool holdDown = k.hold && (k.down || k.lit);  // the hold key shows held while it holds
    Colour textCol = dn (ink);
    juce::Font font = uiFont (13.5f, W::bold);
    auto face = r;
    switch (kd)
    {
        case Kind::clean:
        {
            const float rad = theme::controlRadius (r.getHeight());  // (0.7.2, #62: the window's keys' 11; was 10)
            const auto at = pressed || holdDown ? r.translated (1.5f, 2.0f) : r;
            // (0.7.2, #63) the window's key: its card face and its 3, 3 drop (it was fffaf0 and 2, 3)
            fillAt (g, rounded (at, rad), pressed || holdDown ? 0.5f : 3.0f, pressed || holdDown ? 1.0f : 3.0f, dn (ink));
            g.setColour (holdDown ? theme::pick : theme::card);
            g.fillPath (rounded (at, rad));
            g.setColour (dn (ink));
            g.strokePath (rounded (at.reduced (1.0f), rad - 1.0f), juce::PathStrokeType (2.0f));
            face = at;
            font = uiFont (k.cue ? 12.5f : 14.0f, W::bold);
            break;
        }
        case Kind::black:
        {
            // Sleek dark futuristic studio hardware key harmonized with the dark OLED deck
            const float rad = theme::controlRadius (r.getHeight());
            const auto at = pressed || holdDown ? r.translated (0.0f, 1.0f) : r;
            const auto shape = rounded (at, rad);
            if (! (pressed || holdDown))
                fillAt (g, shape, 0.0f, 1.5f, rgba (0, 0, 0, 0.42f));
            if (holdDown)
            {
                g.setGradientFill (juce::ColourGradient (theme::pick.brighter (0.08f), 0.0f, at.getY(), theme::pick.darker (0.08f), 0.0f, at.getBottom(), false));
                g.fillPath (shape);
                g.setColour (theme::pick.brighter (0.18f));
                g.strokePath (rounded (at.reduced (0.5f), rad - 0.5f), juce::PathStrokeType (1.0f));
                textCol = theme::pickText;
            }
            else
            {
                const Colour hi = theme::isDark() ? theme::c (theme::mat.keyHi) : hex (0x2a3346);
                const Colour lo = theme::isDark() ? theme::c (theme::mat.keyLo) : hex (0x1d2536);
                const Colour edge = theme::isDark() ? theme::c (theme::mat.keyEdge) : hex (0x3a465e);
                g.setGradientFill (juce::ColourGradient (hi, 0.0f, at.getY(), lo, 0.0f, at.getBottom(), false));
                g.fillPath (shape);
                innerEdge (g, shape, at, 1.0f, true, rgba (255, 255, 255, 0.12f));
                g.setColour (k.lit ? theme::pick.withAlpha (0.80f) : edge);
                g.strokePath (rounded (at.reduced (0.5f), rad - 0.5f), juce::PathStrokeType (1.0f));
                textCol = hex (0xf2f5fa);
            }
            face = at;
            font = k.hold || k.cue ? uiFont (k.hold ? 14.0f : 12.5f, W::semibold) : uiFont (13.0f, W::semibold).withExtraKerningFactor (0.03f);
            break;
        }
        case Kind::grey:
        {
            const float rad = theme::controlRadius (r.getHeight());  // (0.7.2, #62: grey's keys' 6; was 7)
            const auto at = pressed || holdDown ? r.translated (0.0f, 1.5f) : r;
            const auto shape = rounded (at, rad);
            if (! (pressed || holdDown))
                softShadow (g, shape, 0.0f, 3.0f, 5.0f, rgba (60, 50, 30, 0.18f));
            fillAt (g, shape, 0.0f, pressed || holdDown ? 0.5f : 2.0f, dn (0x9c968a));
            if (holdDown)
                g.setGradientFill (juce::ColourGradient (dn (0x45443f), 0.0f, at.getY(), dn (0x34332f), 0.0f, at.getBottom(), false));
            else
                g.setGradientFill (juce::ColourGradient (dn (0xefebe3), 0.0f, at.getY(), dn (0xd9d4c9), 0.0f, at.getBottom(), false));
            g.fillPath (shape);
            if (pressed && ! holdDown)
                innerShadow (g, shape, 0.0f, 1.0f, 2.0f, rgba (0, 0, 0, 0.22f));
            else if (! holdDown)
                innerEdge (g, shape, at, 1.0f, true, dn (0xffffff));
            g.setColour (holdDown ? dn (0x25241f) : dn (0xa49e92));
            g.strokePath (rounded (at.reduced (0.5f), rad - 0.5f), juce::PathStrokeType (1.0f));
            if (holdDown)
            {
                g.setColour (dn (0xe8742c));
                g.fillRect (at.getX() + 12.0f, at.getY() + 3.0f, at.getWidth() - 24.0f, 2.0f);
            }
            face = at;
            textCol = holdDown ? dn (0xf1ede5) : dn (0x2f2e2b);
            font = k.hold || k.cue ? uiFont (k.hold ? 14.0f : 12.5f, W::bold) : uiFont (13.0f, W::semibold).withExtraKerningFactor (0.03f);
            break;
        }
        case Kind::purple:
        {
            const bool in = pressed || holdDown;
            const auto at = in ? r.translated (0.0f, 1.0f) : r;
            const float rad = at.getHeight() * 0.5f;
            const auto shape = rounded (at, rad);
            if (! in)
                fillAt (g, shape, 0.0f, 2.0f, dn (0x9f97cf));
            g.setColour (in ? dn (0x5646a6) : dn (0xc6beed));
            g.fillPath (shape);
            if (in)
                innerShadow (g, shape, 0.0f, 3.0f, 3.0f, rgba (0, 0, 0, 0.35f));
            else
            {
                innerEdge (g, shape, at, 2.0f, true, rgba (255, 255, 255, 0.55f));
                innerEdge (g, shape, at, 2.0f, false, rgba (60, 40, 140, 0.22f));
            }
            g.setColour (in ? dn (0x3c2f86) : dn (0x9b92d6));
            g.strokePath (rounded (at.reduced (0.5f), rad - 0.5f), juce::PathStrokeType (1.0f));
            face = at;
            textCol = in ? dn (0xffffff) : dn (0x2a2838);
            font = k.hold || k.cue ? uiFont (12.0f, W::bold) : uiFont (16.0f, W::medium);
            break;
        }
    }
    font = keyFont (k);
    // (0.7.2, #49) under the mouse: the face a step lighter, as every key's (theme's lifted keys)
    if (k.hover)
    {
        const float rad = theme::controlRadius (face.getHeight());
        // Deck is always a dark obsidian hardware surface; keep hover lift subtle in both Day and Night
        g.setColour (Colour (0xffffffff).withAlpha (0.08f));
        g.fillPath (rounded (face.reduced (1.0f), rad - 1.0f));
    }
    // the icon and the words, centred together
    const auto& icon = keyIcon (k.icon);
    const bool stroked = k.icon == Icon::cueSet || k.icon == Icon::cueBack;
    const float iw = iconWidth (k.icon), ih = iw;  // (0.7.2, #71: the hand 14 x 14, was 17 x 19)
    const float gap = 6.0f;                         // (0.7.2, #71: the hand's too, was 9)
    const auto words = (kd == Kind::black || kd == Kind::grey) && ! k.hold && ! k.cue ? upper (k.text) : k.text;
    const float tw = words.isEmpty() ? 0.0f : theme::textWidth (font, words);
    const float total = iw + (words.isEmpty() || iw <= 0.0f ? 0.0f : gap) + tw;
    float x = std::round (face.getCentreX() - total * 0.5f);
    const float cy = face.getCentreY();
    if (iw > 0.0f)
    {
        const Rectangle<float> ib (x, std::round (cy - ih * 0.5f), iw, ih);
        const float box = k.icon == Icon::hand ? 80.0f : (stroked ? 12.0f : 14.0f);
        const float bx = k.icon == Icon::hand ? -40.0f : 0.0f, by = bx;
        const float boxH = box;
        const auto t = juce::AffineTransform::translation (-bx, -by).scaled (iw / box, ih / boxH).translated (ib.getX(), ib.getY());
        // (0.7.2, #55) ▶ ■ and the cue keys' signs from the one table (icons::draw: purple on its cells); the hand is a
        // picture, drawn here
        if (k.icon != Icon::hand)
            icons::draw (g, k.icon == Icon::play ? icons::Id::play : k.icon == Icon::stop ? icons::Id::stop
                                                                   : k.icon == Icon::cueSet ? icons::Id::cueSet : icons::Id::cueBack,
                         ib, textCol);
        else
        {
            auto drawIcon = [&] (juce::Graphics& gg) {
                gg.setColour (textCol);
                gg.fillPath (icon, t);
            };
            if (kd == Kind::purple)  // (0.7.2, #19: purple's signs on whole pixels)
                theme::pixelGlyph (g, ib.expanded (2.0f).getSmallestIntegerContainer(), drawIcon);
            else
                drawIcon (g);
        }
        x += iw + gap;
    }
    if (tw > 0.0f)
    {
        if (iw <= 0.0f && tw > face.getWidth() - 16.0f)
        {
            g.setFont (font);
            g.setColour (textCol);
            g.drawText (words, face.reduced (8.0f, 0.0f), juce::Justification::centred, true);
        }
        else
            text (g, words, font, textCol, { x, face.getY(), tw + 2.0f, face.getHeight() }, juce::Justification::centredLeft);
    }
    // the LED: 6 x 6 at right 6, top 6
    if (k.led)
    {
        const Rectangle<float> led (face.getRight() - 12.0f, face.getY() + 6.0f, 6.0f, 6.0f);
        Path p;
        if (kd == Kind::purple)
            p.addRectangle (led);
        else if (kd == Kind::grey)
            p.addPath (theme::faceShape (led, 2.0f));
        else
            p.addEllipse (led);
        if (! k.lit)
        {
            g.setColour (kd == Kind::clean ? dn (0xe6d5b8) : kd == Kind::black ? dn (0x6b2a26) : kd == Kind::grey ? dn (0x948e83) : dn (0x8f8aa8));
            g.fillPath (p);
            if (kd == Kind::clean)
            {
                g.setColour (dn (ink));
                g.strokePath (p, juce::PathStrokeType (1.5f), juce::AffineTransform::scale (0.75f, 0.75f, led.getCentreX(), led.getCentreY()));
            }
        }
        else
        {
            switch (kd)
            {
                case Kind::clean:
                    g.setColour (dn (0xff4b3e));
                    g.fillPath (p);
                    break;
                case Kind::black:
                {
                    glow (g, p, 5.0f, rgba (255, 59, 48, 0.85f));
                    juce::ColourGradient grad (dn (0xffb3ad), led.getX() + led.getWidth() * 0.35f, led.getY() + led.getHeight() * 0.35f, dn (0xb0170f),
                                               led.getRight(), led.getBottom(), true);
                    grad.addColour (0.55, dn (0xff3b30));
                    g.setGradientFill (grad);
                    g.fillPath (p);
                    break;
                }
                case Kind::grey:
                    glow (g, p, 5.0f, rgba (255, 122, 42, 0.8f));
                    g.setColour (dn (0xff7a2a));
                    g.fillPath (p);
                    break;
                case Kind::purple:
                    glow (g, p, 4.0f, withA (dn (0xe5383b), 0.8f));
                    g.setColour (dn (0xe5383b));
                    g.fillPath (p);
                    g.setColour (dn (0x7a1416));
                    g.strokePath (p, juce::PathStrokeType (1.0f));
                    break;
            }
        }
    }
}

// --- switches -----------------------------------------------------------------------------------------------------

namespace
{
juce::Font segFont (bool curve, bool on)
{
    switch (kind())
    {
        case Kind::black: return uiFont (curve ? 10.5f : 12.5f, W::semibold);
        case Kind::grey: return uiFont (curve ? 10.5f : 12.0f, W::semibold);
        case Kind::purple: return uiFont (curve ? 11.0f : 12.0f, W::semibold);  // (0.7.2, #21: one weight on and off, as a seg)
        case Kind::clean: break;
    }
    juce::ignoreUnused (on);
    return uiFont (curve ? 10.5f : 12.0f, W::semibold);
}
float segPad() { return kind() == Kind::black || kind() == Kind::grey ? 3.0f : 2.0f; }
float segGap() { return kind() == Kind::black ? 3.0f : 2.0f; }
juce::String segWords (const juce::String& s) { return kind() == Kind::black || kind() == Kind::grey ? upper (s) : s; }  // (0.7.2: grey too, as its keys)
} // namespace

std::vector<Rectangle<float>> segItems (Rectangle<float> box, const juce::StringArray& labels, bool curve)
{
    std::vector<Rectangle<float>> out;
    const int n = std::max (1, labels.size());
    const auto in = box.reduced (curve ? 2.0f : segPad());
    const float gap = curve ? 2.0f : segGap();
    if (curve)
    {
        float x = in.getX();
        for (const auto& l : labels)
        {
            const float w = std::ceil (theme::textWidth (segFont (true, true), segWords (l))) + 16.0f;
            out.emplace_back (x, in.getY(), w, in.getHeight());
            x += w + gap;
        }
        return out;
    }
    const float w = (in.getWidth() - gap * (float) (n - 1)) / (float) n;
    for (int i = 0; i < n; ++i)
        out.emplace_back (std::round (in.getX() + (float) i * (w + gap)), in.getY(), std::round (w), in.getHeight());
    return out;
}

int segIdealWidth (const juce::StringArray& labels, bool curve)
{
    float w = 2.0f * (curve ? 2.0f : segPad());
    for (const auto& l : labels)
        w += std::ceil (theme::textWidth (segFont (curve, true), segWords (l))) + 16.0f + 2.0f;
    return (int) std::ceil (w - 2.0f);
}

void paintSeg (juce::Graphics& g, Rectangle<float> box, const juce::StringArray& labels, int picked, bool curve)
{
    const Kind kd = kind();
    // the track. (0.7.2, #21) the corners a seg's (theme::drawWell, pickedItem): black 8 and 5, grey 7 and 5, clean 14 and
    // 11, purple's pill; one weight on and off as a seg's words. The deck keeps its own paint (black's pip, grey's line)
    const float trackRad = std::min (box.getHeight() * 0.5f, kd == Kind::black ? 8.0f : kd == Kind::grey ? 7.0f : kd == Kind::clean ? 14.0f : box.getHeight() * 0.5f);
    const auto track = rounded (box, trackRad);
    switch (kd)
    {
        case Kind::clean:
            g.setColour (theme::well);  // (0.7.2, #63: the window's well; was ecdcbb beside its ecdcbd)
            g.fillPath (track);
            break;
        case Kind::black:
            g.setColour (rgba (0, 0, 0, 0.42f));
            g.fillPath (track);
            g.setColour (rgba (255, 255, 255, 0.10f));
            g.strokePath (rounded (box.reduced (0.5f), trackRad - 0.5f), juce::PathStrokeType (1.0f));
            break;
        case Kind::grey:
            // (0.7.2, #69) the palette's well, as the sampler's segs (was its own #bdb8ad: by night the pick went dark)
            g.setColour (theme::well);
            g.fillPath (track);
            innerShadow (g, track, 0.0f, 1.0f, 2.0f, rgba (0, 0, 0, 0.3f));
            g.setColour (theme::paper.brighter (0.1f));
            g.fillRect (box.getX() + trackRad, box.getBottom(), box.getWidth() - 2.0f * trackRad, 1.0f);
            break;
        case Kind::purple:
            g.setColour (dn (0xc6beed));
            g.fillPath (track);
            g.setColour (dn (0x9b92d6));
            g.strokePath (rounded (box.reduced (0.5f), trackRad - 0.5f), juce::PathStrokeType (1.0f));
            break;
    }
    const auto items = segItems (box, labels, curve);
    for (int i = 0; i < (int) items.size() && i < labels.size(); ++i)
    {
        const auto it = items[(size_t) i];
        const bool on = i == picked;
        const auto words = segWords (labels[i]);
        const auto f = segFont (curve, on);
        Colour tc;
        if (! on)
        {
            tc = kd == Kind::clean ? dn (0x6f5a4a) : kd == Kind::black ? dn (0xd3d9e0) : kd == Kind::grey ? theme::soft : dn (0x3b3950);
            text (g, words, f, tc, it, juce::Justification::centred);
            continue;
        }
        const DayColours onItsPick;  // (the picked item and its words as by day: the pick stays, its print dark)
        const float rad = std::min (it.getHeight() * 0.5f, kd == Kind::black || kd == Kind::grey ? 5.0f : kd == Kind::clean ? 11.0f : it.getHeight() * 0.5f);
        const auto shape = rounded (it, rad);
        switch (kd)
        {
            case Kind::clean:
                g.setColour (dn (theme::cleanGold));
                g.fillPath (shape);
                g.setColour (dn (ink));
                g.strokePath (rounded (it.reduced (curve ? 0.75f : 1.0f), rad - 1.0f), juce::PathStrokeType (curve ? 1.5f : 2.0f));
                tc = dn (ink);
                break;
            case Kind::black:
                g.setGradientFill (juce::ColourGradient (theme::pick.brighter (0.08f), 0.0f, it.getY(), theme::pick.darker (0.08f), 0.0f, it.getBottom(), false));
                g.fillPath (shape);
                innerEdge (g, shape, it, 1.0f, true, rgba (255, 255, 255, 0.24f));
                if (! curve && theme::skin == theme::Skin::black)
                {
                    Path pip;
                    pip.addEllipse (it.getRight() - 7.5f, it.getY() + 4.0f, 3.8f, 3.8f);
                    g.setColour (theme::led);
                    g.fillPath (pip);
                }
                tc = theme::pickText;
                break;
            case Kind::grey:
                // (0.7.2, #69) the sampler's pick (theme::pickedItem: the palette's pick, its shadow), day and night; the
                // orange line only the deck had is gone (one way to show a pick in grey)
                theme::pickedItem (g, it);
                tc = theme::pickText;
                break;
            case Kind::purple:
                g.setColour (dn (0x5646a6));
                g.fillPath (shape);
                innerShadow (g, shape, 0.0f, 2.0f, 2.0f, rgba (0, 0, 0, 0.35f));
                tc = dn (0xffffff);
                break;
        }
        text (g, words, f, tc, it, juce::Justification::centred);
    }
}

void paintCaption (juce::Graphics& g, Rectangle<float> box, const juce::String& t)
{
    const auto b = box.withTrimmedLeft (4.0f);
    text (g, t, uiFont (10.5f, W::semibold).withExtraKerningFactor (0.02f), hex (0x9ca4b5), b, juce::Justification::centredLeft);
}

float captionWidth (const juce::String& t)
{
    return 4.0f + theme::textWidth (uiFont (10.5f, W::semibold).withExtraKerningFactor (0.02f), t);
}

void paintSyncCard (juce::Graphics& g, Rectangle<float> r, const juce::String& title, const juce::String& line, bool on)
{
    const Kind kd = kind();
    Colour t1 = dn (ink), t2 = dn (0x6f5a4a);
    juce::Font f1 = uiFont (13.5f, W::bold), f2 = uiFont (10.0f, W::bold);
    switch (kd)
    {
        case Kind::clean:
        {
            const auto s = rounded (r, 12.0f);
            fillAt (g, s, 2.0f, 3.0f, dn (ink));
            g.setColour (dn (0xfffaf0));
            g.fillPath (s);
            g.setColour (dn (ink));
            g.strokePath (rounded (r.reduced (1.0f), 11.0f), juce::PathStrokeType (2.0f));
            break;
        }
        case Kind::black:
        {
            const auto s = rounded (r, 6.0f);
            g.setColour (dn (0x1d2126));
            g.fillPath (s);
            innerShadow (g, s, 0.0f, 1.0f, 3.0f, rgba (0, 0, 0, 0.6f));
            t1 = dn (0xeef1f4);
            t2 = dn (0xa9c1d9);
            f1 = uiFont (15.0f, W::medium);
            f2 = uiFont (10.5f, W::medium);
            break;
        }
        case Kind::grey:
        {
            const auto s = rounded (r, 6.0f);
            g.setColour (dn (0xa3ae95));
            g.fillPath (s);
            innerShadow (g, s, 0.0f, 1.0f, 3.0f, rgba (30, 40, 20, 0.35f));
            g.setColour (dn (0x5f6a56));
            g.strokePath (rounded (r.reduced (1.0f), 5.0f), juce::PathStrokeType (2.0f));
            t1 = dn (0x232d1f);
            t2 = dn (0x3a4733);
            f1 = lcdFont (15.0f);
            f2 = lcdFont (11.0f);
            break;
        }
        case Kind::purple:
        {
            g.setColour (dn (0x8d8c99));
            g.fillRect (r);
            g.setColour (dn (0xb4b4bd));
            g.fillRect (r.reduced (1.0f));
            // (a CRT: a display by night as by day, its words lit on it)
            const auto screen = r.reduced (4.0f);
            g.setColour (hex (0x100f1e));
            g.fillRect (screen);
            juce::RectangleList<float> lines;
            for (float y = screen.getY(); y < screen.getBottom(); y += 3.0f)
                lines.addWithoutMerging ({ screen.getX(), y, screen.getWidth(), 1.0f });
            g.setColour (rgba (255, 255, 255, 0.05f));
            g.fillRectList (lines);
            t1 = hex (0xe9e6ff);
            t2 = hex (0xbdb6ea);
            f1 = uiFont (12.0f, W::bold);
            f2 = uiFont (11.0f, W::medium);
            break;
        }
    }
    // the lamp, 12 x 12, 12 in; the two lines after it
    const Rectangle<float> lamp (r.getX() + 12.0f, std::round (r.getCentreY() - 6.0f), 12.0f, 12.0f);
    Path lp;
    if (kd == Kind::purple)
        lp.addRectangle (lamp);
    else if (kd == Kind::grey)
        lp.addPath (theme::faceShape (lamp, 2.0f));
    else
        lp.addEllipse (lamp);
    if (! on)
    {
        g.setColour (kd == Kind::clean ? dn (0xe6d5b8) : kd == Kind::black ? dn (0x5a1f1c) : kd == Kind::grey ? dn (0x7d796f) : dn (0x3a3550));
        g.fillPath (lp);
        if (kd == Kind::clean)
        {
            g.setColour (dn (ink));
            g.strokePath (lp, juce::PathStrokeType (2.0f), juce::AffineTransform::scale (0.84f, 0.84f, lamp.getCentreX(), lamp.getCentreY()));
        }
    }
    else
    {
        const Colour on1 = kd == Kind::clean ? dn (0xff4b3e) : kd == Kind::black ? dn (0xff3b30) : kd == Kind::grey ? dn (0xff7a2a) : dn (0xa48cff);
        if (kd != Kind::clean)
            glow (g, lp, kd == Kind::grey ? 8.0f : 9.0f, withA (on1, 0.8f));
        if (kd == Kind::black)
        {
            juce::ColourGradient grad (dn (0xffd0cb), lamp.getX() + 4.0f, lamp.getY() + 4.0f, dn (0xa3150e), lamp.getRight(), lamp.getBottom(), true);
            grad.addColour (0.55, dn (0xff3b30));
            g.setGradientFill (grad);
        }
        else
            g.setColour (on1);
        g.fillPath (lp);
        if (kd != Kind::clean)
        {
            g.setColour (kd == Kind::black ? dn (0x121417) : kd == Kind::grey ? dn (0x3e4a38) : dn (0x2a2440));
            g.strokePath (lp, juce::PathStrokeType (2.0f));
        }
    }
    // (레네, after 0.7.2: grey's two lines "너무 박스 바닥에 붙어있는거같아") the two lines' ink in the card's middle, not
    // their fonts' boxes (grey's LCD face has room over its letters, so the boxes' middle put the words low); the
    // baselines as far apart as before (the second box 2 px under the first)
    const float x = lamp.getRight() + 10.0f;
    const float step = f1.getHeight() + 2.0f + f2.getAscent() - f1.getAscent();
    auto inkOf = [] (const juce::String& t, const juce::Font& f) {
        juce::GlyphArrangement ga;
        ga.addLineOfText (f, t, 0.0f, 0.0f);
        juce::Path outline;
        ga.createPath (outline);
        return outline.getBounds();  // (the letters' own outlines, from the baseline)
    };
    const auto ink1 = inkOf (title, f1), ink2 = inkOf (line, f2);
    const float top = ink1.isEmpty() ? -f1.getAscent() : ink1.getY();
    const float bottom = step + (ink2.isEmpty() ? f2.getDescent() : ink2.getBottom());
    const float base = std::round (r.getCentreY() - (top + bottom) * 0.5f);
    g.setFont (f1);
    g.setColour (t1);
    g.drawSingleLineText (title, juce::roundToInt (x), juce::roundToInt (base));
    g.setFont (f2);
    g.setColour (t2);
    g.drawSingleLineText (line, juce::roundToInt (x), juce::roundToInt (base + step));
}

// --- the fader panel ----------------------------------------------------------------------------------------------

Rectangle<float> faderSlot (Rectangle<float> p) { return { p.getX() + 28.0f, p.getY() + 35.0f, 272.0f, 5.0f }; }
Rectangle<float> faderCaptionBox (Rectangle<float> p)
{
    // (grey's caption face sits its Hangul a pixel low in the box: a pixel up)
    return { p.getX() + 8.0f, p.getY() + faderRowMiddle - (kind() == Kind::grey ? 8.0f : 7.0f), 120.0f, 14.0f };
}
Rectangle<float> faderCap (Rectangle<float> p, float v)
{
    return { std::round (p.getX() + 28.0f + juce::jlimit (0.0f, 1.0f, v) * 272.0f - 11.0f), p.getY() + 24.0f, 22.0f, 27.0f };
}

void paintFaderPanel (juce::Graphics& g, Rectangle<float> p, const juce::String& caption, float value)
{
    const Kind kd = kind();
    auto drawBase = [&] (juce::Graphics& gb, Rectangle<float> pb) {
        switch (kd)
        {
            case Kind::clean:
            {
                const auto s = rounded (pb, 12.0f);
                fillAt (gb, s, 2.0f, 3.0f, dn (ink));
                gb.setColour (dn (0xfffaf0));
                gb.fillPath (s);
                gb.setColour (dn (ink));
                gb.strokePath (rounded (pb.reduced (1.0f), 11.0f), juce::PathStrokeType (2.0f));
                break;
            }
            case Kind::black:
            {
                const auto s = rounded (pb, 7.0f);
                gb.setColour (dn (0x4a535e));
                gb.fillPath (s);
                innerShadow (gb, s, 0.0f, 1.0f, 3.0f, rgba (0, 0, 0, 0.4f));
                gb.setColour (rgba (255, 255, 255, 0.1f));
                gb.fillRect (pb.getX() + 7.0f, pb.getBottom(), pb.getWidth() - 14.0f, 1.0f);
                break;
            }
            case Kind::grey:
            {
                const auto s = rounded (pb, 9.0f);
                gb.setColour (dn (0xc4bfb3));
                gb.fillPath (s);
                innerShadow (gb, s, 0.0f, 1.0f, 3.0f, rgba (0, 0, 0, 0.25f));
                gb.setColour (dn (0xe9e5dc));
                gb.fillRect (pb.getX() + 9.0f, pb.getBottom(), pb.getWidth() - 18.0f, 1.0f);
                break;
            }
            case Kind::purple:
            {
                const auto s = rounded (pb, 3.0f);
                gb.setColour (dn (0xc4c4cb));
                gb.fillPath (s);
                gb.setColour (rgba (0, 0, 0, 0.08f));
                gb.fillRect (pb.getX() + 1.0f, pb.getY() + 1.0f, pb.getWidth() - 2.0f, 2.0f);
                gb.fillRect (pb.getX() + 1.0f, pb.getY() + 1.0f, 2.0f, pb.getHeight() - 2.0f);
                gb.setColour (dn (0xececf0));
                gb.fillRect (pb.getX() + 1.0f, pb.getBottom() - 2.0f, pb.getWidth() - 2.0f, 1.0f);
                gb.fillRect (pb.getRight() - 2.0f, pb.getY() + 1.0f, 1.0f, pb.getHeight() - 2.0f);
                gb.setColour (dn (0xaaaab4));
                gb.drawRect (pb, 1.0f);
                break;
            }
        }
        paintCaption (gb, faderCaptionBox (pb), caption);
        // the ticks: 11 over the slot's width, the first, the middle and the last longer
        const auto slot = faderSlot (pb);
        {
            const Colour tc = kd == Kind::clean ? withA (dn (ink), 0.6f) : kd == Kind::black ? withA (dn (0xa9c1d9), 0.8f) : kd == Kind::grey ? dn (0x6e6a61) : dn (0x6f6e7c);
            const float tw = kd == Kind::purple ? 2.0f : 1.0f;
            gb.setColour (tc);
            for (int i = 0; i < 11; ++i)
            {
                const float x = std::round (slot.getX() + (float) i * slot.getWidth() / 10.0f - tw * 0.5f);
                gb.fillRect (x, pb.getY() + 44.0f, tw, i == 0 || i == 5 || i == 10 ? 6.0f : 4.0f);
            }
        }
        // the slot (a groove)
        const DayColours groove;
        const auto slotShape = rounded (slot, kd == Kind::purple ? 0.0f : 3.0f);
        switch (kd)
        {
            case Kind::clean:
                gb.setColour (dn (ink));
                gb.fillPath (slotShape);
                break;
            case Kind::black:
            case Kind::grey:
                gb.setColour (kd == Kind::black ? dn (0x111316) : dn (0x2e2d2a));
                gb.fillPath (slotShape);
                gb.setColour (rgba (255, 255, 255, kd == Kind::black ? 0.12f : 0.4f));
                gb.fillRect (slot.getX() + 2.0f, slot.getBottom(), slot.getWidth() - 4.0f, 1.0f);
                break;
            case Kind::purple:
                gb.setColour (dn (0x6f6e7c));
                gb.fillRect (slot.expanded (2.0f));
                gb.setColour (dn (0x100f1e));
                gb.fillRect (slot);
                break;
        }
    };
    // Cache the static fader base + DropShadow innerShadow so 30 Hz scratch/fader moves don't run Gaussian blur every frame
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
    constexpr float pad = 4.0f;
    const int bw = (int) std::ceil ((p.getWidth() + 2.0f * pad) * sc);
    const int bh = (int) std::ceil ((p.getHeight() + 2.0f * pad) * sc);
    if (sc > 0.0f && bw > 0 && bh > 0 && bw <= 2048 && bh <= 1024)
    {
        struct FaderCache
        {
            juce::Image im;
            int w = 0, h = 0, kd = -1;
            bool night = false;
            float sc = 0.0f;
            juce::String caption;
        };
        static thread_local FaderCache fc;
        if (! fc.im.isValid() || fc.w != bw || fc.h != bh || fc.kd != (int) kd || fc.night != theme::night
            || fc.sc != sc || fc.caption != caption)
        {
            fc.im = juce::Image (juce::Image::ARGB, bw, bh, true);
            fc.w = bw;
            fc.h = bh;
            fc.kd = (int) kd;
            fc.night = theme::night;
            fc.sc = sc;
            fc.caption = caption;
            juce::Graphics gb (fc.im);
            gb.addTransform (juce::AffineTransform::scale (sc));
            drawBase (gb, { pad, pad, p.getWidth(), p.getHeight() });
        }
        g.drawImageTransformed (fc.im, juce::AffineTransform::scale (1.0f / sc).translated (p.getX() - pad, p.getY() - pad));
    }
    else
        drawBase (g, p);

    // the cap: the fader's own part, as by day (a dark cap by night turned light)
    const DayColours grooveAndCap;
    const auto cap = faderCap (p, value);
    switch (kd)
    {
        case Kind::clean:
        {
            const auto s = rounded (cap, 6.0f);
            fillAt (g, s, 2.0f, 2.0f, dn (ink));
            g.setColour (dn (0xfffaf0));
            g.fillPath (s);
            g.setColour (dn (ink));
            g.strokePath (rounded (cap.reduced (1.0f), 5.0f), juce::PathStrokeType (2.0f));
            g.setColour (dn (0xff4b3e));
            g.fillRect (cap.getCentreX() - 1.25f, cap.getY() + 4.0f, 2.5f, cap.getHeight() - 8.0f);
            break;
        }
        case Kind::black:
        {
            const auto s = rounded (cap, 3.0f);
            softShadow (g, s, 0.0f, 3.0f, 4.0f, rgba (0, 0, 0, 0.45f));
            juce::ColourGradient grad (dn (0x9aa2ab), cap.getX(), 0.0f, dn (0x7e868f), cap.getRight(), 0.0f, false);
            grad.addColour (0.35, dn (0xeef1f4));
            grad.addColour (0.65, dn (0xc8ced5));
            g.setGradientFill (grad);
            g.fillPath (s);
            g.setColour (dn (0x1c1f23));
            g.strokePath (rounded (cap.reduced (0.5f), 2.5f), juce::PathStrokeType (1.0f));
            g.setColour (dn (0xff3b30));
            g.fillRect (cap.getCentreX() - 1.0f, cap.getY() + 4.0f, 2.0f, cap.getHeight() - 8.0f);
            break;
        }
        case Kind::grey:
        {
            const auto s = rounded (cap, 5.0f);
            fillAt (g, s, 0.0f, 3.0f, dn (0x8c8679));
            g.setGradientFill (juce::ColourGradient (dn (0xefebe3), 0.0f, cap.getY(), dn (0xd4cfc4), 0.0f, cap.getBottom(), false));
            g.fillPath (s);
            g.setColour (dn (0x8f897e));
            g.strokePath (rounded (cap.reduced (0.5f), 4.5f), juce::PathStrokeType (1.0f));
            g.setColour (dn (0xe8742c));
            g.fillRect (cap.getCentreX() - 1.5f, cap.getY() + 5.0f, 3.0f, cap.getHeight() - 10.0f);
            break;
        }
        case Kind::purple:
        {
            g.setColour (rgba (0, 0, 0, 0.16f));
            g.fillRect (cap.translated (0.0f, 3.0f));
            g.setColour (dn (0xc6beed));
            g.fillRect (cap);
            g.setColour (rgba (255, 255, 255, 0.6f));
            g.fillRect (cap.getX() + 1.0f, cap.getY() + 1.0f, cap.getWidth() - 2.0f, 2.0f);
            g.setColour (rgba (60, 40, 140, 0.35f));
            g.fillRect (cap.getX() + 1.0f, cap.getBottom() - 4.0f, cap.getWidth() - 2.0f, 3.0f);
            g.setColour (dn (0x3c2f86));
            g.drawRect (cap, 1.0f);
            g.setColour (dn (0x5646a6));
            g.fillRect (cap.getCentreX() - 2.0f, cap.getY() + 6.0f, 4.0f, cap.getHeight() - 12.0f);
            break;
        }
    }
}

// --- (0.6.3) the cue card, the drawer, the pills --------------------------------------------------------------------

void paintCueCard (juce::Graphics& g, Rectangle<float> r)
{
    switch (kind())
    {
        case Kind::clean:
        {
            const auto s = rounded (r, 14.0f);
            g.setColour (dn (0xfff3d6));
            g.fillPath (s);
            g.setColour (withA (dn (ink), 0.55f));
            float dashes[] { 5.0f, 4.0f };
            juce::Path dashed;
            juce::PathStrokeType (1.5f).createDashedStroke (dashed, rounded (r.reduced (1.0f), 13.0f), dashes, 2);
            g.fillPath (dashed);
            break;
        }
        case Kind::black:
        {
            const auto s = rounded (r, 7.0f);
            g.setColour (dn (0x2c323a));
            g.fillPath (s);
            innerShadow (g, s, 0.0f, 1.0f, 3.0f, rgba (0, 0, 0, 0.45f));
            g.setColour (rgba (255, 255, 255, 0.08f));
            g.fillRect (r.getX() + 7.0f, r.getBottom(), r.getWidth() - 14.0f, 1.0f);
            break;
        }
        case Kind::grey:
        {
            const auto s = rounded (r, 9.0f);
            g.setColour (dn (0xc9c4b8));
            g.fillPath (s);
            innerShadow (g, s, 0.0f, 1.0f, 3.0f, rgba (0, 0, 0, 0.2f));
            g.setColour (dn (0xe9e5dc));
            g.fillRect (r.getX() + 9.0f, r.getBottom(), r.getWidth() - 18.0f, 1.0f);
            break;
        }
        case Kind::purple:
            g.setColour (dn (0xc4c4cb));
            g.fillRect (r);
            g.setColour (rgba (0, 0, 0, 0.08f));
            g.fillRect (r.getX() + 1.0f, r.getY() + 1.0f, r.getWidth() - 2.0f, 2.0f);
            g.setColour (dn (0xaaaab4));
            g.drawRect (r, 1.0f);
            break;
    }
}

void paintDrawer (juce::Graphics& g, Rectangle<float> r)
{
    // Unified sleek dark studio console drawer matching the Flipper 2.0 FX deck across all 4 engines
    const float rad = 8.0f;
    const auto s = rounded (r, rad);
    softShadow (g, s, 0.0f, 4.0f, 10.0f, rgba (0, 0, 0, 0.55f));
    Colour topCol = hex (0x151a2c), botCol = hex (0x0c0f1b);
    switch (theme::skin)
    {
        case theme::Skin::cyan: topCol = hex (0x19323d); botCol = hex (0x0b151c); break;
        case theme::Skin::black: topCol = hex (0x1b2029); botCol = hex (0x11151c); break;
        case theme::Skin::grey: topCol = hex (0x20242a); botCol = hex (0x14171c); break;
        case theme::Skin::purple:
            topCol = theme::sfcVariant ? hex (0x1e222e) : hex (0x1a1338);
            botCol = theme::sfcVariant ? hex (0x13161f) : hex (0x0e0922);
            break;
        case theme::Skin::clean: break;
    }
    g.setGradientFill (juce::ColourGradient (topCol, 0.0f, r.getY(), botCol, 0.0f, r.getBottom(), false));
    g.fillPath (s);
    innerEdge (g, s, r, 1.0f, true, rgba (255, 255, 255, 0.09f));
    g.setColour (theme::pick.withAlpha (0.42f));
    g.strokePath (rounded (r.reduced (0.5f), rad - 0.5f), juce::PathStrokeType (1.0f));
}

static void drawVinylGlyph (juce::Graphics& g, juce::Point<float> c, float rad, juce::Colour discInk, juce::Colour labelCol)
{
    // Crisp minimal vector vinyl LP record icon: dark disc + subtle groove + bright specular arc + colored center label + spindle dot
    g.setColour (discInk.withAlpha (0.92f));
    g.fillEllipse (c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f);
    // Concentric groove ring
    const float gr = rad * 0.70f;
    g.setColour (juce::Colours::white.withAlpha (0.20f));
    g.drawEllipse (c.x - gr, c.y - gr, gr * 2.0f, gr * 2.0f, 0.75f);
    // Specular vinyl shine arcs (top-left & bottom-right)
    juce::Path shine;
    shine.addCentredArc (c.x, c.y, rad * 0.72f, rad * 0.72f, 0.0f, -2.55f, -1.75f, true);
    shine.addCentredArc (c.x, c.y, rad * 0.72f, rad * 0.72f, 0.0f, 0.60f, 1.40f, true);
    g.setColour (juce::Colours::white.withAlpha (0.42f));
    g.strokePath (shine, juce::PathStrokeType (0.95f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    // Colored center label + spindle pinhole
    const float lr = rad * 0.36f;
    g.setColour (labelCol);
    g.fillEllipse (c.x - lr, c.y - lr, lr * 2.0f, lr * 2.0f);
    g.setColour (discInk);
    g.fillEllipse (c.x - 0.85f, c.y - 0.85f, 1.7f, 1.7f);
}

void paintPill (juce::Graphics& g, Rectangle<float> r, const juce::String& t, bool lit, int family, int caret, bool hover, bool vinylIcon)
{
    const Colour hue = family >= 0 ? familyHue (family) : theme::pick;
    const float rad = std::min (6.0f, r.getHeight() * 0.5f);
    const Colour face = lit ? hue
                            : (hover ? hex (0x252c40).interpolatedWith (hue, 0.16f)
                                     : hex (0x191f2e));
    const Colour edge = lit ? hue.brighter (0.25f)
                            : (hover ? hue.withAlpha (0.72f) : rgba (255, 255, 255, 0.18f));
    const Colour print = lit ? theme::pickText : hex (0xedf1fa);
    const auto box = lit ? r.translated (0.0f, 0.5f) : r;
    if (! lit)
        fillAt (g, rounded (box, rad), 0.0f, 1.2f, rgba (0, 0, 0, 0.35f));
    g.setGradientFill (juce::ColourGradient (face.brighter (0.07f), 0.0f, box.getY(), face.darker (0.07f), 0.0f, box.getBottom(), false));
    g.fillPath (rounded (box, rad));
    innerEdge (g, rounded (box, rad), box, 1.0f, true, rgba (255, 255, 255, lit ? 0.28f : 0.10f));
    g.setColour (edge);
    g.strokePath (rounded (box.reduced (0.5f), rad - 0.5f), juce::PathStrokeType (hover || lit ? 1.2f : 1.0f));
    const auto f = uiFont (r.getHeight() >= 22.0f ? 11.5f : (r.getHeight() >= 18.0f ? 10.5f : 10.0f), W::bold);
    if (vinylIcon)
    {
        const float tw = theme::textWidth (f, t);
        const float discR = std::min (6.2f, box.getHeight() * 0.31f);
        const float gap = 6.0f;
        const float totalW = discR * 2.0f + gap + tw;
        const float x0 = box.getCentreX() - totalW * 0.5f;
        const auto discCol = lit ? hex (0x12151f) : hex (0x0d1018);
        const auto labCol = lit ? juce::Colours::white : theme::led;
        drawVinylGlyph (g, { x0 + discR, box.getCentreY() }, discR, discCol, labCol);
        text (g, t, f, print, { x0 + discR * 2.0f + gap, box.getY(), tw + 2.0f, box.getHeight() }, juce::Justification::centredLeft);
        return;
    }
    if (caret == 0)
    {
        text (g, t, f, print, box, juce::Justification::centred);
        return;
    }
    text (g, t, f, print, box.withTrimmedRight (12.0f), juce::Justification::centred);
    theme::listCaret (g, { box.getRight() - 10.0f, box.getCentreY() }, print, caret == 2);
}

// --- the fx pads ---------------------------------------------------------------------------------------------------

juce::Colour familyHue (int family)
{
    static const uint32_t clean[] { 0xff9a9a, 0xffcd4a, 0x59d2c4, 0x86b7ff, 0xbb98ff, 0x97d470 };
    static const uint32_t black[] { 0xe0584f, 0xc9b21c, 0x18b1ad, 0x4f8fd6, 0x9a6ccc, 0x79a83c };
    static const uint32_t grey[] { 0xd99a90, 0xcdbf7d, 0x82c9c5, 0x93b4d6, 0xb39fd4, 0xa3c287 };
    static const uint32_t purple[] { 0xa8566a, 0x8a7f2a, 0x278e92, 0x4d6ab6, 0x876dae, 0x58893f };
    const int f = juce::jlimit (0, 5, family);
    switch (kind())
    {
        case Kind::black: return hex (black[f]);
        case Kind::grey: return hex (grey[f]);
        case Kind::purple: return hex (purple[f]);
        case Kind::clean: break;
    }
    return hex (clean[f]);
}

float paintFxPad (juce::Graphics& g, Rectangle<float> r, int slot, bool hit, const juce::String& name, const juce::String& note, bool hover)
{
    const DayColours padColours;  // (0.7.2: a pad's face is its family's colour by night too, as the sampler's pads)
    static const uint32_t tints[] { 0xffe0dc, 0xfff0bf, 0xd3f3ee, 0xdceaff, 0xefe3ff, 0xe6f5d4 };
    const Kind kd = kind();
    const auto& def = fxslots::at (slot);
    const int fam = (int) def.family;
    const auto hue = familyHue (fam);
    auto face = r;
    Colour nameCol = dn (ink), noteCol = dn (0x6f5a4a), glyphCol = dn (ink);
    float nameTop = 9.0f, noteBottom = 7.0f, glyphTop = 8.0f, glyphAlpha = 0.72f;
    juce::Font nameF = uiFont (13.0f, W::bold), noteF = uiFont (10.0f, W::bold);
    bool textShadow = false;
    switch (kd)
    {
        case Kind::clean:
        {
            const float rad = 9.0f;
            const auto at = hit ? r.translated (0.0f, 2.0f) : r;
            fillAt (g, rounded (at, rad), 0.0f, hit ? 1.0f : 3.0f, dn (ink));
            const auto s = rounded (at, rad);
            g.setColour (hit ? hue : hex (tints[fam]));
            g.fillPath (s);
            {
                juce::Graphics::ScopedSaveState ss (g);
                g.reduceClipRegion (s);
                g.setColour (hue);
                g.fillRect (at.withHeight (6.0f));
                g.setColour (dn (ink));
                g.fillRect (at.getX(), at.getY() + 6.0f, at.getWidth(), 2.0f);
            }
            g.setColour (dn (ink));
            g.strokePath (rounded (at.reduced (1.0f), rad - 1.0f), juce::PathStrokeType (2.0f));
            face = at;
            nameTop = 14.0f;
            noteBottom = 6.0f;
            glyphTop = 13.0f;
            noteCol = hit ? dn (ink) : dn (0x6f5a4a);
            break;
        }
        case Kind::black:
        {
            const float rad = 5.0f;
            const auto at = hit ? r.translated (0.0f, 1.0f) : r;
            const auto s = rounded (at, rad);
            fillAt (g, s, 0.0f, hit ? 1.0f : 2.0f, dn (0x121417));
            g.setGradientFill (juce::ColourGradient (dn (0x2a2e34), 0.0f, at.getY(), dn (0x1f2328), 0.0f, at.getBottom(), false));
            g.fillPath (s);
            innerEdge (g, s, at, 1.0f, true, rgba (255, 255, 255, 0.07f));
            g.setColour (hit ? dn (0xf1f3f5) : dn (0x14171a));
            g.strokePath (rounded (at.reduced (hit ? 0.75f : 0.5f), rad - 0.5f), juce::PathStrokeType (hit ? 1.5f : 1.0f));
            const auto strip = rounded ({ at.getX() + 9.0f, at.getY() + 4.0f, at.getWidth() - 18.0f, 3.0f }, 2.0f);
            if (hit)
                glow (g, strip, 7.0f, hue);
            g.setColour (withA (hue, hit ? 1.0f : 0.85f));
            g.fillPath (strip);
            face = at;
            nameCol = dn (0xf1f3f5);
            noteCol = dn (0x98a1ab);
            glyphCol = dn (0xf1f3f5);
            nameTop = 13.0f;
            noteBottom = 6.0f;
            glyphTop = 12.0f;
            nameF = uiFont (14.5f, W::bold);
            noteF = uiFont (10.5f, W::semibold).withExtraKerningFactor (0.04f);
            break;
        }
        case Kind::grey:
        {
            const float rad = 7.0f;
            const auto at = hit ? r.translated (0.0f, 1.5f) : r;
            const auto s = rounded (at, rad);
            if (! hit)
            {
                softShadow (g, s, 0.0f, 3.0f, 5.0f, rgba (60, 50, 30, 0.18f));
                fillAt (g, s, 0.0f, 2.0f, dn (0x8c8679));
                g.setGradientFill (juce::ColourGradient (dn (0xd3cec4), 0.0f, at.getY(), dn (0xb9b4aa), 0.0f, at.getBottom(), false));
            }
            else
                g.setGradientFill (juce::ColourGradient (dn (0xb6b1a7), 0.0f, at.getY(), dn (0xa9a49a), 0.0f, at.getBottom(), false));
            g.fillPath (s);
            if (hit)
                innerShadow (g, s, 0.0f, 1.0f, 2.0f, rgba (0, 0, 0, 0.22f));
            else
                innerEdge (g, s, at, 1.0f, true, rgba (255, 255, 255, 0.55f));
            {
                juce::Graphics::ScopedSaveState ss (g);
                g.reduceClipRegion (s);
                g.setColour (hue);
                g.fillRect (at.withTop (at.getBottom() - 3.0f));
            }
            // (held: a 2 px border that does not push the words in)
            g.setColour (hit ? dn (0x2f2e2b) : dn (0x918b80));
            g.strokePath (rounded (at.reduced (hit ? 1.0f : 0.5f), rad - 0.5f), juce::PathStrokeType (hit ? 2.0f : 1.0f));
            face = at;
            nameCol = dn (0x2f2e2b);
            noteCol = hit ? dn (0x3a3833) : dn (0x55524b);
            glyphCol = dn (0x2f2e2b);
            noteBottom = 8.0f;
            nameF = uiFont (13.5f, W::bold);
            noteF = numFont (11.0f);
            break;
        }
        case Kind::purple:
        {
            g.setColour (hit ? dn (0xffffff) : hue);
            g.fillRect (r);
            if (! hit)
            {
                g.setColour (rgba (255, 255, 255, 0.28f));
                g.fillRect (r.getX(), r.getY(), r.getWidth(), 2.0f);
                g.fillRect (r.getX(), r.getY(), 2.0f, r.getHeight());
                g.setColour (rgba (0, 0, 0, 0.28f));
                g.fillRect (r.getX() + 2.0f, r.getBottom() - 3.0f, r.getWidth() - 2.0f, 3.0f);
                g.fillRect (r.getRight() - 2.0f, r.getY() + 2.0f, 2.0f, r.getHeight() - 2.0f);
                g.setColour (rgba (30, 20, 60, 0.3f));
                g.drawRect (r, 1.0f);
            }
            else
            {
                g.setColour (dn (0x5646a6));
                g.drawRect (r, 2.0f);
            }
            nameCol = hit ? dn (0x2a2838) : dn (0xffffff);
            noteCol = hit ? dn (0x2a2838) : rgba (255, 255, 255, 0.88f);
            glyphCol = nameCol;
            glyphAlpha = 0.85f;
            textShadow = ! hit;
            const bool latin = latinOnly (name);
            nameTop = latin ? 8.0f : 10.0f;
            noteBottom = 5.0f;
            nameF = latin ? uiFont (17.0f, W::medium) : uiFont (12.0f, W::bold);
            noteF = uiFont (12.5f, W::medium);
            break;
        }
    }
    // (0.7.2, #49) under the mouse: the face a step lighter, in its shape (clean 9, black 5, grey 7, purple square)
    if (hover && ! hit)
        theme::hoverLift (g, kd == Kind::purple ? [&] { Path p; p.addRectangle (face); return p; }()
                                                : rounded (face, kd == Kind::clean ? 9.0f : kd == Kind::black ? 5.0f : 7.0f));
    // the glyph 12 x 12 at the right; the name at the top left, the note at the bottom left
    const Rectangle<float> gb (face.getRight() - 8.0f - 12.0f, face.getY() + glyphTop, 12.0f, 12.0f);
    // (0.7.2, #55) from the one table (purple: on its cells)
    icons::draw (g, (icons::Id) ((int) icons::Id::fxCut + juce::jlimit (0, 12, (int) def.glyph)), gb, withA (glyphCol, glyphAlpha));
    const float nh = nameF.getHeight();
    const Rectangle<float> nb (face.getX() + 9.0f, face.getY() + nameTop - 1.0f, gb.getX() - face.getX() - 12.0f, nh + 2.0f);
    auto fitted = nameF;
    float fit = 1.0f;
    if (const float w = theme::textWidth (nameF, name); w > nb.getWidth() && w > 0.0f)
    {
        fit = nb.getWidth() / w;
        fitted = nameF.withHeight (nameF.getHeight() * std::max (0.75f, fit));
    }
    if (textShadow)
        text (g, name, fitted, rgba (0, 0, 0, 0.28f), nb.translated (1.0f, 1.0f), juce::Justification::centredLeft);
    text (g, name, fitted, nameCol, nb, juce::Justification::centredLeft);
    // Crisp Tripper Y2K dot-matrix MIDI keycap badge at bottom-left so every FX pad's MIDI keyboard note is unmistakable
    const auto midiF = flipperfonts::get (flipperfonts::Family::greyLcd, 9.5f, W::semibold);
    const float nw = std::max (24.0f, theme::textWidth (midiF, note) + 9.0f);
    const float nh2 = 14.5f;
    const Rectangle<float> noteBox (face.getX() + 7.5f, face.getBottom() - noteBottom - nh2 + 1.0f, nw, nh2);
    g.setColour (hit ? rgba (255, 255, 255, 0.22f) : rgba (0, 0, 0, 0.34f));
    g.fillRoundedRectangle (noteBox, 3.5f);
    g.setColour (hit ? withA (hue, 0.90f) : rgba (255, 255, 255, 0.14f));
    g.drawRoundedRectangle (noteBox.reduced (0.4f), 3.5f, 0.8f);
    text (g, note, midiF, hit ? dn (0xffffff) : noteCol.interpolatedWith (dn (0xffffff), 0.22f), noteBox, juce::Justification::centred);
    return fit;
}
} // namespace deck
