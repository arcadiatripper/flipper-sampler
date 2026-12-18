// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The settings window (0.2.6, 레네: "not a drop-down, a window of its own; there will be many options"). It opens
// inside the plugin window, over the screen (a dimmed paper behind it), so it never hides behind the DAW and scales
// with the rest: a card with a title and a close key, two columns of sections, each a list of rows (a name on the
// left, its control on the right), sections across the whole width under them (0.5.0: the MIDI list), and a line at
// the bottom. The rows scroll when they are taller than the window (0.5.0); the title and the bottom line stay. A
// click outside the card, Escape or the close key closes it. The editor builds the rows (their names come translated)
// and builds them again on a language change.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Widgets.h"

class SettingsPanel final : public juce::Component
{
public:
    SettingsPanel();
    ~SettingsPanel() override;

    static constexpr int left = 0, right = 1, wide = 2;  // columns: wide = the whole width, under both columns

    void setTitle (const juce::String&);
    void setFooter (const juce::String&);
    const juce::String& footerForTests() const { return footer; }
    void addSection (const juce::String& title, int column);
    widgets::Seg& addChoice (const juce::String& name, const juce::StringArray& items, std::function<int()> get,
                             std::function<void (int)> set, int column);
    // ‹ value ›: text shows the value, step moves it (-1 / +1; shift-click: -12 / +12); with keyText, a key after it
    // (pad 1's note: "listen"), which it returns
    widgets::Key* addStepper (const juce::String& name, std::function<juce::String()> text, std::function<void (int)> step, int column,
                              const juce::String& keyText = {}, std::function<void()> onKey = {});
    // a MIDI note (0.5.2): the stepper's ‹ value › and its key, and on the value a drag up or down or the wheel (shift:
    // an octave), a click to type a name or a number ("C#3", "61"), its ▾ a list of every note by octave. lowest -1:
    // it can be off (below the lowest note)
    struct NoteSpec
    {
        std::function<int()> get;
        std::function<void (int)> set;
        int lowest = 0, highest = 127;
    };
    widgets::Key* addNotePicker (const juce::String& name, std::function<juce::String()> text, NoteSpec, int column,
                                 const juce::String& keyText = {}, std::function<void()> onKey = {});
    widgets::Key& addAction (const juce::String& name, const juce::String& keyText, std::function<void()> onClick, int column);
    void setNote (const juce::String& note, int column);  // a soft line under the last row (what a choice means)
    // a row of the editor's own (the MIDI list's lines), this tall, as wide as its column
    juce::Component& addCustom (std::unique_ptr<juce::Component>, int height, int column);
    // a red mark after the last row's name while warn() says so (a learned note that a pad plays too)
    void setWarning (std::function<bool()> warn);

    std::function<void()> onClose;  // the window asks to be closed (the editor deletes it)
    void sync();                    // shows the values again (the editor's tick)
    std::function<void()> onSync;   // called by sync() (the editor's keys that follow the state: "listen")
    juce::Rectangle<int> cardBounds() const { return card; }
    juce::Component* controlFor (const juce::String& name) const;  // a row's control (tests)
    bool warningShown (const juce::String& name) const;            // the row's red mark is on (tests)
    juce::StringArray textsForTests() const;                       // every row's words: sections, names, notes
    juce::StringPairArray stepperValuesForTests() const;           // each stepper row's name and what it shows now
    juce::Viewport& viewport() { return view; }       // the rows scroll in it
    juce::Component& rowsArea() { return body; }      // the rows' controls are its children
    void scrollToBottom();                            // the snapshot tool, the tests

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void parentHierarchyChanged() override;

    static constexpr int cardWidth = 912;

private:
    struct Stepper;
    struct Body final : juce::Component
    {
        explicit Body (SettingsPanel& p) : owner (p) { setOpaque (true); }
        void paint (juce::Graphics& g) override { owner.paintRows (g); }
        void mouseDown (const juce::MouseEvent&) override {}  // a click between the rows stays in the window
        SettingsPanel& owner;
    };
    // Opaque Viewport drawing its own top/bottom scroll fades so wheel scrolling NEVER repaints the plugin behind the modal!
    struct ScrollView final : juce::Viewport
    {
        ScrollView() { setOpaque (true); }
        void paint (juce::Graphics& g) override { g.fillAll (theme::menuFill()); }
        void paintOverChildren (juce::Graphics& g) override;
        void visibleAreaChanged (const juce::Rectangle<int>&) override
        {
            repaint (0, 0, getWidth(), 16);
            repaint (0, std::max (0, getHeight() - 16), getWidth(), 16);
        }
    };
    struct Row
    {
        enum class Kind { section, choice, stepper, action, note, custom };
        Row (Kind k, juce::String t, int c) : kind (k), text (std::move (t)), column (c) {}
        Kind kind;
        juce::String text;
        int column = 0;
        juce::Component* control = nullptr;  // owned by `owned`
        juce::Rectangle<int> textBox;        // where paintRows draws the text (in the body)
        int height = 0;                      // custom rows
        std::function<bool()> warn;
        theme::InlineMarks noteMarks;        // (0.7.2) its keycaps and colour dots
        juce::TextLayout noteLayout;         // a note's lines, laid out once (layout), drawn as they are (0.5.1)
        juce::TextLayout nameLayout;         // (0.7.1) a name too long for its box: on two lines (never cut)
        juce::uint32 nameInk = 0;            // cached ink ARGB for nameLayout (avoid re-shaping on every scroll frame!)
        bool nameWraps = false;
        uint64_t shown = 0;                  // what its control showed at the last sync (0.5.1: repainted when it changes)
    };
    static uint64_t shownOf (const Row&);
    void add (Row, std::unique_ptr<juce::Component>);
    void layout();
    void paintRows (juce::Graphics&);
    std::vector<Row> rows;
    std::vector<std::unique_ptr<juce::Component>> owned;
    juce::String title, footer;
    widgets::Key close;
public:
    widgets::Key& closeForTests() { return close; }
private:
    Body body { *this };
    ScrollView view;
    juce::Rectangle<int> card, titleBox, footerBox;
    uint64_t shownMarks = 0;  // which rows' red marks are drawn (sync)
};
