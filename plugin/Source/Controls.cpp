// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Widgets.h"
#include "Controls.h"
#include "I18n.h"
#include "Theme.h"
#include "tripper_Text.h"

// --- look --------------------------------------------------------------------------------------------------

FlipperLook::FlipperLook() { useCurrentTheme(); }

void FlipperLook::useCurrentTheme()
{
    using namespace juce;
    // transparent menu windows: the background draws its own rounded card and shadow
    setColour (PopupMenu::backgroundColourId, Colours::transparentBlack);
    setColour (PopupMenu::textColourId, theme::ink);
    setColour (PopupMenu::headerTextColourId, theme::soft);
    setColour (PopupMenu::highlightedBackgroundColourId, theme::pick);
    setColour (PopupMenu::highlightedTextColourId, theme::pickText);
    setColour (TextEditor::backgroundColourId, theme::card);
    setColour (TextEditor::textColourId, theme::ink);
    setColour (TextEditor::highlightColourId, theme::pick.withAlpha (0.6f));
    setColour (TextEditor::highlightedTextColourId, theme::pickText);
    setColour (TextEditor::outlineColourId, theme::ink.withAlpha (0.3f));
    setColour (TextEditor::focusedOutlineColourId, theme::ink);
    setColour (CaretComponent::caretColourId, theme::ink);
    setColour (TextButton::buttonColourId, theme::card);
    setColour (TextButton::buttonOnColourId, theme::pick);
    setColour (TextButton::textColourOffId, theme::ink);
    setColour (TextButton::textColourOnId, theme::pickText);
    setColour (ResizableWindow::backgroundColourId, theme::paper);
    setColour (TooltipWindow::backgroundColourId, theme::ink);
    setColour (TooltipWindow::textColourId, theme::paper);
    // (0.7.2) every scrollbar the skin's (JUCE's blue thumb showed in the bug report)
    setColour (ScrollBar::thumbColourId, theme::ink.withAlpha (0.35f));
    setColour (ScrollBar::trackColourId, Colours::transparentBlack);
    setColour (ScrollBar::backgroundColourId, Colours::transparentBlack);
}

juce::Typeface::Ptr FlipperLook::getTypefaceForFont (const juce::Font& f)
{
    if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName() || f.getTypefaceName().isEmpty())
        return f.isBold() ? flipperfonts::bold() : flipperfonts::regular();
    return LookAndFeel_V4::getTypefaceForFont (f);
}

juce::Font FlipperLook::getPopupMenuFont() { return theme::font (theme::text::base, theme::Weight::semibold); }
juce::Font FlipperLook::getTextButtonFont (juce::TextButton&, int) { return theme::font (theme::text::base, theme::Weight::semibold); }

void FlipperLook::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool highlighted, bool down)
{
    // dialog buttons as keys: the hard shadow inside the button's bounds, pressed = moved onto it
    const auto box = b.getLocalBounds().toFloat().withTrimmedRight (3.0f).withTrimmedBottom (3.0f);
    if (theme::skin != theme::Skin::clean)
    {
        theme::KeyLook k;
        k.on = b.getToggleState();
        k.hover = highlighted;
        k.pressed = down;
        theme::keyFace (g, box, k);
        return;
    }
    const auto fill = b.getToggleState() ? theme::pick : (highlighted ? theme::mix (theme::well, theme::card, 0.45f) : theme::card);
    theme::sticker (g, box, fill, 11.0f, 2.0f, 3.0f, down);
}

void FlipperLook::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool down)
{
    auto face = b.getLocalBounds().toFloat().withTrimmedRight (3.0f).withTrimmedBottom (3.0f);
    const bool skinned = theme::skin != theme::Skin::clean;
    if (down)
        face.translate (0.0f, 1.0f);
    g.setColour (skinned ? theme::keyInk (b.getToggleState()) : (b.getToggleState() ? theme::pickText : theme::ink));
    g.setFont (theme::font (theme::text::base, theme::Weight::semibold));
    widgets::drawSpied (g, theme::cased (theme::Role::ui, b.getButtonText()), face, juce::Justification::centred);
}

