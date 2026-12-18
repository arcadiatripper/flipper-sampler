// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "FxScreen.h"
#include "Icons.h"
#include "Deck.h"
#include "FxSlots.h"
#include "I18n.h"

using theme::Weight;
namespace fx = flipper::fx;

namespace fxui
{
namespace
{
const juce::Colour white (0xffffffff), black (0xff000000);

// a glyph on a 10-unit grid (strokes 1.5 units wide; dots and boxes filled)
// (0.7.2, #55) the slots' and the pads' signs are the one table's (Icons.h): a slot's, a pad's
icons::Id slotId (int slot) { return (icons::Id) ((int) icons::Id::slotFilter + juce::jlimit (0, numSlots - 1, slot)); }

icons::Id padId (int pad)
{
    using P = fx::Pad;
    switch ((P) pad)
    {
        case P::cut: return icons::Id::fxCut;
        case P::cut8:
        case P::cut16: return icons::Id::fxGate;
        case P::stop: return icons::Id::fxBrake;
        case P::back: return icons::Id::fxRew;
        case P::half: return icons::Id::fxHalf;
        case P::rev: return icons::Id::fxRev;
        case P::lowpass: return icons::Id::fxLowpass;
        case P::highpass: return icons::Id::fxHighpass;
        case P::echo: return icons::Id::fxEcho;
        case P::crush: return icons::Id::fxCrush;
        default: return icons::Id::fxRoll;  // the stutters
    }
}

} // namespace

juce::Path padGlyphForTests (int pad)
{
    const auto& gl = icons::get (padId (pad));
    juce::Path all;
    juce::PathStrokeType (icons::stroke).createStrokedPath (all, gl.stroke);
    all.addPath (gl.fill);
    return all;
}

// a word drawn in the box, made smaller (down to 75 %) when it does not fit; returns how much smaller (1: as it is)
float fitted (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> box, juce::Font f, juce::Colour c, juce::Justification j)
{
    const float w = theme::textWidth (f, text);
    float k = 1.0f;
    if (w > box.getWidth() && w > 0.0f)
    {
        k = box.getWidth() / w;
        f = f.withHeight (f.getHeight() * std::max (0.75f, k));
    }
    g.setFont (f);
    g.setColour (c);
    g.drawText (text, box, j, true);
    if (widgets::textSpy)  // (0.6.4: the fit test sees the tiles' words too)
        widgets::textSpy (text, f, box, true);
    return k;
}

juce::Font tileNameFont()
{
    // a tile's name: black and grey print capitals (a size smaller, so they fit beside the icon)
    switch (theme::skin)
    {
        case theme::Skin::cyan:
        case theme::Skin::black: return theme::font (theme::Role::ui, 11.5f, Weight::semibold);
        case theme::Skin::grey: return theme::font (theme::Role::ui, 12.0f, Weight::semibold);
        case theme::Skin::purple: return theme::font (theme::Role::ui, 12.0f, Weight::semibold);
        case theme::Skin::clean: break;
    }
    return theme::font (theme::Role::ui, 13.0f, Weight::semibold);
}

int groupOf (int slot)
{
    for (int i = 0; i < 4; ++i)
        if (slot >= groups[i].first && slot < groups[i].first + groups[i].count)
            return i;
    return 3;
}

const char* slotName (int slot) { return fx::slotId ((fx::Slot) juce::jlimit (0, numSlots - 1, slot)); }

juce::String slotTitle (int slot)
{
    // (0.5.1: the last slot is the master, the chain's end: "all" read as if it held every effect)
    static const char* en[] { "filter", "punch", "distort", "crush", "tape", "chorus", "texture", "echo", "space", "master" };
    const int s = juce::jlimit (0, numSlots - 1, slot);
    return i18n::tr (en[(size_t) s], "rack");  // (the table's "rack|…" words, 0.5.1)
}

juce::String groupTitle (int group)
{
    // (0.5.1: the last group is the end of the chain, where the master is)
    static const char* en[] { "basics", "color", "space", "end" };
    const int g = juce::jlimit (0, 3, group);
    return i18n::tr (en[(size_t) g], "rack group");
}

juce::Colour slotColour (int slot)
{
    const auto base = juce::Colour (theme::fxSlot[(size_t) juce::jlimit (0, numSlots - 1, slot)]);
    if (slot == numSlots - 1)  // all: bright accent on dark themes, dark ink on light themes
        return theme::skin == theme::Skin::clean ? theme::ink
                                                 : (theme::skin == theme::Skin::purple ? juce::Colour (theme::night ? 0xffa8a2cc : 0xff34343c) : theme::c (theme::mat.keyInk));
    switch (theme::skin)
    {
        case theme::Skin::black:
        case theme::Skin::cyan: return base.withMultipliedSaturation (1.05f).withMultipliedBrightness (theme::night ? 0.9f : 1.0f);
        case theme::Skin::grey: return base.withMultipliedSaturation (0.7f).withMultipliedBrightness (0.92f);  // printed
        case theme::Skin::purple: return base.withMultipliedSaturation (1.1f);
        case theme::Skin::clean: break;
    }
    return theme::night ? base.withMultipliedBrightness (0.92f) : base;
}

juce::Colour detailFill (int slot)
{
    const auto c = slot == numSlots - 1 ? theme::mix (theme::ink, theme::paper, 0.5f) : slotColour (slot);
    switch (theme::skin)
    {
        case theme::Skin::black:
        case theme::Skin::cyan: return c;  // a glow of it over the dark panel (paintDetailPanel)
        case theme::Skin::grey: return theme::mix (c, theme::paper, 0.12f);
        case theme::Skin::purple: return theme::mix (c, theme::well, 0.12f);
        case theme::Skin::clean: break;
    }
    return theme::mix (c, theme::paper, theme::night ? 0.2f : 0.24f);
}

void slotIcon (juce::Graphics& g, int slot, juce::Rectangle<float> box, bool live, juce::Colour print)
{
    const auto colour = slotColour (slot);
    const float alpha = live ? 1.0f : 0.5f;
    const auto gl = slotId (slot);
    switch (theme::skin)
    {
        case theme::Skin::black:
        case theme::Skin::cyan:
        case theme::Skin::grey:
        {
            // printed on the key: the glyph alone, in the key's ink (the slot's colour is the key's band)
            const auto ink = print.isTransparent() ? theme::c (theme::mat.keyInk) : print;
            icons::draw (g, gl, box.reduced (1.0f), ink.withMultipliedAlpha (alpha));
            return;
        }
        case theme::Skin::purple:
        case theme::Skin::clean: break;
    }
    // a square of the slot's colour, an ink border, the glyph in white (ink on the light ones)
    constexpr float rad = 5.0f;
    const auto face = box.reduced (0.5f);
    g.setColour (colour.withMultipliedAlpha (alpha));
    theme::fillFace (g, face, rad);
    g.setColour (theme::ink.withMultipliedAlpha (alpha));
    theme::strokeFace (g, face, rad, 1.6f);
    const auto glyphInk = slot == numSlots - 1 ? theme::paper : theme::textOn (colour, theme::ink);
    icons::draw (g, gl, face.reduced (face.getWidth() * 0.12f), glyphInk.withMultipliedAlpha (alpha));
}

const char* padName (int pad) { return fxslots::at (pad).name; }  // (0.6.2: by place, FxSlots.h)

// (0.6.2) each fraction is on one pad only now (the cut on 1/8 and 1/16 went): its name as it is
juce::String padLabel (int pad) { return i18n::tr (padName (pad), "fx pad"); }

juce::String padFullName (int pad)
{
    const juce::String n (padName (pad));
    if (n == "half")
        return i18n::tr ("half speed");
    if (n == "rev")
        return i18n::tr ("reverse");
    return padLabel (pad);
}

juce::Colour padColour (fx::PadGroup group)
{
    if (theme::skin == theme::Skin::purple)
    {
        // the four round buttons: red, yellow, green, blue
        constexpr uint32_t hex[] { 0xffe23b4c, 0xfff2bd2c, 0xff2fa25c, 0xff3a6fe0 };
        return juce::Colour (hex[(size_t) group]);
    }
    const auto c = juce::Colour (theme::fxGroup[(size_t) group]);  // (0.7.2, #67: the slots' hues; its amber was ffb62e)
    if (theme::skin == theme::Skin::grey)
        return c.withMultipliedSaturation (0.8f).withMultipliedBrightness (0.95f);
    return c;
}

void padIcon (juce::Graphics& g, int pad, juce::Rectangle<float> box, juce::Colour ink)
{
    icons::draw (g, padId (pad), box, ink);  // (0.7.2, #55: purple on its cells)
}

void paintDetailPanel (juce::Graphics& g, juce::Rectangle<float> area, int slot, float tabX)
{
    const auto col = slotColour (slot);
    juce::Path tab;
    tab.addTriangle (tabX - 7.0f, area.getY() + 0.5f, tabX + 7.0f, area.getY() + 0.5f, tabX, area.getY() - 6.0f);
    constexpr float rad = 7.0f;
    const bool dark = theme::isDark();
    const auto base = theme::track;
    g.setColour (base);
    theme::fillFace (g, area, rad);
    g.setColour (col.withAlpha (dark ? 0.11f : 0.12f));
    theme::fillFace (g, area, rad);
    theme::insetShadow (g, area, rad, 1.0f, 2.0f, black.withAlpha (dark ? 0.50f : 0.10f));
    g.setColour (col.withAlpha (0.40f));
    theme::strokeFace (g, area.reduced (0.5f), rad - 0.5f, 1.0f);
    g.setColour (theme::mix (col, base, 0.12f));
    g.fillPath (tab);
}

void paintGroupCaption (juce::Graphics& g, juce::Rectangle<float> span, const juce::String& text)
{
    const auto f = theme::labelFont (theme::text::caption, Weight::medium);
    const auto words = theme::cased (theme::Role::label, text);
    const float w = theme::textWidth (f, words);
    g.setFont (f);
    g.setColour (theme::soft);
    g.drawText (words, span.withWidth (w + 2.0f).translated (4.0f, 0.0f), juce::Justification::centredLeft, false);
    const float x = span.getX() + 4.0f + w + 8.0f;
    if (x < span.getRight() - 4.0f)
    {
        g.setColour (theme::ink.withAlpha (theme::isDark() ? 0.12f : 0.14f));
        g.fillRect (x, std::round (span.getCentreY()), span.getRight() - 4.0f - x, 1.0f);
    }
}

void paintFxDrawer (juce::Graphics& g, juce::Rectangle<float> drawer)
{
    constexpr float rad = 7.0f;
    const bool dark = theme::isDark();
    g.setColour (theme::track);
    theme::fillFace (g, drawer, rad);
    theme::insetShadow (g, drawer, rad, 1.0f, 2.0f, black.withAlpha (dark ? 0.50f : 0.12f));
    g.setColour (theme::c (theme::mat.keyEdge).withMultipliedAlpha (0.7f));
    theme::strokeFace (g, drawer.reduced (0.5f), rad - 0.5f, 1.0f);
}
} // namespace fxui

