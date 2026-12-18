// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Format.h"
#include "Icons.h"
#include "tripper_Text.h"
#include "Widgets.h"
#include <map>
#include "Unicode.h"
#include "Deck.h"
#include "I18n.h"

#include <flipper/KeyDetect.h>

using theme::Weight;

namespace
{
constexpr float disabledAlpha = theme::dimOff;
constexpr int keyGlyphRoom = 16;  // a key's ▶ or ■ and the gap after it
constexpr float pi = juce::MathConstants<float>::pi;

// CSS line boxes: text is centred in a box of font-size × line-height, as the browser does
void drawLine (juce::Graphics& g, const juce::String& s, juce::Rectangle<float> box, const juce::Font& f, juce::Colour c,
               juce::Justification j = juce::Justification::centredLeft, bool ellipsis = false)
{
    g.setFont (f);
    g.setColour (c);
    g.drawText (s, box, j, ellipsis);
    if (widgets::textSpy)
        widgets::textSpy (s, f, box, ellipsis);
}

void dimWhenDisabled (juce::Component& c) { widgets::setAlphaClipped (c, c.isEnabled() ? 1.0f : disabledAlpha); }

// (setAlphaClipped) JUCE paints a child whose alpha is under 1 through its cached image, when it has one, in place of
// paintEntireComponent: here that is the clip, then JUCE's own painting (its transparency layer) inside it
struct AlphaClip final : public juce::CachedComponentImage
{
    explicit AlphaClip (juce::Component& c) : owner (c) {}
    void paint (juce::Graphics& g) override
    {
        // the room past the bounds an unclipped control may paint in (its shadow, its pressed face: 3 px at most)
        constexpr int overhang = 12;
        const auto area = owner.isPaintingUnclipped() ? owner.getLocalBounds().expanded (overhang) : owner.getLocalBounds();
        const juce::Graphics::ScopedSaveState ss (g);
        if (! g.reduceClipRegion (area))
            return;  // (the repaint is elsewhere: nothing of it would be drawn)
        owner.paintEntireComponent (g, false);
    }
    bool invalidateAll() override { return true; }
    bool invalidate (const juce::Rectangle<int>&) override { return true; }
    void releaseResources() override {}
    juce::Component& owner;
};

// (0.7.2, 레네 "두 줄로") two words on two lines: split at the first space (one word: one line)
juce::StringArray stackedLines (const juce::String& s)
{
    const int at = s.indexOfChar (' ');
    if (at <= 0)
        return { s };
    return { s.substring (0, at), s.substring (at + 1) };
}
constexpr float stackedLineGap = 0.98f;  // the second line's baseline this many px-sizes under the first's

// (0.6.4) how far a line's glyphs reach above and below a box of this height when drawText centres it there (the skins'
// fonts sit differently in their line boxes: grey's LCD digits low, Galmuri's Hangul tall); measured once per font and
// box on letters that reach up and down in each script
std::pair<float, float> inkOverhang (const juce::Font& f, float boxH)
{
    static std::map<juce::String, std::pair<float, float>> memo;
    const auto key = f.getTypefaceName() + f.getTypefaceStyle() + juce::String (f.getHeight(), 3) + "/" + juce::String (boxH, 2);
    if (const auto it = memo.find (key); it != memo.end())
        return it->second;
    juce::GlyphArrangement ga;
    ga.addLineOfText (f, juce::String::fromUTF8 ("\xc3\x81gjy0123456789%+- \xeb\xb3\xbc\xeb\xa5\xa8\xea\xb1\xb4"), 0.0f, 0.0f);
    const auto ink = ga.getBoundingBox (0, -1, true);
    const float baseline = boxH * 0.5f - f.getHeight() * 0.5f + f.getAscent();
    const std::pair<float, float> r { std::max (0.0f, -(baseline + ink.getY())), std::max (0.0f, baseline + ink.getBottom() - boxH) };
    memo[key] = r;
    return r;
}

// a two-line block (caption over value) in a control of height h: centred while the glyphs of both lines fit; else the
// caption's glyphs from the top and the value's down to the bottom (valueShift: how much the value's line box then moves
// up from under the caption's, their boxes overlapping where the letters do not)
float twoLineTop (float h, float blockH, float captionH, const juce::Font& caption, float valueH, const juce::Font& value,
                  float* valueShift = nullptr)
{
    float y = (h - blockH) * 0.5f;
    const float above = inkOverhang (caption, captionH).first, below = inkOverhang (value, valueH).second;
    if (valueShift != nullptr)
        *valueShift = 0.0f;
    if (y - above >= 0.0f && y + captionH + valueH + below <= h)
        return y;
    y = std::max (y, above);
    const float valueTop = std::min (y + captionH, h - valueH - below);
    if (valueShift != nullptr)
        *valueShift = valueTop - (y + captionH);
    return y;
}


juce::Font semibold (float px) { return theme::font (px, Weight::semibold); }
juce::Font medium (float px) { return theme::font (px, Weight::medium); }
juce::Font labelFont (float px) { return theme::labelFont (px, Weight::medium); }  // captions (black, grey: capitals)

// black and grey print their words in capitals: keys, choices, switches and tabs (ui), captions (label)
juce::String ui (const juce::String& s) { return theme::cased (theme::Role::ui, s); }
juce::String label (const juce::String& s) { return theme::cased (theme::Role::label, s); }

float widthOf (const juce::Font& f, const juce::String& s) { return theme::textWidth (f, s); }

// The mock sets picked choices to weight 700 in Korean. A browser draws that with Fredoka 700 for Latin and
// NanumSquareRound B (its nearest Hangul weight) for Hangul, so such a line is laid out in runs of two fonts.
bool isHangul (juce::juce_wchar c)
{
    return (c >= 0xac00 && c <= 0xd7a3) || (c >= 0x3131 && c <= 0x318e) || (c >= 0x1100 && c <= 0x11ff);
}

juce::GlyphArrangement emphasisLine (const juce::String& s, float px, float& width)
{
    const auto latin = theme::font (px, Weight::bold), hangul = theme::font (px, Weight::semibold);
    juce::GlyphArrangement ga;
    width = 0.0f;
    auto p = s.getCharPointer();
    while (! p.isEmpty())
    {
        const bool h = isHangul (*p);
        const auto start = p;
        while (! p.isEmpty() && (*p == ' ' || isHangul (*p) == h))
            ++p;
        const juce::String run (start, p);
        const auto& f = h ? hangul : latin;
        ga.addLineOfText (f, run, width, 0.0f);
        width += widthOf (f, run);
    }
    return ga;
}

float emphasisWidth (const juce::String& s, float px)
{
    if (! i18n::korean())
        return widthOf (theme::font (px, Weight::semibold), s);
    float w = 0.0f;
    emphasisLine (s, px, w);
    return w;
}

void drawEmphasis (juce::Graphics& g, const juce::String& s, juce::Rectangle<float> box, float px, juce::Colour c,
                   juce::Justification j)
{
    if (! i18n::korean())
        return drawLine (g, s, box, theme::font (px, Weight::semibold), c, j);
    float w = 0.0f;
    auto ga = emphasisLine (s, px, w);
    // both fonts share Fredoka's vertical metrics, so this centres exactly like drawText
    ga.justifyGlyphs (0, ga.getNumGlyphs(), box.getX(), box.getY(), box.getWidth(), box.getHeight(), j);
    g.setColour (c);
    ga.draw (g);
    if (widgets::textSpy)
        widgets::textSpy (s, theme::font (px, Weight::semibold), box.withWidth (std::max (box.getWidth(), 0.0f)), false);
}

void styleEditor (juce::TextEditor& e, const juce::Font& f)
{
    e.setFont (f);
    e.applyFontToAllText (f);
    e.setColour (juce::TextEditor::backgroundColourId, theme::card);
    e.setColour (juce::TextEditor::textColourId, theme::ink);
    e.setColour (juce::TextEditor::highlightColourId, theme::pick.withAlpha (0.6f));
    e.setColour (juce::TextEditor::highlightedTextColourId, theme::pickText);
    e.setColour (juce::TextEditor::outlineColourId, theme::ink);
    e.setColour (juce::TextEditor::focusedOutlineColourId, theme::ink);
    e.setColour (juce::CaretComponent::caretColourId, theme::ink);
    e.setIndents (4, 0);
    e.setJustification (juce::Justification::centredLeft);
}

void dashedRoundedRect (juce::Graphics& g, juce::Rectangle<float> r, float radius, float thickness, float dash, float gap)
{
    juce::Path p, dashed;
    p.addPath (theme::faceShape (r.reduced (thickness * 0.5f), std::max (0.0f, radius - thickness * 0.5f)));
    const float pattern[] = { dash, gap };
    juce::PathStrokeType (thickness).createDashedStroke (dashed, p, pattern, 2);
    g.fillPath (dashed);
}
} // namespace

// === drawing helpers (declared in Theme.h) ===================================================================

namespace theme
{
void paintBackground (juce::Graphics& g, juce::Rectangle<int> area) { paintWindow (g, area); }

void paintDots (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto clip = g.getClipBounds().getIntersection (area).expanded (2);
    if (clip.isEmpty())
        return;
    juce::Path marks;
    // radial-gradient (dot 1.1px, transparent 1.3px) on a 16 px tile: a dot of about r 1.2 in each tile's centre
    const int firstX = area.getX() + 8 + std::max (0, (clip.getX() - area.getX() - 8) / 16) * 16;
    const int firstY = area.getY() + 8 + std::max (0, (clip.getY() - area.getY() - 8) / 16) * 16;
    for (int y = firstY; y < std::min (area.getBottom(), clip.getBottom()); y += 16)
        for (int x = firstX; x < std::min (area.getRight(), clip.getRight()); x += 16)
            marks.addEllipse ((float) x - 1.2f, (float) y - 1.2f, 2.4f, 2.4f);
    g.setColour (dot);
    g.fillPath (marks);
}

void sticker (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour fill, float radius, float, float shadowOffset,
              bool pressed)
{
    const float rad = std::min (radius, 8.0f);
    if (pressed)
        r = r.translated (0.0f, 1.0f);
    else if (shadowOffset > 0.0f)
    {
        g.setColour (juce::Colours::black.withAlpha (isDark() ? 0.35f : 0.10f));
        theme::fillFace (g, r.translated (0.0f, std::min (2.0f, shadowOffset)), rad);
    }
    g.setColour (fill);
    theme::fillFace (g, r.reduced (0.5f), std::max (0.0f, rad - 0.5f));
    g.setColour (c (mat.keyEdge));
    theme::strokeFace (g, r.reduced (0.5f), std::max (0.0f, rad - 0.5f), 1.0f);
}

void drawWell (juce::Graphics& g, juce::Rectangle<float> r, float radius, juce::Colour fill)
{
    radius = wellRadius (radius, r.getHeight());
    const juce::Colour white (0xffffffff), black (0xff000000);
    const bool dark = theme::isDark();
    if (fill.getAlpha() > 0 || fill == juce::Colour())
    {
        g.setColour (white.withAlpha (dark ? 0.045f : 0.70f));
        theme::fillFace (g, r.withTrimmedTop (1.0f), radius);
        g.setColour (fill == juce::Colour() ? theme::well : fill);
        theme::fillFace (g, r.withTrimmedBottom (1.0f), radius);
    }
    insetShadow (g, r, radius, 1.0f, 2.0f, black.withAlpha (dark ? 0.65f : 0.14f));
    g.setColour (c (mat.keyEdge).withMultipliedAlpha (dark ? 0.55f : 0.75f));
    theme::strokeFace (g, r.reduced (0.5f), std::max (0.0f, radius - 0.5f), 1.0f);
}

void stepCircle (juce::Graphics& g, juce::Rectangle<float> disc, const juce::String& text)
{
    const bool big = disc.getHeight() >= 24.0f;
    switch (skin)
    {
        case Skin::black:
        case Skin::cyan:
        {
            // .s-black .step { background: transparent; border: 1.5px solid ink; border-radius: 4px; 24 px, 15 px
            // (the chop bar: 21 px, 13 px) }
            const auto box = disc.withSizeKeepingCentre (big ? 24.0f : 21.0f, big ? 24.0f : 21.0f);
            g.setColour (ink);
            theme::strokeFace (g, box.reduced (0.75f), 3.25f, 1.5f);
            drawLine (g, text, box, font (Role::value, big ? 15.0f : 13.0f, Weight::bold), ink, juce::Justification::centred);
            return;
        }
        case Skin::grey:
            // .s-grey .step { border-radius: 6px; background: ink; color: paper; font-size: 13px }
            g.setColour (ink);
            theme::fillFace (g, disc, 6.0f);
            drawLine (g, text, disc, font (Role::value, big ? 13.0f : 12.0f, Weight::bold), paper, juce::Justification::centred);
            return;
        case Skin::purple:
        {
            // .s-purple .step { background: pick; color: #fff; clip-path: the corners cut 4 px }
            const float q = big ? 4.0f : 3.0f;
            const auto d = disc;
            juce::Path p;
            p.startNewSubPath (d.getX() + q, d.getY());
            p.lineTo (d.getRight() - q, d.getY());
            p.lineTo (d.getRight(), d.getY() + q);
            p.lineTo (d.getRight(), d.getBottom() - q);
            p.lineTo (d.getRight() - q, d.getBottom());
            p.lineTo (d.getX() + q, d.getBottom());
            p.lineTo (d.getX(), d.getBottom() - q);
            p.lineTo (d.getX(), d.getY() + q);
            p.closeSubPath();
            g.setColour (pick);
            g.fillPath (p);
            drawLine (g, text, disc, font (Role::value, big ? 14.0f : 12.5f, Weight::semibold), juce::Colours::white, juce::Justification::centred);
            return;
        }
        case Skin::clean: break;
    }
    g.setColour (ink);
    g.fillEllipse (disc);
    drawLine (g, text, disc, font (big ? 14.0f : 12.5f, Weight::bold), paper, juce::Justification::centred);
}

juce::Rectangle<float> soonBadgeBox (const juce::String& text, float x, float centreY, bool tall)
{
    // inline, the background covers the font's own height; as a flex item, the whole 1.6 line box
    const auto f = flipperfonts::get (9.5f, Weight::semibold);  // .badge { font-family: "flipper ui" } in every skin
    const float h = (tall ? 9.5f * 1.6f : f.getHeight()) + 2.0f;
    return { x, centreY - h * 0.5f, widthOf (f, text) + 10.0f, h };
}

void soonBadge (juce::Graphics& g, juce::Rectangle<float> box, const juce::String& text)
{
    g.setColour (skin == Skin::black ? c (mat.badge) : well);
    theme::fillFace (g, box, 6.0f);
    drawLine (g, text, box, flipperfonts::get (9.5f, Weight::semibold), soft, juce::Justification::centred);
}

void soonFrame (juce::Graphics& g, juce::Rectangle<float> r, float radius)
{
    // the place takes its key's shape: black 7 (a tab 6), grey 6 (5), purple a pill
    switch (skin)
    {
        case Skin::black:
        case Skin::cyan: radius = radius >= 11.0f ? 7.0f : 6.0f; break;
        case Skin::grey: radius = radius >= 11.0f ? 6.0f : 5.0f; break;
        case Skin::purple: radius = r.getHeight() * 0.5f; break;
        case Skin::clean: break;
    }
    g.setColour (ink.withAlpha (emptyLineAlpha()));  // (0.7.2, #68: as an empty pad's; was 28 %, black 30 %)
    dashedRoundedRect (g, r, radius, 1.5f, 4.5f, 3.0f);
}

void hatch (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour stripe, float on, float off, float radius)
{
    if (r.isEmpty())
        return;
    juce::Path clip;
    clip.addPath (theme::faceShape (r, radius));
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clip);
    // stripes where (x - left) + (y - top) runs through [k·period, k·period + on] along the 135° gradient line
    const float root2 = juce::MathConstants<float>::sqrt2, period = (on + off) * root2, width = on * root2;
    const float h = r.getHeight();
    juce::Path p;
    for (float a = 0.0f; a < r.getWidth() + h; a += period)
    {
        p.startNewSubPath (r.getX() + a, r.getY());
        p.lineTo (r.getX() + a + width, r.getY());
        p.lineTo (r.getX() + a + width - h, r.getBottom());
        p.lineTo (r.getX() + a - h, r.getBottom());
        p.closeSubPath();
    }
    g.setColour (stripe);
    g.fillPath (p);
}

namespace
{
const juce::Colour white (0xffffffff), black (0xff000000);

// a corner-cut tile (purple: clip-path cuts 2 px squares out of each corner)
juce::Path notched (juce::Rectangle<float> r, float q)
{
    juce::Path p;
    p.startNewSubPath (r.getX(), r.getY() + q);
    p.lineTo (r.getX() + q, r.getY() + q);
    p.lineTo (r.getX() + q, r.getY());
    p.lineTo (r.getRight() - q, r.getY());
    p.lineTo (r.getRight() - q, r.getY() + q);
    p.lineTo (r.getRight(), r.getY() + q);
    p.lineTo (r.getRight(), r.getBottom() - q);
    p.lineTo (r.getRight() - q, r.getBottom() - q);
    p.lineTo (r.getRight() - q, r.getBottom());
    p.lineTo (r.getX() + q, r.getBottom());
    p.lineTo (r.getX() + q, r.getBottom() - q);
    p.lineTo (r.getX(), r.getBottom() - q);
    p.closeSubPath();
    return p;
}

// a pixel bevel: light along the top and left, dark along the bottom and right (inset 3px 3px / -3px -3px)
void bevel (juce::Graphics& g, juce::Rectangle<float> r, float w, juce::Colour light, juce::Colour dark)
{
    g.setColour (light);
    g.fillRect (r.withHeight (w));
    g.fillRect (r.withWidth (w).withTrimmedTop (w));
    g.setColour (dark);
    g.fillRect (r.withTrimmedTop (r.getHeight() - w).withTrimmedLeft (w));
    g.fillRect (r.withTrimmedLeft (r.getWidth() - w).withTrimmedTop (w).withTrimmedBottom (w));
}

bool midtonePads()
{
    return (skin == Skin::grey && night) || ((skin == Skin::black || skin == Skin::cyan) && ! night);
}

juce::Rectangle<float> skinPad (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour padColour, const PadLook& look)
{
    // Unified flagship studio pad (Maschine / Serato inspired): quiet matte empty slots, sleek active pads
    // with crisp colored top LED strip + soft bloom when sounding, and a sharp selection outline.
    const bool down = look.sounding;
    const bool hot = look.sounding || look.lit;
    constexpr float rad = 6.0f;
    const bool dark = isDark();
    if (look.empty && ! look.lit)
    {
        g.setColour (track);
        theme::fillFace (g, r, rad);
        // The empty face is track, not paper. Keep its outline equally quiet on light and dark skins.
        static thread_local juce::Colour oldTrack, oldInk, outline;
        if (oldTrack != track || oldInk != ink)
        {
            oldTrack = track;
            oldInk = ink;
            float lo = 0.0f, hi = 1.0f;
            for (int pass = 0; pass < 8; ++pass)
            {
                const float mid = 0.5f * (lo + hi);
                if (contrast (track.overlaidWith (ink.withAlpha (mid)), track) < 1.6f) lo = mid;
                else hi = mid;
            }
            outline = ink.withAlpha (hi);
        }
        g.setColour (outline);
        theme::strokeFace (g, r.reduced (0.5f), rad - 0.5f, 1.0f);
        return r;
    }
    if (! down)
    {
        g.setColour (dark ? black.withAlpha (0.45f) : black.withAlpha (0.10f));
        theme::fillFace (g, r.translated (0.0f, 1.5f), rad);
    }
    const auto face = down ? r.translated (0.0f, 1.5f) : r;
    const auto hi = c (hot ? mat.padPlayHi : mat.padHi);
    const auto lo = c (hot ? mat.padPlayLo : mat.padLo);
    g.setGradientFill (juce::ColourGradient (hi, 0.0f, face.getY(), lo, 0.0f, face.getBottom(), false));
    theme::fillFace (g, face, rad);

    // Subtle top ambient color wash inside the pad face (stronger when sounding/selected)
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (theme::faceShape (face.reduced (0.5f), rad - 0.5f));
        const float washAlpha = hot ? (dark ? 0.28f : 0.22f) : (look.selected ? (dark ? 0.12f : 0.10f) : (dark ? 0.06f : 0.05f));
        // Keep the LED bright without carrying its glow through the note name on a mid-tone surface.
        const float washDepth = hot ? (midtonePads() ? 0.14f : 0.55f) : 0.35f;
        g.setGradientFill (juce::ColourGradient (padColour.withAlpha (washAlpha), 0.0f, face.getY(),
                                                 padColour.withAlpha (0.0f), 0.0f, face.getY() + face.getHeight() * washDepth, false));
        g.fillRect (face);
    }

    insetShadow (g, face, rad, 1.0f, 0.0f, white.withAlpha (dark ? (hot ? 0.12f : 0.08f) : 0.85f));
    g.setColour (look.selected ? (dark ? ink : padColour.darker (0.72f)) : c (mat.keyEdge));
    theme::strokeFace (g, face.reduced (look.selected ? 0.75f : 0.5f), rad - 0.5f, look.selected ? 1.6f : 1.0f);

    // Vivid colored top LED bar
    const juce::Rectangle<float> strip (face.getX() + 6.0f, face.getY() + 3.5f, face.getWidth() - 12.0f, 3.0f);
    if (hot)
    {
        for (int i = 3; i >= 1; --i)
        {
            const float gl = (float) i * 2.5f;
            g.setColour (padColour.withAlpha (dark ? 0.14f : 0.10f));
            theme::fillFace (g, strip.expanded (gl), 2.0f + gl);
        }
        g.setColour (padColour.brighter (0.12f));
    }
    else
        g.setColour (padColour.withAlpha (look.selected ? 1.0f : 0.78f));
    theme::fillFace (g, strip, 1.5f);
    return face;
}
} // namespace

juce::Colour padText (const PadLook& look, bool softLine)
{
    if (look.empty)
        return ink.withAlpha (isDark() ? 0.28f : 0.28f);
    if (! softLine || (isDark() && (look.sounding || look.lit)))
        return ink;
    return midtonePads() ? soft.interpolatedWith (ink, 0.62f) : soft;
}

juce::Rectangle<float> padInner (juce::Rectangle<float> face, const PadLook&)
{
    return face.reduced (1.5f).withTrimmedTop (3.5f);
}

void hoverLift (juce::Graphics& g, const juce::Path& face)
{
    g.setColour (white.withAlpha (isDark() ? 0.07f : 0.16f));
    g.fillPath (face);
}

static juce::Rectangle<float> padStickerFace (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour padColour, PadLook look);

juce::Rectangle<float> padSticker (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour padColour, PadLook look)
{
    const auto face = padStickerFace (g, r, padColour, look);
    if (look.hover && ! look.sounding && ! look.empty && ! look.lit)
        hoverLift (g, faceShape (r, padRadius()));
    return face;
}

static juce::Rectangle<float> padStickerFace (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour padColour, PadLook look)
{
    return skinPad (g, r, padColour, look);
}

// --- inline marks (0.7.2, #31 #36) ---------------------------------------------------------------------------