// --- menus: like the dropdown list ---------------------------------------------------------------------------

namespace
{
constexpr int menuMargin = 4;      // around the card: room for the 4 px shadow (and the same on the other sides)
constexpr int menuPadding = 6;     // inside the 2 px border
constexpr float menuTick = 14.0f;  // the left column for ticks
constexpr int sectionHeaderHeight = 22;  // a caption (10.5 px, line 13) with 6 px above it and 3 below
} // namespace

int FlipperLook::getPopupMenuBorderSize() { return menuMargin + 2 + menuPadding; }

void FlipperLook::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    const auto card = juce::Rectangle<float> ((float) width, (float) height).reduced ((float) menuMargin);
    theme::menuCard (g, card, 13.0f, 2.0f, 4.0f);
}

void FlipperLook::getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int, int& idealWidth, int& idealHeight)
{
    if (isSeparator)
    {
        idealWidth = 50;
        idealHeight = 10;
        return;
    }
    const auto lines = juce::StringArray::fromLines (text);
    const auto name = theme::font (theme::text::base, theme::Weight::semibold);
    const auto desc = theme::font (11.0f, theme::Weight::medium);
    float w = theme::textWidth (name, theme::cased (theme::Role::ui, lines[0]));
    if (lines.size() > 1)
        w = std::max (w, theme::textWidth (desc, lines[1]));
    // padding 9, tick column, text, room for a submenu arrow, padding 9
    idealWidth = (int) std::ceil (9.0f + menuTick + w + 18.0f + 9.0f);
    idealHeight = (int) std::ceil (12.0f + 13.5f * 1.25f + (lines.size() > 1 ? 11.0f * 1.25f : 0.0f)) + 2;
}

void FlipperLook::getIdealPopupMenuSectionHeaderSizeWithOptions (const juce::String& text, int, int& idealWidth, int& idealHeight,
                                                                 const juce::PopupMenu::Options&)
{
    // a caption line with a little room above it, not an item's height (JUCE's default makes it half as tall again)
    // the header is drawn inside the item's border and then the border again (see drawPopupMenuSectionHeader), so it asks for both
    const float border = (float) getPopupMenuBorderSize();
    idealWidth = (int) std::ceil (2.0f * border + 9.0f + theme::textWidth (theme::labelFont (theme::text::caption, theme::Weight::medium), theme::cased (theme::Role::label, text)) + 9.0f) + 1;
    idealHeight = sectionHeaderHeight;
}