// === FxLamp ======================================================================================================

FxLamp::FxLamp()
{
    setRepaintsOnMouseActivity (false);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}
FxLamp::~FxLamp() = default;

void FxLamp::bind (juce::RangedAudioParameter* p)
{
    if (p == param)
        return;
    attachment.reset();
    param = p;
    if (p != nullptr)
    {
        attachment = std::make_unique<juce::ParameterAttachment> (*p, [this] (float v) {
            on = v >= 0.5f;
            repaint();
        });
        attachment->sendInitialUpdate();
    }
}

void FxLamp::setStandby (bool s)
{
    if (s == standby)
        return;
    standby = s;
    repaint();
}

void FxLamp::paint (juce::Graphics& g)
{
    // the master off (0.5.1): a lit lamp drawn faint (the slot keeps it; the rack is not heard)
    if (standby && on)
    {
        g.beginTransparencyLayer (0.35f);
        const juce::ScopedValueSetter<bool> plain (standby, false);
        paint (g);
        g.endTransparencyLayer();
        return;
    }
    const auto c = getLocalBounds().toFloat().getCentre();
    const juce::Rectangle<float> l (c.x - 3.5f, c.y - 3.5f, 7.0f, 7.0f);
    if (on)
    {
        for (int i = 3; i >= 1; --i)
        {
            g.setColour (theme::led.withAlpha (0.12f));
            g.fillEllipse (l.expanded (1.3f * (float) i));
        }
        g.setColour (theme::led);
        g.fillEllipse (l);
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.fillEllipse (l.getX() + 1.8f, l.getY() + 1.3f, 2.2f, 1.8f);
    }
    else
    {
        g.setColour (theme::isDark() ? juce::Colours::black.withAlpha (0.45f) : juce::Colours::black.withAlpha (0.12f));
        g.fillEllipse (l);
        g.setColour (theme::c (theme::mat.keyEdge));
        g.drawEllipse (l.reduced (0.5f), 0.9f);
    }
}