namespace
{
const juce::String nbsp = juce::String::charToString (0x00a0);

int colourWordFamily (const juce::String& w)
{
    static const char* const en[] { "red", "yellow", "teal", "blue", "violet", "green" };
    static const char* const ko[] { "\xeb\xb9\xa8\xea\xb0\x95", "\xeb\x85\xb8\xeb\x9e\x91", "\xec\xb2\xad\xeb\xa1\x9d", "\xed\x8c\x8c\xeb\x9e\x91",
                                    "\xeb\xb3\xb4\xeb\x9d\xbc", "\xec\xb4\x88\xeb\xa1\x9d" };  // 빨강 노랑 청록 파랑 보라 초록
    for (int i = 0; i < 6; ++i)
        if (w == en[i] || w == juce::String::fromUTF8 (ko[i]))
            return i;
    return -1;
}

bool keyWordAt (const juce::String& t, int i, int& length)
{
    static const char* const keys[] { "Shift", "Ctrl", "Cmd", "Alt", "Option" };
    for (auto* k : keys)
    {
        const int n = (int) std::strlen (k);
        if (t.substring (i, i + n) == k && (i == 0 || ! juce::CharacterFunctions::isLetter (t[i - 1]))
            && (i + n >= t.length() || ! juce::CharacterFunctions::isLetterOrDigit (t[i + n])))
        {
            length = n;
            return true;
        }
    }
    return false;
}
} // namespace

void appendMarked (juce::AttributedString& s, const juce::String& text, const juce::Font& f, juce::Colour c, InlineMarks& marks, bool bold)
{
    auto at = [&s] { return s.getText().length(); };
    if (bold)
        if (const int family = colourWordFamily (text.trim()); family >= 0)
        {
            s.append (nbsp + nbsp + nbsp + nbsp, f.withHeight (f.getHeight() * 0.99f), c);  // (the dot's room, about 10 px, glued to its word; a run of its own)
            const int start = at();
            s.append (text, f, c);
            marks.dots.push_back ({ { start, at() }, deck::familyHue (family) });
            return;
        }
    juce::String plain;
    for (int i = 0; i < text.length();)
    {
        int n = 0;
        if (keyWordAt (text, i, n))
        {
            if (plain.isNotEmpty())
                s.append (plain, f, c);
            plain.clear();
            s.append (nbsp + nbsp, f, c);
            const int start = at();
            s.append (text.substring (i, i + n), f.withHeight (f.getHeight() * 0.92f), c);  // (its own run)
            marks.keys.push_back ({ start, at() });
            s.append (nbsp + nbsp, f, c);
            i += n;
            continue;
        }
        plain += juce::String::charToString (text[i]);
        ++i;
    }
    if (plain.isNotEmpty())
        s.append (plain, f, c);
}

void drawMarks (juce::Graphics& g, const juce::TextLayout& layout, juce::Point<float> origin, const InlineMarks& marks, juce::Colour ink)
{
    if (marks.keys.empty() && marks.dots.empty())
        return;
    for (int i = 0; i < layout.getNumLines(); ++i)
    {
        const auto& line = layout.getLine (i);
        for (const auto* run : line.runs)
        {
            if (run->glyphs.isEmpty())
                continue;
            const float x0 = origin.x + line.lineOrigin.x + run->glyphs.getReference (0).anchor.x;
            const float x1 = origin.x + line.lineOrigin.x + run->glyphs.getReference (run->glyphs.size() - 1).anchor.x + run->glyphs.getReference (run->glyphs.size() - 1).width;
            const float top = origin.y + line.lineOrigin.y - line.ascent, bottom = origin.y + line.lineOrigin.y + line.descent;
            for (const auto& k : marks.keys)
                if (k.intersects (run->stringRange))
                {
                    // a keycap: an outline 1 px, its corner 3, the word's height and 2.5 px either side (in its no-break spaces)
                    const juce::Rectangle<float> cap (x0 - 2.5f, top + 0.5f, x1 - x0 + 5.0f, bottom - top - 1.0f);
                    g.setColour (ink.withMultipliedAlpha (0.55f));
                    theme::strokeFace (g, cap, 3.0f, 1.0f);
                    g.setColour (ink.withMultipliedAlpha (0.12f));
                    theme::fillFace (g, cap.translated (0.0f, 1.0f).withTrimmedTop (cap.getHeight() - 1.5f), 1.0f);  // (its lip)
                }
            for (const auto& [range, colour] : marks.dots)
                if (range.intersects (run->stringRange))
                {
                    // (6 px, 2 px before its word: inside its four no-break spaces)
                    const float d = 6.0f;
                    const juce::Rectangle<float> dot (x0 - 2.0f - d, (top + bottom) * 0.5f - d * 0.5f, d, d);
                    g.setColour (colour);
                    if (theme::skin == theme::Skin::purple)
                        g.fillRect (dot);
                    else
                        g.fillEllipse (dot);
                }
        }
    }
}

// --- tips -----------------------------------------------------------------------------------------------------

namespace
{
constexpr float tipWidth = 270.0f, tipPadX = 10.0f, tipPadY = 7.0f, tipPx = 11.5f, tipLine = 11.5f * 1.4f;

juce::AttributedString tipText (const juce::String& markup, InlineMarks* marks = nullptr)
{
    InlineMarks none;
    auto& m = marks != nullptr ? *marks : none;
    juce::AttributedString s;
    s.setWordWrap (juce::AttributedString::byWord);
    s.setJustification (juce::Justification::topLeft);
    const auto plain = medium (tipPx), bold = semibold (tipPx);
    s.setLineSpacing (tipLine - plain.getHeight());
    auto text = markup.replace ("<br/>", "\n").replace ("<br>", "\n");
    // bold words in the skin's accent, readable on the bubble in every skin (theme::tipBold)
    const auto highlight = tipBold();
    bool inBold = false;
    while (text.isNotEmpty())
    {
        const auto tag = text.indexOf (inBold ? "</b>" : "<b>");
        const auto run = tag < 0 ? text : text.substring (0, tag);
        if (run.isNotEmpty())
            appendMarked (s, run, inBold ? bold : plain, inBold ? highlight : paper, m, inBold);  // (0.7.2: keycaps, colour dots)
        if (tag < 0)
            break;
        text = text.substring (tag + (inBold ? 4 : 3));
        inBold = ! inBold;
    }
    return s;
}

juce::TextLayout tipLayout (const juce::String& markup, InlineMarks* marks = nullptr)
{
    juce::TextLayout layout;
    tripper::layoutWholeWords (layout, tipText (markup, marks), tipWidth - 2.0f * tipPadX);  // (0.7.2, #22: Korean words never split)
    return layout;
}
} // namespace

TipPlacement placeTip (const juce::String& markup, juce::Rectangle<float> anchor, bool alignRight, juce::Rectangle<float> keepInside)
{
    const auto layout = tipLayout (markup);
    const float h = 2.0f * tipPadY + (float) std::max (1, layout.getNumLines()) * tipLine;
    TipPlacement t;
    t.bubble = { alignRight ? anchor.getRight() + 6.0f - tipWidth : anchor.getX() - 6.0f, anchor.getY() - 9.0f - h, tipWidth, h };
    // the arrow sits 30 px in from the bubble's left edge (46 px from the right edge for right-aligned groups)
    t.arrowX = alignRight ? t.bubble.getRight() - 46.0f - 7.0f : t.bubble.getX() + 30.0f + 7.0f;
    if (! keepInside.isEmpty())
    {
        if (t.bubble.getY() < keepInside.getY() || t.bubble.intersects (tipAvoid))
        {
            t.below = true;
            t.bubble.setY (anchor.getBottom() + 9.0f);
        }
        float dx = 0.0f;
        if (t.bubble.getRight() > keepInside.getRight())
            dx = keepInside.getRight() - t.bubble.getRight();
        if (t.bubble.getX() + dx < keepInside.getX())  // the left edge wins when the bubble is wider than the room
            dx = keepInside.getX() - t.bubble.getX();
        t.bubble.translate (dx, 0.0f);
        t.arrowX = juce::jlimit (t.bubble.getX() + 14.0f, t.bubble.getRight() - 14.0f, t.arrowX);
    }
    return t;
}

TipPlacement placeShortTip (const juce::String& markup, juce::Rectangle<float> anchor, juce::Rectangle<float> keepInside)
{
    const auto layout = tipLayout (markup);
    float words = 0.0f;
    for (int i = 0; i < layout.getNumLines(); ++i)
        words = std::max (words, layout.getLine (i).getLineBoundsX().getEnd());
    const float w = std::ceil (words) + 2.0f * tipPadX;
    const float h = 2.0f * tipPadY + (float) std::max (1, layout.getNumLines()) * tipLine;
    TipPlacement t;
    t.bubble = { std::round (anchor.getCentreX() - w * 0.5f), anchor.getY() - 9.0f - h, w, h };
    t.arrowX = anchor.getCentreX();
    if (! keepInside.isEmpty())
    {
        if (t.bubble.getY() < keepInside.getY() || t.bubble.intersects (tipAvoid))
        {
            t.below = true;
            t.bubble.setY (anchor.getBottom() + 9.0f);
        }
        if (t.bubble.getRight() > keepInside.getRight())
            t.bubble.setX (keepInside.getRight() - w);
        if (t.bubble.getX() < keepInside.getX())
            t.bubble.setX (keepInside.getX());
        t.arrowX = juce::jlimit (t.bubble.getX() + 14.0f, t.bubble.getRight() - 14.0f, t.arrowX);
    }
    return t;
}

void drawTip (juce::Graphics& g, const juce::String& markup, const TipPlacement& t)
{
    const auto b = t.bubble;
    // Always cast a dark shadow (never white theme::ink on dark skins!)
    g.setColour (juce::Colours::black.withAlpha (isDark() ? 0.55f : 0.26f));
    theme::fillFace (g, b.translated (2.0f, 3.0f), 10.0f);
    g.setColour (ink);
    theme::fillFace (g, b, 10.0f);
    juce::Path arrow;
    if (t.below)
        arrow.addTriangle (t.arrowX - 7.0f, b.getY(), t.arrowX + 7.0f, b.getY(), t.arrowX, b.getY() - 7.0f);
    else
        arrow.addTriangle (t.arrowX - 7.0f, b.getBottom(), t.arrowX + 7.0f, b.getBottom(), t.arrowX, b.getBottom() + 7.0f);
    g.fillPath (arrow);
    // the first line's half-leading sits above it, as in CSS
    const float halfLeading = (tipLine - medium (tipPx).getHeight()) * 0.5f;
    InlineMarks marks;
    const auto layout = tipLayout (markup, &marks);
    const auto area = b.reduced (tipPadX, tipPadY).withTrimmedTop (halfLeading);
    drawMarks (g, layout, area.getPosition(), marks, paper);
    layout.draw (g, area);
}

// --- pixel icons ----------------------------------------------------------------------------------------------

namespace
{
using Rows = std::initializer_list<const char*>;

void addCells (juce::Path& p, Rows rows, float dx = 0.0f)
{
    int y = 0;
    for (auto* row : rows)
    {
        for (int x = 0; row[x] != 0; ++x)
            if (row[x] == 'X')
                p.addRectangle (dx + (float) x * 2.0f, (float) y * 2.0f, 2.0f, 2.0f);
        ++y;
    }
}

juce::Path iconPath (Icon icon)
{
    juce::Path p;
    switch (icon)
    {
        case Icon::moon:  // (0.7.2) a crescent: thick at its back, thin tips, the lower one longer (the old one read as a "C")
            addCells (p, { "...XX..", ".XXX...", "XXX....", "XXX....", "XXX....", ".XXXX..", "..XXXX." });
            break;
        case Icon::sun:
            addCells (p, { "...X...", ".X...X.", "..XXX..", "X.XXX.X", "..XXX..", ".X...X.", "...X..." });
            break;
        case Icon::gear:
            // (레네, after 0.7.2: "purple의 설정아이콘도 좀더 톱니바퀴처럼") a cog of 9 x 9 cells, as wide again as the 7 x 7 ones
            // (18 px, a cell 2 px as theirs): a ring round a hole of 3, four teeth square on its sides and four set off
            // a cell at its corners (it was a ring notched two cells a side). Its middle the box's (iconPath's caller)
            addCells (p, { "...XXX...", ".X.XXX.X.", "..XXXXX..", "XXX...XXX", "XXX...XXX", "XXX...XXX", "..XXXXX..", ".X.XXX.X.", "...XXX..." });
            p.applyTransform (juce::AffineTransform::translation (-2.0f, -2.0f));  // (centred on the 7 x 7's middle)
            break;
        case Icon::folder:
            addCells (p, { "XXX....", "XXXXXXX", "X.....X", "X.....X", "X.....X", "XXXXXXX", "......." });
            break;
        case Icon::bang:
            p.addRectangle (5.0f, 0.0f, 4.0f, 8.0f);
            p.addRectangle (5.0f, 10.0f, 4.0f, 4.0f);
            break;
        case Icon::ask:
            addCells (p, { ".XXX.", "X...X", "....X", "..XX.", "..X..", ".....", "..X.." }, 2.0f);
            break;
        case Icon::undo:  // ↶: an arrow back to the left curling over and down (0.7.2, #35: 7 x 6 cells, 14 x 12 as the
                          // folder; it was 12 x 10, the header's smallest)
            addCells (p, { "..XXXX.", ".X....X", "XXX...X", ".X....X", ".....X.", "...XX..", "......." });
            break;
        case Icon::redo:  // ↷, the mirror image
            addCells (p, { ".XXXX..", "X....X.", "X...XXX", "X....X.", ".X.....", "..XX...", "......." });
            break;
    }
    // six rows of cells (12 px) in the 14 px box: half a cell down, on its middle row (a 1 px move, still whole pixels)
    if (icon == Icon::undo || icon == Icon::redo)
        p.applyTransform (juce::AffineTransform::translation (0.0f, 1.0f));
    return p;
}
} // namespace

void pixelIcon (juce::Graphics& g, Icon icon, juce::Rectangle<float> box, juce::Colour colour)
{
    // (0.7.2, #55) outside purple the header's icons are the one table's vectors (one grammar per skin); purple keeps
    // these, its own 7 x 7 cells of 2 px
    if (skin != Skin::purple)
    {
        static constexpr icons::Id ids[] { icons::Id::moon, icons::Id::sun, icons::Id::gear, icons::Id::folder,
                                           icons::Id::bang, icons::Id::ask, icons::Id::undo, icons::Id::redo };
        icons::draw (g, ids[(size_t) icon], box, colour);
        return;
    }
    const float s = std::min (box.getWidth(), box.getHeight()) / 14.0f;
    // on whole pixels, so the 2 px cells stay crisp in odd-sized keys (a 33 px key centres at 16.5)
    const auto origin = (box.getCentre() - juce::Point<float> (7.0f * s, 7.0f * s)).roundToInt().toFloat();
    g.setColour (colour);
    g.fillPath (iconPath (icon), juce::AffineTransform::scale (s).translated (origin));
}
} // namespace theme

