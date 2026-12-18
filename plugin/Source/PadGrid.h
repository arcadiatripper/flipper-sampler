// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The pads start at the bottom left, like hardware pad controllers. Each page holds 16 or 32 pads.
// Each pad is a sticker in its slice's colour
// (2 px ink border, the colour 30 % over card, a strip of it along the top, a hard shadow); a sounding pad is
// pressed in (play fill, moved down-right, no shadow), the selected ones have a 3 px border, a pad past the last
// slice is a dashed outline.
//   16 per page   the number and the note in one line, what the slice changes at the right ("-5 st", "rev")
//   32 per page   the number over the note, a dot top-right when the slice changes something
// Pads mode: clicking a pad selects and plays its slice (held while the mouse is down); shift-click adds it to the
// selection (or takes it out) without playing. While a lazy chop runs, every pad is a tap (it flashes).
// Scratch mode (0.5.0 step 7): the pads as in pads mode (a click scratches the slice with its pattern); a right-click
// gives the pad its own pattern, which its face names (16 per page; 32: the dot).
// Melody mode (0.2.6, 레네: "narrow like a big sampler's, the whole piano, the root marked"): the pads become a keyboard of
// every MIDI note, C-2 .. G8, in one sticker frame; zoom 1 shows all of it, scroll moves along it and cmd + scroll
// or a pinch zooms in (down to two octaves). A key plays the note it is, as a MIDI keyboard would (the scale and the
// "scale on" choice decide what it sounds like); the root (the key that plays the slice as it is, C3 unless moved)
// is in the slice's colour with its name, keys a whole octave from it are tinted, keys that play nothing are grey,
// each C is named. Right-click a key: make it the root. A held key slides along under the mouse.
// The pads fill the bounds; their shadows and pressed faces reach 3 px past the right and bottom edges, so the grid
// paints unclipped and has its parent repaint that strip when what is drawn there changes.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include "PluginProcessor.h"
#include "Theme.h"

class PadGrid final : public juce::Component, public juce::TooltipClient, private juce::Timer
{
public:
    // (0.7.1, 레네: shadows and outlines cut, outlines left behind) what a pad draws reaches this far past its face (the
    // shadow, the pressed face, the picked outline): the grid's bounds hold that margin all round, the pads inside it,
    // so a repaint of the grid covers all of it. Lay it out at the pads' area expanded by this
    static constexpr int reach = 8;
    juce::Rectangle<float> gridArea() const { return getLocalBounds().toFloat().reduced ((float) reach); }
    bool hitTest (int x, int y) override { return gridArea().contains ((float) x, (float) y); }  // (the margin takes no click)
    // (0.7.1) where a pad's reverse mark is (empty: the pad's slice plays forwards); over it the tip "reversed"
    juce::Rectangle<float> reverseMark (int pad) const;
    static juce::Rectangle<float> reverseMarkIn (juce::Rectangle<float> inner);
private:
    std::vector<juce::Rectangle<float>> marksDrawn = std::vector<juce::Rectangle<float>> (128);  // (as last painted)
    std::vector<juce::String> tagsCut = std::vector<juce::String> (128);  // (0.7.2) a pad's settings tag whole, where parts had no room
public:
    juce::String tagShownForTests (int pad) const;  // the settings' tag as drawn (its parts that fit)
private:
public:
    juce::String getTooltip() override;
    juce::String tipAt (juce::Point<float>) const;  // the tip over this point
    int perPageForTests() const { return perPage(); }
    juce::Rectangle<int> padReachForTests (int i) const { return padBounds (i).isEmpty() ? juce::Rectangle<int>() : padBounds (i).expanded (4.0f).getSmallestIntegerContainer(); }
    static juce::Colour keyswitchColour();
    juce::Colour sliceColour (int slice) const { return colour (slice); }  // a slice's pad colour (the fx screen's chips, 0.6.0)
    theme::PadLook padLookForTests (int index) const { return padFace (index, proc.sliceCount()).look; }
    juce::String padSummaryForTests (int index) const;  // what a pad says beside its number (its pattern in scratch mode)  // the keyswitches' keys on the screen keyboard and in the settings (0.5.1)
    explicit PadGrid (FlipperProcessor&);
    void releasePress();
    // (0.6.1, 레네) 16 big pads on a page, 8 x 2 (the default: four pages, 64 slices), or 32, 8 x 4 (two pages); never
    // more by itself
    int perPage() const { return proc.getPadsPerPage() == 32 ? 32 : 16; }
    int rows() const { return perPage() / columns(); }  // 2 or 4
    int pageCount() const { return proc.sliceCapacity() / perPage(); }
    int getPage() const { return juce::jlimit (0, pageCount() - 1, page); }
    void setPage (int);
    void showSlice (int slice);  // turns to the slice's page
    std::function<void (int slice, juce::ModifierKeys)> onSelectSlice;  // shift: a range; cmd (ctrl on Windows): add or take out
    std::function<juce::Colour (int slice)> colourOf;  // the slice's pad colour (the editor: theme::sliceColour)

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scale) override;
    void moved() override;
    void resized() override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    juce::Rectangle<float> padBounds (int index) const;  // index on the page, 0 = bottom left
    static inline bool drawAllForTests = false;  // (0.7.5) every pad drawn, wherever the repaint (partialpaint)
    int sliceOf (int index) const { return getPage() * perPage() + index; }

    // melody mode: a key for every MIDI note, index = the note
    static constexpr int pianoKeys = 128;
    juce::Rectangle<float> keyBounds (int note) const;
    static bool isBlackKey (int note) { return ! flipper::keys::isWhite (note); }
    int keyNote (int index) const;  // the note a key plays (-1 = it plays nothing)
    // the keyboard's view: zoom 1 = every key, at most maxZoom (two octaves); first = the leftmost white key shown
    float getZoom() const { return zoom; }
    float getFirstWhite() const { return first; }
    void setView (float zoom, float firstWhite);
    void zoomAround (float x, float factor);  // x stays over the same key
    void showKey (int note);  // scrolls it into view (a new root)
    static float maxZoom();
    std::function<void (int note)> onKeyMenu;  // right-click on a key (the editor: "make it the root")
    std::function<void (int slice)> onPadMenu;  // scratch mode: right-click on a pad (the editor: its own pattern)
    int shownCount() const { return showsKeys() ? pianoKeys : perPage(); }  // pads or keys on the screen
    int columns() const { return 8; }  // (0.6.1: 8 always; 32 on a page are 4 rows)
    // the FX screen (0.5.0): the fx pads take the top row, the page's bottom row fills the bounds (the top row's pads
    // have no place: padBounds is empty for them)
    void setOneRow (bool);
    bool isOneRow() const { return oneRow; }
    bool isWide() const { return columns() <= 8; }  // 16 per page: number and note in one line

    // what a slice changes, in short: "-5 st", "+3 st -3 dB", "rev", its own scratch pattern first ("crab -5 st";
    // empty = nothing)
    static juce::String settingsSummary (const flipperplug::SliceSettings&);
    void flash (int index);  // a lazy chop tap: the pad presses in for a moment
    // a roll of the die landed (0.5.0): a band of light sweeps once across the pads (or the keys), left to right
    static constexpr double sweepMs = 450.0;
    void sweep();
    void sweepForTests (int msAgo);  // the sweep this far in, held there (pictures); sweep() or stopSweep() ends it
    void stopSweep();
    bool isSweeping() const { return sweepOn; }
    // The editor's tick: repaints when what the pads show from outside (notes sounding, the selection, the slices'
    // settings, colours and words) changed since it was last drawn, so idle pads repaint nothing.
    void sync();

