// tripper ui — shared parts for tripper plugins. (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// One strip for every tripper plugin:  [undo][redo]  [A|B][copy]  [◀ preset ▶]
//   undo / redo   — History (gesture based)
//   A|B           — click to switch slots; copy = current settings into the other slot
//   preset        — ◀ ▶ step through presets, click the name for the menu (factory / mine / save / delete / folder)
// Colours and fonts come from the plugin (Style), so it matches any skin.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "tripper_History.h"
#include "tripper_Presets.h"

namespace tripper
{
struct Style
{
    juce::Colour bg, card, ink, inkSoft, track, accent, onAccent, grid, outline;
    std::function<juce::Font (float size, bool bold)> font;  // size = CSS px
};

class Toolbar final : public juce::Component, private juce::Timer
{
public:
    Toolbar (PresetManager&, History&, ABCompare&, std::function<Style()> style, juce::LookAndFeel* menuLook = nullptr);
    ~Toolbar() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    std::function<void()> beforePopup;  // e.g. refresh the LookAndFeel colours (day / night)
    std::function<juce::String (const juce::String&)> categoryLabel;  // translate preset category names (optional)

    // every word the strip shows, so a plugin can translate it ("%s" = preset name)
    struct Texts
    {
        juce::String noPreset { "no preset" }, factory { "factory" }, mine { "my presets" }, save { "save \"%s\"" },
            saveAs { "save as..." }, remove { "delete \"%s\"" }, folder { "open preset folder" }, deleteTitle { "delete preset" },
            deleteMessage { "move \"%s\" to the Trash?" }, deleteButton { "delete" }, cancel { "cancel" }, saveTitle { "save preset" },
            name { "name" }, saveButton { "save" }, exists { "\"%s\" already exists. replace it?" }, replace { "replace" },
            newName { "my preset" };
    } texts;

    enum class Part { none, undo, redo, a, b, copy, prev, name, next };
    juce::Rectangle<float> area (Part) const;  // for help overlays

private:
    void timerCallback() override { repaint(); }
    Part partAt (juce::Point<float>) const;
    void showPresetMenu();
    void saveAs();
    void loadPreset (const PresetManager::Entry&);

    PresetManager& presets;
    History& history;
    ABCompare& ab;
    std::function<Style()> style;
    juce::LookAndFeel* look;
    Part hovered = Part::none;
    juce::Rectangle<float> undoR, redoR, abR, copyR, presetR;
};

// Breaks text into lines only at spaces (JUCE would split Korean words anywhere). Lines are joined with '\n'.
juce::String wrapAtSpaces (const juce::String& text, const juce::Font& font, float width);

// Text with light markup: **bold** and *italic* (italic is slanted by hand, the bundled fonts have no italic face).
// Lines break only at spaces, measured with the bold font (the wider case).
void appendMarked (juce::AttributedString&, const juce::String& text, const std::function<juce::Font (float, bool)>& font,
                   float size, juce::Colour colour, float width);
void drawMarked (juce::Graphics&, const juce::TextLayout&, juce::Rectangle<float> area);  // like TextLayout::draw, plus slant

// "?" help: dims the plugin and walks through the controls one at a time (a short tour).
// In an item's text, **word** is drawn bold (control names read better that way, especially in lower case)
// and *word* italic (the product name inside a sentence).
// Click anywhere for the next step; the last click, or "close", ends it.
class HelpOverlay final : public juce::Component
{
public:
    struct Item
    {
        juce::Rectangle<float> target;  // what is explained (editor coordinates)
        juce::Point<float> box;         // top-left of the explanation
        juce::String title, text;
        float width = 168.0f;
    };
    explicit HelpOverlay (std::function<Style()> style);
    void setItems (std::vector<Item> items) { entries = std::move (items); step = 0; repaint(); }
    void start() { step = 0; setVisible (true); repaint(); }
    int currentStep() const { return step; }
    void setStep (int s) { step = juce::jlimit (0, juce::jmax (0, (int) entries.size() - 1), s); repaint(); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    std::function<void()> onClose;
    juce::String heading { "help" }, hint { "click for the next step" }, last { "click to finish" }, close { "close" };

private:
    juce::Rectangle<float> closeArea() const;
    std::function<Style()> style;
    std::vector<Item> entries;
    int step = 0;
};

} // namespace tripper