namespace widgets
{
// === WheelSteps ===============================================================================================

int WheelSteps::next (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    // the larger axis, in the device's own direction (natural scrolling), as juce::Slider reads it
    float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? -w.deltaX : w.deltaY;
    if (w.isReversed)
        d = -d;
    if (juce::exactlyEqual (d, 0.0f) || w.isInertial)
        return 0;
    if (! w.isSmooth)
    {
        sum = 0.0f;
        return d > 0.0f ? 1 : -1;
    }
    const auto now = e.eventTime.toMilliseconds();
    if (now - lastMs > 500 || (sum > 0.0f) != (d > 0.0f))  // a new swipe, or the fingers turned back
        sum = 0.0f;
    lastMs = now;
    sum += d;
    const int n = (int) (sum / notch);
    sum -= (float) n * notch;
    return n;
}

// === Knob =====================================================================================================

namespace
{
constexpr float knobGap = 7.0f;
constexpr float captionLine = 11.0f * 1.15f, valueLine = 14.0f * 1.15f, underLineHeight = 11.0f * 1.15f;
} // namespace

ClickAway::ClickAway (juce::Component& c, std::function<void()> f) : inside (c), away (std::move (f)) {}

ClickAway::~ClickAway() { arm (false); }

void ClickAway::arm (bool on)
{
    if (on == armed)
        return;
    armed = on;
    if (on)
        juce::Desktop::getInstance().addGlobalMouseListener (this);
    else
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
}

void ClickAway::mouseDown (const juce::MouseEvent& e)
{
    // JUCE dispatches the opening press to global listeners after the owner
    // has created its editor. That same press is not an outside click.
    if (! inside.isVisible() || e.eventComponent == &inside || e.eventComponent == inside.getParentComponent()
        || inside.isParentOf (e.eventComponent))
        return;
    // (after this press is handled: the value goes in, the editor hides and gives the keyboard back)
    juce::Component::SafePointer<juce::Component> safe (&inside);
    auto f = away;
    juce::MessageManager::callAsync ([safe, f] {
        if (safe != nullptr && safe->isVisible() && f)
            f();
    });
}

Knob::Knob (juce::String c) : caption (std::move (c))
{
    editor.setSelectAllWhenFocused (true);
    // a number only (0.5.1): digits, its sign and point, the space between semitones and cents ("-3 20")
    editor.setInputRestrictions (24, "0123456789.-+ ");
    editor.onReturnKey = [this] {
        const auto t = editor.getText();
        clickAway.arm (false);
        editor.setVisible (false);
        applyTyped (t);
    };
    editor.onEscapeKey = [this] {
        clickAway.arm (false);
        editor.setVisible (false);
    };
    // a click elsewhere applies what was typed, as Enter does: focusOfChildComponentChanged does it as the focus
    // moves; JUCE's own report comes later (by then Enter, Escape, a new binding or that has hidden the editor)
    editor.onFocusLost = [this] { closeEditor (true); };
    addChildComponent (editor);
}

void Knob::closeEditor (bool apply)
{
    if (! editor.isVisible())
        return;
    const auto t = editor.getText();
    clickAway.arm (false);
    editor.setVisible (false);
    if (apply)
        applyTyped (t);
    else
        repaint();
}

// the editor lost the keyboard to a click elsewhere: the value goes in now, before that click is handled (a click on
// the waveform can select another slice, which a drawer knob's typed value must not land on)
void Knob::focusOfChildComponentChanged (FocusChangeType)
{
    if (editor.isVisible() && ! editor.hasKeyboardFocus (true))
        closeEditor (true);
}

Knob::~Knob() { unbind(); }

void Knob::unbind()
{
    if (inGesture)
        endEdit();
    inGesture = false;
    // a press that started on the old binding must not drag its offset into the new one (a drawer knob that
    // follows the selected slice while a pad or MIDI changes the selection): the rest of it is ignored
    if (pressed)
        dragCancelled = true;
    dragged = clickOnValue = false;
    attachment.reset();
    centsAttachment.reset();
    param = centsParam = nullptr;
    custom.reset();
    pitch.reset();
    mode = Mode::none;
    editor.setVisible (false);
}

void Knob::bind (juce::RangedAudioParameter* p)
{
    if (p != nullptr && mode == Mode::param && p == param)
        return;
    unbind();
    param = p;
    if (param == nullptr)
    {
        repaint();
        return;
    }
    mode = Mode::param;
    attachment = std::make_unique<juce::ParameterAttachment> (*param, [this] (float real) {
        paramValue = real;
        repaint();
    });
    attachment->sendInitialUpdate();
}

void Knob::bind (Custom c)
{
    unbind();
    custom = std::move (c);
    mode = Mode::custom;
    repaint();
}

void Knob::bindPitch (Pitch p)
{
    unbind();
    pitch = std::move (p);
    mode = Mode::pitch;
    repaint();
}

void Knob::bindPitch (juce::RangedAudioParameter* semitones, juce::RangedAudioParameter* cents)
{
    if (semitones != nullptr && mode == Mode::pitchParams && semitones == param && cents == centsParam)
        return;
    unbind();
    if (semitones == nullptr || cents == nullptr)
        return;
    param = semitones;
    centsParam = cents;
    mode = Mode::pitchParams;
    attachment = std::make_unique<juce::ParameterAttachment> (*param, [this] (float real) {
        paramValue = real;
        repaint();
    });
    centsAttachment = std::make_unique<juce::ParameterAttachment> (*centsParam, [this] (float real) {
        centsValue = real;
        repaint();
    });
    attachment->sendInitialUpdate();
    centsAttachment->sendInitialUpdate();
}

void Knob::setCaption (const juce::String& c)
{
    caption = c;
    repaint();
}

void Knob::setBipolar (bool b)
{
    bipolar = b;
    repaint();
}

void Knob::setSmall (bool s)
{
    small = s;
    resized();
    repaint();
}

void Knob::setDialOnly (bool d)
{
    dialOnly = d;
    repaint();
}

void Knob::setMinTextWidth (int w)
{
    minTextWidth = w;
    repaint();
}

juce::NormalisableRange<float> Knob::range() const
{
    switch (mode)
    {
        case Mode::param: return param->getNormalisableRange();
        case Mode::custom: return custom->range;
        case Mode::pitch: return { (float) pitch->minCents, (float) pitch->maxCents };
        case Mode::pitchParams:
        {
            // ±24 st and ±50 ct reach ±2450 ct
            const auto& sr = param->getNormalisableRange();
            const auto& cr = centsParam->getNormalisableRange();
            return { sr.start * 100.0f + cr.start, sr.end * 100.0f + cr.end };
        }
        case Mode::none: break;
    }
    return { 0.0f, 1.0f };
}

float Knob::defaultValue() const
{
    switch (mode)
    {
        case Mode::param: return param->convertFrom0to1 (param->getDefaultValue());
        case Mode::custom: return custom->defaultValue;
        case Mode::pitch: return (float) pitch->defaultCents;
        case Mode::pitchParams:
            return param->convertFrom0to1 (param->getDefaultValue()) * 100.0f + centsParam->convertFrom0to1 (centsParam->getDefaultValue());
        case Mode::none: break;
    }
    return 0.0f;
}

float Knob::getValue() const
{
    switch (mode)
    {
        case Mode::param: return paramValue;
        case Mode::custom: return custom->get ? custom->get() : custom->defaultValue;
        case Mode::pitch: return pitch->get ? (float) pitch->get() : 0.0f;
        case Mode::pitchParams: return paramValue * 100.0f + centsValue;
        case Mode::none: break;
    }
    return 0.0f;
}

float Knob::getNormalised() const
{
    if (! bound())
        return 0.0f;
    const auto r = range();
    return r.convertTo0to1 (juce::jlimit (r.start, r.end, getValue()));
}

void Knob::beginEdit()
{
    switch (mode)
    {
        case Mode::param: attachment->beginGesture(); break;
        case Mode::pitchParams:
            attachment->beginGesture();
            centsAttachment->beginGesture();
            break;
        case Mode::custom:
            if (custom->begin)
                custom->begin();
            break;
        case Mode::pitch:
            if (pitch->begin)
                pitch->begin();
            break;
        case Mode::none: break;
    }
}

void Knob::endEdit()
{
    switch (mode)
    {
        case Mode::param: attachment->endGesture(); break;
        case Mode::pitchParams:
            attachment->endGesture();
            centsAttachment->endGesture();
            break;
        case Mode::custom:
            if (custom->end)
                custom->end();
            break;
        case Mode::pitch:
            if (pitch->end)
                pitch->end();
            break;
        case Mode::none: break;
    }
}

void Knob::setValue (float real)
{
    const auto r = range();
    real = juce::jlimit (r.start, r.end, real);
    switch (mode)
    {
        case Mode::param: attachment->setValueAsPartOfGesture (param->getNormalisableRange().snapToLegalValue (real)); break;
        case Mode::custom:
            if (auto& f = exact && custom->setExact ? custom->setExact : custom->set)
                f (custom->range.snapToLegalValue (real));
            break;
        case Mode::pitch:
            if (auto& f = exact && pitch->setExact ? pitch->setExact : pitch->set)
                f (juce::roundToInt (real));
            break;
        case Mode::pitchParams:
        {
            // the nearest semitone and the rest in cents; on a tie (±50 ct) the cents keep their sign, so a
            // semitone drag from "+3 st +50 ct" gives "+4 st +50 ct"; the semitones stay inside their range
            const int cents = juce::roundToInt (real);
            const auto& sr = param->getNormalisableRange();
            const auto& cr = centsParam->getNormalisableRange();
            int st = (int) std::lround ((double) cents / 100.0);
            if (const int rest = cents - 100 * st; std::abs (rest) == 50 && (rest > 0) != (centsValue >= 0.0f))
                st += rest > 0 ? 1 : -1;
            st = juce::jlimit ((int) sr.start, (int) sr.end, st);
            attachment->setValueAsPartOfGesture ((float) st);
            centsAttachment->setValueAsPartOfGesture (juce::jlimit (cr.start, cr.end, (float) (cents - 100 * st)));
            break;
        }
        case Mode::none: return;
    }
    repaint();
    if (onChange)
        onChange();
}

using numfmt::semitonesAndCents;  // (0.7.2, #52: the minus sign, Format.h)

juce::String Knob::pitchText (int cents)
{
    const int st = (int) std::lround ((double) cents / 100.0);
    return semitonesAndCents (st, cents - 100 * st);
}

// the two parameters as they are ("+24 st +50 ct"), not split again from the sum
juce::String Knob::pitchParamsText() const { return semitonesAndCents (juce::roundToInt (paramValue), juce::roundToInt (centsValue)); }

std::optional<int> Knob::parsePitch (const juce::String& typed)
{
    // numbers with an optional unit after each: "+3", "-4 st +20 ct", "-4.2", "-5 20", "20 ct"
    auto t = typed.toLowerCase().replace (",", ".").replace (juce::String::fromUTF8 ("\xe2\x88\x92"), "-");
    struct Number
    {
        double value;
        juce::String unit;
    };
    std::vector<Number> numbers;
    int i = 0;
    while (i < t.length())
    {
        const auto c = t[i];
        if (juce::CharacterFunctions::isDigit (c) || c == '.' || ((c == '-' || c == '+') && i + 1 < t.length()))
        {
            int j = i + 1;
            while (j < t.length() && (juce::CharacterFunctions::isDigit (t[j]) || t[j] == '.'))
                ++j;
            const auto token = t.substring (i, j);
            if (token.containsAnyOf ("0123456789"))
            {
                int k = j;
                while (k < t.length() && t[k] == ' ')
                    ++k;
                int e = k;
                while (e < t.length() && juce::CharacterFunctions::isLetter (t[e]))
                    ++e;
                numbers.push_back ({ token.getDoubleValue(), t.substring (k, e) });
                i = e;
                continue;
            }
            i = j;
            continue;
        }
        ++i;
    }
    if (numbers.empty())
        return std::nullopt;
    auto isCents = [] (const juce::String& u) { return u.startsWith ("c"); };
    if (numbers.size() == 1)
        return isCents (numbers[0].unit) ? juce::roundToInt (numbers[0].value) : juce::roundToInt (numbers[0].value * 100.0);
    const auto& a = numbers[0];
    const auto& b = numbers[1];
    if (isCents (a.unit) && ! isCents (b.unit))
        return juce::roundToInt (b.value * 100.0 + a.value);
    return juce::roundToInt (a.value * 100.0 + b.value);
}

juce::String Knob::valueText() const
{
    if (! bound())
        return juce::String::fromUTF8 ("\xe2\x80\x93");
    if (mode == Mode::pitchParams && ! format)
        return pitchParamsText();
    return textFor (getValue());
}

juce::String Knob::textFor (float v) const
{
    if (format)
        return format (v);
    switch (mode)
    {
        case Mode::param:
        {
            // (0.5.1) a parameter's own word ("off", "smooth") and unit ("bits") in the window's words
            auto words = [] (const juce::String& t) { return t.containsAnyOf ("abcdefghijklmnopqrstuvwxyz") ? i18n::tr (t, "value") : t; };
            const auto unit = param->getLabel();
            return words (param->getText (param->convertTo0to1 (v), 32)) + (unit.isEmpty() ? juce::String() : " " + words (unit));
        }
        case Mode::custom: return juce::String (v, 1);
        case Mode::pitch:
        case Mode::pitchParams: return pitchText (juce::roundToInt (v));
        case Mode::none: break;
    }
    return {};
}

namespace
{
// The widest of many texts, quickly: each text estimated from its characters' advances (kerning is a fraction of a
// pixel), then the widest few measured as drawn; one pixel more covers what the estimate could have missed.
float widestText (const juce::Font& f, const std::vector<juce::String>& texts)
{
    std::array<float, 128> ascii;
    ascii.fill (-1.0f);
    std::map<juce::juce_wchar, float> other;
    auto advance = [&] (juce::juce_wchar c) {
        float& w = c < 128 ? ascii[(size_t) c] : other.try_emplace (c, -1.0f).first->second;
        if (w < 0.0f)
            w = widthOf (f, juce::String::charToString (c));
        return w;
    };
    std::vector<std::pair<float, size_t>> estimate;
    estimate.reserve (texts.size());
    for (size_t i = 0; i < texts.size(); ++i)
    {
        float w = 0.0f;
        for (auto p = texts[i].getCharPointer(); ! p.isEmpty(); ++p)
            w += advance (*p);
        estimate.push_back ({ w, i });
    }
    const auto few = std::min<size_t> (estimate.size(), 24);
    std::partial_sort (estimate.begin(), estimate.begin() + (std::ptrdiff_t) few, estimate.end(), std::greater<>());
    float widest = 0.0f;
    for (size_t i = 0; i < few; ++i)
        widest = std::max (widest, widthOf (f, texts[estimate[i].second]));
    return few > 0 ? widest + 1.0f : 0.0f;
}
} // namespace

void Knob::fitRange (const juce::StringArray& underLines)
{
    fitLines = underLines;
    fitted = true;
    measureFit();
    repaint();
}

void Knob::measureFit() const
{
    fitSkin = (int) theme::skin;
    rangeTextWidth = underLineWidth = 0.0f;
    // (0.7.5) the widest value text depends only on the parameter (its id: every flipper's is the same), the range, the
    // mode, the skin's font and the language: kept for the process when no format of the knob's own makes the text
    // (opening the window measured some 20000 texts a knob, 60 of its 66 ms)
    juce::String fitKey;
    if (bound() && (! format || formatKey.isNotEmpty()))
    {
        fitKey << formatKey << '|';
        const auto r = range();
        fitKey << (param != nullptr ? param->getParameterID() : juce::String ("-")) << '|' << (centsParam != nullptr ? centsParam->getParameterID() : juce::String ("-"))
               << '|' << (int) mode << '|' << r.start << '|' << r.end << '|' << r.interval << '|' << r.skew << '|' << fitSkin << '|' << (int) i18n::korean();
        if (centsParam != nullptr)
            fitKey << '|' << centsParam->getNormalisableRange().start << '|' << centsParam->getNormalisableRange().end;
        if (param != nullptr)
            fitKey << '|' << param->getNormalisableRange().start << '|' << param->getNormalisableRange().end << '|' << param->getLabel();
    }
    static std::map<juce::String, float> fitWidths;  // (message thread)
    if (fitKey.isNotEmpty())
        if (auto it = fitWidths.find (fitKey); it != fitWidths.end())
        {
            rangeTextWidth = it->second;
            if (! fitLines.isEmpty())
                underLineWidth = widestText (underFont(), std::vector<juce::String> (fitLines.begin(), fitLines.end()));
            return;
        }
    if (bound())
    {
        std::vector<juce::String> texts;
        if (mode == Mode::pitchParams && ! format)
        {
            // every pair the two parameters can hold ("+3 st -50 ct" and "+2 st +50 ct" are both there)
            const auto& sr = param->getNormalisableRange();
            const auto& cr = centsParam->getNormalisableRange();
            for (int st = (int) sr.start; st <= (int) sr.end; ++st)
                for (int ct = (int) cr.start; ct <= (int) cr.end; ++ct)
                    texts.push_back (semitonesAndCents (st, ct));
        }
        else
        {
            // every value the range holds (pitch: every cent); a long range every 2nd, 5th, 10th … step, which keeps
            // the whole numbers among them (about 20000 texts at most)
            const auto r = range();
            const bool cents = mode == Mode::pitch || mode == Mode::pitchParams;
            double step = cents ? 1.0 : (double) r.interval;
            if (step <= 0.0)
                step = (double) (r.end - r.start) / 2000.0;
            const double steps = (double) (r.end - r.start) / step;
            int every = 1;
            for (int decade = 1; every == 1 && steps > 20000.0; decade *= 10)
                for (int m : { 1, 2, 5 })
                    if (decade * m > 1 && steps / (decade * m) <= 20000.0)
                    {
                        every = decade * m;
                        break;
                    }
            step *= every;
            const int n = (int) std::floor ((double) (r.end - r.start) / step + 1.0e-6);
            texts.reserve ((size_t) n + 2);
            for (int i = 0; i <= n; ++i)
                texts.push_back (textFor ((float) ((double) r.start + step * i)));
            texts.push_back (textFor (r.end));
        }
        rangeTextWidth = widestText (valueFont(), texts);
        if (fitKey.isNotEmpty() && fitWidths.size() < 4096)
            fitWidths[fitKey] = rangeTextWidth;
    }
    if (! fitLines.isEmpty())
        underLineWidth = widestText (underFont(), std::vector<juce::String> (fitLines.begin(), fitLines.end()));
}

// weight 600 in both languages: the mock's knob value rule outranks its Korean weight rule
juce::Font Knob::valueFont() const { return theme::valueFont (theme::text::knobValue, Weight::semibold); }

void Knob::setValueOnly (bool v)
{
    valueOnly = v;
    setMouseCursor (v ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

juce::Rectangle<float> Knob::dialBounds() const
{
    if (valueOnly)
        return { 0.0f, (float) getHeight() * 0.5f, 0.0f, 0.0f };  // (no dial: the value from the left)
    if (dialOnly)  // the dial alone fills its box (a rack tile's is smaller than a small knob's)
        return getLocalBounds().toFloat().withSizeKeepingCentre ((float) std::min (getWidth(), getHeight()),
                                                                 (float) std::min (getWidth(), getHeight()));
    const float d = (float) (small ? size::knobSmall : size::knob);
    return { 0.0f, ((float) getHeight() - d) * 0.5f, d, d };
}

juce::Rectangle<float> Knob::textBlock() const
{
    const auto under = underLine ? underLine() : juce::String();
    const float x = valueOnly ? 4.0f : dialBounds().getRight() + knobGap;
    // (0.7.2, #60) no caption of its own (its row's caption over it): the value alone, on the dial's middle
    if (caption.isEmpty() && under.isEmpty())
        return { x, ((float) getHeight() - valueLine) * 0.5f, std::max (0.0f, (float) getWidth() - x), valueLine };
    const float h = captionLine + valueLine + (under.isNotEmpty() ? underLineHeight : 0.0f);
    const float y = under.isNotEmpty() ? ((float) getHeight() - h) * 0.5f
                                       : twoLineTop ((float) getHeight(), h, captionLine, labelFont (theme::text::knobCaption), valueLine, valueFont());
    return { x, y, std::max (0.0f, (float) getWidth() - x), h };
}

float Knob::valueShift() const
{
    if ((underLine && underLine().isNotEmpty()) || dialOnly)
        return 0.0f;
    float shift = 0.0f;
    twoLineTop ((float) getHeight(), captionLine + valueLine, captionLine, labelFont (theme::text::knobCaption), valueLine, valueFont(), &shift);
    return shift;
}

int Knob::getIdealWidth() const
{
    if (dialOnly)
        return small ? size::knobSmall : size::knob;
    if (fitted && fitSkin != (int) theme::skin)
        measureFit();
    const auto under = underLine ? underLine() : juce::String();
    const auto value = valueText();
    const auto key = WidthMemo::mix (WidthMemo::mix (WidthMemo::key ({ caption, value, under }, { (uint64_t) minTextWidth, (uint64_t) small }),
                                                     rangeTextWidth),
                                     underLineWidth);
    return widthMemo.get (WidthMemo::mix (key, (uint64_t) valueOnly), [&] {
        const float underWidth = under.isEmpty() ? 0.0f : std::max (widthOf (underFont(), under), underLineWidth);
        const float text = std::max ({ widthOf (labelFont (theme::text::knobCaption), label (caption)), widthOf (valueFont(), value), rangeTextWidth,
                                       underWidth, (float) minTextWidth });
        if (valueOnly)
            return 4 + (int) std::ceil (text) + 6;  // (the value 4 px in, its hover's room after it)
        return (small ? size::knobSmall : size::knob) + (int) knobGap + (int) std::ceil (text);
    });
}

int Knob::getIdealHeight() const
{
    const bool under = underLine && underLine().isNotEmpty();
    if (small && ! under)
        return size::knobSmall;
    return under ? size::knobWithUnderLine : size::knob;
}

juce::Rectangle<int> Knob::getValueTextBounds() const
{
    if (dialOnly)
        return {};
    const auto t = textBlock();
    const float w = widthOf (valueFont(), valueText());
    const float top = caption.isEmpty() && ! (underLine && underLine().isNotEmpty()) ? 0.0f : captionLine;
    return juce::Rectangle<float> (t.getX(), t.getY() + top + valueShift(), w + 4.0f, valueLine).getSmallestIntegerContainer();
}

void Knob::resized()
{
    if (editor.isVisible())
        showEditor();
}

void Knob::paint (juce::Graphics& g)
{
    // (0.7.2, #49) under the mouse (or dragged), a soft ring round the dial: it can be turned, as a key lifts
    if (valueOnly)
    {
        // the value alone: under the mouse (or dragged) a pale field round it, as a list's row
        if (bound() && isEnabled() && (isMouseOverOrDragging() || pressed || hoverForTests))
        {
            g.setColour (theme::mix (theme::ink, theme::well, pressed ? 0.12f : 0.07f));
            theme::fillFace (g, getLocalBounds().toFloat().reduced (0.5f, 2.0f), theme::menuRowRadius());
        }
    }
    else if (bound() && isEnabled() && (isMouseOverOrDragging() || pressed || hoverForTests))
    {
        // (레네, after 0.7.2: the fade knobs' and grey's key knob's ring "짤림") on the dial's own edge, inside the knob
        // (2.5 px out from it, the knob's edge cut it: the dial starts at its left and fills its height)
        const auto ring = dialBounds().reduced (0.75f);
        g.setColour (theme::ink.withAlpha (pressed ? 0.45f : 0.3f));
        if (theme::skin == theme::Skin::purple)
            theme::strokeFace (g, ring, ring.getHeight() * 0.5f, 1.5f);
        else
            g.drawEllipse (ring, 1.5f);
    }
    if (! valueOnly)
        theme::dial (g, dialBounds(), getNormalised(), bipolar, bound());
    if (dialOnly)
        return;
    // black's header band: the volume knob's words in the band's inks
    const auto ink = theme::bandInk (*this, theme::ink), soft = theme::bandSoft (*this, theme::soft);
    auto t = textBlock();
    if (caption.isNotEmpty() || (underLine && underLine().isNotEmpty()))
        drawLine (g, label (caption), t.removeFromTop (captionLine), labelFont (theme::text::knobCaption), soft);
    if (! editor.isVisible())
        drawLine (g, valueText(), t.removeFromTop (valueLine).translated (0.0f, valueShift()), valueFont(), ink);
    else
        t.removeFromTop (valueLine);
    const auto under = underLine ? underLine() : juce::String();
    if (under.isNotEmpty())
        drawLine (g, under, t.removeFromTop (underLineHeight), underFont(), soft);
}

void Knob::mouseMove (const juce::MouseEvent& e)
{
    // (0.7.2, #49) the value: typed into; the dial: dragged up and down, as a sample field's
    setMouseCursor (bound() && getValueTextBounds().contains (e.getPosition()) ? juce::MouseCursor::IBeamCursor
                    : (bound() && isEnabled() && dialBounds().expanded (3.0f).contains (e.position) ? juce::MouseCursor::UpDownResizeCursor
                                                                                                    : juce::MouseCursor::NormalCursor));
}

void Knob::mouseDown (const juce::MouseEvent& e)
{
    pressed = true;
    dragged = false;
    clickOnValue = false;
    dragCancelled = false;
    if (! bound() || ! isEnabled() || e.mods.isPopupMenu())
        return;
    if (onPress)
        onPress();
    if (e.mods.isAltDown() || e.mods.isCommandDown())
    {
        beginEdit();
        exact = true;  // a reset sets every picked slice, as a double-click does
        setValue (defaultValue());
        exact = false;
        endEdit();
        return;
    }
    clickOnValue = getValueTextBounds().contains (e.getPosition());
    dragAnchor = dragPosition (e);
    dragStartValue = getValue();
    fineDrag = e.mods.isShiftDown();
}

// The mouse in the parent's coordinates (the knob's own units): a layout pass that moves the knob mid-drag (a
// control before it changed its width) leaves the distance dragged alone, where the knob's own coordinates would
// jump by the move.
juce::Point<float> Knob::dragPosition (const juce::MouseEvent& e) const
{
    if (auto* parent = getParentComponent())
        return parent->getLocalPoint (this, e.position);
    return e.position;
}

void Knob::mouseDrag (const juce::MouseEvent& e)
{
    if (dragCancelled || ! bound() || ! isEnabled() || e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isCommandDown())
        return;
    if (! dragged && e.getDistanceFromDragStart() < 3)
        return;
    if (! dragged)
    {
        dragged = true;
        beginEdit();
        inGesture = true;
    }
    const auto at = dragPosition (e);
    if (e.mods.isShiftDown() != fineDrag)  // shift pressed or let go mid-drag: carry on from here
    {
        fineDrag = e.mods.isShiftDown();
        dragAnchor = at;
        dragStartValue = getValue();
    }
    // right and up both turn it up
    const float d = (at.x - dragAnchor.x) - (at.y - dragAnchor.y);
    if (mode == Mode::pitch || mode == Mode::pitchParams)
    {
        const auto r = range();
        if (fineDrag)
        {
            setValue (dragStartValue + (float) juce::roundToInt (d / 2.0f));
            if (onFineChange)
                onFineChange();
        }
        else
        {
            const float pxPerSemitone = std::max (4.0f, 200.0f / ((r.end - r.start) / 100.0f));
            setValue (wholeSemitones (dragStartValue, juce::roundToInt (d / pxPerSemitone)));
        }
        return;
    }
    const auto r = range();
    const float n = r.convertTo0to1 (juce::jlimit (r.start, r.end, dragStartValue)) + d / (fineDrag ? 2000.0f : 200.0f);
    setValue (r.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, n)));
}

// a pitch moved by whole semitones keeps its cents: at the end of the range it stops on the last semitone that
// keeps them ("-24 st" from "0 st", not "-24 st -50 ct", which only shift reaches)
float Knob::wholeSemitones (float from, int semitones) const
{
    const auto r = range();
    float v = from + 100.0f * (float) semitones;
    while (v < r.start - 0.5f && v + 100.0f <= r.end + 0.5f)
        v += 100.0f;
    while (v > r.end + 0.5f && v - 100.0f >= r.start - 0.5f)
        v -= 100.0f;
    return v;
}

void Knob::mouseUp (const juce::MouseEvent&)
{
    pressed = false;
    if (std::exchange (dragCancelled, false))
        return;
    if (inGesture)
    {
        endEdit();
        inGesture = false;
    }
    else if (clickOnValue && ! dragged && isEnabled())
        showEditor();
}

void Knob::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || ! bound() || ! isEnabled() || getValueTextBounds().contains (e.getPosition()))
        return;
    beginEdit();
    exact = true;
    setValue (defaultValue());
    exact = false;
    endEdit();
}

void Knob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! bound() || ! isEnabled() || inGesture)
        return;
    const int n = wheel.next (e, w);
    if (n == 0)
        return;
    beginEdit();
    if (mode == Mode::pitch || mode == Mode::pitchParams)
    {
        setValue (e.mods.isShiftDown() ? getValue() + (float) n : wholeSemitones (getValue(), n));
        if (e.mods.isShiftDown() && onFineChange)
            onFineChange();
    }
    else
    {
        const auto r = range();
        if (r.interval >= 1.0f)
        {
            // Step in real-value space so skewed integer knobs (fx_echo_ms, glideKnob) never freeze at low values!
            const float stepVal = e.mods.isShiftDown() ? r.interval : (r.end - r.start >= 200.0f ? std::max (r.interval, std::round ((r.end - r.start) * 0.01f)) : r.interval);
            const float next = r.snapToLegalValue (juce::jlimit (r.start, r.end, getValue() + (float) n * stepVal));
            setValue (next);
        }
        else
        {
            const float step = e.mods.isShiftDown() ? 0.002f : 0.01f;
            setValue (r.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, getNormalised() + (float) n * step)));
        }
    }
    endEdit();
}

void Knob::enablementChanged()
{
    dimWhenDisabled (*this);
    if (! isEnabled())
        editor.setVisible (false);
}

void Knob::showEditor()
{
    if (! bound())
        return;
    auto font = valueFont();
    if (mode == Mode::pitch || mode == Mode::pitchParams)
    {
        const float widest = std::max (widthOf (font, "-24 st -50 ct"), widthOf (font, semitonesAndCents (-24, -50)));
        if (widest > 0.0f)
            font = font.withHorizontalScale (font.getHorizontalScale() * juce::jlimit (0.70f, 1.0f, (float) (getWidth() - 10) / widest));
    }
    styleEditor (editor, font);
    const auto v = getValueTextBounds();
    // over the value line and the room after it (fitRange keeps room for the widest value; a child past the knob's
    // edges would be cut off, its outline too); its top on the value line, so the outline stays off the caption
    // Borrow the dial area while typing a folded semitone/cents pair. Keep the caption and neighbours fixed.
    const int x = mode == Mode::pitch || mode == Mode::pitchParams ? 0 : std::max (0, v.getX() - 4);
    editor.setBounds (x, v.getY(), std::max (0, getWidth() - x), std::min (v.getHeight() + 3, getHeight() - v.getY()));
    if (! editor.isVisible())
    {
        juce::String start;
        if (mode == Mode::param)
            start = param->getText (param->convertTo0to1 (getValue()), 32);
        else if (mode == Mode::custom)
            start = format ? format (getValue()) : juce::String (getValue(), 1);
        else
            start = format ? format (getValue()) : pitchText (juce::roundToInt (getValue()));  // as shown (the drawer's folded pitch)
        editStart = start;
        editor.setText (start, false);  // (as shown, selected: what is typed over it is digits only, 0.5.1)
        editor.setVisible (true);
        editor.grabKeyboardFocus();
        editor.selectAll();
        clickAway.arm (true);
    }
    repaint();
}

