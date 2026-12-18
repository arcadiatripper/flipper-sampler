// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The start choices (레네 2026-10-18: "샘플 넣기 전엔 깡통"): an empty flipper shows big cards in the middle of the window
// instead of a popup or an empty deck: "drop a sample to chop" (a file dropped there goes to the sampler; a click picks
// one) and, with a drum kit (the drum branch), "make a drum kit" (a click opens the drum screen; files dropped there fill
// the cells from cell 1). They go as soon as anything is loaded. While a file loads, or when one would not, the sample's
// card says so (0.6.4: never a silent failure). Choosing never changes the note mapping. It follows the skin and the
// language as the rest of the window does.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

class StartChoices final : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    StartChoices();

    void setKitChoice (bool);  // the second card (the drum branch); off: the sample's card alone
    int numChoices() const { return kit ? 2 : 1; }
    void relabel();
    // the sample card's second line instead of "or click to pick a file": loading, or why the last file would not load
    // (empty: the usual line); an error is drawn as one
    void setStatus (const juce::String& text, bool isError);
    juce::String getStatus() const { return status; }
    juce::Rectangle<float> choiceBounds (int which) const;  // 0 the sample, 1 the kit; in this component
    static juce::Colour faceColour();  // a card's face in the skin worn now (the skin's waveform box)
    int choiceAt (juce::Point<float>) const;

    std::function<void (const juce::StringArray&)> onSampleFiles, onKitFiles;
    std::function<void()> onPickSample, onMakeKit;

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;
    const juce::String& kitLineForTests() const { return kitLine; }

private:
    void setHover (int);
    int hover = -1;
    bool kit = false, statusError = false;
    juce::String sampleTitle, sampleLine, kitTitle, kitLine, status;
};
