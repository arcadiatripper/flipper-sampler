// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The pond: the little well in the header that answers every slice that starts. It has four looks (0.2.4, picked by
// 레네 from the pond lab on 2026-10-15) and a click on it goes to the next one:
//   paper    paper-cut confetti stickers pop out of the hit, tumble, settle and peel away (PondPaper.cpp)
//   strings  three fine strings plucked where the slice sits, ringing in its colour (PondStrings.cpp)
//   koi      a tiny pond from above: koi glide and dart to where the sound fell (PondKoi.cpp)
//   ink      floating ink: each hit blooms into rings that curl with the water and clear (PondInk.cpp)
// The looks draw with pond::Ctx (PondCanvas.h), line-by-line ports of the lab's canvas programs. The pond draws the
// well around them and repaints at 60 Hz while a look moves (20 Hz while the koi only glide) and not at all when
// it is still or hidden. Turning the animation off draws the look as it is and stops. In the engine skins the look
// shows on the machine's display: black a red (gold at night) LED matrix, grey an LCD, purple a CRT in 4 px blocks.
#pragma once

#include "PondCanvas.h"
#include <functional>

class Pond final : public juce::Component, private juce::Timer
{
public:
    Pond();
    ~Pond() override;

    // a slice started: x = where it sits in the range (0..1, FlipperProcessor::slicePlace), its pad and pond colours,
    // brightness 0..1 (FlipperProcessor::sliceBrightness), velocity 0..1, reversed = the slice plays backwards.
    // The time is the pond's clock.
    void hit (int slice, float x, juce::Colour colour, juce::Colour deep, float brightness, float velocity, bool reversed);
    bool wantsSamples() const { return animated && style >= (int) pond::Style::scope; }
    void setSamples (const float*, const float*, int, double);
    void setAudioLevel (float left, float right);  // live stereo peak energy (keeps scope alive during tails & drums)
    void setAnimated (bool);  // off = the look holds still; hits are ignored
    bool isAnimated() const { return animated; }


    void setStyle (int);  // 0 paper, 1 strings, 2 koi, 3 ink, 4 scope, 5 spectrum
    int getStyle() const { return style; }
    std::function<void (int)> onStyleChange;  // a click went to the next look

    void setClockForTests (std::function<double()> msNow);  // the snapshot tool and tests: a fixed clock (ms)
    bool isMoving() const { return isTimerRunning(); }
    int frameRate() const { return isTimerRunning() ? hz : 0; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    double now() const;
    pond::Theme currentTheme() const;
    void makeLook (float dpr);
    void schedule (int framesPerSecond);

    bool paintDisplay (juce::Graphics&, juce::Rectangle<float>, double t);  // returns whether the look moves  // the skins: the look on a pixel display

    std::unique_ptr<pond::Look> look;

    juce::Image offscreen;  // the skins: the look drawn here first, then shown in the display's pixels
    juce::Path blackLensDots;
    int blackLensW = 0, blackLensH = 0;
    int lookSkin = -1;
    bool lookSfc = false;
    int style = 0, hz = 0;
    float lookW = 0, lookH = 0, lookDpr = 0;
    bool lookNight = false, animated = true;
    double stillAt = 0.0;  // the time a look holds while the animation is off
    std::function<double()> clock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Pond)
};
