// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (0.7.1, 레네) The bug report: the footer's "report a bug" at the bottom right, and the window it opens over the
// screen (as the settings do). The reporter writes what happened, sees the technical facts whole, agrees, and sends:
// to the form (BugReport.h), else copied with the form's page opened to paste it, or saved as a file. Nothing is sent
// before the send key is pressed with the consent box ticked.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "BugReport.h"
#include "Widgets.h"

class FlipperProcessor;

// the footer's bottom right: a small speech bubble and the words, in the footer's ink (every skin)
class ReportLink final : public juce::Component, public juce::SettableTooltipClient
{
public:
    ReportLink();
    void relabel();             // words and tip in the language now
    int getIdealWidth() const;  // the bubble, a gap, the words
    void setOffset (juce::Point<float> o) { offset = o; repaint(); }  // as the footer's (grey's palm rest)
    void setOnDarkDeck (bool d)
    {
        if (darkDeck != d)
        {
            darkDeck = d;
            repaint();
        }
    }
    juce::Point<float> getOffset() const { return offset; }
    std::function<void()> onClick;

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

private:
    juce::String words;
    juce::Point<float> offset;
    bool darkDeck = false;
};

class ReportPanel final : public juce::Component, private juce::Timer, private juce::FocusChangeListener
{
public:
    // info: the technical facts to show (technicalInfo, or a past session's after a crash prompt)
    ReportPanel (FlipperProcessor&, const juce::String& info);
    ~ReportPanel() override;

    std::function<void()> onClose;  // the window asks to be closed (the editor deletes it)

    // tests: where it sends, opens a page, copies, saves (the defaults: the form, the browser, the clipboard, a chooser)
    flipperplug::report::Form form = flipperplug::report::form();
    std::function<void (const juce::URL&)> openPage;
    std::function<void (const juce::String&)> copyText;
    std::function<void (const juce::String&)> saveText;

    flipperplug::report::Fields fields() const;  // what would go now
    void press();                                // the send key, as a click (tests)
    void saveAsFile();
    bool canSend() const;                        // what happened written and the consent ticked
    const juce::String& statusForTests() const { return status; }
    juce::TextEditor& whatForTests() { return what; }
    juce::TextEditor& contactForTests() { return contact; }
    widgets::Toggle& consentForTests() { return consent; }
    widgets::Toggle& includeForTests() { return include; }
    widgets::Key& sendForTests() { return sendKey; }
    widgets::Seg& repeatForTests() { return repeat; }
    widgets::Key& closeForTests() { return closeKey; }
    juce::Rectangle<int> cardBounds() const { return card; }
    int sendsForTests() const { return sends; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void timerCallback() override;
    void globalFocusChanged (juce::Component*) override;
    void sync();  // the send key's state and its tip
    void sent (const flipperplug::report::Result&);
    void fallBack (const juce::String& why);

    FlipperProcessor& proc;
    juce::TextEditor what, expected, contact, info;
    widgets::Seg repeat;
    widgets::Toggle include, consent;
    widgets::Key sendKey, saveKey, closeKey;
    juce::String status, infoText;
    juce::Rectangle<int> card, titleBox, whatLabel, expectedLabel, repeatLabel, contactLabel, contactNote, infoLabel, statusBox;
    bool includeOn = true, agreed = false;
    int repeatPick = -1;
    double blockedUntil = 0.0;  // the send key rests 30 s after a press (no double sends)
    bool sending = false;
    int sends = 0;
    std::unique_ptr<juce::FileChooser> chooser;
};