private:
    void timerCallback() override;  // the flash is over
    void repaintWithShadows();
    juce::Colour colour (int slice) const;
    int indexAt (juce::Point<float>) const;  // the pad or key under a point (-1 = none)
    juce::Rectangle<float> boundsOf (int index) const { return showsKeys() ? keyBounds (index) : padBounds (index); }
    // what a pad shows; paint draws it and sync compares it, so the two never disagree on what counts
    struct Face
    {
        int lazyAction = -1;
        theme::PadLook look, text;  // text: the label's look (dimmed on a pad with nothing on it)
        juce::Colour colour;
        juce::String big, small, summary;
        bool label = true, dot = false;
        bool reversed = false;  // (0.7.1) the slice plays backwards: the slice row's mark at the top right
    };
    Face padFace (int index, int slices) const;  // slices = how many there are (0 = no sample)
    Face keyFace (int index) const;
    uint64_t shownSeed() const;                    // the digest of the page's faces starts from this
    static uint64_t digest (uint64_t, const Face&);  // and takes in each face
    // returns the settings' tag whole when its last parts had no room (0.7.2: shown in the pad's tooltip), else empty
    juce::String paintLabel (juce::Graphics&, juce::Rectangle<float> face, const theme::PadLook&, const juce::String& big,
                             const juce::String& small, const juce::String& summary, bool dot, bool reversed = false);
    juce::Rectangle<float> keysArea() const;  // inside the frame's border
    void paintKeyboard (juce::Graphics&, const std::array<Face, pianoKeys>&);

    void paintSweep (juce::Graphics&);
    struct SweepTimer final : juce::Timer
    {
        explicit SweepTimer (PadGrid& p) : grid (p) {}
        void timerCallback() override;
        PadGrid& grid;
    };
    SweepTimer sweepTimer { *this };
    double sweepStart = 0.0;
    bool sweepOn = false, sweepHeld = false;

    struct Overview
    {
        uint64_t id = 0;
        int64_t start = -1, end = -1;
        std::array<float, 44> bars {};
    };
    std::array<Overview, 16> overviews {};
    void drawOverview (juce::Graphics&, juce::Rectangle<float>, const Face&, int, const flipperplug::SampleData&);
    FlipperProcessor& proc;
    bool showsKeys() const { return proc.isKeysMode() && ! proc.isLazyChopping(); }
    int lastLazyPage = -1;
    bool cueBright = true;
    int page = 0, held = -1, heldNote = -1, flashing = -1, hoverPad = -1;  // (0.7.2, #49 hoverPad: the pad under the mouse)
    bool oneRow = false;
    // purple: a pad flashes white for a moment when it starts to sound (sync sees it start)
    std::array<double, 64> whiteUntil {};
    std::array<bool, 64> wasSounding {};
    float zoom = 1.0f, first = 0.0f;
    uint64_t edgeSeen = 0;  // what was drawn past the right and bottom edges last time
    uint64_t shownSeen = 0;  // the faces last drawn or synced
    // (0.7.0, 레네: a click froze the screen a moment) each pad's face as last drawn: a change repaints that pad (and the
    // strip its shadow and its pressed face reach), not the whole grid over the window's background. 0 = not known
    std::array<uint64_t, 64> faceSeen {};
    uint64_t seedSeen = 0;
    juce::Rectangle<int> padArea (int index) const;
    juce::Rectangle<int> painted;  // the area (in the parent) the pads and their shadows were last drawn in

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PadGrid)
};