void FxLamp::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || ! isEnabled() || e.mods.isPopupMenu())
        return;
    attachment->setValueAsCompleteGesture (on ? 0.0f : 1.0f);
}

// === RackTile ====================================================================================================

RackTile::RackTile (int s) : slot (s)
{
    setPaintingIsUnclipped (true);  // the shadow, 3 px past the right and bottom edges
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    dial.setSmall (true);
    dial.setDialOnly (true);
    addAndMakeVisible (dial);
    addAndMakeVisible (lamp);
}

void RackTile::setTitle (const juce::String& t)
{
    if (t != title)
    {
        title = t;
        repaint();
    }
}

void RackTile::setState (const juce::String& value, bool isLive, bool isPicked)
{
    if (value == valueText && isLive == live && isPicked == picked)
        return;
    const bool look = isLive != live || isPicked != picked;
    valueText = value;
    live = isLive;
    picked = isPicked;
    if (look)
        repaintAll();
    else
        repaint();
}

void RackTile::resized()
{
    // (0.6.4) narrow (the drum screen's tiles): a smaller dial at the top right, beside the icon
    if (getWidth() < 72)
        dial.setBounds (getWidth() - 20 - 5, 4, 20, 20);
    else
        dial.setBounds (getWidth() - dialSize - 4, getHeight() - dialSize - 3, dialSize, dialSize);
    lamp.setBounds (getWidth() - FxLamp::size - 1, theme::skin == theme::Skin::black ? 5 : 2, FxLamp::size, FxLamp::size);
    repaintAll();
}

