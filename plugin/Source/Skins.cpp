// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The skin materials (declared in Theme.h, 0.4.0): how clean, black, grey and purple draw a key, a well, a pick, a
// lamp, a field, a popup card, a knob's dial and the window. Every number comes from the skins page (mock.css and
// the knob painters in app.js); the CSS each one follows is quoted beside it.
#include "Theme.h"
#include <juce_gui_basics/juce_gui_basics.h>
#if FLIPPER_HAS_TEXTURES
 #include "FlipperTextures.h"
#endif

namespace theme
{
namespace
{
constexpr float pi = juce::MathConstants<float>::pi;
const juce::Colour white (0xffffffff), black (0xff000000);

juce::Path rounded (juce::Rectangle<float> r, float radius) { return faceShape (r, radius); }

// a soft glow around a dot (CSS box-shadow: 0 0 blur colour), in rings that fade out
void glow (juce::Graphics& g, juce::Point<float> c, float r, juce::Colour colour, float blur, float strength = 0.5f)
{
    if (blur <= 0.0f)
        return;
    constexpr int rings = 4;
    for (int i = rings; i >= 1; --i)
    {
        const float rr = r + blur * (float) i / (float) rings;
        g.setColour (colour.withMultipliedAlpha (strength / (float) rings));
        g.fillEllipse (c.x - rr, c.y - rr, 2.0f * rr, 2.0f * rr);
    }
}

// lighter for the mouse: a light key gets more of the white than a dark one
juce::Colour lifted (juce::Colour c) { return mix (white, c, c.getPerceivedBrightness() > 0.5f ? 0.4f : 0.07f); }

// an octagon with its corners cut by q (pixel art: every edge flat, upright or at 45 degrees)
juce::Path octagon (float cx, float cy, float r, float q)
{
    juce::Path p;
    p.startNewSubPath (cx - r + q, cy - r);
    p.lineTo (cx + r - q, cy - r);
    p.lineTo (cx + r, cy - r + q);
    p.lineTo (cx + r, cy + r - q);
    p.lineTo (cx + r - q, cy + r);
    p.lineTo (cx - r + q, cy + r);
    p.lineTo (cx - r, cy + r - q);
    p.lineTo (cx - r, cy - r + q);
    p.closeSubPath();
    return p;
}
} // namespace

juce::Path faceShape (juce::Rectangle<float> r, float radius)
{
    juce::Path p;
    p.addRoundedRectangle (r, std::max (0.0f, radius));
    return p;
}

void pixelGlyph (juce::Graphics& g, juce::Rectangle<int> area, const std::function<void (juce::Graphics&)>& draw)
{
    if (area.isEmpty())
        return;
    juce::Image im (juce::Image::ARGB, area.getWidth(), area.getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics gi (im);
        gi.addTransform (juce::AffineTransform::translation ((float) -area.getX(), (float) -area.getY()));
        draw (gi);
    }
    const juce::Image::BitmapData bd (im, juce::Image::BitmapData::readOnly);
    int most = 0;  // the ink's own alpha (a dimmed glyph's cells as dim)
    for (int y = 0; y < bd.height; ++y)
        for (int x = 0; x < bd.width; ++x)
            most = std::max (most, (int) bd.getPixelColour (x, y).getAlpha());
    if (most == 0)
        return;
    // the glyph's own colours (where it covers a pixel fully); a cell takes the nearest, so an edge's rounding never
    // leaves a blend
    std::vector<juce::Colour> inks;
    for (int y = 0; y < bd.height; ++y)
        for (int x = 0; x < bd.width; ++x)
            if (const auto c = bd.getPixelColour (x, y); c.getAlpha() == most && std::find (inks.begin(), inks.end(), c) == inks.end() && inks.size() < 8)
                inks.push_back (c);
    for (int y = 0; y < bd.height; ++y)
        for (int x = 0; x < bd.width; ++x)
            if (const auto c = bd.getPixelColour (x, y); c.getAlpha() * 100 >= most * 45)
            {
                auto best = inks.empty() ? c : inks.front();
                int bestD = 1 << 30;
                for (const auto& k : inks)
                    if (const int d = std::abs (k.getRed() - c.getRed()) + std::abs (k.getGreen() - c.getGreen()) + std::abs (k.getBlue() - c.getBlue()); d < bestD)
                    {
                        bestD = d;
                        best = k;
                    }
                g.setColour (best.withAlpha ((juce::uint8) most));
                g.fillRect (area.getX() + x, area.getY() + y, 1, 1);
            }
}

void listCaret (juce::Graphics& g, juce::Point<float> c, juce::Colour colour, bool up)
{
    juce::Path p;
    if (up)
        p.addTriangle (c.x - 4.0f, c.y + 2.0f, c.x + 4.0f, c.y + 2.0f, c.x, c.y - 2.0f);
    else
        p.addTriangle (c.x - 4.0f, c.y - 2.0f, c.x + 4.0f, c.y - 2.0f, c.x, c.y + 2.0f);
    g.setColour (colour);
    g.fillPath (p);
}

void warnMark (juce::Graphics& g, juce::Rectangle<float> box)
{
    g.setColour (ink);
    g.fillEllipse (box);
    g.setColour (paper);
    g.setFont (font (11.0f, Weight::bold));
    g.drawText ("!", box, juce::Justification::centred);
}

void stepArrow (juce::Graphics& g, juce::Point<float> c, bool next, juce::Colour colour)
{
    const float dx = next ? 2.0f : -2.0f;
    juce::Path p;
    p.startNewSubPath (c.x - dx, c.y - 4.0f);
    p.lineTo (c.x + dx, c.y);
    p.lineTo (c.x - dx, c.y + 4.0f);
    g.setColour (colour);
    g.strokePath (p, juce::PathStrokeType (1.65f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void fillFace (juce::Graphics& g, juce::Rectangle<float> r, float radius)
{
    g.fillRoundedRectangle (r, std::max (0.0f, radius));
}

void strokeFace (juce::Graphics& g, juce::Rectangle<float> r, float radius, float thickness)
{
    g.drawRoundedRectangle (r, std::max (0.0f, radius), thickness);
}

void insetShadow (juce::Graphics& g, juce::Rectangle<float> r, float radius, float dy, float blur, juce::Colour colour)
{
    if (colour.isTransparent() || r.isEmpty())
        return;
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (rounded (r, radius));
    // the shape moved by dy cut out of everything around it; a blur is three such cuts, the edge at -b/2, 0, +b/2
    const int steps = blur > 0.0f ? 3 : 1;
    g.setColour (colour.withMultipliedAlpha (1.0f / (float) steps));
    for (int i = 0; i < steps; ++i)
    {
        const float grow = steps == 1 ? 0.0f : blur * 0.5f * (float) (i - 1);
        const auto hole = r.translated (0.0f, dy).reduced (grow);
        juce::Path p;
        p.addRectangle (r.expanded (blur + std::abs (dy) + 2.0f));
        if (! hole.isEmpty())
            p.addPath (faceShape (hole, std::max (0.0f, radius - grow)));
        p.setUsingNonZeroWinding (false);
        g.fillPath (p);
    }
}

// --- keys -------------------------------------------------------------------------------------------------------

juce::Rectangle<float> keyFace (juce::Graphics& g, juce::Rectangle<float> r, const KeyLook& k)
{
    // Unified precision studio button across all 4 engines: crisp 6px radius, 1px hairline border,
    // subtle top sheen, gentle 1px elevation (no cartoon 2px borders or 3px hard drop shadows).
    const float rad = std::min (6.0f, r.getHeight() * 0.5f);
    const auto edge = c (mat.keyEdge);
    const auto face = k.pressed ? r.translated (0.0f, 1.0f) : r;
    const bool dark = isDark();
    const bool glass = skin == Skin::clean;
    if (! k.pressed && ! k.switchPill)
    {
        g.setColour (dark ? black.withAlpha (0.38f) : black.withAlpha (0.08f));
        fillFace (g, r.translated (0.0f, 1.0f), rad);
    }
    if (k.on)
    {
        // Lightening a selected blue or violet key can wash out its white label.
        const auto onCol = ! k.hover ? pick : pickText == white ? pick.darker (0.07f) : lifted (pick);
        g.setGradientFill (juce::ColourGradient (onCol.brighter (0.08f), 0.0f, face.getY(), onCol.darker (0.07f), 0.0f, face.getBottom(), false));
        fillFace (g, face, rad);
        insetShadow (g, face, rad, 1.0f, 0.0f, white.withAlpha (k.hover ? 0.44f : (glass ? 0.34f : 0.22f)));
        g.setColour (k.hover ? (dark ? white.withAlpha (0.48f) : onCol.darker (0.42f))
                             : (glass && dark ? onCol.brighter (0.28f) : onCol.darker (0.28f)));
        strokeFace (g, face.reduced (0.5f), rad - 0.5f, k.hover ? 1.25f : 1.0f);
    }
    else
    {
        auto hi = c (mat.keyHi), lo = c (mat.keyLo);
        if (k.hover)
        {
            if (dark)
            {
                hi = lifted (hi);
                lo = lifted (lo);
            }
            else
            {
                // Light/Day skins: subtle accent-tinted lift so hover is unmistakable even on pure white glass keys
                hi = mix (pick, hi, 0.07f);
                lo = mix (pick, lo, 0.11f);
            }
        }
        g.setGradientFill (juce::ColourGradient (hi, 0.0f, face.getY(), lo, 0.0f, face.getBottom(), false));
        fillFace (g, face, rad);
        insetShadow (g, face, rad, 1.0f, 0.0f, c (mat.keyGloss));
        if (glass)
        {
            // Extra frosted crystal top catch-light along the upper glass bevel
            g.setColour (white.withAlpha (dark ? 0.20f : 0.90f));
            g.fillRect (face.getX() + rad * 0.8f, face.getY() + 1.0f, std::max (0.0f, face.getWidth() - rad * 1.6f), 1.0f);
        }
        const auto hoverEdge = dark ? mix (pick, edge.brighter (0.30f), 0.38f) : mix (pick, ink, 0.35f).withAlpha (0.72f);
        g.setColour (k.hover ? hoverEdge : edge);
        strokeFace (g, face.reduced (0.5f), rad - 0.5f, k.hover ? 1.25f : 1.0f);
    }
    return face;
}

juce::Colour keyInk (bool on)
{
    return on ? pickText : c (mat.keyInk);
}

juce::Colour keySoft()
{
    return soft;
}

float lamp (juce::Graphics& g, juce::Rectangle<float> key, bool on)
{
    // Clean hardware LED indicator: round on clean/black/purple, subtle rounded-square on grey (MPC60 nod)
    const float cy = key.getCentreY();
    const bool sq = skin == Skin::grey;
    const float sz = 7.0f;
    const juce::Rectangle<float> l (key.getX() + 10.0f, cy - sz * 0.5f, sz, sz);
    if (on)
    {
        const float gl = skin == Skin::black ? 5.0f : 3.5f;
        glow (g, l.getCentre(), sz * 0.5f, led, gl, 0.45f);
        g.setColour (led);
        if (sq)
            fillFace (g, l, 1.8f);
        else
            g.fillEllipse (l);
        g.setColour (white.withAlpha (0.45f));
        g.fillEllipse (l.getX() + 1.8f, l.getY() + 1.4f, 2.2f, 1.8f);
    }
    else
    {
        g.setColour (isDark() ? black.withAlpha (0.45f) : black.withAlpha (0.14f));
        if (sq)
            fillFace (g, l, 1.8f);
        else
            g.fillEllipse (l);
        g.setColour (c (mat.keyEdge).withMultipliedAlpha (0.85f));
        if (sq)
            strokeFace (g, l.reduced (0.4f), 1.4f, 0.8f);
        else
            g.drawEllipse (l.reduced (0.4f), 0.8f);
    }
    return l.getRight() + 7.0f;
}

// --- wells and picks ------------------------------------------------------------------------------------------

float wellRadius (float, float height)
{
    return std::min (7.0f, height * 0.5f);
}

void pickedItem (juce::Graphics& g, juce::Rectangle<float> item)
{
    const float rad = std::min (5.0f, item.getHeight() * 0.5f);
    g.setColour (isDark() ? black.withAlpha (0.45f) : black.withAlpha (0.14f));
    fillFace (g, item.translated (0.0f, 1.0f), rad);
    g.setGradientFill (juce::ColourGradient (pick.brighter (0.06f), 0.0f, item.getY(), pick.darker (0.05f), 0.0f, item.getBottom(), false));
    fillFace (g, item, rad);
    insetShadow (g, item, rad, 1.0f, 0.0f, white.withAlpha (0.28f));
    // Subtle SP-1200 hardware LED pip in the corner when running the black engine
    if (skin == Skin::black && item.getWidth() >= 34.0f)
    {
        const juce::Point<float> pip (item.getRight() - 5.5f, item.getY() + 5.5f);
        glow (g, pip, 1.8f, led, 3.0f, 0.5f);
        g.setColour (led);
        g.fillEllipse (pip.x - 1.8f, pip.y - 1.8f, 3.6f, 3.6f);
    }
}

float fieldRadius (juce::Rectangle<float> r, float maxRadius)
{
    return std::min (controlRadius (r.getHeight()), maxRadius);
}

void fieldWell (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour fill, float maxRadius)
{
    const float rad = fieldRadius (r, maxRadius);
    g.setColour (fill);
    fillFace (g, r, rad);
    insetShadow (g, r, rad, 1.0f, 2.0f, black.withAlpha (isDark() ? 0.55f : 0.14f));
    g.setColour (c (mat.keyEdge).withMultipliedAlpha (isDark() ? 0.75f : 0.9f));
    strokeFace (g, r.reduced (0.5f), std::max (0.0f, rad - 0.5f), 1.0f);
}

// --- popup cards ----------------------------------------------------------------------------------------------

void menuCard (juce::Graphics& g, juce::Rectangle<float> r, float, float, float)
{
    constexpr float rad = 8.0f;
    g.setColour (black.withAlpha (isDark() ? 0.55f : 0.18f));
    fillFace (g, r.translated (0.0f, 3.0f), rad);
    g.setColour (menuFill());
    fillFace (g, r, rad);
    insetShadow (g, r, rad, 1.0f, 0.0f, white.withAlpha (isDark() ? 0.06f : 0.8f));
    g.setColour (c (mat.keyEdge));
    strokeFace (g, r.reduced (0.5f), rad - 0.5f, 1.0f);
}

float menuRowRadius() { return 5.0f; }

juce::Colour menuFill() { return c (mat.menuBg); }

// --- the knob's dial ------------------------------------------------------------------------------------------

void dial (juce::Graphics& g, juce::Rectangle<float> box, float v, bool bipolar, bool bound)
{
    const float a0 = -0.75f * pi, a1 = 0.75f * pi;
    const float at = a0 + juce::jlimit (0.0f, 1.0f, v) * (a1 - a0);
    const float from = bipolar ? 0.0f : a0;
    const auto cc = box.getCentre();
    auto pt = [&cc] (float r, float angle) { return juce::Point<float> (cc.x + r * std::sin (angle), cc.y - r * std::cos (angle)); };
    auto lit = [&] (float d) {
        if (! bound)
            return false;
        const float slack = 0.1f * pi / 180.0f;
        if (bipolar)
            return at >= 0.0f ? (d >= -slack && d <= at + slack) : (d <= slack && d >= at - slack);
        return d <= at + slack;
    };

    const float k = box.getWidth() / 38.0f;
    // Outer meter ring: smooth studio arc for clean & grey (MPC), 11 glowing LED dots for black (SP-1200),
    // 11 crisp stepped blocks for purple (SNES) — unified silhouette with unmistakable retro soul.
    if (skin == Skin::black || skin == Skin::cyan)
    {
        for (int i = 0; i <= 10; ++i)
        {
            const float d = a0 + (a1 - a0) * (float) i / 10.0f;
            const auto p = pt (16.0f * k, d);
            if (lit (d))
            {
                g.setColour (meter.withAlpha (0.28f));
                g.fillEllipse (p.x - 2.8f * k, p.y - 2.8f * k, 5.6f * k, 5.6f * k);
                g.setColour (meter);
                g.fillEllipse (p.x - 1.45f * k, p.y - 1.45f * k, 2.9f * k, 2.9f * k);
            }
            else
            {
                g.setColour (c (mat.mtrack));
                g.fillEllipse (p.x - 1.2f * k, p.y - 1.2f * k, 2.4f * k, 2.4f * k);
            }
        }
    }
    else if (skin == Skin::purple)
    {
        const float bs = std::max (2.0f, 2.6f * k);
        for (int i = 0; i <= 10; ++i)
        {
            const float d = a0 + (a1 - a0) * (float) i / 10.0f;
            const auto p = pt (16.0f * k, d);
            g.setColour (lit (d) ? meter : c (mat.mtrack));
            g.fillRoundedRectangle (p.x - bs * 0.5f, p.y - bs * 0.5f, bs, bs, 0.7f);
        }
    }
    else
    {
        const juce::PathStrokeType stroke (2.8f * k, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        juce::Path ring;
        ring.addCentredArc (cc.x, cc.y, 16.0f * k, 16.0f * k, 0.0f, a0, a1, true);
        g.setColour (c (mat.mtrack));
        g.strokePath (ring, stroke);
        if (bound && std::abs (at - from) > 0.5f * pi / 180.0f)
        {
            juce::Path value;
            value.addCentredArc (cc.x, cc.y, 16.0f * k, 16.0f * k, 0.0f, std::min (from, at), std::max (from, at), true);
            g.setColour (meter);
            g.strokePath (value, stroke);
        }
    }

    // CNC matte anodized encoder cap (consistent hardware feel in both Dark and Light studio modes)
    const float r = 11.8f * k;
    g.setColour (black.withAlpha (isDark() ? 0.55f : 0.20f));
    g.fillEllipse (cc.x - r, cc.y - r + 1.2f * k, 2.0f * r, 2.0f * r);
    const juce::Colour capTop (isDark() ? 0xff2c313d : 0xff363c49), capBot (isDark() ? 0xff1b1f27 : 0xff222630);
    g.setGradientFill (juce::ColourGradient (capTop, cc.x, cc.y - r, capBot, cc.x, cc.y + r, false));
    g.fillEllipse (cc.x - r, cc.y - r, 2.0f * r, 2.0f * r);
    g.setColour (black.withAlpha (isDark() ? 0.85f : 0.45f));
    g.drawEllipse (cc.x - r + 0.5f, cc.y - r + 0.5f, 2.0f * r - 1.0f, 2.0f * r - 1.0f, 1.0f);
    // Subtle top rim catch-light
    {
        juce::Path sheen;
        sheen.addCentredArc (cc.x, cc.y, r - 1.4f * k, r - 1.4f * k, 0.0f, -65.0f * pi / 180.0f, 55.0f * pi / 180.0f, true);
        g.setColour (white.withAlpha (0.16f));
        g.strokePath (sheen, juce::PathStrokeType (1.0f));
    }
    if (bound)
    {
        juce::Path pointer;
        pointer.startNewSubPath (pt (3.6f * k, at));
        pointer.lineTo (pt (9.8f * k, at));
        g.setColour (juce::Colour (0xfff4f5f8));
        g.strokePath (pointer, juce::PathStrokeType (1.9f * k, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

// --- the window -------------------------------------------------------------------------------------------------

// --- the die (0.5.0) -------------------------------------------------------------------------------------------

namespace
{
// where a face's pips sit on a 3 x 3 grid (column, row)
std::vector<juce::Point<int>> pipCells (int pips)
{
    switch (juce::jlimit (1, 6, pips))
    {
        case 1: return { { 1, 1 } };
        case 2: return { { 0, 0 }, { 2, 2 } };
        case 3: return { { 0, 0 }, { 1, 1 }, { 2, 2 } };
        case 4: return { { 0, 0 }, { 2, 0 }, { 0, 2 }, { 2, 2 } };
        case 5: return { { 0, 0 }, { 2, 0 }, { 1, 1 }, { 0, 2 }, { 2, 2 } };
        default: return { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 2, 0 }, { 2, 1 }, { 2, 2 } };
    }
}

juce::Point<float> pipAt (juce::Rectangle<float> die, juce::Point<int> cell, float inset)
{
    const float step = (die.getWidth() - 2.0f * inset) * 0.5f;
    return { die.getX() + inset + step * (float) cell.x, die.getY() + inset + step * (float) cell.y };
}
} // namespace

void die (juce::Graphics& g, juce::Rectangle<float> box, const DieLook& d)
{
    juce::Graphics::ScopedSaveState state (g);
    const auto cells = pipCells (d.pips);
    const auto b = box.translated (0.0f, -d.hop);
    if (std::abs (d.angle) > 1.0e-4f)
        g.addTransform (juce::AffineTransform::rotation (d.angle, b.getCentreX(), b.getCentreY()));
    const auto body = b.reduced (0.5f);
    g.setColour (c (mat.disp));
    fillFace (g, body, 3.0f);
    g.setColour (c (mat.keyEdge));
    strokeFace (g, body, 3.0f, 1.0f);
    const auto pipCol = skin == Skin::clean ? juce::Colour (0xfff0f2f6) : (skin == Skin::grey ? c (mat.dispInk) : led);
    for (auto cell : cells)
    {
        const auto p = pipAt (body, cell, 4.0f);
        g.setColour (pipCol);
        g.fillEllipse (p.x - 1.25f, p.y - 1.25f, 2.5f, 2.5f);
    }
}

void clip (juce::Graphics& g, juce::Rectangle<float> box)
{
    const auto b = box.withSize (clipWidth, clipHeight).withPosition (std::round (box.getX()), std::round (box.getY()));
    const float x = b.getX(), y = b.getY();
    std::array<juce::Rectangle<float>, 3> notes;
    for (int k = 0; k < 3; ++k)
        notes[(size_t) k] = { x + 3.0f + 5.0f * (float) k, y + 9.0f - 2.0f * (float) k, 4.0f, 2.0f };
    juce::Graphics::ScopedSaveState state (g);
    const auto lens = b.reduced (0.5f);
    g.setColour (c (mat.disp));
    fillFace (g, lens, 3.0f);
    {
        juce::Graphics::ScopedSaveState inside (g);
        g.reduceClipRegion (faceShape (lens.reduced (0.5f), 2.5f));
        g.setColour (pick.withAlpha (0.28f));
        g.fillRect (x, y, clipWidth, 4.0f);
    }
    g.setColour (c (mat.keyEdge));
    strokeFace (g, lens, 3.0f, 1.0f);
    const auto noteCol = skin == Skin::grey ? c (mat.dispInk) : pick;
    for (auto n : notes)
    {
        g.setColour (noteCol);
        fillFace (g, n, 0.7f);
    }
}

// --- the header's volume meter (0.6.1) --------------------------------------------------------------------------------

void levelMeter (juce::Graphics& g, juce::Rectangle<float> track, juce::Rectangle<float> ledBox, const MeterLook& m)
{
    juce::Graphics::ScopedSaveState state (g);
    track = track.toNearestInt().toFloat();
    auto inner = track.reduced (3.0f, 3.0f);
    const float barH = std::floor ((inner.getHeight() - 2.0f) * 0.5f);
    const std::array<juce::Rectangle<float>, 2> bars { inner.withHeight (barH), inner.withTrimmedTop (inner.getHeight() - barH) };
    const float x0 = inner.getX(), w = inner.getWidth();
    auto xAt = [&] (float t) { return x0 + w * juce::jlimit (0.0f, 1.0f, t); };
    const juce::Colour coolC (skin == Skin::clean ? 0xff38e8ff
                                                  : (skin == Skin::grey ? (night ? 0xff86b6ea : 0xffa6d87e)
                                                                        : (skin == Skin::purple ? (sfcVariant ? 0xff2ec978 : 0xff38d4ff) : 0xff46d99a)));
    const juce::Colour warnC (0xfff0b23a);
    const juce::Colour hotC = led;

    // Unified sleek OLED recessed stereo LED bar meter (emerald/machine -> amber at -6 dB -> red at 0 dB)
    g.setColour (c (mat.disp));
    fillFace (g, track, 4.0f);
    insetShadow (g, track, 4.0f, 1.0f, 2.0f, black.withAlpha (0.65f));
    g.setColour (c (mat.keyEdge).withMultipliedAlpha (night ? 0.85f : 0.9f));
    strokeFace (g, track.reduced (0.5f), 3.5f, 1.0f);

    const juce::Colour segOff (0xff232732);
    for (int ch = 0; ch < 2; ++ch)
    {
        const auto bar = bars[(size_t) ch];
        const float lx = m.level[(size_t) ch] >= 0.0f ? xAt (m.level[(size_t) ch]) : -1.0e9f;
        const float hx = m.hold[(size_t) ch] >= 0.0f ? xAt (m.hold[(size_t) ch]) : -1.0e9f;
        for (float x = bar.getX(); x + 2.0f <= bar.getRight() + 0.01f; x += 3.0f)
        {
            const float mid = x + 1.0f;
            const bool lit = mid <= lx || (hx > -1.0e8f && std::abs (mid - hx) <= 1.5f);
            juce::Colour col = segOff;
            if (lit)
                col = mid > xAt (m.zero) ? hotC : (mid > xAt (m.hot) ? warnC : coolC);
            g.setColour (col);
            g.fillRect (juce::Rectangle<float> (x, bar.getY(), 2.0f, bar.getHeight()));
        }
    }
    if (m.reduction > 0.0f)
    {
        const float len = std::max (1.0f, std::round (w * 0.5f * juce::jlimit (0.0f, 1.0f, m.reduction)));
        g.setColour (hotC.withMultipliedAlpha (0.85f));
        g.fillRect (juce::Rectangle<float> (inner.getRight() - len, inner.getY(), len, inner.getHeight()));
    }
    // Crisp 0 dB reference hairline
    g.setColour (white.withAlpha (0.35f));
    g.fillRect (juce::Rectangle<float> (std::round (xAt (m.zero)), track.getY() + 1.0f, 1.0f, track.getHeight() - 2.0f));

    // Machined studio fader cap
    const float hx = std::round (xAt (m.handle));
    const juce::Rectangle<float> handle (hx - 3.5f, track.getY() - 2.5f, 7.0f, track.getHeight() + 5.0f);
    if (m.bound)
    {
        g.setColour (black.withAlpha (0.35f));
        fillFace (g, handle.translated (0.0f, 1.0f), 2.0f);
        g.setGradientFill (juce::ColourGradient (c (mat.keyHi), handle.getX(), handle.getY(), c (mat.keyLo), handle.getX(), handle.getBottom(), false));
        fillFace (g, handle, 2.0f);
        g.setColour (c (mat.keyEdge));
        strokeFace (g, handle.reduced (0.5f), 1.8f, 1.0f);
        g.setColour (pick);
        g.fillRect (juce::Rectangle<float> (hx - 0.5f, handle.getY() + 4.0f, 1.0f, handle.getHeight() - 8.0f));
    }
    // Clip LED
    const auto p = ledBox.getCentre();
    if (m.clip)
        glow (g, p, 3.0f, hotC, 4.0f, 0.55f);
    g.setColour (m.clip ? hotC : (isDark() ? juce::Colour (0xff272b35) : juce::Colour (0xffc4c9d4)));
    g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (p));
}

namespace
{
#if FLIPPER_HAS_TEXTURES
// Build a guaranteed 100% seamless 256x256 centered-luminance overlay tile (white highlights + black micro-shadows
// around neutral mean, mirror-tiled so edges never show seams) ONCE per material. Zero per-frame CPU cost!
juce::Image buildSeamlessTile (const void* data, int size)
{
    auto raw = juce::ImageFileFormat::loadFrom (data, (size_t) size);
    if (! raw.isValid())
        return {};
    auto small = raw.rescaled (128, 128, juce::Graphics::mediumResamplingQuality);
    const juce::Image::BitmapData src (small, juce::Image::BitmapData::readOnly);
    // Compute mean luminance so the tile introduces zero color/brightness shift
    double sum = 0.0;
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x)
            sum += (double) src.getPixelColour (x, y).getBrightness();
    const float mean = (float) (sum / (128.0 * 128.0));

    juce::Image tile (juce::Image::ARGB, 256, 256, true, juce::SoftwareImageType());
    juce::Image::BitmapData dst (tile, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < 128; ++y)
    {
        for (int x = 0; x < 128; ++x)
        {
            const float d = (src.getPixelColour (x, y).getBrightness() - mean) * 2.2f;
            const juce::uint8 a = (juce::uint8) juce::jlimit (0, 255, juce::roundToInt (std::abs (d) * 255.0f));
            const juce::Colour px = d >= 0.0f ? juce::Colours::white.withAlpha (a) : juce::Colours::black.withAlpha (a);
            dst.setPixelColour (x, y, px);
            dst.setPixelColour (255 - x, y, px);
            dst.setPixelColour (x, 255 - y, px);
            dst.setPixelColour (255 - x, 255 - y, px);
        }
    }
    return tile;
}

const juce::Image& materialTile (Skin s)
{
    static const juce::Image tiles[4] {
        buildSeamlessTile (FlipperTextures::tex_glass_png, FlipperTextures::tex_glass_pngSize),
        buildSeamlessTile (FlipperTextures::tex_metal_png, FlipperTextures::tex_metal_pngSize),
        buildSeamlessTile (FlipperTextures::tex_powder_png, FlipperTextures::tex_powder_pngSize),
        buildSeamlessTile (FlipperTextures::tex_console_png, FlipperTextures::tex_console_pngSize),
    };
    const int idx = s == Skin::cyan ? 1 : juce::jlimit (0, 3, (int) s);
    return tiles[(size_t) idx];
}
#endif
} // namespace

void paintWindow (juce::Graphics& g, juce::Rectangle<int> area)
{
    // Futuristic backlit hardware chassis (baked once into paintBackgroundCached() — 0% per-frame CPU overhead):
    // 1) Engine-specific vertical gradient, 2) multi-point aurora / backlight glow,
    // 3) subtle Nano Banana seamless material texture (glass / brushed metal / powder-coat / console plastic),
    // 4) 3px luminous neon engine filament.
    const auto r = area.toFloat();
    const auto topCol = paper.brighter (night ? 0.06f : 0.05f);
    const auto botCol = paper.darker (night ? 0.14f : 0.08f);
    g.setGradientFill (juce::ColourGradient (topCol, 0.0f, r.getY(), botCol, 0.0f, r.getBottom(), false));
    g.fillRect (area);

    // Subtle radial top backlight aura (gives mystical depth without any DropShadow blur cost)
    const float cx = r.getCentreX(), cy = r.getY();
    const float rad = std::max (r.getWidth() * 0.58f, 360.0f);
    if (skin == Skin::clean)
    {
        // Mystical Tripper Klein-Blue + Ethereal Lilac + Moon Cyan aurora crystal backlight
        const auto cMain = night ? juce::Colour (0xff3e5cff) : juce::Colour (0xffa8c2ff);
        const auto cLilac = night ? juce::Colour (0xff9460ff) : juce::Colour (0xffcbb2ff);
        const auto cCyan = night ? juce::Colour (0xff38e8ff) : juce::Colour (0xffffffff);
        g.setGradientFill (juce::ColourGradient (cMain.withAlpha (night ? 0.24f : 0.36f), cx, cy, cMain.withAlpha (0.0f), cx + rad, cy + rad * 0.52f, true));
        g.fillRect (area.withHeight (std::min (area.getHeight(), (int) (rad * 0.70f))));
        g.setGradientFill (juce::ColourGradient (cLilac.withAlpha (night ? 0.15f : 0.22f), r.getX() + r.getWidth() * 0.82f, cy + 28.0f,
                                                 cLilac.withAlpha (0.0f), r.getX() + r.getWidth() * 0.82f + 290.0f, cy + 240.0f, true));
        g.fillRect (area.withHeight (std::min (area.getHeight(), 300)));
        g.setGradientFill (juce::ColourGradient (cCyan.withAlpha (night ? 0.11f : 0.35f), r.getX() + r.getWidth() * 0.18f, cy + 16.0f,
                                                 cCyan.withAlpha (0.0f), r.getX() + r.getWidth() * 0.18f + 260.0f, cy + 200.0f, true));
        g.fillRect (area.withHeight (std::min (area.getHeight(), 260)));
    }
    else
    {
        const juce::Colour auraCol = [&] {
            switch (skin)
            {
                case Skin::black: return night ? juce::Colour (0xffe7bb66) : juce::Colour (0xffa6ccf2);
                case Skin::grey: return night ? juce::Colour (0xff6f9ed4) : juce::Colour (0xfffffaf0);
                case Skin::purple: return sfcVariant ? (night ? juce::Colour (0xff3b76ff) : juce::Colour (0xffffffff))
                                                     : (night ? juce::Colour (0xff9366ff) : juce::Colour (0xffffffff));
                case Skin::cyan: return night ? juce::Colour (0xff2be6ff) : juce::Colour (0xff5ef4ff);
                case Skin::clean: break;
            }
            return juce::Colour (0xffffffff);
        }();
        const float auraAlpha = night ? ((skin == Skin::purple && ! sfcVariant) || skin == Skin::cyan ? 0.18f : 0.14f)
                                      : ((skin == Skin::black || skin == Skin::cyan) ? 0.14f : 0.38f);
        g.setGradientFill (juce::ColourGradient (auraCol.withAlpha (auraAlpha), cx, cy, auraCol.withAlpha (0.0f), cx + rad, cy + rad * 0.52f, true));
        g.fillRect (area.withHeight (std::min (area.getHeight(), (int) (rad * 0.65f))));
    }

   #if FLIPPER_HAS_TEXTURES
    // Subtle seamless Nano Banana hardware material texture (baked once into background cache!)
    if (const auto& tile = materialTile (skin); tile.isValid())
    {
        const float opacity = skin == Skin::clean ? (night ? 0.055f : 0.045f)
                            : skin == Skin::black ? (night ? 0.085f : 0.095f)
                            : skin == Skin::grey  ? (night ? 0.075f : 0.070f)
                                                  : (night ? 0.065f : 0.060f);
        juce::Graphics::ScopedSaveState texState (g);
        g.setTiledImageFill (tile, 0, 0, opacity);
        g.fillRect (area);
    }
   #endif

    // 3px Top Luminous Engine Filament (fast linear gradient along the top bevel)
    if (r.getY() >= -1.0f && r.getY() <= 4.0f)
    {
        if (skin == Skin::purple && sfcVariant)
        {
            // Iconic Japan Super Famicom 4-Color ABXY Bar (Red / Yellow / Green / Blue)
            const float qw = r.getWidth() * 0.25f;
            const uint32_t cols[4] { 0xffe63946, 0xfff4c430, 0xff2bae66, 0xff2962ff };
            for (int i = 0; i < 4; ++i)
            {
                g.setColour (juce::Colour (cols[i]));
                g.fillRect (r.getX() + (float) i * qw, r.getY(), qw + 0.5f, 3.0f);
            }
        }
        else
        {
            juce::Colour f0, f1, f2, f3;
            switch (skin)
            {
                case Skin::black:
                    f0 = juce::Colour (0xff324052); f1 = juce::Colour (0xff93bde6);
                    f2 = juce::Colour (0xffe7bb66); f3 = juce::Colour (0xffff3b2f);
                    break;
                case Skin::grey:
                    if (night)
                    {
                        f0 = juce::Colour (0xff272b30); f1 = juce::Colour (0xff6e9cd6);
                        f2 = juce::Colour (0xff9ea5ae); f3 = juce::Colour (0xffe03a2e);
                    }
                    else
                    {
                        f0 = juce::Colour (0xff5c5a52); f1 = juce::Colour (0xff8fb870);
                        f2 = juce::Colour (0xffb6de86); f3 = juce::Colour (0xffee4426);
                    }
                    break;
                case Skin::purple:
                    f0 = juce::Colour (0xff4d38c4); f1 = juce::Colour (0xff9366ff);
                    f2 = juce::Colour (0xff38d4ff); f3 = juce::Colour (0xffff428e);
                    break;
                case Skin::cyan:
                    f0 = juce::Colour (0xff123040); f1 = juce::Colour (0xff18b8d8);
                    f2 = juce::Colour (0xff46f6ff); f3 = juce::Colour (0xffb8ffff);
                    break;
                case Skin::clean:
                default:
                    f0 = juce::Colour (0xff1d0a71); f1 = juce::Colour (0xff3a4cff);
                    f2 = juce::Colour (0xff48e5ff); f3 = juce::Colour (0xffb07cff);
                    break;
            }
            juce::ColourGradient fil (f0, r.getX(), r.getY(), f3, r.getRight(), r.getY(), false);
            fil.addColour (0.34, f1);
            fil.addColour (0.68, f2);
            g.setGradientFill (fil);
            g.fillRect (r.withHeight (3.0f));
        }
        g.setColour (white.withAlpha (isDark() ? 0.14f : 0.50f));
        g.fillRect (r.withY (r.getY() + 3.0f).withHeight (1.0f));
    }

    // (Flipper 2.0) "Cherry on Top" iconic retro hardware chassis details (baked once into cache — 0% CPU):
    if (skin != Skin::clean && r.getHeight() >= 200.0f)
    {
        // Subtle recessed hardware deck seam under the header bar (y = 53..55 in window space)
        const float seamY = r.getY() + 53.0f;
        if (seamY > r.getY() + 10.0f && seamY < r.getBottom() - 20.0f)
        {
            g.setColour (black.withAlpha (isDark() ? 0.34f : 0.14f));
            g.fillRect (r.getX(), seamY, r.getWidth(), 1.0f);
            g.setColour (white.withAlpha (isDark() ? 0.08f : 0.55f));
            g.fillRect (r.getX(), seamY + 1.0f, r.getWidth(), 1.0f);
            if (skin == Skin::grey)
            {
                // MPC60 iconic Akai crimson studio pinstripe
                g.setColour (juce::Colour (0xffd93829).withAlpha (night ? 0.62f : 0.72f));
                g.fillRect (r.getX() + 18.0f, seamY - 1.0f, r.getWidth() - 36.0f, 1.5f);
            }
            else if (skin == Skin::black)
            {
                // SP-1200 subtle warm gold/amber panel hairline
                g.setColour (juce::Colour (0xffe7bb66).withAlpha (night ? 0.36f : 0.44f));
                g.fillRect (r.getX() + 18.0f, seamY - 1.0f, r.getWidth() - 36.0f, 1.0f);
            }
        }

        // Bottom-center hardware signature emblem (clean open footer bezel between tripper logo & nameplate)
        const float footY = r.getBottom() - 15.0f;
        const float midX = r.getCentreX() - 48.0f;
        if (skin == Skin::purple && sfcVariant)
        {
            // Iconic Japan Super Famicom 4-Color Slanted ABXY Emblem
            const uint32_t cols[4] { 0xffe63946, 0xfff4c430, 0xff2bae66, 0xff2962ff };
            for (int i = 0; i < 4; ++i)
            {
                const float bx = midX + (float) i * 11.5f;
                juce::Path pill;
                pill.startNewSubPath (bx + 2.5f, footY - 3.5f);
                pill.lineTo (bx + 9.5f, footY - 3.5f);
                pill.lineTo (bx + 7.0f, footY + 3.5f);
                pill.lineTo (bx, footY + 3.5f);
                pill.closeSubPath();
                g.setColour (juce::Colour (cols[i]).withAlpha (night ? 0.88f : 0.92f));
                g.fillPath (pill);
                g.setColour (white.withAlpha (0.28f));
                g.strokePath (pill, juce::PathStrokeType (0.6f));
            }
        }
        else if (skin == Skin::purple)
        {
            // Iconic US SNES two-tone concave/convex violet micro-button jewels
            const uint32_t cols[4] { 0xffb79eff, 0xffb79eff, 0xff7048e8, 0xff7048e8 };
            for (int i = 0; i < 4; ++i)
            {
                const float bx = midX + (float) i * 10.5f;
                g.setColour (juce::Colour (cols[i]).withAlpha (night ? 0.80f : 0.85f));
                g.fillEllipse (bx, footY - 3.0f, 6.2f, 6.2f);
                g.setColour (white.withAlpha (0.25f));
                g.drawEllipse (bx + 0.4f, footY - 2.6f, 5.4f, 5.4f, 0.7f);
            }
        }
        else if (skin == Skin::grey)
        {
            // MPC60 Roger Linn machined studio cooling vent micro-slots
            for (int i = 0; i < 9; ++i)
            {
                const float sx = midX - 10.0f + (float) i * 6.5f;
                g.setColour (black.withAlpha (night ? 0.55f : 0.24f));
                g.fillRoundedRectangle (sx, footY - 2.5f, 3.2f, 5.5f, 1.4f);
                g.setColour (white.withAlpha (night ? 0.08f : 0.48f));
                g.fillRect (sx + 0.4f, footY + 3.0f, 2.4f, 0.8f);
            }
        }
        else if (skin == Skin::black)
        {
            // SP-1200 machined rack-mount corner hex screws (4 outer corners, never touching any control)
            auto drawScrew = [&] (float sx, float sy) {
                g.setColour (black.withAlpha (0.52f));
                g.fillEllipse (sx - 4.0f, sy - 3.4f, 8.0f, 8.0f);
                g.setGradientFill (juce::ColourGradient (juce::Colour (night ? 0xff4c5664 : 0xff7c8899), sx - 3.0f, sy - 3.5f,
                                                         juce::Colour (night ? 0xff1e242c : 0xff3b4350), sx + 3.0f, sy + 3.5f, false));
                g.fillEllipse (sx - 3.6f, sy - 3.6f, 7.2f, 7.2f);
                g.setColour (black.withAlpha (0.65f));
                g.drawLine (sx - 2.0f, sy - 0.8f, sx + 2.0f, sy + 0.8f, 1.1f);
                g.setColour (white.withAlpha (0.24f));
                g.drawEllipse (sx - 3.2f, sy - 3.2f, 6.4f, 6.4f, 0.6f);
            };
            if (r.getY() >= -1.0f && r.getY() <= 4.0f)
            {
                drawScrew (r.getX() + 9.0f, r.getY() + 10.0f);
                drawScrew (r.getRight() - 9.0f, r.getY() + 10.0f);
                drawScrew (r.getX() + 9.0f, r.getBottom() - 9.0f);
                drawScrew (r.getRight() - 9.0f, r.getBottom() - 9.0f);
            }
        }
    }
}

bool onBand (const juce::Component&) { return false; }
juce::Colour bandInk (const juce::Component&, juce::Colour otherwise) { return otherwise; }
juce::Colour bandSoft (const juce::Component&, juce::Colour otherwise) { return otherwise; }
} // namespace theme
