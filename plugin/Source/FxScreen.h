// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The FX screen's own parts (0.5.0, plan 04 §06–08). The screen is the sound screen with three rows swapped:
//   rack       the sample and sound rows become the effect rack: ten tiles in four groups (basics: filter, punch,
//              distort · colour: crush, tape, chorus, noise · space: echo, space · out: all), each with its icon, its
//              name, a lamp and its big knob; under them the picked tile's detail row, tinted in its colour, with a
//              small tab under the tile it belongs to
//   drawer     the fx pads' settings: press (while held | latch), kicks in (now | 1/16 | beat), pads (top row | 2 rows),
//              MIDI notes ‹ C1–D#2 › and listen
//   pads       the top row of slice pads becomes the 16 fx pads (pills in four group colours: red fader, yellow
//              stutter, teal tape, blue throw), or both rows when "2 rows" is picked
// The header, the waveform, the play row and the bottom row of slice pads stay as they are; the chop bar's room is
// kept clean for the record row (step 6).
// Each skin dresses them as its machine (black: light keys with a colour band on top and a red LED; grey: putty keys
// with the band at the bottom, the picked tile dark grey; purple: lavender keys with pixel icons, the picked tile a
// concave purple) and gives the fx pads the material its slice pads do not have, so the two read apart at a glance.
// Positions never change with the skin.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <flipper/Rack.h>
#include "PluginProcessor.h"
#include "Theme.h"
#include "Widgets.h"

namespace fxui
{
juce::Path padGlyphForTests (int pad);  // (0.7.2) an fx pad's glyph, stroked and filled as one outline (#55: 12 x 12, Icons.h)
constexpr int numSlots = flipper::fx::numSlots;  // 10
constexpr int numPads = flipper::fx::numPads;    // 16

// the four groups of the rack (basics, colour, space, out): their first slot and how many
struct Group
{
    const char* name;
    int first, count;
};
constexpr Group groups[] { { "basics", 0, 3 }, { "color", 3, 4 }, { "space", 7, 2 }, { "out", 9, 1 } };
int groupOf (int slot);

const char* slotName (int slot);   // "filter" … "all" (English, as in the parameters' ids)
juce::String slotTitle (int slot);  // in the screen's language (필터 … 전체)
juce::String groupTitle (int group);  // basics, colour, space, out (기본, 색, 공간, 전체)
juce::Colour slotColour (int slot);  // the slot's own colour in this skin (icons, bands, the detail row's tint)
// the detail row's fill: the slot's colour taken into the skin's panel
juce::Colour detailFill (int slot);
// the slot's icon in its box: clean and grey a glyph on a square of the slot's colour, black the glyph alone in ink,
// purple a pixel glyph (every stroke on whole pixels of a 10-unit grid)
void slotIcon (juce::Graphics&, int slot, juce::Rectangle<float> box, bool live, juce::Colour print = {});  // print: black and grey's ink
juce::Font tileNameFont();  // a tile's name (the skin's ui face, a size that fits beside the icon)
// a word drawn in the box, made smaller (down to 75 %) when it does not fit; returns the box's width over the word's
// (1: as it is; under 0.75 the word is cut)
float fitted (juce::Graphics&, const juce::String& text, juce::Rectangle<float> box, juce::Font, juce::Colour,
              juce::Justification = juce::Justification::centredLeft);

const char* padName (int pad);  // "cut", "1/8", … "crush" (the cut and stutter fractions are their own words)
juce::String padLabel (int pad);  // (0.6.1) its name on the grid, in the window's words: "cut 1/8", "rpt 1/8", "stop"
juce::String padFullName (int pad);  // (0.7.2, #44) where there is room (lists): "half speed", "reverse"; else as on the pad
juce::Colour padColour (flipper::fx::PadGroup);  // deep: red, yellow, teal, blue (purple: red, yellow, green, blue)
void padIcon (juce::Graphics&, int pad, juce::Rectangle<float> box, juce::Colour ink);

// the detail row's panel at `area` with its tab pointing up at x (the picked tile's middle)
void paintDetailPanel (juce::Graphics&, juce::Rectangle<float> area, int slot, float tabX);
// a group's caption and the rule after it, over its tiles
void paintGroupCaption (juce::Graphics&, juce::Rectangle<float> span, const juce::String& text);
// the drawer's panel on the FX screen (the sound screen's drawer look, no slice colour)
void paintFxDrawer (juce::Graphics&, juce::Rectangle<float> area);
} // namespace fxui

// A slot's lamp: on, the slot is in the rack; off, it is left out (its big knob kept). A bool parameter; a click
// flips it (one undo step). The all slot's lamp is fx on (every slot at once; the fx pads stay).
class FxLamp final : public juce::Component, public juce::SettableTooltipClient
{
public:
    FxLamp();
    ~FxLamp() override;
    void bind (juce::RangedAudioParameter*);
    bool isOn() const { return on; }
    // the master's lamp is off (0.5.1): a lit lamp is drawn faint, kept but not heard
    void setStandby (bool);
    bool isStandby() const { return standby; }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    static constexpr int size = 16;  // its box (the light inside it is smaller)

private:
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    bool on = true, standby = false;
};