void RackTile::mouseDown (const juce::MouseEvent& e)
{
    dragging = false;
    dragFrom = getPosition();
    if (! e.mods.isPopupMenu() && onPick)
        onPick();
}

static constexpr int numSlotsForDrag = fxui::numSlots;

void RackTile::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || slot == numSlotsForDrag - 1 || ! onDrop)
        return;
    if (! dragging && e.getDistanceFromDragStart() < 6)
        return;
    dragging = true;
    toFront (false);
    int nx = dragFrom.x + e.getDistanceFromDragStartX();
    if (auto* p = getParentComponent())
        nx = juce::jlimit (18, std::max (18, p->getWidth() - 18 - getWidth()), nx);
    setTopLeftPosition (nx, dragFrom.y);
}

void RackTile::mouseUp (const juce::MouseEvent&)
{
    if (! dragging)
        return;
    dragging = false;
    if (onDrop)
        onDrop (slot, getBounds().getCentreX());
}

void RackTile::repaintAll()
{
    auto* parent = getParentComponent();
    const auto now = parent != nullptr && isVisible() ? getBounds().withSize (getWidth() + 4, getHeight() + 4) : juce::Rectangle<int>();
    if (parent != nullptr && ! painted.isEmpty() && painted != now)
        parent->repaint (painted);
    if (parent != nullptr && ! now.isEmpty())
        parent->repaint (now);
    painted = now;
}

void RackTile::parentHierarchyChanged()
{
    painted = {};
    repaintAll();
}

