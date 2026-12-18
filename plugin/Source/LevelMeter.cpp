// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The header's volume meter and slider (0.6.1, LevelMeter.h).
#include "LevelMeter.h"
#include "Widgets.h"

namespace widgets
{
namespace
{
constexpr float noLevel = -100.0f;
constexpr float clipOnDb = -0.4f;      // limiter on: within 0.1 dB of its -0.3 dBFS ceiling
constexpr float reductionFullDb = 24.0f;  // the limiter's mark at its longest (half the track)
constexpr float hotDb = -6.0f;         // black's bars turn red here

// Authentic studio console fader taper (IEC 60268-18 / Logic Pro / SSL style, UI-only so host automation stays 100% compatible):
//   -60 .. -36 dB -> 0.00 .. 0.12  (quick rolloff to silence)
//   -36 .. -18 dB -> 0.12 .. 0.30
//   -18 ..  -6 dB -> 0.30 .. 0.54
//    -6 ..   0 dB -> 0.54 .. 0.78  (generous 24% mixing sweet spot: ~0.22 dB/px)
//     0 ..  +6 dB -> 0.78 .. 0.92
//    +6 .. +12 dB -> 0.92 .. 1.00
constexpr float kZeroTrack = 0.78f;
constexpr float kDetentHalf = 0.024f;  // ~2.5 px magnetic unity pocket at 0.0 dB (bypassed with Shift)

float dbToTrack (float db)
{
    db = juce::jlimit (VolumeMeter::floorDb, VolumeMeter::topDb, db);
    if (db >= 6.0f)
        return 0.92f + ((db - 6.0f) / 6.0f) * 0.08f;
    if (db >= 0.0f)
        return 0.78f + (db / 6.0f) * 0.14f;
    if (db >= -6.0f)
        return 0.54f + ((db + 6.0f) / 6.0f) * 0.24f;
    if (db >= -18.0f)
        return 0.30f + ((db + 18.0f) / 12.0f) * 0.24f;
    if (db >= -36.0f)
        return 0.12f + ((db + 36.0f) / 18.0f) * 0.18f;
    return ((db + 60.0f) / 24.0f) * 0.12f;
}

float trackToDb (float x)
{
    x = juce::jlimit (0.0f, 1.0f, x);
    if (x >= 0.92f)
        return 6.0f + ((x - 0.92f) / 0.08f) * 6.0f;
    if (x >= 0.78f)
        return ((x - 0.78f) / 0.14f) * 6.0f;
    if (x >= 0.54f)
        return -6.0f + ((x - 0.54f) / 0.24f) * 6.0f;
    if (x >= 0.30f)
        return -18.0f + ((x - 0.30f) / 0.24f) * 12.0f;
    if (x >= 0.12f)
        return -36.0f + ((x - 0.12f) / 0.18f) * 18.0f;
    return -60.0f + (x / 0.12f) * 24.0f;
}

float toDb (float gain) { return gain > 1.0e-5f && std::isfinite (gain) ? 20.0f * std::log10 (gain) : noLevel; }

void style (juce::TextEditor& e, const juce::Font& f)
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

// a screen reader's view: a slider in dB
class Value final : public juce::AccessibilityRangedNumericValueInterface
{
public:
    explicit Value (VolumeMeter& m, std::function<void (float)> set) : meter (m), setter (std::move (set)) {}
    bool isReadOnly() const override { return false; }
    double getCurrentValue() const override { return meter.getValue(); }
    void setValue (double v) override { setter ((float) v); }
    AccessibleValueRange getRange() const override { return { { VolumeMeter::floorDb, VolumeMeter::topDb }, 0.1 }; }

private:
    VolumeMeter& meter;
    std::function<void (float)> setter;
};
} // namespace

VolumeMeter::VolumeMeter()
{
    setName ("volume");
    setTitle ("volume");
    setWantsKeyboardFocus (false);
    editor.setSelectAllWhenFocused (true);
    editor.setInputRestrictions (12, "0123456789.-+ dBinf");
    editor.onReturnKey = [this] {
        const auto t = editor.getText();
        clickAway.arm (false);
        editor.setVisible (false);
        applyTyped (t);
    };
    editor.onEscapeKey = [this] {
        clickAway.arm (false);
        editor.setVisible (false);
        repaint();
    };
    editor.onFocusLost = [this] { closeEditor (true); };
    addChildComponent (editor);
}

VolumeMeter::~VolumeMeter()
{
    if (inGesture)
        endEdit();
}

void VolumeMeter::bind (juce::RangedAudioParameter* p)
{
    if (p == param)
        return;
    attachment.reset();
    param = p;
    if (param == nullptr)
        return;
    attachment = std::make_unique<juce::ParameterAttachment> (*param, [this] (float real) {
        if (! juce::exactlyEqual (value, real))
            changedAt = juce::Time::getMillisecondCounterHiRes();
        value = real;
        repaint();
    });
    attachment->sendInitialUpdate();
    changedAt = -1.0e9;  // (the value it starts with is no change: the number stays hidden)
}

float VolumeMeter::getNormalised() const { return dbToTrack (value); }

juce::String VolumeMeter::textFor (float db)
{
    if (db <= floorDb + 0.05f)
        return "-inf";
    const float r = std::round (db * 10.0f) / 10.0f;
    return (r > 0.0f ? "+" : "") + juce::String (std::abs (r) < 0.05f ? 0.0f : r, 1) + " dB";
}

juce::String VolumeMeter::getValueText() const { return param != nullptr ? textFor (value) : juce::String::fromUTF8 ("\xe2\x80\x93"); }

juce::Font VolumeMeter::valueFont() const { return flipperfonts::get (flipperfonts::Family::greyLcd, 10.0f, theme::Weight::semibold); }  // Tripper Y2K dot-matrix dB readout

int VolumeMeter::getIdealWidth() const { return (compact ? compactTrackWidth : trackWidth) + 16; }

bool VolumeMeter::isNumberShown() const
{
    return pressed || isMouseOverOrDragging() || editor.isVisible()
        || juce::Time::getMillisecondCounterHiRes() - changedAt < 1100.0;
}

juce::Rectangle<int> VolumeMeter::getValueTextBounds() const
{
    const auto bar = getTrackBounds();
    return { bar.getX(), bar.getBottom() + 1, bar.getWidth(), getHeight() - bar.getBottom() - 1 };
}

juce::Rectangle<int> VolumeMeter::getClipBounds() const
{
    return { getWidth() - 9, getHeight() / 2 - 5, 6, 6 };
}

juce::Rectangle<int> VolumeMeter::getTrackBounds() const
{
    return { 3, getHeight() / 2 - 11, std::max (10, getWidth() - 16), 18 };
}

float VolumeMeter::xOf (float db) const { return dbToTrack (db); }

uint64_t VolumeMeter::drawnKey() const
{
    // what the paint shows, to the pixel: repaint only when it changes
    const float w = (float) std::max (1, getTrackBounds().getWidth());
    uint64_t h = WidthMemo::seed;
    for (int ch = 0; ch < 2; ++ch)
    {
        h = WidthMemo::mix (h, (uint64_t) std::lround (level[(size_t) ch] <= floorDb ? -1.0f : xOf (level[(size_t) ch]) * w));
        h = WidthMemo::mix (h, (uint64_t) std::lround (hold[(size_t) ch] <= floorDb ? -1.0f : xOf (hold[(size_t) ch]) * w));
    }
    h = WidthMemo::mix (h, (uint64_t) std::lround (reduction / reductionFullDb * w * 0.5f));
    h = WidthMemo::mix (h, (uint64_t) std::lround (value * 10.0f + 1000.0f));  // (the number)
    return WidthMemo::mix (h, (uint64_t) clipLit | ((uint64_t) isNumberShown() << 1));
}

void VolumeMeter::feed (float peakLeft, float peakRight, float lowestGain, bool limiterOn, double nowMs)
{
    const double dt = lastFeed < 0.0 ? 0.0 : juce::jlimit (0.0, 1.0, (nowMs - lastFeed) / 1000.0);
    lastFeed = nowMs;
    const std::array<float, 2> peaks { peakLeft, peakRight };
    const float clipAtDb = limiterOn ? clipOnDb : 0.0f;
    // the bar: the peak smoothed over barSeconds both ways (in amplitude, shown in dB); the dot: the peak, held a second
    const float k = dt > 0.0 ? (float) (1.0 - std::exp (-dt / barSeconds)) : 1.0f;
    for (size_t ch = 0; ch < 2; ++ch)
    {
        const float db = toDb (peaks[ch]);
        const float now = level[ch] <= floorDb ? 0.0f : juce::Decibels::decibelsToGain (level[ch]);
        const float bar = now + (std::max (0.0f, peaks[ch]) - now) * k;
        level[ch] = bar < 1.0e-3f ? noLevel : toDb (bar);
        if (db >= hold[ch] || nowMs - holdAt[ch] > holdMs)
        {
            hold[ch] = db < floorDb ? noLevel : db;
            holdAt[ch] = nowMs;
        }
        if (db >= clipAtDb - 1.0e-4f)
        {
            clipLit = true;
            clipAt = nowMs;
        }
    }
    if (clipLit && nowMs - clipAt > clipMs)
        clipLit = false;
    const float gr = juce::jlimit (0.0f, 60.0f, -toDb (std::max (1.0e-3f, lowestGain)));
    reduction = std::max (gr < 0.01f ? 0.0f : gr, std::max (0.0f, reduction - reductionFallDbPerSecond * (float) dt));
    if (const auto k = drawnKey(); k != drawn)
    {
        drawn = k;
        repaint();
    }
}

void VolumeMeter::resetClip()
{
    if (! clipLit)
        return;
    clipLit = false;
    drawn = drawnKey();
    repaint();
}

void VolumeMeter::resized()
{
    if (editor.isVisible())
        showEditor();
}

void VolumeMeter::paint (juce::Graphics& g)
{
    theme::MeterLook look;
    for (size_t ch = 0; ch < 2; ++ch)
    {
        look.level[ch] = level[ch] > floorDb ? xOf (std::min (level[ch], topDb)) : -1.0f;
        look.hold[ch] = hold[ch] > floorDb ? xOf (std::min (hold[ch], topDb)) : -1.0f;
    }
    look.zero = xOf (0.0f);
    look.hot = xOf (hotDb);
    look.handle = getNormalised();
    look.reduction = juce::jlimit (0.0f, 1.0f, reduction / reductionFullDb);
    look.clip = clipLit;
    look.bound = param != nullptr;
    theme::levelMeter (g, getTrackBounds().toFloat(), getClipBounds().toFloat(), look);
    if (isNumberShown() && ! editor.isVisible())
    {
        g.setFont (valueFont());
        g.setColour (theme::ink);
        g.drawText (getValueText(), getValueTextBounds().toFloat(), juce::Justification::centred, false);
        if (widgets::textSpy)
            widgets::textSpy (getValueText(), valueFont(), getValueTextBounds().toFloat(), false);
    }
}

void VolumeMeter::beginEdit()
{
    if (attachment != nullptr)
        attachment->beginGesture();
}

void VolumeMeter::endEdit()
{
    if (attachment != nullptr)
        attachment->endGesture();
}

void VolumeMeter::setValue (float db)
{
    if (attachment == nullptr)
        return;
    const auto& r = param->getNormalisableRange();
    const float snapped = r.snapToLegalValue (juce::jlimit (r.start, r.end, db));
    // Skip redundant host notifications (prevents AU event-queue saturation when resting in 0.0 dB detent or sub-step moves)
    if (std::abs (snapped - value) < 1.0e-4f)
        return;
    attachment->setValueAsPartOfGesture (snapped);
}

void VolumeMeter::turnForTests (float db)
{
    beginEdit();
    setValue (db);
    endEdit();
}

void VolumeMeter::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (getValueTextBounds().contains (e.getPosition()) ? juce::MouseCursor::IBeamCursor
                                                                     : juce::MouseCursor::LeftRightResizeCursor);
}

