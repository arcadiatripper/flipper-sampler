// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "RecordRow.h"
#include "WaveformView.h"

#include "Theme.h"
#include "Deck.h"
#include "I18n.h"

namespace recui
{
namespace
{
constexpr float twoPi = juce::MathConstants<float>::twoPi;
const juce::Colour white (0xffffffff), black (0xff000000);

} // namespace

// === Chips ========================================================================================================

juce::Rectangle<float> Chips::chipBounds (int slice) const
{
    const int n = count ? std::max (1, count()) : 1;
    const float gap = n > 32 ? 2.0f : 4.0f, inset = 3.0f;  // (the picked one's ring reaches 3 px out)
    const float w = ((float) getWidth() - 2.0f * inset - gap * (float) (n - 1)) / (float) n;
    return { inset + std::round ((w + gap) * (float) slice), 0.0f, std::max (1.0f, std::round (w)), (float) getHeight() };
}

int Chips::chipAt (juce::Point<float> p) const
{
    const int n = count ? count() : 0;
    for (int i = 0; i < n; ++i)
        if (chipBounds (i).expanded (2.0f, 0.0f).contains (p))
            return i;
    return -1;
}

void Chips::sync()
{
    const int n = count ? count() : 0, c = current ? current() : -1;
    if (n != shownCount || c != shownCurrent)
    {
        shownCount = n;
        shownCurrent = c;
        repaint();
    }
}

void Chips::paint (juce::Graphics& g)
{
    const int n = count ? count() : 0, c = current ? current() : -1;
    shownCount = n;
    shownCurrent = c;
    // (0.6.1) the slice on the record is the one filled in its colour (with a red ring, the needle's: the record's
    // sound). (0.7.2, #17) each chip the sampler's slice cell in the skin (they were clean's pastel stickers in all four)
    std::vector<WaveformView::SliceCell> cells ((size_t) std::max (0, n));
    for (int i = 0; i < n; ++i)
    {
        const bool picked = i == c;
        const auto b = chipBounds (i).reduced (0.5f, 1.0f);
        const auto col = colourOf ? colourOf (i) : theme::pick;
        WaveformView::paintSliceCell (g, b, col, {}, picked);
        cells[(size_t) i] = { b, col, picked };
        if (picked)
        {
            g.setColour (theme::led);
            theme::strokeFace (g, b.expanded (1.5f, 0.5f), 6.0f, 2.5f);
        }
    }
    WaveformView::paintSliceLabels (g, cells, getLocalBounds().toFloat());  // (레네, after 0.7.2: every number, or every step-th)
}

void Chips::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    if (const int i = chipAt (e.position); i >= 0 && onPick)
        onPick (i);
}

// === SyncLamp =====================================================================================================

void SyncLamp::setTexts (const juce::String& t, const juce::String& l)
{
    title = t;
    line = l;
    repaint();
}

void SyncLamp::sync()
{
    const int on = get && get() ? 1 : 0;
    if (on != shown)
    {
        shown = on;
        repaint();
    }
}

void SyncLamp::paint (juce::Graphics& g)
{
    // (0.6.2) the deck's sync card (Deck.h)
    const bool on = get && get();
    shown = on ? 1 : 0;
    deck::paintSyncCard (g, getLocalBounds().toFloat(), title, line, on);
}

void SyncLamp::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || ! e.mouseWasClicked() || ! getLocalBounds().contains (e.getPosition()))
        return;
    if (set && get)
        set (! get());
    repaint();
}

// === Fader =======================================================================================================

Fader::Fader()
{
    setPaintingIsUnclipped (true);  // (0.6.2: the panel's drop and its bottom light hang past it)
    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
}

Fader::~Fader()
{
    if (inGesture && attachment != nullptr)
        attachment->endGesture();
}

void Fader::bind (juce::RangedAudioParameter* p)
{
    if (p == param)
        return;
    attachment.reset();
    param = p;
    if (p != nullptr)
    {
        attachment = std::make_unique<juce::ParameterAttachment> (*p, [this] (float v) {
            if (! juce::exactlyEqual (v, value))
            {
                value = v;
                repaint();
            }
        });
        attachment->sendInitialUpdate();
    }
}

void Fader::setReversed (bool r)
{
    if (r != reversed)
    {
        reversed = r;
        repaint();
    }
}

// (0.6.2) the deck's fader panel: the slot 28 .. 300 across, the cap 22 x 27 (Deck.h)
juce::Rectangle<float> Fader::trackArea() const { return deck::faderSlot (getLocalBounds().toFloat()); }