void RackTile::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto colour = fxui::slotColour (slot);
    constexpr float rad = 6.0f;
    g.setColour (theme::isDark() ? juce::Colours::black.withAlpha (0.35f) : juce::Colours::black.withAlpha (0.08f));
    theme::fillFace (g, r.translated (0.0f, 1.5f), rad);
    g.setGradientFill (juce::ColourGradient (theme::c (theme::mat.keyHi), 0.0f, r.getY(), theme::c (theme::mat.keyLo), 0.0f, r.getBottom(), false));
    theme::fillFace (g, r, rad);
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (theme::faceShape (r.reduced (0.5f), rad - 0.5f));
        if (picked || live)
        {
            g.setGradientFill (juce::ColourGradient (colour.withAlpha (picked ? 0.16f : 0.09f), 0.0f, r.getY(),
                                                     colour.withAlpha (0.0f), 0.0f, r.getY() + r.getHeight() * 0.55f, false));
            g.fillRect (r);
        }
        g.setColour (colour.withMultipliedAlpha (live || picked ? 0.95f : 0.25f));
        g.fillRect (r.withHeight (3.0f));
    }
    const bool hover = isMouseOver (true) && isEnabled();
    theme::insetShadow (g, r, rad, 1.0f, 0.0f, theme::c (theme::mat.keyGloss));
    const auto borderCol = picked ? colour
                                  : (hover ? theme::mix (colour, theme::c (theme::mat.keyEdge), 0.55f)
                                           : (live ? colour.withAlpha (0.65f) : theme::c (theme::mat.keyEdge)));
    g.setColour (borderCol);
    theme::strokeFace (g, r.reduced (picked ? 0.75f : 0.5f), rad - 0.5f, picked ? 1.5f : (hover ? 1.25f : 1.0f));
    juce::Colour print = theme::c (theme::mat.keyInk);
    juce::Colour softPrint = theme::keySoft();
    if (! live && ! picked)
        softPrint = softPrint.withMultipliedAlpha (theme::dimOff);
    auto valueInk = live ? print : softPrint;
    if (getWidth() < 72)
    {
        const float d = (float) dial.getBottom();
        fxui::slotIcon (g, slot, { 7.0f, (float) dial.getY() + 2.5f, 15.0f, 15.0f }, live || picked, print);
        const juce::Rectangle<float> nameBox (7.0f, d + 1.0f, (float) getWidth() - 12.0f, 14.0f);
        nameScale = fxui::fitted (g, theme::cased (theme::Role::ui, title), nameBox, fxui::tileNameFont(), live || picked ? print : softPrint);
        const juce::Rectangle<float> valueBox (7.0f, nameBox.getBottom(), (float) getWidth() - 12.0f, (float) getHeight() - nameBox.getBottom() - 3.0f);
        valueScale = fxui::fitted (g, valueText, valueBox, theme::valueFont (12.0f, Weight::semibold), valueInk);
        return;
    }
    const float top = 6.5f;
    const juce::Rectangle<float> icon (7.0f, top + 1.0f, 15.0f, 15.0f);
    fxui::slotIcon (g, slot, icon, live || picked, print);
    const float nameX = icon.getRight() + 5.0f, nameRight = (float) lamp.getX() + 2.0f;
    nameScale = fxui::fitted (g, theme::cased (theme::Role::ui, title), { nameX, top, nameRight - nameX, 17.0f }, fxui::tileNameFont(),
                              live || picked ? print : softPrint);
    const juce::Rectangle<float> valueBox (8.0f, (float) dial.getY() + 1.0f, (float) dial.getX() - 10.0f, (float) dial.getHeight() - 2.0f);
    valueScale = fxui::fitted (g, valueText, valueBox, theme::valueFont (13.5f, Weight::semibold), valueInk);
}

// === FxPads ======================================================================================================

FxPads::FxPads (FlipperProcessor& p) : proc (p)
{
    setPaintingIsUnclipped (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);  // (0.7.2, #49: as the slice pads)
}

