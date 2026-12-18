// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (레네, after 0.7.4: "아직 기본ui가 나오는데가 있던데. new flip 만들때 저장하시겠습니까?") every question and notice the
// plug-in asks: a sheet over the window, what is behind it dimmed, in the skin's colours, faces and keys. Enter is the first
// key, Escape or a click outside the card is cancel; a name's field has the keyboard, its words selected. The words wrap,
// never cut. It belongs to the window it covers (gone with it, its answer unasked).
//
// The answers, as the alert windows' were: with two keys or more the first is 1, the next 2, the last (cancel) 0
// (Spec::cancelKey: another); a single key is 1. Escape and a click outside are always 0. The answer comes after the sheet has closed, so it may open
// another. Message thread.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

class SheetDialog final : public juce::Component, private juce::ComponentListener
{
public:
    struct Spec
    {
        juce::String title, message;
        juce::StringArray keys;
        bool firstKeyRight = false;  // the first key (Enter's) at the row's right end, the others before it
        int cancelKey = -1;          // the key that answers 0 as Escape does (-1: the last); the others answer their place + 1
    };
    static void setHost (juce::Component&);  // the window sheets cover (the view: in its units and its scale)
    static void show (juce::Component& from, const Spec&, std::function<void (int)> answer = {});
    // with a field: the answer has its words
    static void askText (juce::Component& from, const Spec&, const juce::String& text, std::function<void (int, const juce::String&)> answer);

    ~SheetDialog() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    // (tests)
    static SheetDialog* showingForTests();  // the top one
    const Spec& specForTests() const { return spec; }
    juce::TextEditor* fieldForTests() { return field.get(); }
    juce::Rectangle<int> cardForTests() const { return card; }
    void answerForTests (int code) { finish (code); }
    void clickKeyForTests (int index);
    juce::String fitProblemForTests() const;  // empty: every word and key inside the card, inside the window

private:
    SheetDialog (juce::Component& host, const Spec&, const juce::String* text, std::function<void (int, const juce::String&)>);
    static SheetDialog& open (juce::Component& from, const Spec&, const juce::String* text, std::function<void (int, const juce::String&)>);
    void componentBeingDeleted (juce::Component&) override;
    void componentMovedOrResized (juce::Component&, bool moved, bool resized) override;
    void parentHierarchyChanged() override;
    void takeKeyboard();
    void finish (int code);
    int codeOfKey (int index) const;
    juce::TextLayout wrapped (const juce::String&, const juce::Font&, float width) const;

    juce::Component& host;
    Spec spec;
    std::function<void (int, const juce::String&)> answer;
    juce::OwnedArray<juce::Component> keys;
    std::unique_ptr<juce::TextEditor> field;
    juce::Component::SafePointer<juce::Component> focusBefore;
    juce::Rectangle<int> card;
    juce::Rectangle<float> titleBox, messageBox;
    juce::TextLayout titleLayout, messageLayout;
    bool finished = false;
};