juce::Point<float> VolumeMeter::dragPosition (const juce::MouseEvent& e) const
{
    // in the parent's coordinates: a layout pass mid-drag leaves the distance dragged alone
    if (auto* parent = getParentComponent())
        return parent->getLocalPoint (this, e.position);
    return e.position;
}

void VolumeMeter::mouseDown (const juce::MouseEvent& e)
{
    if (param == nullptr || ! isEnabled() || e.mods.isPopupMenu())
        return;
    pressed = true;
    dragged = clickOnValue = clickOnClip = false;
    if (getClipBounds().expanded (2).contains (e.getPosition()))
    {
        clickOnClip = true;
        return;
    }
    if (e.mods.isAltDown() || e.mods.isCommandDown())
    {
        turnForTests (param->convertFrom0to1 (param->getDefaultValue()));
        return;
    }
    clickOnValue = getValueTextBounds().contains (e.getPosition());
    dragAnchor = dragPosition (e);
    dragStartValue = value;
    dragAxis = 0;
    fineDrag = e.mods.isShiftDown();
}

void VolumeMeter::mouseDrag (const juce::MouseEvent& e)
{
    if (param == nullptr || ! isEnabled() || clickOnClip || e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isCommandDown())
        return;
    if (! dragged && e.getDistanceFromDragStart() < 3)
        return;
    const auto at = dragPosition (e);
    if (! dragged)
    {
        dragged = true;
        beginEdit();
        inGesture = true;
        // On the horizontal fader track, ALWAYS track horizontally (never flip axes mid-drag!).
        // On the numeric value readout, lock to whichever axis the user began dragging along.
        dragAxis = (clickOnValue && std::abs (at.y - dragAnchor.y) > std::abs (at.x - dragAnchor.x)) ? 1 : 0;
    }
    if (e.mods.isShiftDown() != fineDrag)  // shift pressed or let go mid-drag: seamless anchor handoff
    {
        fineDrag = e.mods.isShiftDown();
        dragAnchor = at;
        dragStartValue = value;
    }
    const float delta = dragAxis == 1 ? -(at.y - dragAnchor.y) : (at.x - dragAnchor.x);
    // Natural ~1.15x physical track travel (tracks pointer like a silky ALPS hardware fader; Shift = 0.15x mastering trim)
    const float trackPx = std::max (104.0f, (float) getTrackBounds().getWidth() * 1.15f);
    const float d = (delta / trackPx) * (fineDrag ? 0.15f : 1.0f);
    float targetDb = 0.0f;
    if (! fineDrag)
    {
        // Continuous C0 detent-expanded coordinate space: zero jump on drag start or Shift release!
        const float t0 = dbToTrack (dragStartValue);
        const float u0 = t0 > kZeroTrack + 1.0e-4f ? (t0 + 2.0f * kDetentHalf)
                       : (t0 < kZeroTrack - 1.0e-4f ? t0 : (kZeroTrack + kDetentHalf));
        const float u = u0 + d;
        if (u >= kZeroTrack && u <= kZeroTrack + 2.0f * kDetentHalf)
            targetDb = 0.0f;
        else
        {
            const float adjusted = u > kZeroTrack + 2.0f * kDetentHalf ? (u - 2.0f * kDetentHalf) : u;
            targetDb = trackToDb (juce::jlimit (0.0f, 1.0f, adjusted));
        }
    }
    else
    {
        const float raw = dbToTrack (dragStartValue) + d;
        targetDb = trackToDb (juce::jlimit (0.0f, 1.0f, raw));
    }
    pendingDragDb = targetDb;
    // Throttle AU host notifications (~80 Hz max) while playing notes so macOS NSEventTrackingRunLoopMode never stalls
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    if (nowMs - lastHostWriteMs >= 12.0)
    {
        lastHostWriteMs = nowMs;
        setValue (targetDb);
    }
}