void Knob::applyTyped (const juce::String& typed)
{
    // Enter on the text it started with changes nothing (shown values are rounded: "1.23 s", "-inf", "50 %")
    if (typed.trim() == editStart.trim())
    {
        repaint();
        return;
    }
    std::optional<float> v;
    if (parse)
        v = parse (typed);
    else if (mode == Mode::pitch || mode == Mode::pitchParams)
    {
        if (auto c = parsePitch (typed))
            v = (float) *c;
    }
    else if (mode == Mode::param)
    {
        // (0.7.1) no digit (".", "-": the restriction lets them through) is no value: it goes back (a parameter
        // reads it as 0 and the knob jumped there)
        if (typed.containsAnyOf ("0123456789") || typed.containsIgnoreCase ("inf"))
            v = param->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, param->getValueForText (typed.trim())));
    }
    else if (mode == Mode::custom)
    {
        const auto digits = typed.retainCharacters ("0123456789.-+");
        if (digits.containsAnyOf ("0123456789"))
            v = digits.getFloatValue();
    }
    if (v.has_value())
    {
        beginEdit();
        exact = true;
        setValue (*v);
        exact = false;
        endEdit();
    }
    repaint();
}

// === Seg ======================================================================================================

namespace
{
constexpr float segPad = 3.0f;
// each item's room either side of its word (tight: 9 before 0.5.1's fourth play-as word); (0.6.4) purple's wide face
// keeps a little more, its picked pill's border and drop eat into it ("누르는 동안" ran edge to edge on Windows)
float segItemRoom (bool tight) { return theme::skin == theme::Skin::purple ? (tight ? 7.0f : 16.0f) : (tight ? 7.0f : 13.0f); }  // (0.7.3: tight alike in every skin)
}

Seg::Seg (juce::StringArray l) : labels (std::move (l)) { disabled.resize ((size_t) labels.size(), false); }

Seg::~Seg() = default;

juce::Rectangle<float> Seg::itemArea (int i) const
{
    const auto all = itemBounds();
    return i >= 0 && i < (int) all.size() ? all[(size_t) i] : juce::Rectangle<float>();
}

void Seg::setLabels (juce::StringArray l)
{
    labels = std::move (l);
    disabled.resize ((size_t) labels.size(), false);
    repaint();
}

void Seg::setSizingLabels (std::vector<juce::StringArray> words)
{
    sizing = std::move (words);
    sizingMemo.assign (sizing.size(), WidthMemo());
    sizingKey.clear();
    for (const auto& item : sizing)
    {
        auto key = WidthMemo::seed;
        for (const auto& w : item)
            key = WidthMemo::mix (key, w);
        sizingKey.push_back (key);
    }
    repaint();
}

void Seg::bind (juce::RangedAudioParameter* p, std::vector<int> valueOfItem)
{
    attachment.reset();
    getIndex = nullptr;
    setIndex = nullptr;
    param = p;
    order = std::move (valueOfItem);
    if (param != nullptr)
    {
        attachment = std::make_unique<juce::ParameterAttachment> (*param, [this] (float real) {
            const int value = juce::roundToInt (real);
            const auto it = std::find (order.begin(), order.end(), value);
            index = it != order.end() ? (int) std::distance (order.begin(), it) : value;
            repaint();
        });
        attachment->sendInitialUpdate();
    }
    repaint();
}

void Seg::bind (std::function<int()> get, std::function<void (int)> set)
{
    attachment.reset();
    param = nullptr;
    getIndex = std::move (get);
    setIndex = std::move (set);
    repaint();
}

void Seg::setItemEnabled (int i, bool enabled)
{
    if (i >= 0 && i < (int) disabled.size() && disabled[(size_t) i] == enabled)
    {
        disabled[(size_t) i] = ! enabled;
        repaint();
    }
}

void Seg::setCompact (bool c)
{
    compact = c;
    repaint();
}

void Seg::setTight (bool t)
{
    if (tight != t)
    {
        tight = t;
        repaint();
    }
}

int Seg::getSelected() const
{
    if (getIndex)
        return getIndex();
    return param != nullptr ? index : -1;
}

float Seg::itemTextWidth (int i) const
{
    // the wider of the two weights, so a pick never moves its neighbours (stacked: the wider line, in the small size)
    auto width = [this] (const juce::String& s) {
        if (stacked && stackedLines (s).size() > 1)
        {
            float w = 0.0f;
            for (const auto& l : stackedLines (s))
                w = std::max ({ w, widthOf (semibold (theme::text::small), ui (l)), emphasisWidth (ui (l), theme::text::small) });
            return w;
        }
        return std::max (widthOf (semibold (theme::text::base), ui (s)), emphasisWidth (ui (s), theme::text::base));
    };
    float w = width (labels[i]);
    if (i < (int) sizing.size() && ! sizing[(size_t) i].isEmpty())
    {
        // (in whole pixels up: the memo keeps ints; measured once per language and skin, not per label)
        w = std::max (w, (float) sizingMemo[(size_t) i].get (sizingKey[(size_t) i], [&] {
            float most = 0.0f;
            for (const auto& s : sizing[(size_t) i])
                most = std::max (most, width (s));
            return (int) std::ceil (most);
        }));
    }
    return w;
}

int Seg::getIdealWidth() const
{
    if (stagePair) return 110;
    if (deckStyle)
        return deck::segIdealWidth (labels, deckCurve);
    auto key = WidthMemo::seed;
    for (const auto& l : labels)
        key = WidthMemo::mix (key, l);
    for (auto k : sizingKey)
        key = WidthMemo::mix (key, k);
    key = WidthMemo::mix (key, (uint64_t) (tight ? 1 : 0) + (stacked ? 2 : 0));
    return widthMemo.get (key, [this] {
        float w = 2.0f * segPad;
        for (int i = 0; i < labels.size(); ++i)
            w += itemTextWidth (i) + 2.0f * segItemRoom (tight);
        return (int) std::ceil (w);
    });
}

void Seg::setDeck (bool curve)
{
    deckStyle = true;
    deckCurve = curve;
    setPaintingIsUnclipped (true);
    repaint();
}

void Seg::setEven (bool e)
{
    even = e;
    repaint();
}

void Seg::setStacked (bool s)
{
    if (s == stacked)
        return;
    stacked = s;
    repaint();
}

std::vector<juce::Rectangle<float>> Seg::itemBounds() const
{
    if (deckStyle)
        return deck::segItems (getLocalBounds().toFloat(), labels, deckCurve);
    std::vector<juce::Rectangle<float>> out;
    const auto r = getLocalBounds().toFloat().reduced (segPad);
    if (even && labels.size() > 0)
    {
        const float w = r.getWidth() / (float) labels.size();
        for (int i = 0; i < labels.size(); ++i)
            out.emplace_back (r.getX() + w * (float) i, r.getY(), w, r.getHeight());
        return out;
    }
    float total = 0.0f;
    for (int i = 0; i < labels.size(); ++i)
        total += itemTextWidth (i) + 2.0f * segItemRoom (tight);
    // too little room is shared out in proportion; when fill is set, extra room is split evenly so fixed-width segs have no empty right gutter
    const float k = total > r.getWidth() && total > 0.0f ? r.getWidth() / total : 1.0f;
    const float extra = (fill && r.getWidth() > total && labels.size() > 0) ? (r.getWidth() - total) / (float) labels.size() : 0.0f;
    float x = r.getX();
    for (int i = 0; i < labels.size(); ++i)
    {
        const float w = (itemTextWidth (i) + 2.0f * segItemRoom (tight)) * k + extra;
        out.emplace_back (x, r.getY(), w, r.getHeight());
        x += w;
    }
    return out;
}

int Seg::itemAt (juce::Point<int> p) const
{
    const auto items = itemBounds();
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].expanded (0.0f, segPad).contains (p.toFloat()))
            return (int) i;
    return -1;
}

void Seg::paint (juce::Graphics& g)
{
    if (deckStyle)
    {
        deck::paintSeg (g, getLocalBounds().toFloat(), labels, getSelected(), deckCurve);
        return;
    }
    if (! stagePair)
        theme::drawWell (g, getLocalBounds().toFloat(), 14.0f, wellFill);
    const int picked = getSelected();
    auto items = itemBounds();
    if (stagePair)
        for (auto& item : items)
        {
            item = item.reduced (2.0f, 0.0f);
            theme::drawWell (g, item, 14.0f, wellFill);
        }
    // (0.7.2, #49) the item under the mouse a pale fill, as a list's row: first, 1.5 px in, so the picked one (its edge,
    // its drop) is drawn over it (레네, after 0.7.2: "all 에 마우스커서를 올리면 slice 단일을 겹침")
    const int hovered = hover >= 0 ? hover : hoverForTests;
    if (hovered >= 0 && hovered < (int) items.size() && hovered != picked && ! disabled[(size_t) hovered] && isEnabled())
    {
        const auto hbox = items[(size_t) hovered].reduced (1.5f);
        g.setColour (theme::mix (theme::pick, theme::well, theme::isDark() ? 0.14f : 0.12f));
        theme::fillFace (g, hbox, theme::menuRowRadius());
        g.setColour (theme::mix (theme::pick, theme::ink, 0.40f).withAlpha (theme::isDark() ? 0.28f : 0.24f));
        theme::strokeFace (g, hbox.reduced (0.5f), theme::menuRowRadius() - 0.5f, 1.0f);
    }
    for (int i = 0; i < (int) items.size(); ++i)
    {
        const auto item = items[(size_t) i];
        const bool on = i == picked || (stagePair && picked == 2);
        const bool off = disabled[(size_t) i];
        if (on && markPick)
        {
            g.setColour (theme::ink);
            theme::strokeFace (g, item.reduced (1.0f), theme::menuRowRadius(), 1.5f);
        }
        else if (on)
            theme::pickedItem (g, item);
        auto colour = on ? (markPick ? theme::ink : theme::pickText) : (i == hovered && ! off ? theme::ink : theme::soft);
        if (off)
            colour = colour.withMultipliedAlpha (disabledAlpha);
        const auto lines = stacked ? stackedLines (labels[i]) : juce::StringArray { labels[i] };
        const float px = lines.size() > 1 ? theme::text::small : theme::text::base;
        for (int l = 0; l < lines.size(); ++l)
        {
            // (two lines: each in a line box, the pair centred on the item)
            const float step = px * stackedLineGap, cy = item.getCentreY() + ((float) l - 0.5f * (float) (lines.size() - 1)) * step;
            const auto box = lines.size() > 1 ? item.withHeight (step).withCentre ({ item.getCentreX(), cy }) : item;
            if (on)
                drawEmphasis (g, ui (lines[l]), box, px, colour, juce::Justification::centred);
            else
                drawLine (g, ui (lines[l]), box, semibold (px), colour, juce::Justification::centred);
        }
        // (0.7.0) the step dots, under the word: ● the step it is on, ○ the other
        if ((size_t) i < dots.size() && dots[(size_t) i].first > 0)
        {
            const int count = dots[(size_t) i].first, lit = dots[(size_t) i].second;
            const float r = 1.6f, gap = 5.0f, y = item.getBottom() - 2.5f;  // (0.7.1, 레네: 2 px lower, off the word)
            const float x0 = item.getCentreX() - gap * (float) (count - 1) * 0.5f;
            g.setColour (colour);
            for (int k = 0; k < count; ++k)
            {
                const juce::Rectangle<float> dot (x0 + gap * (float) k - r, y - r, 2.0f * r, 2.0f * r);
                if (k == lit)
                    g.fillEllipse (dot);
                else
                    g.drawEllipse (dot.reduced (0.4f), 0.8f);
            }
        }
    }
}

void Seg::setItemDots (int index, int count, int lit)
{
    if (index < 0)
        return;
    if ((size_t) index >= dots.size())
        dots.resize ((size_t) index + 1, { 0, 0 });
    if (dots[(size_t) index] == std::pair<int, int> { count, lit })
        return;
    dots[(size_t) index] = { count, lit };
    repaint();
}

void Seg::mouseMove (const juce::MouseEvent& e)
{
    const int i = isEnabled() ? itemAt (e.getPosition()) : -1;
    const bool clickable = i >= 0 && ! disabled[(size_t) i] && (i != getSelected() || ((size_t) i < dots.size() && dots[(size_t) i].first > 0 && onReclick));
    setMouseCursor (clickable ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    if (i != hover)
    {
        hover = i;
        repaint();
        if (onHover)
            onHover (i);
    }
}

void Seg::mouseExit (const juce::MouseEvent&)
{
    hover = -1;
    repaint();
    if (onHover)
        onHover (-1);
}

void Seg::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    int i = itemAt (e.getPosition());
    if (i < 0 || disabled[(size_t) i])
        return;
    if (stagePair)
    {
        const int current = getSelected();
        if (current == i) return; // The lamp bypasses the entire chain.
        i = current == 2 ? 1 - i : 2;
    }
    if (i == getSelected() && onReclick)
    {
        onReclick (i);
        repaint();
        return;
    }
    if (setIndex)
        setIndex (i);
    else if (param != nullptr && attachment != nullptr)
        attachment->setValueAsCompleteGesture ((float) (i < (int) order.size() ? order[(size_t) i] : i));
    else
        return;
    repaint();
    if (onChange)
        onChange (i);
}

void Seg::enablementChanged() { dimWhenDisabled (*this); }

namespace
{
// Keys, switches and dropdowns draw their hard shadow (and a pressed face) up to 3 px outside their bounds. JUCE
// repaints just the bounds when a component moves, hides or fades, which would leave the old shadow behind or the
// new one unpainted: this repaints the old and the new outside area in the parent.
void repaintWithShadow (juce::Component& c, juce::Rectangle<int>& painted, int reach = size::shadow + 1)
{
    auto* parent = c.getParentComponent();
    if (parent == nullptr)
    {
        painted = {};
        c.repaint();
        return;
    }
    const auto now = c.isVisible() ? c.getBounds().expanded (reach) : juce::Rectangle<int>();
    if (! painted.isEmpty() && painted != now)
        parent->repaint (painted);
    if (! now.isEmpty())
        parent->repaint (now);
    painted = now;
}
} // namespace

// === Toggle ===================================================================================================