void FlipperLook::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                                     bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                                     const juce::String& shortcutKeyText, const juce::Drawable*, const juce::Colour* textColour)
{
    // JUCE lays every item out across the whole menu window, border size included: draw inside the card's padding
    const auto r = area.toFloat().reduced ((float) getPopupMenuBorderSize(), 0.0f);
    if (isSeparator)
    {
        juce::Path line, dashed;
        line.startNewSubPath (r.getX() + 4.0f, r.getCentreY());
        line.lineTo (r.getRight() - 4.0f, r.getCentreY());
        const float pattern[] = { 4.5f, 3.0f };
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, line, pattern, 2);
        g.setColour (theme::ink.withAlpha (0.25f));
        g.fillPath (dashed);
        return;
    }
    const auto row = r.reduced (0.0f, 1.0f);
    // (0.7.2, #16) as the dropdowns' lists: the picked (ticked) item in pick, the one under the mouse a pale fill (the
    // yellow meant "picked" in a list and "the mouse is here" in a menu)
    const bool lit = isTicked && isActive;
    if (lit)
    {
        g.setColour (theme::pick);
        theme::fillFace (g, row, theme::menuRowRadius());
    }
    else if (isHighlighted && isActive)
    {
        g.setColour (theme::mix (theme::well, theme::menuFill(), 0.6f));
        theme::fillFace (g, row, theme::menuRowRadius());
    }
    auto ink = lit ? theme::pickText : (textColour != nullptr ? *textColour : theme::ink);
    if (! isActive)
        ink = theme::ink.withMultipliedAlpha (theme::dimOff);  // (0.7.2, #68: one can't-use strength; was soft at 70 %)
    auto content = row.reduced (9.0f, 5.0f);
    content.removeFromLeft (menuTick);  // (the tick's column kept: the names line up with the headers; the fill is the tick)
    if (isTicked && ! isActive)
    {
        g.setColour (ink);  // (a ticked item that is off: its dot, as before)
        g.fillEllipse (juce::Rectangle<float> (row.getX() + 9.0f, content.getY() + 13.5f * 1.25f * 0.5f - 3.5f, menuTick, 7.0f).withSizeKeepingCentre (7.0f, 7.0f));
    }
    if (hasSubMenu)
    {
        const float cx = content.getRight() - 4.0f, cy = content.getY() + 13.5f * 1.25f * 0.5f;
        juce::Path arrow;
        arrow.addTriangle (cx - 2.5f, cy - 4.5f, cx - 2.5f, cy + 4.5f, cx + 2.5f, cy);
        g.setColour (ink);
        g.fillPath (arrow);
        content.removeFromRight (14.0f);
    }
    const auto lines = juce::StringArray::fromLines (text);
    auto nameBox = content.removeFromTop (13.5f * 1.25f);
    g.setColour (ink);
    g.setFont (theme::font (theme::text::base, theme::Weight::semibold));
    widgets::drawSpied (g, theme::cased (theme::Role::ui, lines[0]), nameBox, juce::Justification::centredLeft);
    if (lines.size() > 1)
    {
        g.setColour (lit ? theme::pickText : theme::soft);
        g.setFont (theme::font (11.0f, theme::Weight::medium));
        widgets::drawSpied (g, lines[1], content.removeFromTop (11.0f * 1.25f), juce::Justification::centredLeft);
    }
    if (shortcutKeyText.isNotEmpty())
    {
        g.setColour (lit ? theme::pickText : theme::soft);
        g.setFont (theme::font (11.0f, theme::Weight::medium));
        widgets::drawSpied (g, shortcutKeyText, nameBox, juce::Justification::centredRight);
    }
}

void FlipperLook::drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& name)
{
    g.setColour (theme::soft);
    g.setFont (theme::labelFont (theme::text::caption, theme::Weight::medium));
    // JUCE hands the header its item's width less the border; one more border in lines it up with the items' tick column
    g.drawText (theme::cased (theme::Role::label, name), area.toFloat().reduced ((float) getPopupMenuBorderSize() + 9.0f, 0.0f).withTrimmedBottom (3.0f),
                juce::Justification::bottomLeft, true);
}

// (0.7.2, #48) the mouse's tip in the help bubble's material: ink with paper words, the skin's card corner, a hard
// shadow (clean's sticker 3, 3; the others' 0, 3 in the shadow token, a light ink would cast a light one), lines
// wrapped at 270 px whole words first, as tall as they are (it was a square 22 px strip on one line)
namespace
{
constexpr int tipMaxWidth = 270, tipPadX = 9, tipPadY = 5, tipShadow = 3;
juce::Font mouseTipFont() { return theme::font (theme::text::small, theme::Weight::medium); }
juce::TextLayout mouseTipLayout (const juce::String& text, float width)
{
    juce::AttributedString a;
    a.setWordWrap (juce::AttributedString::byWord);
    a.setJustification (juce::Justification::topLeft);
    a.append (text, mouseTipFont(), theme::paper);
    juce::TextLayout tl;
    tripper::layoutWholeWords (tl, a, width);
    return tl;
}
float tipCorner() { return theme::skin == theme::Skin::clean ? 8.0f : (theme::skin == theme::Skin::purple ? 6.0f : 5.0f); }
} // namespace

