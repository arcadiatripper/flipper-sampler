// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The header's volume (0.6.1): one horizontal meter and slider in place of the volume knob. Two thin bars (left over
// right) show what leaves the plugin, with a peak-hold tick each (1.5 s); a short mark grows in from the right end
// while the safety limiter takes gain off; a clip LED after the number lights when the output reached the ceiling
// (limiter on: within 0.1 dB of -0.3 dBFS; off: 0 dBFS) and goes out by itself after 3 s or at a click. The handle
// on top is the volume: drag it left or right (shift: finer; up and down work too, as on a knob), the wheel steps it,
// a double-click (or alt / cmd-click) sets 0 dB, a click on the number types a value. The bars, the handle and the
// volume share one scale (-60 .. +12 dB, 0 dB marked). Drawn per skin (theme::levelMeter in Skins.cpp): clean an inked
// slot on paper, black an LED bar on black, grey an LCD, purple pixel blocks.
//
// The audio thread publishes peaks and the limiter's gain (FlipperProcessor::takeOutputMeter); the editor's timer
// hands them to feed(), which does the hold, the fall and the repaint (only when what is drawn changes).
#pragma once

#include "Widgets.h"

namespace widgets
{
class VolumeMeter final : public juce::Component, public juce::SettableTooltipClient
{
public:
    VolumeMeter();
    ~VolumeMeter() override;

    void bind (juce::RangedAudioParameter*);  // the volume (-60 .. +12 dB)

    // what left since the last call: each channel's peak (a gain), the limiter's lowest gain, whether the limiter is on
    // (the clip LED's level), the time now (ms; the hold and the fall run on it)
    void feed (float peakLeft, float peakRight, float lowestGain, bool limiterOn, double nowMs);
    void resetClip();

    float getValue() const { return value; }  // dB
    float getNormalised() const;
    juce::String getValueText() const;  // "-3.0 dB", "+2.5 dB", "0.0 dB", "-inf"
    static juce::String textFor (float db);
    float levelDb (int channel) const { return level[(size_t) (channel & 1)]; }  // shown (falls), -100 = nothing
    float holdDb (int channel) const { return hold[(size_t) (channel & 1)]; }
    float reductionDb() const { return reduction; }
    bool isClipLit() const { return clipLit; }

    // A temporary, editable readout under the meter. Its hit area never overlaps the track.
    static constexpr int trackWidth = 96, compactTrackWidth = 72, idealHeight = 42;
    bool isNumberShown() const;
    void setCompact (bool c) { compact = c; }  // the standalone app's header (its tempo field): a shorter track
    int getIdealWidth() const;
    int getIdealHeight() const { return idealHeight; }
    juce::Rectangle<int> getTrackBounds() const;
    juce::Rectangle<int> getValueTextBounds() const;
    juce::Rectangle<int> getClipBounds() const;
    void turnForTests (float db);  // as a drag would

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void enablementChanged() override;
    void focusOfChildComponentChanged (FocusChangeType) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    static constexpr float floorDb = -60.0f, topDb = 12.0f;
    static constexpr double holdMs = 1000.0, clipMs = 3000.0;  // (0.6.4: the peak dot held 1 s)
    static constexpr float fallDbPerSecond = 26.0f, reductionFallDbPerSecond = 30.0f;
    // (0.6.4, 레네: "it moves too fast") the bar rises and falls as a VU meter does, over about 300 ms; the peak dot and
    // the clip LED still answer at once
    static constexpr double barSeconds = 0.3;

private:
    juce::Font valueFont() const;
    float xOf (float db) const;  // 0..1 along the track
    void setValue (float db);
    void beginEdit();
    void endEdit();
    void showEditor();
    void closeEditor (bool apply);
    void applyTyped (const juce::String&);
    juce::Point<float> dragPosition (const juce::MouseEvent&) const;
    uint64_t drawnKey() const;

    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    float value = 0.0f;
    std::array<float, 2> level { -100.0f, -100.0f }, hold { -100.0f, -100.0f };
    std::array<double, 2> holdAt { 0.0, 0.0 };
    float reduction = 0.0f;
    bool clipLit = false;
    double clipAt = 0.0, lastFeed = -1.0, changedAt = -1.0e9;
    uint64_t drawn = 0;
    bool compact = false;

    bool pressed = false, dragged = false, inGesture = false, clickOnValue = false, clickOnClip = false, fineDrag = false;
    int dragAxis = 0;  // 0: horizontal (track), 1: vertical (numeric text vertical drag)
    float dragStartValue = 0.0f, pendingDragDb = 0.0f;
    double lastHostWriteMs = 0.0;
    juce::Point<float> dragAnchor;
    WheelSteps wheel;
    juce::TextEditor editor;
    juce::String editStart;
    ClickAway clickAway { editor, [this] { closeEditor (true); } };
};
} // namespace widgets