Toggle::Toggle (juce::String t) : text (std::move (t))
{
    setPaintingIsUnclipped (true);  // purple's drop hangs 2 px under it (0.4.1: cut flat, the pill lost its foot)
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

Toggle::~Toggle() = default;

void Toggle::setText (const juce::String& t)
{
    text = t;
    if (glyph != 0)
        setTooltip (does.isEmpty() ? text : text + ": " + does);  // (an icon key: its words in its tip)
    repaintAll();
}

void Toggle::setDoes (const juce::String& words)
{
    does = words;
    if (glyph != 0)
        setTooltip (does.isEmpty() ? text : text + ": " + does);
}

void Toggle::bind (juce::RangedAudioParameter* p)
{
    attachment.reset();
    getOn = nullptr;
    setOn = nullptr;
    param = p;
    if (param != nullptr)
    {
        attachment = std::make_unique<juce::ParameterAttachment> (*param, [this] (float real) {
            on = real >= 0.5f;
            repaintAll();
        });
        attachment->sendInitialUpdate();
    }
    repaintAll();
}

void Toggle::bind (std::function<bool()> get, std::function<void (bool)> set)
{
    attachment.reset();
    param = nullptr;
    getOn = std::move (get);
    setOn = std::move (set);
    repaintAll();
}

void Toggle::setCompact (bool c)
{
    compact = c;
    repaintAll();
}

bool Toggle::isOn() const { return getOn ? getOn() : on; }

// the signs on keys and icon toggles: a 10 px sign from x, centred on cy, in ink (0.7.1: one painter for both).
// (0.7.2, #55) from the one table (Icons.h): drawn in a 12 px box round the 10 px place (the grid's margin), purple on
// its cells; the stepper's chevrons are theme::stepArrow's
static void paintGlyph (juce::Graphics& g, Key::Glyph glyph, float x, float cy, juce::Colour ink, bool on)
{
    using G = Key::Glyph;
    if (glyph == G::stepPrev || glyph == G::stepNext)
    {
        theme::stepArrow (g, { x + 5.0f, cy }, glyph == G::stepNext, ink);
        return;
    }
    if (glyph == G::magnet)
    {
        // Crisp horseshoe magnet across all skins (including spc/sfc Night where keyLav is dark)
        juce::Path u;
        u.startNewSubPath (x + 1.6f, cy - 6.0f);
        u.lineTo (x + 1.6f, cy + 0.8f);
        u.addCentredArc (x + 5.0f, cy + 0.8f, 3.4f, 3.4f, 0.0f, 1.5f * pi, 0.5f * pi);
        u.lineTo (x + 8.4f, cy - 6.0f);
        g.setColour (ink);
        g.strokePath (u, juce::PathStrokeType (3.4f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
        for (const float px : { x - 0.4f, x + 6.4f })
        {
            const juce::Rectangle<float> pole (px, cy - 7.0f, 4.0f, 4.4f);
            g.setColour (ink.getPerceivedBrightness() > 0.5f ? juce::Colour (0xff262038) : juce::Colour (0xfff6f1e7));
            g.fillRect (pole);
            g.setColour (ink);
            g.drawRect (pole, 1.2f);
        }
        return;
    }
    icons::Id id = icons::Id::stop;
    switch (glyph)
    {
        case G::play: id = icons::Id::play; break;
        case G::hold: id = icons::Id::hold; break;
        case G::scissors: id = icons::Id::scissors; break;
        case G::rechop: id = icons::Id::rechop; break;
        case G::normalize: id = icons::Id::normalize; break;
        case G::record: id = icons::Id::record; break;
        case G::magnet: id = icons::Id::magnet; break;
        case G::reverse: id = icons::Id::reverse; break;
        case G::skip: id = icons::Id::skip; break;
        case G::stereo: id = on ? icons::Id::stereoOn : icons::Id::stereo; break;
        case G::cueBack: id = icons::Id::cueBack; break;
        default: break;  // stop, the cue's dot: a block
    }
    // the record dot: the skin's LED while it records or waits for the bar (0.7.2, #67)
    icons::draw (g, id, { x - 1.0f, cy - 6.0f, 12.0f, 12.0f }, glyph == G::record && on ? theme::led : ink);
}

int Toggle::getIdealWidth() const
{
    if (glyph != 0)
        return compact ? size::compact : 38;  // Match the adjacent compact icon keys.
    // Flipper 2.0 lit toggle button (no left lamp dot -> cleaner & frees +34 px for sample info!)
    return widthMemo.get (WidthMemo::key ({ text, stacked ? "2" : "1" }), [this] {
        float tw = 0.0f;
        const auto lines = stacked ? stackedLines (text) : juce::StringArray { text };
        for (const auto& l : lines)
            tw = std::max (tw, widthOf (semibold (lines.size() > 1 ? theme::text::small : theme::text::base), ui (l)));
        return (int) std::ceil (tw + 24.0f);
    });
}

void Toggle::setGlyph (int keyGlyph)
{
    glyph = keyGlyph;
    setTooltip (glyph != 0 ? (does.isEmpty() ? text : text + ": " + does) : juce::String());
    repaintAll();
}

void Toggle::paint (juce::Graphics& g)
{
    if (glyph != 0)
    {
        theme::KeyLook k;
        k.on = isOn();
        k.hover = isMouseOver() && isEnabled();
        k.shadowOffset = (float) size::shadow;
        const auto face = theme::keyFace (g, getLocalBounds().toFloat(), k);
        auto ink = theme::keyInk (k.on);
        if (! isEnabled())
            ink = ink.withMultipliedAlpha (disabledAlpha);
        paintGlyph (g, (Key::Glyph) glyph, std::round (face.getCentreX() - 5.0f), std::round (face.getCentreY()), ink, k.on);
        return;
    }
    // Flipper 2.0 full-lit studio toggle button: illuminates cleanly in theme::pick when ON!
    const bool lit = isOn();
    theme::KeyLook k;
    k.on = lit;
    k.hover = isMouseOver() && isEnabled();
    k.switchPill = true;
    const auto face = theme::keyFace (g, getLocalBounds().toFloat(), k);
    auto textCol = theme::keyInk (lit);
    if (! isEnabled())
        textCol = textCol.withMultipliedAlpha (disabledAlpha);
    // Subtle SP-1200 red LED pip in top-right corner when ON on the 1200 skin
    if (lit && theme::skin == theme::Skin::black && face.getWidth() >= 34.0f)
    {
        g.setColour (theme::led);
        g.fillEllipse (face.getRight() - 7.0f, face.getY() + 4.0f, 3.6f, 3.6f);
    }
    auto f = semibold (face.getHeight() < 22.0f ? theme::text::small : theme::text::base);
    for (int i = 0; i < 8; ++i)
    {
        const auto [up, down] = inkOverhang (f, face.getHeight());
        if (up + down <= 0.0f || f.getHeight() <= 8.0f)
            break;
        f = f.withHeight (f.getHeight() - 0.5f);
    }
    const auto lines = stacked ? stackedLines (text) : juce::StringArray { text };
    if (lines.size() > 1)
    {
        const auto fs = semibold (theme::text::small);
        const float step = theme::text::small * stackedLineGap;
        for (int l = 0; l < 2; ++l)
            drawLine (g, ui (lines[l]), face.withHeight (step).withCentre ({ face.getCentreX(), face.getCentreY() + ((float) l - 0.5f) * step }), fs, textCol,
                      juce::Justification::centred);
        return;
    }
    drawLine (g, ui (text), face, f, textCol, juce::Justification::centred);
}

void Toggle::setStacked (bool s)
{
    if (s == stacked)
        return;
    stacked = s;
    repaintAll();
}

void Toggle::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    const bool next = ! isOn();
    if (setOn)
        setOn (next);
    else if (param != nullptr && attachment != nullptr)
        attachment->setValueAsCompleteGesture (next ? 1.0f : 0.0f);
    else
        return;
    repaintAll();
    if (onChange)
        onChange (next);
}

void Toggle::repaintAll() { repaintWithShadow (*this, painted); }

void Toggle::parentHierarchyChanged()
{
    painted = {};  // that area belonged to the old parent
    repaintAll();
}

void Toggle::enablementChanged()
{
    dimWhenDisabled (*this);
    setMouseCursor (isEnabled() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

// === Key ======================================================================================================

Key::Key (juce::String t) : text (std::move (t))
{
    setPaintingIsUnclipped (true);  // the shadow and the pressed face reach 3 px past the bounds
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void Key::setText (const juce::String& t)
{
    if (t == text)
        return;  // the editor sets its texts every tick: unchanged, nothing repaints
    text = t;
    repaintAll();
}

void Key::setIcon (theme::Icon i, bool ledColour)
{
    if (icon == i && led == ledColour)
        return;
    icon = i;
    led = ledColour;
    repaintAll();
}

void Key::clearIcon()
{
    icon.reset();
    repaintAll();
}

void Key::setGlyph (Glyph g)
{
    if (g != glyph)
    {
        glyph = g;
        repaintAll();
    }
}

void Key::setSmall (bool s)
{
    small = s;
    repaintAll();
}

void Key::setCompact (bool c)
{
    compact = c;
    repaintAll();
}

void Key::setOn (bool o)
{
    if (on != o)
    {
        on = o;
        repaintAll();
    }
}

void Key::setPressed (bool p)
{
    if (down != p)
    {
        down = p;
        repaintAll();
    }
}

int Key::getIdealWidth() const
{
    if (deckStyle)
    {
        deck::KeyState k;
        k.text = text;
        k.icon = (deck::Icon) deckIcon;
        k.hold = deckHold;
        k.cue = deckCue;
        return deck::keyIdealWidth (k);
    }
    if (headerIcon) return 28;
    if (transport) return 12 + keyGlyphRoom + (int) std::ceil (widthOf (semibold (theme::text::base), ui (text)));
    if (icon.has_value())
        return small ? size::smallIconKey : size::iconKey;
    if ((glyph == Glyph::stepPrev || glyph == Glyph::stepNext) && text.isEmpty())
        return (small ? 22 : 34) + 6;  // (0.7.2: as wide as the "‹" key it replaces)
    if (glyph != Glyph::none && text.isEmpty())
        return small ? 30 : 38;  // the sign alone (the record row's ▶ and ■, 0.5.0 step 7)
    return widthMemo.get (WidthMemo::key ({ text }, { (uint64_t) small, (uint64_t) glyph }), [this] {
        return (small ? 22 : 34) + (glyph != Glyph::none ? keyGlyphRoom : 0) + (int) std::ceil (widthOf (semibold (theme::text::base), ui (text)));
    });
}

bool Key::iconOnly() const
{
    if (deckStyle)
        return deckIcon != 0 && text.isEmpty();
    return icon.has_value() || (glyph != Glyph::none && text.isEmpty());
}

void drawGlyph (juce::Graphics& g, Key::Glyph glyph, float x, float cy, juce::Colour ink) { paintGlyph (g, glyph, x, cy, ink, false); }

bool isIconOnly (const juce::Component& c)
{
    if (auto* k = dynamic_cast<const Key*> (&c))
        return k->iconOnly();
    if (auto* t = dynamic_cast<const Toggle*> (&c))
        return t->iconOnly();
    if (auto* d = dynamic_cast<const Dice*> (&c))
        return d->iconOnly();
    return false;
}

void Key::setPill (bool b)
{
    pill = b;
    repaintAll();
}

void Key::repaintAll() { repaintWithShadow (*this, painted, deckStyle ? 12 : size::shadow + 1); }

void Key::setDeck (int icon, bool hasLed, bool hold, bool cue)
{
    deckStyle = true;
    deckIcon = icon;
    deckLed = hasLed;
    deckHold = hold;
    deckCue = cue;
    repaintAll();
}

void Key::alphaChanged() { repaintAll(); }

void Key::parentHierarchyChanged()
{
    painted = {};  // that area belonged to the old parent
    repaintAll();
}

void Key::paint (juce::Graphics& g)
{
    if (deckStyle)
    {
        deck::KeyState k;
        k.text = text;
        k.icon = (deck::Icon) deckIcon;
        k.led = deckLed;
        k.lit = on;
        k.down = down && isEnabled();
        k.hold = deckHold;
        k.cue = deckCue;
        k.hover = isMouseOver() && isEnabled() && ! k.down;
        deck::paintKey (g, getLocalBounds().toFloat(), k);
        return;
    }
    theme::KeyLook k;
    k.on = on;
    k.hover = isMouseOver() && isEnabled();
    k.pressed = down && isEnabled();
    k.shadowOffset = (float) size::shadow;
    k.switchPill = pill;
    // (0.7.2, #58) bare: the sign on its parent's well, ink under the mouse, a little softer at rest (a field's arrows)
    auto face = bare ? getLocalBounds().toFloat() : theme::keyFace (g, getLocalBounds().toFloat(), k);
    if (statusLamp)
    {
        const auto lamp = juce::Rectangle<float> (face.getX() + 6.0f, face.getCentreY() - 2.5f, 5.0f, 5.0f);
        const auto col = theme::keyInk (on);
        g.setColour (col.withAlpha (on ? 1.0f : 0.48f));
        if (on) g.fillEllipse (lamp); else g.drawEllipse (lamp, 1.0f);
        face.removeFromLeft (10.0f);
    }
    auto ink = bare ? (k.hover || k.pressed ? theme::ink : theme::ink.withAlpha (0.75f)) : theme::keyInk (on);
    if (transport)
    {
        // A steady stop key is visible even when the transport is armed and silent.
        auto colour = on ? juce::Colour (0xffb52940) : theme::pick;
        if (k.pressed) colour = colour.darker (0.18f);
        else if (k.hover) colour = colour.brighter (0.08f);
        g.setColour (colour);
        theme::fillFace (g, face.reduced (0.5f), 5.0f);
        if (on) ink = juce::Colours::white;
        else ink = theme::pickText;
    }
    if (icon.has_value())
        theme::pixelIcon (g, *icon, face.withSizeKeepingCentre (14.0f, 14.0f), led ? theme::led : ink);
    else if (glyph != Glyph::none)
    {
        // the sign and the words centred together: a 10 px sign, 6 px, the words
        const auto f = semibold (theme::text::base);
        const auto words = ui (text);
        const float w = words.isEmpty() ? 10.0f : (float) keyGlyphRoom + widthOf (f, words);  // (the sign alone: centred)
        const float x = std::round (face.getCentreX() - w * 0.5f), cy = std::round (face.getCentreY());
        g.setColour (ink);
        paintGlyph (g, glyph, x, cy, ink, isOn());
        drawLine (g, words, face.withLeft (x + (float) keyGlyphRoom).withWidth (w - (float) keyGlyphRoom + 2.0f), f, ink,
                  juce::Justification::centredLeft);
    }
    else
    {
        const auto f = semibold (theme::text::base);
        const auto words = ui (text);
        if (widthOf (f, words) > face.getWidth() - 10.0f)
        {
            g.setFont (f);
            g.setColour (ink);
            g.drawText (words, face.reduced (5.0f, 0.0f), juce::Justification::centred, true);
        }
        else
            drawLine (g, words, face, f, ink, juce::Justification::centred);
    }
}

void Key::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    down = true;
    repaintAll();
    if (onPress)
        onPress (true);
}

void Key::mouseDrag (const juce::MouseEvent& e)
{
    if (onPress)
        return;  // (a held key stays held until the mouse lets go, wherever it goes)
    const bool inside = isEnabled() && getLocalBounds().contains (e.getPosition()) && ! e.mods.isPopupMenu();
    if (inside != down)
    {
        down = inside;
        repaintAll();
    }
}

void Key::mouseUp (const juce::MouseEvent& e)
{
    const bool fire = down && isEnabled() && getLocalBounds().contains (e.getPosition());
    releasePress();
    if (fire && onClick)
        onClick();  // last: it may delete this key
}

void Key::releasePress()
{
    if (! down)
        return;
    down = false;
    repaintAll();
    if (onPress)
        onPress (false);
}

void Key::visibilityChanged()
{
    if (! isVisible())
        releasePress();
    repaintAll();
}

void Key::enablementChanged()
{
    releasePress();
    dimWhenDisabled (*this);
    setMouseCursor (isEnabled() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    repaintAll();
}

// === Dice =====================================================================================================

namespace
{
constexpr float diePad = 11.0f, dieSize = 16.0f, dieGap = 7.0f;
const int tumble[] { 3, 6, 2, 5, 1, 4 };  // the faces a roll shows, in turn (the same every time)
} // namespace

int Dice::pipsFor (double c) { return 1 + (int) std::lround (juce::jlimit (0.0, 1.0, std::isfinite (c) ? c : 0.0) * 5.0); }

Dice::Dice (juce::String t) : text (std::move (t))
{
    setPaintingIsUnclipped (true);  // the shadow and the pressed face reach 3 px past the bounds
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

Dice::~Dice() { stopTimer(); }

void Dice::setText (const juce::String& t)
{
    if (t == text)
        return;
    text = t;
    repaintAll();
}

void Dice::setChaos (double c)
{
    c = std::isfinite (c) ? juce::jlimit (0.0, 1.0, c) : 0.0;
    const bool redraw = pipsFor (c) != pipsFor (chaos);
    chaos = c;
    if (redraw)
        repaintAll();
}

int Dice::getIdealWidth() const
{
    // border 2, padding 9, die 16, gap 7, text, padding 12, border 2
    if (text.isEmpty())
        return size::compact;  // 16 px die centred in the same square as the adjacent icons
    return widthMemo.get (WidthMemo::key ({ text }), [this] { return 48 + (int) std::ceil (widthOf (semibold (theme::text::base), ui (text))); });
}

juce::Rectangle<int> Dice::getDieBounds() const
{
    const float x = text.isEmpty() ? std::round (((float) getWidth() - (float) widgets::size::shadow - dieSize) * 0.5f) : diePad;  // (alone: centred on its face)
    return juce::Rectangle<float> (x, ((float) getHeight() - dieSize) * 0.5f, dieSize, dieSize).getSmallestIntegerContainer();
}

double Dice::elapsedMs() const { return held ? rollStart : juce::Time::getMillisecondCounterHiRes() - rollStart; }  // held: the test's moment

void Dice::roll()
{
    if (rolling)
        return;
    rolling = true;
    held = false;
    rollStart = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (60);
    repaintAll();
}

void Dice::landNow()
{
    if (! rolling)
        return;
    stopTimer();
    rolling = held = false;
    repaintAll();
    if (onLanded)
        onLanded();  // last: it may change this die
}

void Dice::rollForTests (int msAgo)
{
    stopTimer();
    rolling = held = true;
    rollStart = (double) msAgo;
    repaintAll();
}

void Dice::setDragForTests (bool on)
{
    down = dragging = on;
    repaintAll();
}

void Dice::timerCallback()
{
    if (elapsedMs() >= (double) rollMs)
        landNow();
    else
        repaintAll();
}

void Dice::repaintAll() { repaintWithShadow (*this, painted); }

void Dice::parentHierarchyChanged()
{
    painted = {};
    repaintAll();
}

void Dice::enablementChanged()
{
    down = dragging = false;
    dimWhenDisabled (*this);
    setMouseCursor (isEnabled() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    repaintAll();
}

void Dice::paint (juce::Graphics& g)
{
    theme::KeyLook k;
    k.hover = isMouseOver() && isEnabled();
    k.pressed = down && isEnabled();
    k.shadowOffset = (float) size::shadow;
    const auto face = theme::keyFace (g, getLocalBounds().toFloat(), k);
    theme::DieLook d;
    d.pips = pipsFor (chaos);
    if (rolling)
    {
        // the faces go by fast, then slow down; the last fifth shows where it lands
        const double t = juce::jlimit (0.0, 1.0, elapsedMs() / (double) rollMs);
        const auto step = (int) std::floor (std::sqrt (t) * 9.0);
        d.rolling = t < 0.8;
        if (d.rolling)
            d.pips = tumble[(size_t) (step + d.pips) % 6];
        const double ease = 1.0 - std::pow (1.0 - t, 3.0);
        d.angle = (float) ((1.0 - ease) * juce::MathConstants<double>::twoPi * 1.25);  // spins back to upright
        d.hop = (float) (std::sin (t * juce::MathConstants<double>::pi) * 3.0);
        if (theme::skin != theme::Skin::clean)
            d.hop = d.rolling ? (step % 2 == 0 ? 1.0f : -1.0f) : 0.0f;  // a shake, not a spin
    }
    const juce::Rectangle<float> box (text.isEmpty() ? std::round (face.getCentreX() - dieSize * 0.5f) : face.getX() + diePad, face.getCentreY() - dieSize * 0.5f,
                                      dieSize, dieSize);  // (0.7.1 sweep: alone, centred)
    theme::die (g, box, d);
    drawLine (g, ui (text), face.withTrimmedLeft (diePad + dieSize + dieGap), semibold (theme::text::base), theme::keyInk (false));
}

void Dice::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    down = true;
    dragging = false;
    repaintAll();
}

void Dice::mouseDrag (const juce::MouseEvent& e)
{
    if (! down || ! isEnabled())
        return;
    if (! dragging && e.getDistanceFromDragStart() < 4)
        return;  // a click that wobbled
    dragging = true;
    const double c = juce::jlimit (0.0, 1.0, std::round ((double) e.getDistanceFromDragStart() / (double) dragRange * 100.0) / 100.0);
    setChaos (c);
    if (onDrag)
        onDrag (c);
}

void Dice::mouseUp (const juce::MouseEvent& e)
{
    if (! down)
        return;
    const bool wasDrag = dragging, inside = getLocalBounds().contains (e.getPosition());
    down = dragging = false;
    repaintAll();
    if (! isEnabled())
        return;
    if (wasDrag)
    {
        if (onDragEnd)
            onDragEnd (chaos);  // last: it may change this die
    }
    else if (inside && onClick)
        onClick();
}

// === ClipKey ==================================================================================================

ClipKey::ClipKey (juce::String t) : text (std::move (t))
{
    setPaintingIsUnclipped (true);  // the shadow and the pressed face reach 3 px past the bounds
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
}

void ClipKey::setText (const juce::String& t)
{
    if (t == text)
        return;
    text = t;
    repaintAll();
}

void ClipKey::setCompact (bool c)
{
    if (c != compact)
    {
        compact = c;
        repaintAll();
    }
}

juce::String ClipKey::getTooltip()
{
    const auto how = SettableTooltipClient::getTooltip();
    if (! compact || text.isEmpty())
        return how;
    return how.isEmpty() ? text : text + juce::String::fromUTF8 (": ") + how;
}

int ClipKey::getFullWidth() const
{
    // the die key's measures with a wider picture: border 2, padding 9, clip 20, gap 7, text, padding 12, border 2
    return widthMemo.get (WidthMemo::key ({ text }), [this] { return 52 + (int) std::ceil (widthOf (semibold (theme::text::base), ui (text))); });
}

juce::Rectangle<int> ClipKey::getClipBounds() const
{
    return juce::Rectangle<float> (diePad, std::round (((float) getHeight() - theme::clipHeight) * 0.5f), theme::clipWidth, theme::clipHeight)
        .getSmallestIntegerContainer();
}

void ClipKey::setPressed (bool p)
{
    if (down != p)
    {
        down = p;
        repaintAll();
    }
}

void ClipKey::repaintAll() { repaintWithShadow (*this, painted); }

void ClipKey::parentHierarchyChanged()
{
    painted = {};
    repaintAll();
}

void ClipKey::enablementChanged()
{
    down = false;
    dimWhenDisabled (*this);
    setMouseCursor (isEnabled() ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    repaintAll();
}

void ClipKey::paint (juce::Graphics& g)
{
    theme::KeyLook k;
    k.hover = isMouseOver() && isEnabled();
    k.pressed = down && isEnabled();
    k.shadowOffset = (float) size::shadow;
    const auto face = theme::keyFace (g, getLocalBounds().toFloat(), k);
    theme::clip (g, { face.getX() + diePad, face.getCentreY() - theme::clipHeight * 0.5f, theme::clipWidth, theme::clipHeight });
    if (! compact)
        drawLine (g, ui (text), face.withTrimmedLeft (diePad + theme::clipWidth + dieGap), semibold (theme::text::base), theme::keyInk (false));
}

void ClipKey::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    down = true;
    repaintAll();
}

void ClipKey::mouseDrag (const juce::MouseEvent& e)
{
    if (! down || ! isEnabled() || e.getDistanceFromDragStart() < dragStart)
        return;
    // the drag leaves with the file: the key stands up again, and the mouse-up after it (if one comes) is no click
    down = false;
    repaintAll();
    if (onDragOut)
        onDragOut();
}

void ClipKey::mouseUp (const juce::MouseEvent& e)
{
    if (! down)
        return;
    down = false;
    repaintAll();
    if (isEnabled() && getLocalBounds().contains (e.getPosition()) && onClick)
        onClick();  // last: it opens a menu
}

// === KeyChip ==================================================================================================

namespace
{
// border 2 and padding 10 (purple's pill 14), the lines, a gap of 8, the chevron (10 x 5, stroke 2), padding 11 and
// border 2; the small line 10.5 px (line 12) over the value 13.5 px (line 16), the cents 11 px 5 px after the value
constexpr float chipPadRight = 9.0f, chevronWidth = 10.0f, chevronGap = 5.0f,  // (after 0.7.2: 13, 8; the chop bar's room for the gain)
                chipLine = 12.0f, chipValueLine = 16.0f,
                centsGap = 5.0f, centsPx = 11.0f;

juce::Font chipLineFont() { return labelFont (theme::text::caption); }
juce::Font chipValueFont() { return semibold (theme::text::base); }
juce::Font chipCentsFont() { return medium (centsPx); }
} // namespace

KeyChip::KeyChip() { setPaintingIsUnclipped (true); }  // the shadow and the pressed face reach 3 px past the bounds

void KeyChip::set (const juce::String& l, const juce::String& v, const juce::String& c, bool s)
{
    if (l == line && v == value && c == cents && s == soft)
        return;
    line = l;
    value = v;
    cents = c;
    soft = s;
    repaintAll();
}

void KeyChip::setSizingLines (const juce::StringArray& lines) { sizingLines = lines; }

void KeyChip::setOpen (bool o)
{
    if (open != o)
    {
        open = o;
        repaintAll();
    }
}

float KeyChip::padLeft() const { return 9.0f; }  // (after 0.7.2: 16, 12; 0.7.3: purple's 12 as the others' 9)

int KeyChip::getIdealWidth() const
{
    return widthMemo.get (WidthMemo::key ({ sizingLines.joinIntoString ("|"), line }, { (uint64_t) centsShown }), [this] {
        // the widest key name twice with the arrow between, and the widest cents
        const auto vf = chipValueFont(), cf = chipCentsFont();
        float name = 0.0f;
        for (int t = 0; t < 12; ++t)
            for (bool minor : { false, true })
                name = std::max (name, widthOf (vf, juce::String (flipper::keydetect::keyName (t, minor))));
        const float values = 2.0f * name + widthOf (vf, juce::String::fromUTF8 (" \xe2\x86\x92 "));
        const float centsW = std::max (widthOf (cf, juce::String::fromUTF8 ("\xe2\x88\x92" "50 ct")), widthOf (cf, "+50 ct"));
        float lines = widthOf (chipLineFont(), label (line));
        for (const auto& l : sizingLines)
            lines = std::max (lines, widthOf (chipLineFont(), label (l)));
        const float content = std::max (lines, values + (centsShown ? centsGap + centsW : 0.0f));
        return (int) std::ceil (padLeft() + content + chevronGap + chevronWidth + chipPadRight);
    });
}

juce::Rectangle<float> KeyChip::lineArea() const
{
    const auto r = getLocalBounds().toFloat();
    const float line = compact ? chipLine - 1.0f : chipLine, valueLine = compact ? chipValueLine - 1.0f : chipValueLine;
    const float top = std::round (r.getCentreY() - (line + valueLine) * 0.5f);
    return { r.getX() + padLeft(), top, r.getWidth() - padLeft() - chipPadRight - chevronWidth - chevronGap, line };
}

juce::Rectangle<float> KeyChip::valueArea() const
{
    const auto l = lineArea();
    return l.withY (l.getBottom()).withHeight (compact ? chipValueLine - 1.0f : chipValueLine)
        .withWidth (std::min (l.getWidth(), std::ceil (widthOf (chipValueFont(), value)) + 1.0f));
}

void KeyChip::setCentsShown (bool c)
{
    centsShown = c;
    repaintAll();
}

juce::Rectangle<float> KeyChip::centsArea() const
{
    if (cents.isEmpty() || ! centsShown)
        return {};
    const auto v = valueArea();
    return v.withX (v.getRight() + centsGap - 1.0f).withWidth (std::ceil (widthOf (chipCentsFont(), cents)) + 1.0f);
}

juce::Rectangle<float> KeyChip::chevronArea() const
{
    const auto r = getLocalBounds().toFloat();
    return { r.getRight() - chipPadRight - chevronWidth, r.getCentreY() - 2.5f, chevronWidth, 5.0f };
}

void KeyChip::repaintAll() { repaintWithShadow (*this, painted); }

void KeyChip::parentHierarchyChanged()
{
    painted = {};
    repaintAll();
}

void KeyChip::enablementChanged()
{
    down = false;
    dimWhenDisabled (*this);
    setMouseCursor (isEnabled() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    repaintAll();
}

void KeyChip::paint (juce::Graphics& g)
{
    theme::KeyLook k;
    k.hover = isMouseOver() && isEnabled() && ! open;
    k.pressed = isEnabled() && (down || open);  // as the dropdown's key (0.7.2: clean too)
    k.shadowOffset = (float) size::shadow;
    k.radius = theme::controlRadius ((float) getHeight());  // (0.7.2, #62: a control's corner, 11 in clean; was 10)
    const auto face = theme::keyFace (g, getLocalBounds().toFloat(), k);
    const auto shift = face.getPosition() - getLocalBounds().toFloat().getPosition();
    const auto print = theme::keyInk (false), quiet = theme::keySoft();

    drawLine (g, label (line), lineArea() + shift, chipLineFont(), quiet);
    const auto v = valueArea() + shift;
    drawLine (g, value, v.withWidth (lineArea().getWidth()), chipValueFont(), soft ? quiet : print);
    if (cents.isNotEmpty() && centsShown)
    {
        // on the value's baseline
        const auto vf = chipValueFont(), cf = chipCentsFont();
        const float baseline = v.getY() + (v.getHeight() - vf.getHeight()) * 0.5f + vf.getAscent();
        juce::GlyphArrangement ga;
        ga.addLineOfText (cf, cents, (centsArea() + shift).getX() + 1.0f, baseline);
        g.setColour (quiet);
        ga.draw (g);
    }
    // (0.7.2, #33) the list's caret, as every list's (it was a 2 px line chevron), on the value's line
    const auto c = chevronArea() + shift;
    theme::listCaret (g, { c.getCentreX(), c.getCentreY() }, print);
}

void KeyChip::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    down = true;
    repaintAll();
}

void KeyChip::mouseUp (const juce::MouseEvent& e)
{
    const bool click = down && isEnabled() && getLocalBounds().contains (e.getPosition());
    down = false;
    repaintAll();
    if (click && onClick)
        onClick();  // last: it opens a menu
}

// === StepperValue =============================================================================================

std::optional<int> parseNote (const juce::String& typed)
{
    const auto t = typed.trim().toUpperCase();
    if (t.isEmpty())
        return std::nullopt;
    if (t == "OFF" || t == juce::String::fromUTF8 ("\xeb\x81\x94"))
        return -1;
    if (t.containsOnly ("0123456789"))
        return t.getIntValue();
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    static const char* flats[] { "C", "DB", "D", "EB", "E", "F", "GB", "G", "AB", "A", "BB", "B" };
    for (int len : { 2, 1 })
        for (int pc = 0; pc < 12; ++pc)
            for (auto* n : { names[pc], flats[pc] })
                if ((int) strlen (n) == len && t.startsWith (n))
                {
                    const auto rest = t.substring (len).trim();
                    const auto digits = rest.startsWith ("-") ? rest.substring (1) : rest;
                    if (digits.isEmpty() || ! digits.containsOnly ("0123456789"))
                        continue;
                    return (rest.getIntValue() + 2) * 12 + pc;  // C-2 = 0, C3 = 60
                }
    return std::nullopt;
}

StepperValue::StepperValue (Style appearance) : style (appearance)
{
    if (style == Style::dragField)
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    editor.setSelectAllWhenFocused (true);
    editor.onReturnKey = [this] { finishTyping (true); };
    editor.onEscapeKey = [this] { finishTyping (false); };
    editor.onFocusLost = [this] { finishTyping (true); };
    addChildComponent (editor);
}

void StepperValue::paint (juce::Graphics& g)
{
    if (style != Style::dragField)
        return;
    const auto r = getLocalBounds().toFloat();
    const bool hot = pressed || isMouseOver();
    theme::fieldWell (g, r, hot ? theme::mix (theme::ink, theme::track, 0.06f) : theme::track);
    if (isTyping())
        return;

    // Keep the pitch centred. The mark is a single drag handle, not a pair of buttons.
    const auto f = font ? font() : theme::font (theme::text::base, Weight::bold);
    if (textToEdit)
        drawLine (g, textToEdit(), r.reduced (20.0f, 0.0f), f, theme::ink, juce::Justification::centred);
    const float x = r.getRight() - 13.0f, y = r.getCentreY();
    juce::Path grip;
    grip.startNewSubPath (x, y - 6.5f);
    grip.lineTo (x, y + 6.5f);
    for (const float side : { -1.0f, 1.0f })
    {
        grip.startNewSubPath (x - 3.0f, y + side * 3.5f);
        grip.lineTo (x, y + side * 6.5f);
        grip.lineTo (x + 3.0f, y + side * 3.5f);
    }
    g.setColour (hot ? theme::ink : theme::soft);
    g.strokePath (grip, juce::PathStrokeType (theme::glyphStroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void StepperValue::mouseEnter (const juce::MouseEvent&)
{
    if (style == Style::dragField)
        repaint();
}

void StepperValue::mouseExit (const juce::MouseEvent&)
{
    if (style == Style::dragField)
        repaint();
}

void StepperValue::cancelInteraction()
{
    pressed = dragged = false;
    wheel = {};
    finishTyping (false);
}

void StepperValue::resized() { editor.setBounds (getLocalBounds()); }

void StepperValue::startTyping()
{
    if (! textToEdit || ! onSubmit)
        return;
    styleEditor (editor, font ? font() : theme::font (theme::text::base, Weight::bold));
    editor.setJustification (juce::Justification::centred);
    editor.setInputRestrictions (6, "0123456789CDEFGABcdefgab#-");
    editor.setText (textToEdit(), false);
    editor.setBounds (getLocalBounds());
    editor.setVisible (true);
    editor.grabKeyboardFocus();
    editor.selectAll();
    clickAway.arm (true);
}

void StepperValue::finishTyping (bool apply)
{
    if (! editor.isVisible())
        return;
    const auto t = editor.getText();
    clickAway.arm (false);
    editor.setVisible (false);
    if (apply && onSubmit)
        onSubmit (t);  // (not a value: nothing changes, the value shown stays)
    repaint();
}

void StepperValue::focusOfChildComponentChanged (FocusChangeType)
{
    if (editor.isVisible() && ! editor.hasKeyboardFocus (true))
        finishTyping (true);
}

void StepperValue::mouseDown (const juce::MouseEvent& e)
{
    pressed = isEnabled() && ! e.mods.isPopupMenu() && ! isTyping();
    fromY = e.getPosition().y;
    stepsDone = 0;
    dragged = false;
}

void StepperValue::mouseDrag (const juce::MouseEvent& e)
{
    if (! pressed || e.getDistanceFromDragStart() < 3)
        return;
    dragged = true;
    const int steps = (fromY - e.getPosition().y) / pixelsPerStep;
    if (steps != stepsDone && onStep)
        onStep ((steps - stepsDone) * (e.mods.isShiftDown() ? octave : 1));
    stepsDone = steps;
}

void StepperValue::mouseUp (const juce::MouseEvent& e)
{
    const bool clicked = pressed && ! dragged && getLocalBounds().contains (e.getPosition());
    pressed = false;
    if (clicked && (style == Style::overlay || e.getNumberOfClicks() > 1))
        startTyping();
    if (style == Style::dragField)
        repaint();
}

void StepperValue::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! isEnabled() || isTyping())
        return;
    if (const int n = wheel.next (e, w); n != 0 && onStep)
        onStep (n * (e.mods.isShiftDown() ? octave : 1));
}

// === Field ====================================================================================================

namespace
{
constexpr float fieldPad = 12.0f, captionFieldPad = 8.0f, caretWidth = 8.0f, caretGap = 8.0f;
constexpr float fieldCaptionLine = 12.0f, fieldValueLine = 16.0f;  // a captioned field's two lines
const juce::String prevArrow = juce::String::fromUTF8 ("\xe2\x80\xb9"), nextArrow = juce::String::fromUTF8 ("\xe2\x80\xba");
} // namespace

Field::Field()
{
    editor.setSelectAllWhenFocused (true);
    editor.onReturnKey = [this] {
        const auto t = editor.getText();
        clickAway.arm (false);
        editor.setVisible (false);
        repaint();
        if (onSubmit)
            onSubmit (t);
    };
    editor.onEscapeKey = [this] {
        clickAway.arm (false);
        editor.setVisible (false);
        repaint();
    };
    // a click elsewhere applies a change, as Enter does (Escape is the way out without one): as the focus moves
    // (focusOfChildComponentChanged), or when JUCE reports it later
    editor.onFocusLost = [this] { closeEditor (true); };
    addChildComponent (editor);
}

void Field::setNumeric (const juce::String& allowed) { editor.setInputRestrictions (allowed.isEmpty() ? 0 : 16, allowed); }

void Field::closeEditor (bool apply)
{
    if (! editor.isVisible())
        return;
    const auto t = editor.getText();
    clickAway.arm (false);
    editor.setVisible (false);
    repaint();
    if (apply && t.trim() != editStart.trim() && onSubmit)
        onSubmit (t);
}

void Field::focusOfChildComponentChanged (FocusChangeType)
{
    if (editor.isVisible() && ! editor.hasKeyboardFocus (true))
        closeEditor (true);
}

void Field::setText (const juce::String& t)
{
    if (t == text)
        return;  // the editor sets its texts every tick: unchanged, nothing repaints
    text = t;
    repaint();
}

void Field::setPlaceholder (const juce::String& p)
{
    if (p == placeholder)
        return;
    placeholder = p;
    repaint();
}

void Field::setDimmed (bool d)
{
    if (d == dimmed)
        return;
    dimmed = d;
    repaint();
}

void Field::setEditable (bool e) { editable = e; }

void Field::setCentred (bool c)
{
    centred = c;
    repaint();
}

void Field::setArrows (bool a)
{
    arrows = a;
    repaint();
}

void Field::setCaret (bool c)
{
    caret = c;
    repaint();
}

void Field::setCaption (const juce::String& c)
{
    caption = c;
    repaint();
}

void Field::setSizingText (const juce::String& t)
{
    sizingText = t;
    repaint();
}

void Field::setSizingCaptions (const juce::StringArray& c)
{
    sizingCaptions = c.joinIntoString ("\n");
    repaint();
}

void Field::setSuffix (const juce::String& t)
{
    if (t == suffix)
        return;
    suffix = t;
    repaint();
}

juce::String Field::getShownText() const
{
    if (text.isEmpty())
        return placeholder;
    if (suffix.isEmpty())
        return text;  // drawn with JUCE's own ellipsis
    // the text cut (at a character, "…" after it) to leave the suffix its room
    const auto f = textFont();
    const float room = textArea().getWidth() - widthOf (f, suffix);
    if (widthOf (f, text) <= room)
        return text + suffix;
    const auto dots = juce::String::charToString (0x2026);
    for (int n = text.length() - 1; n > 0; --n)
        if (const auto cut = flipperplug::unicode::cutAt (text, n).trimEnd() + dots; widthOf (f, cut) <= room)  // (0.6.4: never inside a character)
            return cut + suffix;
    return dots + suffix;
}

int Field::getIdealWidth() const
{
    const auto key = WidthMemo::key ({ text, suffix, placeholder, sizingText, caption, sizingCaptions }, { (uint64_t) arrows, (uint64_t) caret });
    return widthMemo.get (key, [this] {
        const auto f = textFont();
        const float textWidth = std::max ({ widthOf (f, text + suffix), widthOf (f, placeholder), widthOf (f, sizingText) });
        if (caption.isNotEmpty())
        {
            float w = std::max (textWidth, widthOf (labelFont (theme::text::caption), label (caption)));
            for (const auto& c : juce::StringArray::fromLines (sizingCaptions))
                w = std::max (w, widthOf (labelFont (theme::text::caption), label (c)));
            if (arrows)  // ‹ and › either side of the value (0.5.0 step 7: the record row's pattern)
                w = std::max (w, textWidth + 2.0f * (widthOf (f, prevArrow) + 7.0f));
            return (int) std::ceil (2.0f * captionFieldPad + w + (caret ? caretWidth + caretGap : 0.0f));
        }
        float w = 2.0f * fieldPad + textWidth;
        if (arrows)
            w += 2.0f * (widthOf (f, prevArrow) + 16.0f);
        if (caret)
            w += caretGap + caretWidth;
        return (int) std::ceil (w);
    });
}

int Field::getMinimumWidth() const
{
    const auto f = textFont();
    const auto shown = text.isNotEmpty() ? text : placeholder;
    constexpr int letters = 3;
    const auto least = shown.length() > letters ? flipperplug::unicode::cutAt (shown, letters).trimEnd() + juce::String::charToString (0x2026) : shown;
    float w = 2.0f * fieldPad + std::min (widthOf (f, shown + suffix), widthOf (f, least + suffix));
    if (caption.isEmpty() && arrows)
        w += 2.0f * (widthOf (f, prevArrow) + 6.0f) + 2.0f;  // (as textArea leaves it: no spare room)
    if (caption.isEmpty() && caret)
        w += caretGap + caretWidth;
    return std::min (getIdealWidth(), (int) std::ceil (w));
}

juce::Rectangle<float> Field::caretArea() const
{
    const auto r = getLocalBounds().toFloat();
    return r.withLeft (r.getRight() - fieldPad - caretWidth - caretGap * 0.5f);
}

Field::Part Field::partAt (juce::Point<int> p) const
{
    if (arrows)
    {
        const int zone = caption.isEmpty() ? 26 : 22;
        if (p.x < zone)
            return Part::prev;
        if (p.x >= getWidth() - zone)
            return Part::next;
        return Part::text;
    }
    if (caret && caretArea().contains (p.toFloat()))
        return Part::caret;
    return Part::text;
}

void Field::resized()
{
    if (editor.isVisible())
        editor.setBounds (getLocalBounds().reduced (6, 5));
}

// numbers in the skin's readout face (.field { font-family: fValue }); a flip's name with arrows in the UI face
juce::Font Field::textFont() const { return arrows ? semibold (theme::text::base) : theme::valueFont (theme::text::base, Weight::semibold); }

juce::Rectangle<float> Field::textArea() const
{
    const auto r = getLocalBounds().toFloat();
    if (caption.isNotEmpty())
        return r.withTrimmedRight (caret ? caretWidth + caretGap : 0.0f)
                .reduced (captionFieldPad, (r.getHeight() - fieldCaptionLine - fieldValueLine) * 0.5f).withTrimmedTop (fieldCaptionLine);
    auto content = r.reduced (fieldPad, 0.0f);
    if (arrows)
        content = content.reduced (widthOf (textFont(), prevArrow) + 6.0f, 0.0f);
    if (caret)
        content.setRight (caretArea().getRight() - fieldPad - caretWidth - caretGap);
    return content;
}

juce::String Field::getTooltip()
{
    if (editor.isVisible() || text.isEmpty())
        return {};
    return widthOf (textFont(), text + suffix) > textArea().getWidth() ? text + suffix : tip;
}

void Field::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const bool interactive = isEnabled() && (editable || onClick || arrows || caret);
    auto fill = theme::track;
    if (editor.isVisible())
        fill = theme::card;
    else if (interactive && hover != Part::none)
        fill = theme::mix (theme::ink, theme::track, 0.05f);
    theme::fieldWell (g, r, fill);
    if (editor.isVisible())
    {
        const float rad = theme::fieldRadius (r) - 1.0f;  // (0.7.2, #62: its well's corner, less the ring's inset)
        g.setColour (theme::ink);
        theme::strokeFace (g, r.reduced (1.0f), rad, 2.0f);
        return;
    }

    const auto f = textFont();
    if (arrows)
    {
        // (a captioned field: on the value's line)
        const auto row = caption.isEmpty() ? r.reduced (fieldPad, 0.0f)
                                           : r.reduced (captionFieldPad, 0.0f).withY (textArea().getY()).withHeight (textArea().getHeight());
        auto arrowColour = [this] (Part p) { return hover == p ? theme::ink : theme::ink.withAlpha (0.75f); };
        // (0.7.2, #33) the stepper's chevrons, not the font's ‹ ›: where the font's sat (their middle 3 px in)
        theme::stepArrow (g, { row.getX() + 3.0f, row.getCentreY() }, false, arrowColour (Part::prev));
        theme::stepArrow (g, { row.getRight() - 3.0f, row.getCentreY() }, true, arrowColour (Part::next));
    }
    if (caret)
    {
        const auto a = caretArea();
        const float cx = a.getRight() - fieldPad - caretWidth * 0.5f, cy = a.getCentreY();
        theme::listCaret (g, { cx, cy }, hover == Part::caret ? theme::ink : theme::soft);
    }
    const bool empty = text.isEmpty();
    // (0.7.2, #68) an empty value is a hint: the soft ink (was ink at 45 %); dimmed is can't-use-now (was 35 %)
    auto colour = empty ? theme::soft : theme::ink;
    if (dimmed)
        colour = theme::ink.withAlpha (theme::dimOff);
    if (caption.isNotEmpty())
    {
        // the caption over the value, the pair centred in the field
        const auto lines = r.withTrimmedRight (caret ? caretWidth + caretGap : 0.0f)
                               .reduced (captionFieldPad, (r.getHeight() - fieldCaptionLine - fieldValueLine) * 0.5f);
        drawLine (g, label (caption), lines.withHeight (fieldCaptionLine), labelFont (theme::text::caption), theme::soft, juce::Justification::centred);
    }
    // a long preset name ends in "…" (its tooltip shows all of it), before the suffix (" *": changed) if any
    drawLine (g, empty || suffix.isNotEmpty() ? getShownText() : text, textArea(), f, colour,
              arrows || centred || caption.isNotEmpty() ? juce::Justification::centred : juce::Justification::centredLeft, true);
}

void Field::mouseMove (const juce::MouseEvent& e)
{
    const auto p = isEnabled() ? partAt (e.getPosition()) : Part::none;
    const bool clickable = p != Part::none && (p != Part::text || editable || onClick);
    setMouseCursor (! clickable ? juce::MouseCursor::NormalCursor
                                : (p == Part::text && editable ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::PointingHandCursor));
    if (p != hover)
    {
        hover = p;
        repaint();
    }
}

void Field::mouseExit (const juce::MouseEvent&)
{
    hover = Part::none;
    repaint();
}

void Field::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    switch (partAt (e.getPosition()))
    {
        case Part::prev:
            if (onPrev)
                onPrev();
            break;
        case Part::next:
            if (onNext)
                onNext();
            break;
        case Part::caret:
            if (onCaret)
                onCaret();
            break;
        case Part::text:
            if (editable || (arrows && steps))
            {
                // (0.7.1) "‹ name ›": a drag up or down steps it (as a stepper's value), a click opens its list
                namePressed = true;
                nameDragged = false;
                dragFromY = e.getPosition().y;
                dragSteps = 0;
                break;
            }
            if (onClick)
                onClick();
            break;
        case Part::none: break;
    }
}

void Field::setSteps (bool b) { steps = b; }

void Field::stepBy (int n)
{
    for (int i = 0; i < std::abs (n); ++i)
        if (auto& f = n > 0 ? onNext : onPrev)
            f();
}

void Field::mouseDrag (const juce::MouseEvent& e)
{
    if (! namePressed || (! nameDragged && e.getDistanceFromDragStart() < 3))
        return;
    if (editable)
    {
        if (! onScrub || (! nameDragged && std::abs (dragFromY - e.getPosition().y) < 3))
            return;
        nameDragged = true;
        const int delta = dragFromY - e.getPosition().y;
        dragFromY = e.getPosition().y;
        if (delta != 0) onScrub (delta, e.mods.isShiftDown());
        return;
    }
    nameDragged = true;
    const int steps = (dragFromY - e.getPosition().y) / StepperValue::pixelsPerStep;
    stepBy (steps - dragSteps);
    dragSteps = steps;
}

void Field::mouseUp (const juce::MouseEvent& e)
{
    const bool pressed = namePressed;
    namePressed = false;
    if (! pressed) return;
    if (nameDragged)
    {
        if (editable && onScrubEnd) onScrubEnd();
        return;
    }
    if (! isEnabled() || ! getLocalBounds().contains (e.getPosition()) || partAt (e.getPosition()) != Part::text) return;
    if (editable) startEditing();
    else if (onClick) onClick();
}

void Field::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! arrows || ! steps || ! isEnabled() || isEditing())
    {
        Component::mouseWheelMove (e, w);  // (anything else: the wheel goes on to the parent, as before)
        return;
    }
    stepBy (wheelSteps.next (e, w));
}

void Field::startEditing()
{
    styleEditor (editor, textFont());
    editor.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    editor.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    editStart = textToEdit ? textToEdit() : text;
    editor.setText (editStart, false);
    editor.setBounds (getLocalBounds().reduced (6, 5));
    editor.setVisible (true);
    editor.grabKeyboardFocus();
    editor.selectAll();
    clickAway.arm (true);
    repaint();
}

void Field::cancelInteraction()
{
    closeEditor (false);
    const bool scrub = editable && namePressed && nameDragged;
    namePressed = nameDragged = false;
    if (scrub && onScrubEnd) onScrubEnd();
}

void Field::enablementChanged()
{
    dimWhenDisabled (*this);
    if (! isEnabled())
        cancelInteraction();
}

// === Dropdown =================================================================================================

namespace
{
constexpr float listBorder = 2.0f, listPad = 6.0f, listShadow = 4.0f, rowGap = 3.0f, rowPadX = 9.0f, rowPadY = 6.0f;
constexpr float nameLine = 13.5f * 1.25f, descLine = 11.0f * 1.25f, separatorHeight = 3.0f + 1.5f + 3.0f;
// the picked item's options sit at the bottom, under every item (0.4.1, 레네: "settings right under it look messy;
// at the very bottom it feels stable"): a line, the machine's name as a heading, then the options in their well
constexpr float optionsHeading = 10.5f * 1.25f + 3.0f, optionsWell = 4.0f;
} // namespace

Dropdown::Dropdown()
{
    setPaintingIsUnclipped (true);  // the shadow reaches 3 px past the bounds
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

Dropdown::~Dropdown() { list.reset(); }

void Dropdown::setItems (std::vector<Item> i)
{
    items = std::move (i);
    if (list != nullptr)
        hideList();
    repaintAll();
}

void Dropdown::bind (std::function<int()> get, std::function<void (int)> set)
{
    getIndex = std::move (get);
    setIndex = std::move (set);
    repaintAll();
}

void Dropdown::setSelected (int i)
{
    index = i;
    repaintAll();
}

int Dropdown::getSelected() const { return getIndex ? getIndex() : index; }

void Dropdown::setSoonText (const juce::String& s)
{
    soonText = s;
    repaint();
}

juce::String Dropdown::soon() const { return soonText.isNotEmpty() ? soonText : i18n::tr ("soon"); }

// (0.6.1) the chip's names as written: lowercase in every skin and both languages
juce::String Dropdown::nameShown (const juce::String& name) const { return chipDot ? name : ui (name); }

void Dropdown::setChip (std::function<juce::Colour (int)> dotColour)
{
    chipDot = std::move (dotColour);
    repaintAll();
}

int Dropdown::getIdealWidth() const
{
    // border 2, padding 13, the name, gap 8, caret 10, padding 10, border 2
    const int i = getSelected();
    const auto name = i >= 0 && i < (int) items.size() ? items[(size_t) i].name : mixedText;
    if (chipDot)  // the chip: border 2, padding 8, dot 10, gap 5, the name, gap 5, caret 8, padding 6, border 2
        return widthMemo.get (WidthMemo::key ({ name, "chip" }), [&name] { return 46 + (int) std::ceil (widthOf (semibold (theme::text::base), name)); });
    return widthMemo.get (WidthMemo::key ({ name }, { (uint64_t) tight }), [&name, this] { return (tight ? 33 : 45) + (int) std::ceil (widthOf (semibold (tight ? theme::text::small : theme::text::base), ui (name))); });
}

void Dropdown::setTight (bool t)
{
    if (t == tight)
        return;
    tight = t;
    repaintAll();
}

int Dropdown::getWidestWidth() const
{
    float w = 0.0f;
    for (const auto& item : items)
        w = std::max (w, widthOf (semibold (tight ? theme::text::small : theme::text::base), nameShown (item.name)));
    return (tight ? 33 : 45) + (int) std::ceil (w);
}

void Dropdown::repaintAll() { repaintWithShadow (*this, painted); }

void Dropdown::alphaChanged() { repaintAll(); }

void Dropdown::visibilityChanged()
{
    if (! isVisible())
        hideList();
    repaintAll();
}

void Dropdown::parentHierarchyChanged()
{
    painted = {};  // that area belonged to the old parent
    hideList();    // the list lives in an ancestor that may not be one any more
    repaintAll();
}

void Dropdown::paint (juce::Graphics& g)
{
    theme::KeyLook k;
    k.hover = isMouseOver() && isEnabled() && list == nullptr;
    k.pressed = (down || list != nullptr) && isEnabled();  // .dd.open: down 2 px (0.7.2, #14: clean too, as every skin)
    k.shadowOffset = (float) size::shadow;
    const auto face = theme::keyFace (g, getLocalBounds().toFloat(), k);
    const int i = getSelected();
    const auto name = i >= 0 && i < (int) items.size() ? items[(size_t) i].name : mixedText;
    if (chipDot)
    {
        // the chip: the dot, the name, a small caret
        const auto dot = juce::Rectangle<float> (face.getX() + 8.0f, face.getCentreY() - 5.0f, 10.0f, 10.0f);
        g.setColour (chipDot (i));
        g.fillEllipse (dot);
        g.setColour (theme::keyInk (false).withMultipliedAlpha (0.8f));
        g.drawEllipse (dot.reduced (0.5f), 1.0f);
        const float cx = face.getRight() - 2.0f - 6.0f - 4.0f, cy = face.getCentreY();
        theme::listCaret (g, { cx, cy }, theme::keyInk (false));
        drawLine (g, name, face.withLeft (dot.getRight() + 5.0f).withRight (cx - 5.0f - 5.0f + 1.0f), semibold (theme::text::base),
                  theme::keyInk (false));
        return;
    }
    // the caret: a 10 × 5 triangle, 10 px in from the right border (0.7.1, tight: 6 px; the name 9 px in, 5 px before it)
    const float cx = face.getRight() - 2.0f - (tight ? 6.0f : 10.0f) - 5.0f, cy = face.getCentreY();
    theme::listCaret (g, { cx, cy }, theme::keyInk (false));
    drawLine (g, ui (name), face.withTrimmedLeft (tight ? 10.0f : 15.0f).withRight (cx - 5.0f - (tight ? 5.0f : 8.0f) + 1.0f), semibold (tight ? theme::text::small : theme::text::base), theme::keyInk (false));
}

void Dropdown::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    down = true;
    repaintAll();
}

void Dropdown::mouseUp (const juce::MouseEvent& e)
{
    const bool open = down && isEnabled() && getLocalBounds().contains (e.getPosition());
    down = false;
    repaintAll();
    if (open && onOpen)
        onOpen();  // last: it may change this dropdown
    else if (open)
        showList();
}

void Dropdown::enablementChanged()
{
    dimWhenDisabled (*this);
    if (! isEnabled())
        hideList();
    repaintAll();
}

namespace
{
const juce::Identifier listHostProperty { "dropdownListHost" };
} // namespace

void Dropdown::setListHost (juce::Component& c) { c.getProperties().set (listHostProperty, true); }

juce::Component* Dropdown::listHost() const
{
    // the nearest ancestor with a transform (the editor scales its view with one: a list in an unscaled component
    // would be drawn at 100 % next to 150 % keys) or marked as the host, else the top-level component. Never past
    // the marked one: at 100 % the view has no transform, and the list landed in the plugin wrapper's window, whose
    // AU version deletes all its children on close (the list first, then the editor, whose dropdown deleted it
    // again: the host crashed)
    juce::Component* host = nullptr;
    for (auto* p = getParentComponent(); p != nullptr; p = p->getParentComponent())
    {
        host = p;
        if (p->isTransformed() || (bool) p->getProperties().getWithDefault (listHostProperty, false))
            break;
    }
    return host;
}

void Dropdown::showList()
{
    if (list != nullptr)
    {
        hideList();
        return;
    }
    auto* host = listHost();
    if (host == nullptr || items.empty())
        return;
    list = std::make_unique<List> (*this);
    host->addAndMakeVisible (*list);
    placeList();
    list->grabKeyboardFocus();  // (0.5.1: no modal state; the keys still step it, Escape closes it)
    repaintAll();
}

void Dropdown::placeList()
{
    auto* host = list != nullptr ? list->getParentComponent() : nullptr;
    if (host == nullptr)
        return;
    // in the host's units, which are this key's
    const auto key = host->getLocalArea (this, getLocalBounds());
    const int w = list->getIdealWidth(), h = list->getIdealHeight();
    juce::Rectangle<int> b (key.getX(), key.getBottom() + 6, w, h);
    if (b.getBottom() > host->getHeight() && key.getY() - 6 - h >= 0)
        b.setY (key.getY() - 6 - h);  // no room below: open upwards
    b.setX (juce::jlimit (0, std::max (0, host->getWidth() - w), b.getX()));
    list->setBounds (b);
}

void Dropdown::hideList()
{
    if (list == nullptr)
        return;
    list.reset();
    repaintAll();
}

juce::Component* Dropdown::listForTests() const { return list.get(); }

void Dropdown::pressedForTests (const juce::MouseEvent& e)
{
    if (list != nullptr)
        list->outside.mouseDown (e);
}

void Dropdown::List::Outside::mouseDown (const juce::MouseEvent& e)
{
    // (fixes-073, 레네: "다른 창을 누르면 … 닫혔으면") a press anywhere else closes it and still does its own job (a pad
    // plays: 0.5.1 kept the list open over the pads and keys; no more)
    for (auto* c = e.eventComponent; c != nullptr; c = c->getParentComponent())
        if (c == &list || c == &list.owner)
            return;  // the list itself (its options too), its key (which closes it)
    list.closeSoon();
}

namespace
{
std::atomic<int> listsOpen { 0 };  // (0.7.1) the dropdowns' lists open now (no tooltip over them)
}

bool Dropdown::anyListShowing() { return listsOpen.load() > 0; }

Dropdown::List::List (Dropdown& d) : owner (d)
{
    ++listsOpen;
    juce::Desktop::getInstance().addGlobalMouseListener (&outside);
    setWantsKeyboardFocus (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    hover = owner.getSelected();
    showOptions();
}

Dropdown::List::~List()
{
    --listsOpen;
    juce::Desktop::getInstance().removeGlobalMouseListener (&outside);
    if (shown != nullptr)
        removeChildComponent (shown);  // its owner keeps it
    // deleted by its parent (one that deletes its children): the dropdown must not delete it again. While the
    // dropdown deletes it, its pointer is already empty
    if (owner.list.get() == this)
        owner.list.release();
}

juce::Component* Dropdown::List::pickedOptions() const
{
    const int i = owner.getSelected();
    return i >= 0 && i < (int) owner.items.size() ? owner.items[(size_t) i].options : nullptr;
}

int Dropdown::listWords() const
{
    // a row's room for the widest name (with its badge) or description: a skin's wider faces must not cut a line off
    uint64_t key = WidthMemo::seed;
    for (const auto& item : items)
        key = WidthMemo::mix (WidthMemo::mix (WidthMemo::mix (key, item.name), item.description), (uint64_t) item.soon);
    return wordsMemo.get (WidthMemo::mix (key, soon()), [this] {
        float words = 0.0f;
        const auto badge = soon();
        for (const auto& item : items)
        {
            float w = widthOf (semibold (theme::text::base), nameShown (item.name));
            if (item.soon)
                w += 6.0f + theme::soonBadgeBox (badge, 0.0f, 0.0f).getWidth();
            words = std::max ({ words, w, widthOf (medium (11.0f), item.description) });
        }
        return (int) std::ceil (words + 2.0f * rowPadX + 1.0f);
    });
}

int Dropdown::getListRoom() const
{
    const int row = std::max (size::listWidth - (int) listShadow - (int) std::ceil (2.0f * (listBorder + listPad)), listWords());
    return row - (int) std::ceil (2.0f * rowPadX);
}

int Dropdown::List::getIdealWidth() const
{
    // wider for options that need it: the widest of every item's, so picking another machine never changes the width
    int inner = owner.listWords();
    for (const auto& item : owner.items)
        if (item.options != nullptr)
            inner = std::max (inner, item.options->getWidth() + (int) std::ceil (2.0f * rowPadX));
    return std::max (size::listWidth, inner + (int) std::ceil (2.0f * (listBorder + listPad))) + (int) listShadow;
}

std::vector<juce::Rectangle<float>> Dropdown::List::rows() const
{
    std::vector<juce::Rectangle<float>> out;
    float y = listBorder + listPad;
    const float x = listBorder + listPad, w = (float) (getIdealWidth() - (int) listShadow) - 2.0f * (listBorder + listPad);
    for (size_t i = 0; i < owner.items.size(); ++i)
    {
        const auto& item = owner.items[i];
        if (i > 0)
            y += rowGap;
        if (item.separatorBefore && i > 0)
            y += separatorHeight + rowGap;
        const float h = 2.0f * rowPadY + nameLine + (item.description.isNotEmpty() ? descLine : 0.0f);
        out.emplace_back (x, y, w, h);
        y += h;
    }
    return out;
}

juce::Rectangle<float> Dropdown::List::optionsHeadingArea() const
{
    const auto r = rows();
    if (pickedOptions() == nullptr || r.empty())
        return {};
    const auto last = r.back();
    return { last.getX() + rowPadX, last.getBottom() + rowGap + separatorHeight, last.getWidth() - 2.0f * rowPadX, optionsHeading };
}

juce::Rectangle<float> Dropdown::List::optionsArea() const
{
    const auto* o = pickedOptions();
    const auto heading = optionsHeadingArea();
    if (o == nullptr || heading.isEmpty())
        return {};
    return { heading.getX(), heading.getBottom() + 2.0f * optionsWell, (float) o->getWidth(), (float) o->getHeight() };
}

void Dropdown::List::showOptions()
{
    auto* want = pickedOptions();
    if (shown != nullptr && shown != want)
        removeChildComponent (shown);
    shown = want;
    if (shown != nullptr)
    {
        addAndMakeVisible (shown);
        shown->setBounds (optionsArea().getSmallestIntegerContainer());
    }
}

int Dropdown::List::getIdealHeight() const
{
    const auto r = rows();
    float bottom = r.empty() ? listBorder + listPad : r.back().getBottom();
    if (const auto o = optionsArea(); ! o.isEmpty())
        bottom = o.getBottom() + optionsWell;
    return (int) std::ceil (bottom + listPad + listBorder + listShadow);
}

void Dropdown::List::paint (juce::Graphics& g)
{
    const auto frame = getLocalBounds().toFloat().withTrimmedRight (listShadow).withTrimmedBottom (listShadow);
    theme::menuCard (g, frame, 13.0f, listBorder, listShadow);
    const float rowRadius = theme::menuRowRadius();
    const auto r = rows();
    const int picked = owner.getSelected();
    const auto soon = owner.soon();
    for (size_t i = 0; i < r.size(); ++i)
    {
        const auto& item = owner.items[i];
        const auto row = r[i];
        if (item.separatorBefore && i > 0)
        {
            const float y = row.getY() - rowGap - separatorHeight + 3.0f;
            juce::Path line, dashed;
            line.startNewSubPath (row.getX() + 4.0f, y + 0.75f);
            line.lineTo (row.getRight() - 4.0f, y + 0.75f);
            const float pattern[] = { 4.5f, 3.0f };
            juce::PathStrokeType (1.5f).createDashedStroke (dashed, line, pattern, 2);
            g.setColour (theme::ink.withAlpha (0.25f));
            g.fillPath (dashed);
        }
        const bool on = (int) i == picked;
        if (on)
        {
            g.setColour (theme::pick);
            theme::fillFace (g, row, rowRadius);
        }
        else if ((int) i == hover && item.enabled)
        {
            g.setColour (theme::mix (theme::well, theme::menuFill(), 0.6f));
            theme::fillFace (g, row, rowRadius);
        }
        auto text = row.reduced (rowPadX, rowPadY);
        const auto nameBox = text.removeFromTop (nameLine);
        const auto f = semibold (theme::text::base);
        const auto name = owner.nameShown (item.name);
        drawLine (g, name, nameBox, f, on ? theme::pickText : theme::ink);
        if (item.soon)
        {
            const auto badge = theme::soonBadgeBox (soon, nameBox.getX() + widthOf (f, name) + 6.0f, nameBox.getCentreY() - 0.5f);
            theme::soonBadge (g, badge, soon);
        }
        if (item.description.isNotEmpty())
            drawLine (g, item.description, text.removeFromTop (descLine), medium (11.0f), on ? theme::pickText : theme::soft);
    }
    // the picked item's options at the bottom: a line over them, the machine's name, and a well of their own
    if (const auto o = optionsArea(); ! o.isEmpty())
    {
        const auto heading = optionsHeadingArea();
        g.setColour (theme::ink.withAlpha (0.18f));
        g.fillRect (juce::Rectangle<float> (r.back().getX() + 4.0f, heading.getY() - separatorHeight + 3.0f, r.back().getWidth() - 8.0f, 1.0f));
        if (picked >= 0 && picked < (int) owner.items.size())
            drawLine (g, label (owner.items[(size_t) picked].name), heading.withTrimmedBottom (3.0f), labelFont (10.5f), theme::soft);
        // .menu .opts { background: well; border-radius: 10px } (black: optsBg, 6, inset 0 1px 2px #000; grey 5)
        const auto box = o.expanded (rowPadX, optionsWell);
        switch (theme::skin)
        {
            case theme::Skin::cyan:
            case theme::Skin::black:
                g.setColour (theme::c (theme::mat.optsBg));
                theme::fillFace (g, box, 6.0f);
                theme::insetShadow (g, box, 6.0f, 1.0f, 2.0f, juce::Colours::black);
                break;
            case theme::Skin::grey:
            case theme::Skin::purple:
                g.setColour (theme::well);
                theme::fillFace (g, box, theme::skin == theme::Skin::grey ? 5.0f : 10.0f);
                break;
            case theme::Skin::clean:
                g.setColour (theme::mix (theme::well, theme::card, 0.5f));
                theme::fillFace (g, box, 9.0f);
                break;
        }
    }
}

int Dropdown::List::rowAt (juce::Point<int> p) const
{
    if (optionsArea().expanded (rowPadX, optionsWell).contains (p.toFloat()))
        return -1;  // the options' own (between their controls)
    const auto r = rows();
    for (size_t i = 0; i < r.size(); ++i)
        if (r[i].expanded (0.0f, rowGap * 0.5f).contains (p.toFloat()))
            return (int) i;
    return -1;
}

void Dropdown::List::mouseMove (const juce::MouseEvent& e)
{
    const int i = rowAt (e.getPosition());
    const bool ok = i >= 0 && owner.items[(size_t) i].enabled;
    setMouseCursor (ok ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    if (i != hover)
    {
        hover = i;
        repaint();
    }
}

void Dropdown::List::mouseExit (const juce::MouseEvent&)
{
    hover = -1;
    repaint();
}

void Dropdown::List::mouseUp (const juce::MouseEvent& e)
{
    const int i = rowAt (e.getPosition());
    if (i >= 0 && owner.items[(size_t) i].enabled)
        pick (i);
}

bool Dropdown::List::keyPressed (const juce::KeyPress& k)
{
    const int n = (int) owner.items.size();
    auto step = [this, n] (int dir) {
        for (int tries = 0, i = hover; tries < n; ++tries)
        {
            i = ((i < 0 ? (dir > 0 ? -1 : n) : i) + dir + n) % n;
            if (owner.items[(size_t) i].enabled)
            {
                hover = i;
                repaint();
                return;
            }
        }
    };
    if (k == juce::KeyPress::escapeKey)
        inputAttemptWhenModal();
    else if (k == juce::KeyPress::downKey)
        step (1);
    else if (k == juce::KeyPress::upKey)
        step (-1);
    else if (k == juce::KeyPress::returnKey && hover >= 0 && owner.items[(size_t) hover].enabled)
        pick (hover);
    else
        return false;
    return true;
}

void Dropdown::List::inputAttemptWhenModal() { closeSoon(); }

void Dropdown::List::closeSoon()
{
    // a list alive means its dropdown is alive (the dropdown owns it)
    juce::Component::SafePointer<List> self (this);
    juce::MessageManager::callAsync ([self] {
        if (self != nullptr)
            self->owner.hideList();
    });
}

void Dropdown::List::pick (int i)
{
    // The callbacks may rebuild the items (setItems closes and deletes this list while its mouse or key handler is
    // still running) or delete the dropdown: after them only the safe pointers are used, never this or owner.
    juce::Component::SafePointer<List> self (this);
    juce::Component::SafePointer<Dropdown> dropdown (&owner);
    bool anyHasOptions = false;
    for (const auto& item : owner.items)
        if (item.options != nullptr)
        {
            anyHasOptions = true;
            break;
        }
    // Keep engine-style dropdowns (which host machine options) open when switching to ANY engine — including clean!
    const bool stay = anyHasOptions && i != owner.getSelected();
    if (dropdown->setIndex)
        dropdown->setIndex (i);
    else
        dropdown->index = i;
    if (dropdown != nullptr && dropdown->onPick)
        dropdown->onPick (i);
    if (self == nullptr)
        return;
    if (stay && dropdown != nullptr)
    {
        // its options show at the bottom: the list stays open, as big as it is now
        self->showOptions();
        dropdown->placeList();
        self->showOptions();  // (the width may have changed)
        self->repaint();
    }
    else
        self->closeSoon();
}

// === small pieces =============================================================================================

StepCircle::StepCircle (juce::String t) : text (std::move (t)) { setInterceptsMouseClicks (false, false); }

void StepCircle::setText (const juce::String& t)
{
    text = t;
    repaint();
}

void StepCircle::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const float d = std::min (r.getWidth(), r.getHeight());
    theme::stepCircle (g, r.withSizeKeepingCentre (d, d), text);
}

Tab::Tab (juce::String t) : text (std::move (t))
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void Tab::setText (const juce::String& t)
{
    text = t;
    repaint();
}

void Tab::setOn (bool o)
{
    if (o != on)
    {
        on = o;
        repaint();
    }
}

void Tab::setSegment (int side)
{
    segment = side;
    repaint();
}

int Tab::getIdealWidth() const
{
    // Six pixels of padding on each side in the joined header control.
    return widthMemo.get (WidthMemo::key ({ text }, { (uint64_t) (segment + 1) }),
                          [this] { return (segment >= 0 ? 12 : 24) + (int) std::ceil (widthOf (semibold (theme::text::base), ui (text))); });
}

void Tab::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto fill = theme::pick;
    const auto onInk = theme::pickText;
    const auto offInk = isMouseOver() ? theme::ink : theme::soft;
    const float rad = 6.0f;
    if (segment >= 0)
    {
        const bool left = segment == 0, middle = segment == 2;
        constexpr float frameW = 1.0f;
        const auto frame = theme::c (theme::mat.keyEdge);
        const float cr = std::min (rad, r.getHeight() * 0.5f), hw = frameW * 0.5f;
        const auto body = r.reduced (hw);
        juce::Path fillPath, framePath;
        if (middle)
        {
            const float x0 = r.getX(), y0 = body.getY(), x1 = body.getRight(), y1 = body.getBottom();
            fillPath.addRectangle (x0, y0, x1 - x0, y1 - y0);
            framePath.startNewSubPath (x0, y0);
            framePath.lineTo (x1, y0);
            framePath.lineTo (x1, y1);
            framePath.lineTo (x0, y1);
        }
        else
        {
            fillPath.addRoundedRectangle (body.getX(), body.getY(), body.getWidth() + (left ? 0.0f : hw), body.getHeight(), cr, cr, left, ! left, left, ! left);
            if (! left)
                fillPath.applyTransform (juce::AffineTransform::translation (-hw, 0.0f));
            if (left)
                framePath = fillPath;
            else
            {
                const float x0 = r.getX(), y0 = body.getY(), x1 = body.getRight(), y1 = body.getBottom();
                framePath.startNewSubPath (x0, y0);
                framePath.lineTo (x1 - cr, y0);
                framePath.quadraticTo (x1, y0, x1, y0 + cr);
                framePath.lineTo (x1, y1 - cr);
                framePath.quadraticTo (x1, y1, x1 - cr, y1);
                framePath.lineTo (x0, y1);
            }
        }
        g.setColour (on ? fill : theme::well);
        g.fillPath (fillPath);
        g.setColour (frame);
        g.strokePath (framePath, juce::PathStrokeType (frameW));
    }
    else if (on)
    {
        g.setColour (fill);
        theme::fillFace (g, r, rad);
    }
    drawLine (g, ui (text), r, semibold (theme::text::base), on ? onInk : offInk, juce::Justification::centred);
    if (badge)
    {
        g.setColour (on ? onInk : theme::led);
        g.fillEllipse (r.getRight() - 8.5f, r.getY() + 4.5f, 4.5f, 4.5f);
    }
}

void Tab::mouseUp (const juce::MouseEvent& e)
{
    if (isEnabled() && ! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()) && onClick)
        onClick();
}

SoonSlot::SoonSlot (juce::String t, Shape s) : text (std::move (t)), shape (s) { setInterceptsMouseClicks (false, false); }

void SoonSlot::setText (const juce::String& t)
{
    text = t;
    repaint();
}

void SoonSlot::setValue (const juce::String& v)
{
    value = v;
    repaint();
}

void SoonSlot::setSoonText (const juce::String& s)
{
    soonText = s;
    repaint();
}

void SoonSlot::setSmall (bool s)
{
    small = s;
    repaint();
}

void SoonSlot::setCompact (bool c)
{
    compact = c;
    repaint();
}

juce::String SoonSlot::soon() const { return soonText.isNotEmpty() ? soonText : i18n::tr ("soon"); }

int SoonSlot::getIdealWidth() const
{
    const auto badgeText = soon();
    return widthMemo.get (WidthMemo::key ({ badgeText, text, value }, { (uint64_t) shape, (uint64_t) small }), [&] {
        const float badge = theme::soonBadgeBox (badgeText, 0.0f, 0.0f).getWidth();  // the same width at either height
        switch (shape)
        {
            case Shape::key: return (int) std::ceil (3.0f + 2.0f * (small ? 9.0f : 15.0f) + widthOf (semibold (theme::text::base), ui (text)) + 6.0f + badge);
            case Shape::tab: return (int) std::ceil (3.0f + 24.0f + widthOf (semibold (theme::text::base), ui (text)) + 6.0f + badge);
            case Shape::chip:
                return (int) std::ceil (3.0f + 20.0f
                                        + std::max (widthOf (labelFont (10.0f), label (text)) + 6.0f + badge, widthOf (semibold (theme::text::base), value)));
        }
        return 0;
    });
}

int SoonSlot::getIdealHeight() const
{
    if (shape == Shape::tab)
        return 30;
    return compact && shape == Shape::key ? size::compact : size::control;
}

void SoonSlot::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto badgeText = soon();
    const auto f = semibold (theme::text::base);
    const auto shown = ui (text);
    if (theme::onBand (*this))
    {
        // black's header band: .top .soon { border-color: trimInk 40 %; color: trimSoft }, its badge trimInk 12 %
        g.setColour (theme::c (theme::mat.trimInk).withMultipliedAlpha (0.4f));
        dashedRoundedRect (g, r, shape == Shape::tab ? 6.0f : 7.0f, 1.5f, 4.5f, 3.0f);
        const float textW = widthOf (f, shown);
        const auto badge = theme::soonBadgeBox (badgeText, 0.0f, 0.0f, true);
        const float x = r.getCentreX() - (textW + 6.0f + badge.getWidth()) * 0.5f;
        const auto trimSoft = theme::c (theme::mat.trimSoft);
        drawLine (g, shown, r.withX (x).withWidth (textW + 1.0f), f, trimSoft);
        const auto box = theme::soonBadgeBox (badgeText, x + textW + 6.0f, r.getCentreY(), true);
        g.setColour (theme::c (theme::mat.trimInk).withMultipliedAlpha (0.12f));
        theme::fillFace (g, box, 6.0f);
        drawLine (g, badgeText, box, flipperfonts::get (9.5f, Weight::semibold), trimSoft, juce::Justification::centred);
        return;
    }
    theme::soonFrame (g, r, shape == Shape::tab ? 10.0f : 11.0f);
    if (shape == Shape::chip)
    {
        // a small line (10 px, line height 1.1, the badge lifts it to 12) over the value (13.5 px × 1.1)
        const float top = r.getCentreY() - (12.0f + 14.85f) * 0.5f;
        const juce::Rectangle<float> line1 (r.getX() + 11.5f, top, r.getWidth() - 23.0f, 12.0f);
        drawLine (g, label (text), line1, labelFont (10.0f), theme::soft);
        const auto badge = theme::soonBadgeBox (badgeText, line1.getX() + widthOf (labelFont (10.0f), label (text)) + 6.0f, line1.getCentreY() - 0.5f);
        theme::soonBadge (g, badge, badgeText);
        drawLine (g, value, line1.translated (0.0f, 12.0f).withHeight (14.85f), f, theme::soft);
        return;
    }
    const float textW = widthOf (f, shown);
    const auto badge0 = theme::soonBadgeBox (badgeText, 0.0f, 0.0f, true);
    const float total = textW + 6.0f + badge0.getWidth();
    const float x = r.getCentreX() - total * 0.5f;
    drawLine (g, shown, r.withX (x).withWidth (textW + 1.0f), f, theme::soft);
    // a flex item in the mock's keys and tabs: centred, as tall as its line box (vertical-align has no effect)
    theme::soonBadge (g, theme::soonBadgeBox (badgeText, x + textW + 6.0f, r.getCentreY(), true), badgeText);
}

// === Caption ==================================================================================================

namespace
{
constexpr float captionIndent = 7.0f, captionText = theme::text::caption, inlineLine = captionText * 1.15f;

juce::StringArray wrapWords (const juce::String& s, const juce::Font& f, float width)
{
    juce::StringArray lines;
    juce::String line;
    for (const auto& word : juce::StringArray::fromTokens (s, " ", ""))
    {
        const auto candidate = line.isEmpty() ? word : line + " " + word;
        if (line.isNotEmpty() && widthOf (f, candidate) > width)
        {
            lines.add (line);
            line = word;
        }
        else
            line = candidate;
    }
    if (line.isNotEmpty())
        lines.add (line);
    return lines;
}
} // namespace

Caption::Caption (juce::String t) : text (std::move (t)) {}

void Caption::setText (const juce::String& t)
{
    if (text == t)
        return;
    text = t;
    repaint();
}

void Caption::setTip (const juce::String& markup) { tip = markup; }
void Caption::setTipAlignRight (bool r) { tipRight = r; }

void Caption::setInline (bool i)
{
    isInline = i;
    repaint();
}

void Caption::attach (juce::Component* c) { control = c; }

void Caption::setHelp (bool h)
{
    if (help != h)
    {
        help = h;
        setMouseCursor (h && tip.isNotEmpty() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

int Caption::getIdealWidth() const
{
    if (isInline)
    {
        // the widest word (0.7.2, #46: no 34 px floor, so the words end a side caption's gap before the control)
        return widthMemo.get (WidthMemo::key ({ text }, { 1 }), [this] {
            float w = 0.0f;
            for (const auto& word : juce::StringArray::fromTokens (label (text), " ", ""))
                w = std::max (w, std::ceil (widthOf (labelFont (captionText), word)) + 1.0f);
            return (int) w;
        });
    }
    if (deckStyle)  // (0.7.2, #46) as deck::paintCaption draws it: its 4 px indent and the skin's deck face
        return widthMemo.get (WidthMemo::key ({ text }, { 2 }), [this] { return (int) std::ceil (deck::captionWidth (text)) + 1; });
    return widthMemo.get (WidthMemo::key ({ text }), [this] { return (int) std::ceil (captionIndent + widthOf (labelFont (captionText), label (text))); });
}

juce::Rectangle<int> Caption::getGroupBounds() const
{
    auto b = getBounds();
    if (auto* c = control.getComponent(); c != nullptr && c->getParentComponent() == getParentComponent())
        b = b.getUnion (c->getBounds());
    return b;
}

void Caption::paint (juce::Graphics& g)
{
    if (deckStyle)
    {
        deck::paintCaption (g, getLocalBounds().toFloat(), text);
        return;
    }
    const auto f = labelFont (captionText);
    const auto shown = label (text);
    const bool underline = help && tip.isNotEmpty();
    auto dots = [&g, &f] (const juce::String& line, float x, float baseline) {
        // text-decoration: underline dotted, 2 px under the baseline
        const float w = widthOf (f, line);
        g.setColour (theme::soft);
        for (float dx = 0.5f; dx < w; dx += 2.5f)
            g.fillEllipse (x + dx - 0.6f, baseline + 2.4f, 1.2f, 1.2f);
    };
    if (isInline)
    {
        const auto lines = wrapWords (shown, f, (float) getWidth());
        const float h = inlineLine * (float) lines.size();
        float y = ((float) getHeight() - h) * 0.5f;
        for (const auto& line : lines)
        {
            const juce::Rectangle<float> box (0.0f, y, (float) getWidth(), inlineLine);
            drawLine (g, line, box, f, theme::soft);
            if (underline)
                dots (line, 0.0f, box.getCentreY() - f.getHeight() * 0.5f + f.getAscent());
            y += inlineLine;
        }
        return;
    }
    // All skins now share the same Latin and Korean label face and baseline.
    const juce::Rectangle<float> box (captionIndent, (float) getHeight() - theme::text::captionGap - captionText,
                                      (float) getWidth() - captionIndent, captionText);
    drawLine (g, shown, box, f, theme::soft);
    if (underline)
        dots (shown, captionIndent, box.getCentreY() - f.getHeight() * 0.5f + f.getAscent());
}

// === RowLayout ================================================================================================

RowLayout::RowLayout (juce::Rectangle<int> r, int g, bool c) : row (r), gap (g), centre (c) {}

RowLayout& RowLayout::add (juce::Component& control, int width, int height, int bottomInset)
{
    entries.push_back ({ &control, nullptr, width, height, bottomInset, pendingExtra, right });
    pendingExtra = 0;
    return *this;
}

RowLayout& RowLayout::add (Caption& caption, juce::Component& control, int width, int height)
{
    entries.push_back ({ &control, &caption, width, height, 0, pendingExtra, right });
    pendingExtra = 0;
    caption.attach (&control);
    return *this;
}

RowLayout& RowLayout::space (int extra)
{
    pendingExtra += extra;
    return *this;
}

RowLayout& RowLayout::spacer()
{
    right = true;
    return *this;
}

int RowLayout::apply()
{
    auto groupWidth = [] (const Entry& e) {
        if (e.caption == nullptr)
            return e.width;
        if (e.caption->isInlineCaption())
            return e.caption->getIdealWidth() + theme::text::sideCaptionGap + e.width;
        return std::max (e.width, e.caption->getIdealWidth());
    };
    auto place = [this] (const Entry& e, int x) {
        const int bottom = centre ? row.getCentreY() + (e.height + 1) / 2 : row.getBottom() - e.bottomInset;
        const int top = bottom - e.height;
        if (e.caption != nullptr && e.caption->isInlineCaption())
        {
            // "chop by": the caption left of its control, as tall as it
            const int w = e.caption->getIdealWidth();
            e.caption->setBounds (x, top, w, e.height);
            e.control->setBounds (x + w + theme::text::sideCaptionGap, top, e.width, e.height);  // (0.7.2, #46: 6, was the knob's 7)
            return;
        }
        // a control under a wider caption stretches to it (the mock's column flex)
        const int w = e.caption != nullptr ? std::max (e.width, e.caption->getIdealWidth()) : e.width;
        e.control->setBounds (x, top, w, e.height);
        if (e.caption != nullptr)
            e.caption->setBounds (x, top - size::caption, w, size::caption);
    };
    // a row a skin's wider words would push past its end closes its gaps up (down to 4 px) to fit
    int leftGap = gap;
    {
        int words = 0, gaps = 0;
        for (const auto& e : entries)
            if (! e.right)
            {
                words += groupWidth (e) + e.extraBefore;
                ++gaps;
            }
        gaps = std::max (0, gaps - 1);
        while (leftGap > 4 && gaps > 0 && words + gaps * leftGap > row.getWidth())
            --leftGap;
    }
    int x = row.getX();
    bool first = true;
    for (const auto& e : entries)
        if (! e.right)
        {
            x += (first ? 0 : leftGap) + e.extraBefore;
            place (e, x);
            x += groupWidth (e);
            first = false;
        }
    const int leftEnd = x;
    int total = 0;
    first = true;
    for (const auto& e : entries)
        if (e.right)
        {
            total += (first ? 0 : gap + e.extraBefore) + groupWidth (e);
            first = false;
        }
    x = row.getRight() - total;
    first = true;
    for (const auto& e : entries)
        if (e.right)
        {
            x += first ? 0 : gap + e.extraBefore;
            place (e, x);
            x += groupWidth (e);
            first = false;
        }
    return leftEnd;
}

// === TipLayer =================================================================================================

TipLayer::TipLayer() { setInterceptsMouseClicks (false, false); }

TipLayer::~TipLayer()
{
    stopTimer();
    if (auto* p = listened.getComponent())
        p->removeMouseListener (this);
}

void TipLayer::parentHierarchyChanged()
{
    // one listener on the parent sees the mouse enter every caption and control under it, including controls a
    // caption is attached to after watch() (the editor lays its rows out, and attaches, in resized())
    auto* p = getParentComponent();
    if (p == listened.getComponent())
        return;
    if (auto* old = listened.getComponent())
        old->removeMouseListener (this);
    listened = p;
    if (p != nullptr)
        p->addMouseListener (this, true);
}

void TipLayer::watch (Caption& c)
{
    captions.emplace_back (&c);
    c.setHelp (help);
}

TipLayer::ControlTip& TipLayer::entryFor (juce::Component& control)
{
    for (auto& c : controls)
        if (c.control.getComponent() == &control)
            return c;
    controls.push_back ({});
    controls.back().control = &control;
    return controls.back();
}

void TipLayer::watch (juce::Component& target, const juce::String& markup, bool alignRight)
{
    auto& c = entryFor (target);
    c.tip = markup;
    c.alignRight = alignRight;
}

void TipLayer::setHint (juce::Component& target, const juce::String& markup, std::function<bool()> wanted, std::function<void()> shown)
{
    auto& c = entryFor (target);
    c.hint = markup;
    c.hintWanted = std::move (wanted);
    c.hintShown = std::move (shown);
}

TipLayer::ControlTip* TipLayer::controlTipFor (juce::Component* comp)
{
    for (auto& c : controls)
        if (auto* control = c.control.getComponent(); control != nullptr && (comp == control || control->isParentOf (comp)))
            return &c;
    return nullptr;
}

void TipLayer::showControlTip (const ControlTip& c, const juce::String& markup)
{
    auto* target = c.control.getComponent();
    if (markup.isEmpty() || target == nullptr || target->getParentComponent() == nullptr || ! target->isVisible())
        return;
    show (markup, getLocalArea (target->getParentComponent(), target->getBounds()), c.alignRight);
}

void TipLayer::timerCallback()
{
    stopTimer();
    auto* control = hintPending.getComponent();
    hintPending = nullptr;
    if (help || control == nullptr || ! control->isMouseOverOrDragging (true))
        return;
    if (auto* c = controlTipFor (control); c != nullptr && c->hint.isNotEmpty() && (! c->hintWanted || c->hintWanted()))
    {
        showControlTip (*c, c->hint);
        if (c->hintShown)
            c->hintShown();
    }
}

void TipLayer::setHelp (bool on)
{
    help = on;
    for (auto& c : captions)
        if (c != nullptr)
            c->setHelp (on);
    if (! on)
        hide();
}

Caption* TipLayer::captionFor (juce::Component* comp) const
{
    for (auto& c : captions)
        if (c != nullptr)
        {
            auto* control = c->getControl();
            if (comp == c.getComponent() || (control != nullptr && (comp == control || control->isParentOf (comp))))
                return c.getComponent();
        }
    return nullptr;
}

void TipLayer::mouseEnter (const juce::MouseEvent& e)
{
    if (! help)
    {
        // a one-time hint, after a moment over the control (passing over it shows nothing)
        if (auto* c = controlTipFor (e.eventComponent); c != nullptr && c->hint.isNotEmpty() && (! c->hintWanted || c->hintWanted()))
        {
            hintPending = c->control.getComponent();
            startTimer (600);
        }
        return;
    }
    if (auto* c = captionFor (e.eventComponent))
        showFor (*c);
    else if (auto* t = controlTipFor (e.eventComponent))
        showControlTip (*t, t->tip);
}

void TipLayer::mouseExit (const juce::MouseEvent& e)
{
    if (captionFor (e.eventComponent) != nullptr)
        hide();
    else if (auto* t = controlTipFor (e.eventComponent))
    {
        // leaving a child of the control for the control itself is no exit
        auto* control = t->control.getComponent();
        if (control != nullptr && control->isMouseOver (true))
            return;
        stopTimer();
        hintPending = nullptr;
        hide();
    }
}

void TipLayer::showFor (Caption& c)
{
    if (c.getTip().isEmpty() || c.getParentComponent() == nullptr)
    {
        hide();
        return;
    }
    show (c.getTip(), getLocalArea (c.getParentComponent(), c.getGroupBounds()), c.isTipAlignedRight());
}

void TipLayer::show (const juce::String& m, juce::Rectangle<int> anchor, bool alignRight)
{
    hide();
    markup = m;
    placement = theme::placeTip (markup, anchor.toFloat(), alignRight, getLocalBounds().toFloat().reduced (4.0f));
    showing = true;
    repaintBubble();
}

void TipLayer::showValue (const juce::String& m, juce::Rectangle<int> anchor)
{
    if (showing && m == markup)
        return;
    hide();
    markup = m;
    placement = theme::placeShortTip (markup, anchor.toFloat(), getLocalBounds().toFloat().reduced (4.0f));
    showing = true;
    repaintBubble();
}

void TipLayer::hide()
{
    if (! showing)
        return;
    showing = false;
    repaintBubble();
}

void TipLayer::repaintBubble()
{
    // 3 px more up and left: an area that holds only the shadow strip of a key would repaint the background there
    // but skip the key (JUCE skips children whose bounds miss the area), wiping its shadow
    repaint (placement.bubble.expanded (10.0f).getSmallestIntegerContainer().withTrimmedLeft (-size::shadow).withTrimmedTop (-size::shadow));
}

juce::StringArray TipLayer::tipsForTests() const
{
    juce::StringArray all;
    for (auto& c : controls)
        for (auto* t : { &c.tip, &c.hint })
            if (t->isNotEmpty())
                all.add (*t);
    for (auto& c : captions)
        if (c != nullptr && c->getTip().isNotEmpty())
            all.add (c->getTip());
    return all;
}

void TipLayer::paint (juce::Graphics& g)
{
    if (showing)
        theme::drawTip (g, markup, placement);
}
// --- SampleField ----------------------------------------------------------------------------------------------

namespace
{
constexpr float arrowW = 9.0f;  // the hover arrows' column, after the number
}

SampleField::SampleField (juce::String c) : caption (std::move (c))
{
    editor.setSelectAllWhenFocused (true);
    editor.setInputRestrictions (9, "0123456789");
    editor.onReturnKey = [this] { closeEditor (true); };
    editor.onEscapeKey = [this] { closeEditor (false); };
    editor.onFocusLost = [this] { closeEditor (true); };
    addChildComponent (editor);
}

SampleField::~SampleField()
{
    if (inGesture && binding.end)
        binding.end();
}

void SampleField::bind (Binding b)
{
    if (inGesture && binding.end)
        binding.end();
    inGesture = dragged = false;
    binding = std::move (b);
    repaint();
}

void SampleField::setCaption (const juce::String& c)
{
    caption = c;
    repaint();
}

int64_t SampleField::getValue() const { return binding.get != nullptr ? binding.get() : -1; }

juce::String SampleField::getValueText() const
{
    const auto v = getValue();
    return v < 0 ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) : juce::String ((juce::int64) v);
}

juce::Font SampleField::valueFont() const { return theme::valueFont (theme::text::knobValue, Weight::semibold); }

int SampleField::getIdealWidth() const
{
    // 8 digits whatever the value, and the arrows' column
    const float text = std::max (widthOf (labelFont (theme::text::knobCaption), label (caption)), widthOf (valueFont(), "88888888"));
    return (int) std::ceil (text + 3.0f + arrowW);
}

int SampleField::getIdealHeight() const { return size::knobSmall; }

juce::Rectangle<float> SampleField::textBlock() const
{
    const float h = captionLine + valueLine;
    return { 0.0f, twoLineTop ((float) getHeight(), h, captionLine, labelFont (theme::text::knobCaption), valueLine, valueFont()), (float) getWidth(), h };
}

juce::Rectangle<int> SampleField::getValueTextBounds() const
{
    const auto t = textBlock();
    float shift = 0.0f;
    twoLineTop ((float) getHeight(), captionLine + valueLine, captionLine, labelFont (theme::text::knobCaption), valueLine, valueFont(), &shift);
    return juce::Rectangle<float> (t.getX(), t.getY() + captionLine + shift, std::max (0.0f, t.getWidth() - arrowW - 1.0f), valueLine).toNearestInt();
}

juce::Rectangle<int> SampleField::arrowBounds (bool up) const
{
    const auto v = getValueTextBounds();
    const float x = (float) getWidth() - arrowW, half = (float) v.getHeight() * 0.5f;
    return juce::Rectangle<float> (x, (float) v.getY() + (up ? 0.0f : half), arrowW, half).getSmallestIntegerContainer();
}

double SampleField::fpp() const
{
    const double f = binding.framesPerPixel ? binding.framesPerPixel() : 1.0;
    return std::isfinite (f) && f > 0.0 ? f : 1.0;
}

juce::String SampleField::getTooltip()
{
    const auto v = getValue();
    const double rate = binding.sampleRate ? binding.sampleRate() : 0.0;
    if (v < 0 || rate <= 0.0)
        return {};
    return (unitWord.isNotEmpty() ? juce::String ((juce::int64) v) + " " + unitWord + juce::String::fromUTF8 (" \xc2\xb7 ") : juce::String())
           + juce::String ((double) v / rate, 4) + " s";
}

void SampleField::resized()
{
    if (editor.isVisible())
        showEditor();
}

void SampleField::paint (juce::Graphics& g)
{
    const auto ink = theme::bandInk (*this, theme::ink), soft = theme::bandSoft (*this, theme::soft);
    auto t = textBlock();
    drawLine (g, label (caption), t.removeFromTop (captionLine), labelFont (theme::text::knobCaption), soft);
    if (! editor.isVisible())
        drawLine (g, getValueText(), getValueTextBounds().toFloat(), valueFont(), ink);
    if (showsArrows() && isEnabled())
        for (const bool up : { true, false })
        {
            const auto b = arrowBounds (up).toFloat().reduced (1.5f, 1.0f);
            juce::Path p;
            const float cx = b.getCentreX(), w = std::min (b.getWidth(), 7.0f) * 0.5f, h = std::min (b.getHeight(), 5.0f);
            const float y0 = b.getCentreY() - h * 0.5f, y1 = y0 + h;
            if (up)
                p.addTriangle (cx - w, y1, cx + w, y1, cx, y0);
            else
                p.addTriangle (cx - w, y0, cx + w, y0, cx, y1);
            g.setColour (soft);
            g.fillPath (p);
        }
}

void SampleField::mouseEnter (const juce::MouseEvent&)
{
    hover = true;
    repaint();
}

void SampleField::mouseExit (const juce::MouseEvent&)
{
    hover = false;
    repaint();
}

void SampleField::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (! bound() ? juce::MouseCursor::NormalCursor
                    : getValueTextBounds().contains (e.getPosition()) ? juce::MouseCursor::IBeamCursor
                                                                      : juce::MouseCursor::UpDownResizeCursor);
}

void SampleField::step (int64_t from, double frames)
{
    if (binding.set == nullptr)
        return;
    const auto to = std::max<int64_t> (0, from + (int64_t) std::llround (frames));
    if (to != getValue())
        binding.set (to);
    repaint();
}

void SampleField::mouseDown (const juce::MouseEvent& e)
{
    pressed = true;
    dragged = clickOnValue = false;
    if (! bound() || ! isEnabled() || e.mods.isPopupMenu())
        return;
    // an arrow clicked: one step (a waveform pixel; shift: a frame)
    for (const bool up : { true, false })
        if (arrowBounds (up).contains (e.getPosition()))
        {
            if (binding.begin)
                binding.begin();
            step (getValue(), (up ? 1.0 : -1.0) * (e.mods.isShiftDown() ? 1.0 : std::max (1.0, fpp())));
            if (binding.end)
                binding.end();
            pressed = false;
            return;
        }
    clickOnValue = getValueTextBounds().contains (e.getPosition());
    anchorY = e.position.y;
    dragFrom = getValue();
    fine = e.mods.isShiftDown();
}

void SampleField::dragForTests (float pixelsUp, bool shift)
{
    if (! bound())
        return;
    if (binding.begin)
        binding.begin();
    step (getValue(), (double) pixelsUp * (shift ? 1.0 : fpp()));
    if (binding.end)
        binding.end();
}

void SampleField::mouseDrag (const juce::MouseEvent& e)
{
    if (! pressed || ! bound() || ! isEnabled() || e.mods.isPopupMenu())
        return;
    if (! dragged && e.getDistanceFromDragStart() < 3)
        return;
    if (! dragged)
    {
        dragged = true;
        if (binding.begin)
            binding.begin();
        inGesture = true;
        anchorY = e.position.y;
        dragFrom = getValue();
    }
    if (e.mods.isShiftDown() != fine)  // shift pressed or let go mid-drag: carry on from here
    {
        fine = e.mods.isShiftDown();
        anchorY = e.position.y;
        dragFrom = getValue();
    }
    step (dragFrom, (double) (anchorY - e.position.y) * (fine ? 1.0 : fpp()));  // up = later
}

void SampleField::mouseUp (const juce::MouseEvent&)
{
    if (! std::exchange (pressed, false))
        return;
    if (inGesture)
    {
        inGesture = false;
        if (binding.end)
            binding.end();
    }
    else if (clickOnValue && ! dragged && isEnabled())
        showEditor();
}

void SampleField::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() && bound() && isEnabled())
        showEditor();
}