void VolumeMeter::mouseUp (const juce::MouseEvent& e)
{
    pressed = false;
    if (inGesture)
    {
        setValue (pendingDragDb);  // flush exact final dB before closing gesture
        endEdit();
        inGesture = false;
        return;
    }
    if (e.mods.isPopupMenu())
        return;
    if (clickOnClip && getClipBounds().expanded (2).contains (e.getPosition()))
    {
        resetClip();
        return;
    }
    if (clickOnValue && ! dragged && getValueTextBounds().contains (e.getPosition()) && param != nullptr && isEnabled())
        showEditor();  // matches Help text & Knob/SampleField single-click typing
}

void VolumeMeter::mouseDoubleClick (const juce::MouseEvent& e)
{
    // (0.6.3) a double-click on the number types it; on the track: 0 dB
    if (e.mods.isPopupMenu() || param == nullptr || ! isEnabled() || getClipBounds().expanded (2).contains (e.getPosition()))
        return;
    if (getValueTextBounds().contains (e.getPosition()))
    {
        showEditor();
        return;
    }
    closeEditor (false);
    turnForTests (param->convertFrom0to1 (param->getDefaultValue()));  // 0 dB
}

void VolumeMeter::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (param == nullptr || ! isEnabled() || inGesture)
        return;
    const int n = wheel.next (e, w);
    if (n == 0)
        return;
    // 0.5 dB per notch (0.1 dB with Shift); snaps cleanly onto 0.0 dB when crossing unity
    const float step = e.mods.isShiftDown() ? 0.1f : 0.5f;
    float next = value + (float) n * step;
    if (! e.mods.isShiftDown() && ((value < 0.0f && next > 0.0f) || (value > 0.0f && next < 0.0f)))
        next = 0.0f;
    turnForTests (next);
}

