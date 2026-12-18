// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The take panel (0.6.4, 레네: recording into flipper), opened from the record key beside the sample's open key: where
// from (the side-chain input or flipper's own output), when (at once or on the next bar while the DAW plays), how long
// (until stopped, or 1, 2, 4, 8 bars), the record / stop key, the source's level, and what it is doing. The take loads
// when it ends (the window does that: it may ask first); closing the panel does not stop it.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "Widgets.h"

class TakePanel final : public juce::Component, private juce::Timer
{
public:
    // setup: what the panel was last set to, kept by its window (0.7.0 sweep: per plugin window, not saved)
    TakePanel (FlipperProcessor&, flipperplug::Recorder::Setup& setup);
    ~TakePanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    static constexpr int width = 340, height = 236;
    widgets::Key& goKeyForTests() { return goKey; }
    widgets::Seg& sourceForTests() { return source; }
    widgets::Seg& lengthForTests() { return length; }
    flipperplug::Recorder::Setup& lastSetup() { return setup; }
    void shut() { stopTimer(); }  // (0.7.0 sweep, tests) it reads the processor no more
    bool isRunningForTests() const { return isTimerRunning(); }
    // (0.7.0) where a take started now would go: -1 the sampler, else that drum cell (its window's screen and cell)
    std::function<int()> whereNow;
    const juce::String& statusForTests() const { return status; }
    void syncForTests() { sync(); }

private:
    void timerCallback() override;
    void sync();
    FlipperProcessor& proc;
    flipperplug::Recorder::Setup& setup;
    widgets::Seg source, start, length;
    widgets::Key goKey;
    float level = 0.0f;
    int levelSeen = -1;
    juce::String status, goWords;
};