void SampleField::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! bound() || ! isEnabled() || inGesture)
        return;
    const int n = wheel.next (e, w);
    if (n == 0)
        return;
    if (binding.begin)
        binding.begin();
    step (getValue(), (double) n * (e.mods.isShiftDown() ? 1.0 : std::max (1.0, fpp())));
    if (binding.end)
        binding.end();
}

void SampleField::enablementChanged()
{
    dimWhenDisabled (*this);
    if (! isEnabled())
        editor.setVisible (false);
}

void SampleField::focusOfChildComponentChanged (FocusChangeType)
{
    if (editor.isVisible() && ! editor.hasKeyboardFocus (true))
        closeEditor (true);
}

void SampleField::showEditor()
{
    if (! bound())
        return;
    styleEditor (editor, valueFont());
    const auto v = getValueTextBounds();
    const int x = std::max (0, v.getX() - 4);
    editor.setBounds (x, v.getY(), std::max (0, getWidth() - x), std::min (v.getHeight() + 3, getHeight() - v.getY()));
    if (! editor.isVisible())
    {
        editStart = getValueText();
        editor.setText (editStart, false);
        editor.setVisible (true);
        editor.grabKeyboardFocus();
        editor.selectAll();
        clickAway.arm (true);
    }
    repaint();
}