void VolumeMeter::enablementChanged()
{
    widgets::setAlphaClipped (*this, isEnabled() ? 1.0f : 0.4f);  // (0.7.5: Widgets.h)
    if (! isEnabled())
        editor.setVisible (false);
}

void VolumeMeter::focusOfChildComponentChanged (FocusChangeType)
{
    if (editor.isVisible() && ! editor.hasKeyboardFocus (true))
        closeEditor (true);
}

void VolumeMeter::showEditor()
{
    if (param == nullptr)
        return;
    style (editor, valueFont());
    const auto v = getValueTextBounds();  // (where the number shows)
    editor.setBorder (juce::BorderSize<int> (0));
    editor.setBounds (v);
    if (! editor.isVisible())
    {
        editStart = param->getText (param->convertTo0to1 (value), 32);
        editor.setText (editStart, false);
        editor.setVisible (true);
        editor.grabKeyboardFocus();
        editor.selectAll();
        clickAway.arm (true);
    }
    repaint();
}

void VolumeMeter::closeEditor (bool apply)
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

void VolumeMeter::applyTyped (const juce::String& typed)
{
    // Enter on the text it started with changes nothing ("-inf" stays the bottom, a shown value stays as it is)
    if (param == nullptr || typed.trim() == editStart.trim())
    {
        repaint();
        return;
    }
    const auto t = typed.trim();
    float db;
    if (t.containsIgnoreCase ("inf"))
        db = floorDb;
    else
    {
        const auto digits = t.retainCharacters ("0123456789.-+");
        if (! digits.containsAnyOf ("0123456789"))
        {
            repaint();
            return;
        }
        db = digits.getFloatValue();
    }
    turnForTests (db);
}

std::unique_ptr<juce::AccessibilityHandler> VolumeMeter::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions(),
        juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this, [this] (float db) { turnForTests (db); }) });
}
} // namespace widgets