// (0.6.3) the value is how open it is; its place along the slot: normal, open at the left end (the turntable's side),
// reversed (the hamster setting) at the right
float Fader::placeOf (float open) const
{
    const float v = juce::jlimit (0.0f, 1.0f, open);
    return reversed ? v : 1.0f - v;
}

float Fader::xOf (float v) const
{
    const auto t = trackArea();
    return t.getX() + placeOf (v) * t.getWidth();
}

float Fader::valueAt (float x) const
{
    const auto t = trackArea();
    return placeOf (juce::jlimit (0.0f, 1.0f, (x - t.getX()) / t.getWidth()));  // (its own inverse)
}

void Fader::showPattern (float open)
{
    const float p = std::isfinite (open) && open >= 0.0f ? juce::jlimit (0.0f, 1.0f, open) : -1.0f;
    if (std::abs (p - pattern) > 0.002f || (p < 0.0f) != (pattern < 0.0f))
    {
        pattern = p;
        repaint();
    }
}

float Fader::getShown() const { return placeOf (pattern < 0.0f ? value : pattern); }

juce::Rectangle<float> Fader::capArea() const { return deck::faderCap (getLocalBounds().toFloat(), getShown()); }

void Fader::paint (juce::Graphics& g) { deck::paintFaderPanel (g, getLocalBounds().toFloat(), i18n::tr ("fader"), getShown()); }

void Fader::set (float v)
{
    v = juce::jlimit (0.0f, 1.0f, v);
    if (attachment == nullptr)
        return;
    value = v;
    attachment->setValueAsPartOfGesture (v);
    repaint();
}

void Fader::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || attachment == nullptr || e.position.y < 20.0f)
        return;  // ((0.6.2) the panel's caption line is not the slot)
    // on the cap: it is taken where it is held; elsewhere it jumps there (a scratch DJ's quick cut)
    const auto cap = capArea().expanded (2.0f, 4.0f);
    grab = cap.contains (e.position) ? e.position.x - xOf (value) : 0.0f;
    attachment->beginGesture();
    inGesture = true;
    set (valueAt (e.position.x - grab));
    if (onTouched)
        onTouched();
}

void Fader::mouseDrag (const juce::MouseEvent& e)
{
    if (inGesture)
        set (valueAt (e.position.x - grab));
}

void Fader::mouseUp (const juce::MouseEvent&)
{
    if (inGesture && attachment != nullptr)
        attachment->endGesture();
    inGesture = false;
}

void Fader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || attachment == nullptr)
        return;
    attachment->setValueAsCompleteGesture (1.0f);  // open
}

void Fader::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (attachment == nullptr)
        return;
    const int steps = wheel.next (e, w);
    if (steps != 0)
        attachment->setValueAsCompleteGesture (juce::jlimit (0.0f, 1.0f, value + 0.02f * (float) steps));
}
// === PillKey (0.6.3) ================================================================================================

PillKey::PillKey()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setMouseClickGrabsKeyboardFocus (false);
    setPaintingIsUnclipped (true);  // (clean's drop hangs 2 px under it)
}

void PillKey::setText (const juce::String& t)
{
    if (t != text)
    {
        text = t;
        repaint();
    }
}

void PillKey::setLit (bool on)
{
    if (on != lit)
    {
        lit = on;
        repaint();
    }
}

int PillKey::getIdealWidth() const
{
    return (int) std::ceil (theme::textWidth (deck::uiFont (11.0f, deck::W::bold), text)) + 18 + (caret != 0 ? 12 : 0) + (vinylIcon ? 18 : 0);
}

void PillKey::paint (juce::Graphics& g)
{
    deck::paintPill (g, getLocalBounds().toFloat().withTrimmedBottom (2.0f), text, lit || down, family, caret, isMouseOver() && isEnabled(), vinylIcon);
}

void PillKey::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    down = true;
    repaint();
    if (onPress)
        onPress (true);
}

void PillKey::enablementChanged()
{
    releasePress();
    setMouseCursor (isEnabled() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void PillKey::releasePress()
{
    if (! down)
        return;
    down = false;
    repaint();
    if (onPress)
        onPress (false);
}

void PillKey::mouseUp (const juce::MouseEvent& e)
{
    if (! down)
        return;
    releasePress();
    if (isEnabled() && onClick && getLocalBounds().contains (e.getPosition()))
        onClick();
}
} // namespace recui