void SampleField::closeEditor (bool apply)
{
    if (! editor.isVisible())
        return;
    const auto t = editor.getText();
    clickAway.arm (false);
    editor.setVisible (false);
    if (apply)
        applyTyped (t);
    repaint();
}

void SampleField::applyTyped (const juce::String& typed)
{
    const auto digits = typed.retainCharacters ("0123456789");
    if (digits.isEmpty() || typed.trim() == editStart.trim() || ! bound())
        return;
    const auto v = (int64_t) digits.substring (0, 12).getLargeIntValue();
    if (binding.begin)
        binding.begin();
    if (binding.setExact)
        binding.setExact (v);
    else if (binding.set)
        binding.set (v);
    if (binding.end)
        binding.end();
    repaint();
}

} // namespace widgets

namespace widgets
{
void setAlphaClipped (juce::Component& c, float alpha)
{
    c.setAlpha (alpha);
    const bool clipped = c.getAlpha() < 1.0f;
    if (clipped == (dynamic_cast<AlphaClip*> (c.getCachedComponentImage()) != nullptr))
        return;
    if (! clipped)
        c.setCachedComponentImage (nullptr);
    else if (c.getCachedComponentImage() == nullptr)  // (never in place of another cache)
        c.setCachedComponentImage (new AlphaClip (c));
}
} // namespace widgets