juce::String FxPads::getTooltip()
{
    const int i = hoverPad >= 0 ? hoverPad : padAt (getMouseXYRelative().toFloat());
    if (i < 0 || i >= count())
        return {};
    const int slot = slotOf (i);
    switch (slot)
    {
        case 0: return i18n::tr ("cut: instant mute kill-switch while held");
        case 4: return i18n::tr ("stop: vinyl turntable tape-stop brake");
        case 5: return i18n::tr ("back: quick DJ tape rewind spinback");
        case 6: return i18n::tr ("half: instant half-speed pitch-down");
        case 7: return i18n::tr ("rev: real-time reverse playback");
        case 12: return i18n::tr ("echo: momentary dub echo throw");
        case 13: return i18n::tr ("crush: momentary lo-fi bitcrusher");
        case 15: return i18n::tr ("gate: rhythmic 1/16th slicer mute-gate");
        default: return {};
    }
}

void FxPads::setGrid (bool g)
{
    if (g != grid)
    {
        grid = g;
        repaintAll();
    }
}

void FxPads::setTwoRows (bool two)
{
    if (two != twoRows)
    {
        twoRows = two;
        repaintAll();
    }
}

juce::Rectangle<float> FxPads::padBounds (int pad) const
{
    const auto b = getLocalBounds().toFloat();
    if (grid)
    {
        // (0.6.0) the fx screen's deck: pad 1 top left; (0.6.3) 4 x 2, the strips over them
        constexpr float gap = 8.0f;
        const float w = (b.getWidth() - 3.0f * gap) / 4.0f, h = (b.getHeight() - gap) / 2.0f;
        const int col = pad % 4, row = pad / 4;
        const float x0 = std::round ((float) col * (w + gap)), y0 = std::round ((float) row * (h + gap));
        return { x0, y0, std::round ((float) col * (w + gap) + w) - x0, std::round ((float) row * (h + gap) + h) - y0 };
    }
    const int cols = twoRows ? 8 : 16;
    const float gap = twoRows ? 8.0f : 6.0f, rowGap = 7.0f;
    const float w = (b.getWidth() - (float) (cols - 1) * gap) / (float) cols;
    const int col = pad % cols, row = twoRows ? pad / cols : 0;
    const float h = twoRows ? (b.getHeight() - rowGap) / 2.0f : b.getHeight();
    const float x0 = std::round ((float) col * (w + gap)), x1 = std::round ((float) col * (w + gap) + w);
    const float y0 = row == 0 ? 0.0f : std::round (h + rowGap), y1 = row == 0 ? std::round (h) : b.getHeight();
    return { x0, y0, x1 - x0, y1 - y0 };
}

int FxPads::count() const { return grid ? fxslots::deckCount : fxui::numPads; }
int FxPads::slotOf (int pad) const { return grid ? fxslots::deckSlots[juce::jlimit (0, fxslots::deckCount - 1, pad)] : pad; }

int FxPads::padAt (juce::Point<float> pos) const
{
    for (int i = 0; i < count(); ++i)
        if (padBounds (i).contains (pos))
            return i;
    return -1;
}

bool FxPads::isMarked (int pad) const
{
    if (grid || proc.isFxMode())
        return false;  // (0.6.0: in fx mode the fx pads' notes are theirs)
    const int slice = proc.getFxNote() + fxslots::noteOf (slotOf (pad)) - proc.getBaseNote();
    return ! proc.isKeysMode() && slice >= 0 && slice < std::max (1, proc.sliceCount());
}

uint64_t FxPads::shownKey() const
{
    uint64_t h = widgets::WidthMemo::seed;
    auto mix = [&h] (uint64_t v) { h = widgets::WidthMemo::mix (h, v); };
    mix (forcing ? forced : lit);
    mix (twoRows ? 1u : 0u);
    mix (grid ? 1u : 0u);
    mix ((uint64_t) proc.getFxNote());
    mix ((uint64_t) proc.getDrumView());
    mix ((uint64_t) proc.getFxKeys());
    mix ((uint64_t) proc.getExtendedChop());
    mix ((uint64_t) proc.getFxChannel());
    mix ((uint64_t) proc.getBaseNote());
    mix ((uint64_t) std::max (1, proc.sliceCount()));
    mix ((uint64_t) (proc.isKeysMode() ? 1 : 0));
    mix ((uint64_t) theme::revision);
    mix ((uint64_t) (i18n::korean() ? 1 : 0));
    return h;
}