void FlipperLook::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto card = juce::Rectangle<float> ((float) (width - tipShadow), (float) (height - tipShadow));
    // Always cast a dark shadow (never theme::ink, which is white on dark skins!)
    g.setColour (juce::Colours::black.withAlpha (theme::isDark() ? 0.55f : 0.26f));
    theme::fillFace (g, theme::skin == theme::Skin::clean ? card.translated (2.0f, 3.0f) : card.translated (0.0f, 3.0f), tipCorner());
    g.setColour (theme::ink);
    theme::fillFace (g, card, tipCorner());
    if (theme::skin != theme::Skin::clean)
    {
        g.setColour (theme::c (theme::mat.keyEdge));
        theme::strokeFace (g, card.reduced (0.5f), tipCorner() - 0.5f, 1.0f);
    }
    mouseTipLayout (text, card.getWidth() - 2.0f * tipPadX).draw (g, card.reduced ((float) tipPadX, (float) tipPadY));
    if (widgets::textSpy)
        widgets::textSpy (text, mouseTipFont(), card.reduced ((float) tipPadX, (float) tipPadY), false);
}

juce::Rectangle<int> FlipperLook::tipBeside (juce::Rectangle<int> r, int w, int h, juce::Rectangle<int> area)
{
    const bool right = r.getCentreX() > area.getCentreX();
    int y = r.getBottom() + 3 + 6;  // (its shadow, 6 px)
    if (y + h > area.getBottom())
        y = r.getY() - 6 - h;
    return juce::Rectangle<int> (right ? r.getRight() - w : r.getX(), y, w, h).constrainedWithin (area);
}

juce::Rectangle<int> FlipperLook::getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea)
{
    const int words = (int) std::ceil (theme::textWidth (mouseTipFont(), tipText));
    const int w = std::min (words, tipMaxWidth - 2 * tipPadX) + 2 * tipPadX + tipShadow;
    const auto tl = mouseTipLayout (tipText, (float) (w - tipShadow - 2 * tipPadX));
    const int h = std::max (22, (int) std::ceil (tl.getHeight()) + 2 * tipPadY) + tipShadow;
    // (0.7.1, 레네) beside the control it describes, not where the mouse is: under it (6 px and its shadow off), else
    // over it, lined up with its left edge (its right one in the window's right half); never on it (a tip from the mouse
    // point covered the key's own row and "select all" over it)
    // (the one whose tip this is: a stale owner, another window's, is not taken)
    juce::Component* control = FlipperTooltips::tipOwner (tipText, juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse());
    if (control != nullptr && control->isShowing())
    {
        // Large canvas components (PadGrid, WaveformView, DrumScreen > 320 px wide): anchor near the hovered cursor.
        // JUCE TooltipWindow ALREADY converts `screenPos` into `parentArea`'s coordinate space (parent-local when
        // parented, display-screen when unparented), so use `screenPos` directly without double-transforming!
        if (control->getWidth() > 320)
        {
            const int x = screenPos.x + w + 14 <= parentArea.getRight() ? screenPos.x + 12 : screenPos.x - w - 12;
            const int y = screenPos.y - h - 10 >= parentArea.getY() ? screenPos.y - h - 10 : screenPos.y + 18;
            return juce::Rectangle<int> (x, y, w, h).constrainedWithin (parentArea);
        }
        // JUCE TooltipWindow passes parentArea in its parent's local coordinates when parented (e.g. FlipperView),
        // and in display screen coordinates when unparented. Match the exact coordinate space so tooltips anchor
        // cleanly beside their control at any window position and any UI zoom (75%..150%).
        if (auto* tipParent = FlipperTooltips::ownerParent().getComponent();
            tipParent != nullptr && tipParent->isParentOf (control) && tipParent->getLocalBounds() == parentArea)
        {
            return tipBeside (tipParent->getLocalArea (control, control->getLocalBounds()), w, h, parentArea);
        }
        // Fallback: if control lives in a parent whose local bounds match parentArea, use local coordinates
        for (auto* anc = control->getParentComponent(); anc != nullptr; anc = anc->getParentComponent())
            if (anc->getLocalBounds() == parentArea)
                return tipBeside (anc->getLocalArea (control, control->getLocalBounds()), w, h, parentArea);
        return tipBeside (control->getScreenBounds(), w, h, parentArea);
    }
    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6, w, h)
        .constrainedWithin (parentArea);
}