// One tile of the rack: icon and name on top, the lamp at the top right, the big knob's value at the bottom left
// and its dial at the bottom right. A click on the tile (not its dial or lamp) picks it: the detail row shows its
// knobs. Live (its big knob up, its lamp and fx on) it is tinted in its colour; off it is dimmed.
class RackTile final : public juce::Component
{
public:
    explicit RackTile (int slot);
    int getSlot() const { return slot; }
    void setTitle (const juce::String&);           // the slot's name, translated
    void setState (const juce::String& value, bool live, bool picked);  // repaints only what changed
    const juce::String& getValueText() const { return valueText; }
    float getNameScale() const { return nameScale; }    // how the name fitted when last drawn (< 0.75: cut)
    float getValueScale() const { return valueScale; }  // and the value
    bool isLive() const { return live; }
    bool isPicked() const { return picked; }
    std::function<void()> onPick;
    // (0.6.0) dragged by its body: it follows the mouse across the row; let go, onDrop gets where its middle is (x in
    // the parent). The master stays at the end
    std::function<void (int slot, int centreX)> onDrop;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool isDragged() const { return dragging; }

    widgets::Knob dial;  // the big knob (dial only: the tile prints its value)
    FxLamp lamp;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaintAll(); }
    void mouseExit (const juce::MouseEvent&) override { repaintAll(); }
    void parentHierarchyChanged() override;
    void moved() override { repaintAll(); }
    void visibilityChanged() override { repaintAll(); }
    static constexpr int height = 50, dialSize = 24;

private:
    void repaintAll();  // with the shadow under it, in the parent
    int slot;
    bool dragging = false;
    juce::Point<int> dragFrom;
    juce::String title, valueText;
    bool live = false, picked = false;
    float nameScale = 1.0f, valueScale = 1.0f;
    juce::Rectangle<int> painted;
};

// The fx pads: on the fx screen's deck (0.6.3) eight, 4 x 2 (stop · back · half · rev, echo · crush · chirp · baby: the
// cut is a key on the fader panel, the stutters and the filters are the strips); 0.5's one row of 16 pills (over the
// slice pads' bottom row) or two big rows of 8 (name and note) are kept for the tests. A press
// holds the pad while the mouse is down (latch: the rack keeps it until pressed again); lit pads (held, latched or
// held from MIDI) are drawn pressed in, lighter. A pad whose note a slice plays too carries a small red mark.
class FxPads final : public juce::Component, public juce::TooltipClient
{
public:
    explicit FxPads (FlipperProcessor&);
    void releasePress();
    juce::String getTooltip() override;
    void setTwoRows (bool);
    bool isTwoRows() const { return twoRows; }
    void setGrid (bool);  // (0.6.0) 4 x 4, no notes: the fx screen's deck
    bool isGrid() const { return grid; }
    juce::Rectangle<float> padBounds (int pad) const;
    int padAt (juce::Point<float>) const;
    int count() const;           // (0.6.3) the deck's grid: 8 (fxslots::deckSlots), else 16
    int slotOf (int pad) const;  // the fx pad's place (FxSlots.h) a pad of this grid plays
    bool isMarked (int pad) const;  // the red mark: a slice plays this pad's note too (and wins it)
    float getNameFit() const { return nameFit; }  // the tightest pad name when last drawn (a box over the word; < 0.75: cut)
    // (0.6.1) what each pad of the grid said when last drawn: "name|note" ("cut 1/8|C#1")
    const juce::StringArray& drawnForTests() const { return drawn; }
    int slotOfForTests (int pad) const { return slotOf (pad); }
    void sync();  // the editor's tick: repaints when the lit pads, the notes or the words changed
    void pressForTests (uint32_t lit);  // draws these pads pressed (pictures), until sync sees the rack's again
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;  // (0.7.2, #49) the pad under the mouse a step lighter
    void mouseExit (const juce::MouseEvent&) override;
    void resized() override { repaintAll(); }
    void moved() override { repaintAll(); }
    void visibilityChanged() override;
    void parentHierarchyChanged() override;

private:
    void repaintAll();
    uint64_t shownKey() const;
    FlipperProcessor& proc;
    bool twoRows = false, grid = false;
    int held = -1, hoverPad = -1;
    uint32_t lit = 0, forced = 0;
    bool forcing = false;
    float nameFit = 1.0f;
    std::vector<float> padFit;  // (0.7.4) each pad's fit when it was last drawn
    juce::StringArray drawn;
    uint64_t shownSeen = 0;
    juce::Rectangle<int> painted;
};