void FxPads::sync()
{
    if (! forcing)
        lit = proc.fxPadsLit();
    if (const auto k = shownKey(); k != shownSeen)
    {
        shownSeen = k;
        repaintAll();
    }
}

void FxPads::pressForTests (uint32_t mask)
{
    forcing = true;
    forced = mask;
    repaintAll();
}

void FxPads::repaintAll()
{
    auto* parent = getParentComponent();
    const auto now = parent != nullptr && isVisible() ? getBounds().withSize (getWidth() + 4, getHeight() + 4) : juce::Rectangle<int>();
    if (parent != nullptr && ! painted.isEmpty() && painted != now)
        parent->repaint (painted);
    if (parent != nullptr && ! now.isEmpty())
        parent->repaint (now);
    painted = now;
}

void FxPads::parentHierarchyChanged()
{
    painted = {};
    repaintAll();
}

namespace
{
juce::String noteText (int note) { return juce::MidiMessage::getMidiNoteName (note, true, true, 3); }
} // namespace

void FxPads::paint (juce::Graphics& g)
{
    // (0.6.2) the deck's pads (deck_spec 3.8, 7): each in its row's colour, the name at the top left, the glyph at the
    // right, the note at the bottom left; held or latched: the hit look
    const uint32_t on = forcing ? forced : lit;
    const int first = proc.getFxNote();
    drawn.clear();
    // (0.7.4, CPU 15) a pad with its shadows and glow (at most 10 px out) wholly outside what is repainted changes no
    // pixel: it is not drawn (a fader's or a neighbour's repaint drew all 16 with their blurs); it keeps its last fit
    padFit.resize ((size_t) count(), 1.0f);
    const int ch = proc.fxKeyboardChannel (proc.isKeysMode());
    for (int i = 0; i < count(); ++i)
    {
        const int slot = slotOf (i);
        const auto r = padBounds (i);
        const bool down = ((on >> slot) & 1u) != 0;
        const auto name = fxui::padLabel (slot);
        const auto baseNote = noteText (first + fxslots::noteOf (slot));  // (after 0.7.3: the keys in order)
        const auto note = ch < 0 ? juce::String::fromUTF8 (i18n::korean() ? "건반 꺼짐" : "keys off")
                         : ch > 0 ? baseNote + " ch" + juce::String (ch) : baseNote;
        if (g.clipRegionIntersects (r.expanded (24.0f).getSmallestIntegerContainer()))  // (the areas, not their bounds)
            padFit[(size_t) i] = deck::paintFxPad (g, r, slot, down, name, note, i == hoverPad);
        drawn.add (name + "|" + note);
    }
    nameFit = 1.0f;
    for (float f : padFit)
        nameFit = std::min (nameFit, f);
}

void FxPads::mouseMove (const juce::MouseEvent& e)
{
    const int i = padAt (e.position);
    if (i != hoverPad)
    {
        for (int p : { hoverPad, i })
            if (p >= 0)
                repaint (padBounds (p).expanded (3.0f).getSmallestIntegerContainer());
        hoverPad = i;
    }
}

void FxPads::mouseExit (const juce::MouseEvent&)
{
    if (hoverPad >= 0)
        repaint (padBounds (hoverPad).expanded (3.0f).getSmallestIntegerContainer());
    hoverPad = -1;
}

void FxPads::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    releasePress();
    held = padAt (e.position);
    if (held >= 0)
        proc.fxPadDown (slotOf (held));
    forcing = false;
}

void FxPads::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || held < 0)
        return;
    // sliding onto another pad lets the first go and holds the new one
    const int now = padAt (e.position);
    if (now >= 0 && now != held && ! proc.getFxLatch())
    {
        proc.fxPadUp (slotOf (held));
        held = now;
        proc.fxPadDown (slotOf (held));
    }
}

void FxPads::mouseUp (const juce::MouseEvent&) { releasePress(); }

void FxPads::releasePress()
{
    if (held >= 0)
        proc.fxPadUp (slotOf (held));
    held = -1;
}

void FxPads::visibilityChanged()
{
    if (! isVisible())
        releasePress();
    repaintAll();
}
