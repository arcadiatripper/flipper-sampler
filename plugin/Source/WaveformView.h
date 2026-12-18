// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The waveform box's body (the editor draws the box, its border and the chop bar above): the range's ends as tabs
// on a strip along the top (S, E), the sample, the markers (a line with the slice number on a flag; a locked one
// has a filled flag, the selected slices a yellow one), skipped parts (hatched, an "×" flag and a "skip" label),
// the hits at the chop's sensitivity (ticks), the selected slices tinted, a band of slice colours under it, a
// scroll bar, and a playhead for every sounding slice. Outside the range is dimmed.
//   double-click             add a marker (snaps to a hit nearby; alt = exactly there)
//   double-click a marker    delete it (its slice joins the one before)
//   drag a marker            move it (snaps to hits; alt = no snapping)
//   click a marker or slice  select it (shift = add to the selection); a click in a skipped part selects nothing
//   click "×" or "skip"      the skipped part comes back (its slices again)
//   drag across empty space  select the markers in between; Delete or Backspace removes the selected markers
//   right-click              delete, lock / unlock, skip this part / keep this part, range start / end here, the
//                            whole sample, zoom to fit
//   drag a tab at the top    move the range's start (S) or end (E)
//   wheel / pinch            zoom around the mouse; shift-wheel or a sideways swipe scrolls
//   the bar along the bottom drag it to scroll, click it to jump, double-click it to see the whole sample
// The record (0.5.0 step 6): on the FX screen the waveform is the record. Its needle (a red mark on the strip and a
// line) shows where it plays; a drag on the sample scratches (the hand grabs the record where it is and moves it as
// far as the mouse goes, so the needle never jumps: right is forwards); a double-click drops the needle there. The
// tabs, the scroll bar, the zoom and a right-click work as ever; a "scratch" hint shows until the record is first
// played or scratched.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <set>
#include "PluginProcessor.h"

class WaveformView final : public juce::Component, public juce::TooltipClient, private juce::Timer
{
public:
    juce::String getTooltip() override;
    explicit WaveformView (FlipperProcessor&);
    ~WaveformView() override;
    void visibilityChanged() override;
    void releasePress();
    void setSample (std::shared_ptr<const flipperplug::SampleData>, bool keepView = false);  // also resets the zoom (keepView: not; 0.7.1, the same sample heard otherwise)
    // (0.7.1, 레네) the stereo view: the stored sample's left and right as two lanes, those heard bright (mid and side:
    // both half, with a small M or S); off, the sample as heard
    void setLanes (bool on, std::shared_ptr<const flipperplug::SampleData> stored, int channelsMode);
    bool lanesShown() const { return lanesOn && laneSource != nullptr; }
    void setMessage (const juce::String& m)  // shown when there is no sample (set every tick: unchanged, no repaint)
    {
        if (m != message)
        {
            message = m;
            repaint();
        }
    }
    void themeChanged() { cache = {}; tiles = {}; repaint(); }
    // the skin changed: the sample screen switches on the new machine's way (clean: the bars grow out of the centre
    // line; black: the rows fill top down; grey: the LCD draws left to right; purple: the CRT's line opens up).
    // Nothing else moves. The editor calls it only when the animation is on.
    void land();
    bool isLanding() const { return landAt >= 0.0; }
    void landForTests (double msAgo);  // the snapshot tool: a landing frame
    // The editor's tick: repaints when what this draws from outside (the chop, the selection, the hits, the slices'
    // colours, notes sounding, the lazy chop, the words) changed; its own changes (zoom, drags, the marker
    // selection) repaint where they happen, so an idle waveform repaints nothing.
    void sync();
    void zoomToFit();
    // (after 0.7.2, 레네: "세라토샘플처럼 플레이헤드를 따라가게") zoomed in, the view follows what plays: a hit (or ▶) off
    // screen glides there (180 ms, the playhead a quarter in from the left), then the playhead stays between 20 and
    // 80 % of the width. A scroll, the wheel, a pinch or a press of the mouse pauses it until the next hit. This
    // computer's setting (on by default); a 30 Hz timer only while it follows (60 while the skin lands)
    static bool followSetting();
    static void setFollowSetting (bool);
    bool isFollowing() const { return followWho != noFollow && ! followPaused && zoomedIn() && ! recordMode; }
    bool followPausedForTests() const { return followPaused; }
    double viewStartForTests() const { return viewStart; }
    double viewLengthForTests() const { return viewLength; }
    void followStepForTests (double msNow) { followStep (msNow); }
    void showFrames (double start, double length);  // zoom to these sample frames (the snapshot tool)
    // sample frames under one pixel at the zoom now (0.6.4: the drawer's numbers move this much a pixel)
    double framesPerPixel() const { return viewLength / std::max (1, getWidth()); }
    // the record (0.5.0 step 6, the FX screen)
    void setRecordMode (bool);
    bool isRecordMode() const { return recordMode; }
    bool isScratching() const { return drag == Drag::scratch; }
    juce::Rectangle<float> needleMark() const;   // the needle's mark on the strip (empty: no record, or off screen)
    juce::Rectangle<float> scratchHint() const;  // the "scratch" hint (empty: not shown; 0.6.1: words on the top strip)
    // (레네, after 0.7.2: "현재 이 fx가 어떤 상태인지") the deck's state in words at the strip's right end (once the hint has
    // gone): dim while it runs as it should, strong (a dot lit) when something else has the record. Its place is as
    // wide as `widest` (the longest of the states in these words), so it never moves; only it repaints
    void setDeckState (const juce::String& text, bool strong, const juce::StringArray& every);
    juce::Rectangle<float> deckStateArea() const;  // (empty: not shown)
    void paintDeckState (juce::Graphics&);
    const juce::String& deckStateText() const { return stateText; }
    bool deckStateStrong() const { return stateStrong; }
    static juce::Font hintFont();
    static juce::String hintText();  // (0.7.2, #71) its word; the arrows either side are drawn (Icons.h)
    void setHintForTests (bool shown) { hintDone = ! shown; repaint(); }
    std::function<void (int slice, juce::ModifierKeys)> onSelectSlice;  // shift: a range; cmd (ctrl on Windows): add or take out
    std::function<void()> onChopChanged;  // after an edit made here
    std::function<juce::Colour (int slice)> colourOf;  // the slice's pad colour (the editor: theme::sliceColour)

    void paint (juce::Graphics&) override;
    void resized() override { cache = {}; }
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scale) override;
    bool keyPressed (const juce::KeyPress&) override;
    void followMarkerFocus();  // (0.6.3) the keys only while markers are picked

    // where things are (local coordinates; the snapshot tool and tests)
    juce::Rectangle<float> waveArea() const;    // the sample (x maps the view's frames)
    juce::Rectangle<float> markerArea() const;  // the markers, skipped parts, tint and playheads
    juce::Rectangle<int> sampleTitleArea (int idealWidth) const;
    juce::Rectangle<float> tabArea() const;     // the strip along the top with the range's tabs
    juce::Rectangle<float> bandArea() const;    // the slice colours under the waveform
    juce::Rectangle<float> scrollArea() const;  // the scroll bar along the bottom
    float xOf (double frame) const;
    double frameAt (float x) const;
    struct Flag
    {
        int marker = -1;
        juce::Rectangle<float> box;
        juce::String text;
        bool skip = false;  // the "×" of a skipped part
        bool reversed = false;  // (0.7.1) the slice plays backwards: the slice row's mark after its number
    };
    struct SkipZone
    {
        int marker = -1;                // the part's first marker
        juce::Rectangle<float> zone;    // hatched (on screen)
        juce::Rectangle<float> label;   // "skip" (empty = it does not fit)
    };
    std::vector<Flag> flags() const;          // the marker flags on screen, in drawing order (two rows)
    std::vector<SkipZone> skipZones() const;  // the skipped parts on screen
    const std::set<int>& markerSelection() const { return selectedMarkers; }  // marker indices (Delete removes them)
    const juce::Image& waveImage() const { return cache; }  // the sample as last drawn, at the pixels it landed on
    // what a right-click menu item does: 1 delete the selected markers, 2 lock / unlock `marker`, 3 add a marker at
    // `at`, 4 / 5 the range starts / ends at `at`, 6 the whole sample, 7 zoom to fit, 8 skip `slice`, 9 keep the
    // skipped part of marker `skipped`
    void menuAction (int item, int marker, int64_t at, int slice, int skipped);
    void selectMarkers (std::set<int> m) { selectedMarkers = std::move (m); revisionSeen = proc.chopRevision(); repaint(); }

private:
    juce::String stateText;
    juce::StringArray stateEvery;
    bool stateStrong = false;
    enum class Drag : uint8_t { none, marker, rangeStart, rangeEnd, span, scroll, scratch };
    juce::Colour colour (int slice) const;
    juce::Rectangle<float> thumb() const;
    juce::Rectangle<float> rangeTab (bool end) const;
    bool zoomedIn() const;
    void scrollTo (float x);
    int markerAt (juce::Point<float>) const;  // -1 = none
    int keepAt (juce::Point<float>) const;    // a skipped part's "×" or "skip" here: its first marker (-1 = none)
    Drag rangeTabAt (juce::Point<float>) const;
    int64_t snapped (double frame, bool alt) const;
    void zoom (double factor, float aroundX);
    void clampView();
    void renderCache (float pixelScale);
    void paintScreen (juce::Graphics&);  // the skins' sample screen behind the sample
    void paintMarks (juce::Graphics&);   // the sample and what sits on it
    void paintBand (juce::Graphics&);    // the slice colours under it
    void paintNeedle (juce::Graphics&);  // the record's needle and the scratch hint (record mode)
    void makeTiles (float pixelScale);
    void timerCallback() override;
    static constexpr int noFollow = -2, followPreview = -1;
    int followWho = noFollow;          // the slice followed (followPreview: the ▶ preview)
    bool followPaused = false, followHit = false, previewOn = false;
    int followDir = 1;                 // the way it plays (-1: reversed)
    double followLast = -1.0;          // the followed playhead's frame at the last step
    double glideFrom = 0.0, glideAt = -1.0;  // the glide to a hit off screen (ms; -1 = none)
    std::vector<float> followSeen;     // each slice's position at the last tick (-1: silent)
    void watchHits();                  // (sync) a new hit or ▶: follow it
    double followedFrame() const;      // the followed playhead's frame (-1: none)
    bool followStep (double msNow);    // the timer: the view moves with it (true: it moved)
    void pauseFollow() { followPaused = true; glideAt = -1.0; }
    double landProgress() const;  // 0..1 while landing, 1 otherwise
    void showMenu (const juce::MouseEvent&);
    void deleteSelectedMarkers();
    void keep (int marker);
    void changed();

    FlipperProcessor& proc;
    std::shared_ptr<const flipperplug::SampleData> sample;
    juce::String message;
    double viewStart = 0.0, viewLength = 1.0;  // sample frames
    juce::Image cache;
    bool lanesOn = false;
    int laneMode = 0;
    std::shared_ptr<const flipperplug::SampleData> laneSource;
    std::array<flipperplug::Peaks, 2> lanePeaks;  // laneSource's channels, each alone
    std::pair<float, float> laneRange (int channel, int64_t from, int64_t to) const;
    double cacheStart = -1.0, cacheLength = -1.0;
    float cacheScale = 0.0f;  // physical pixels per point it was drawn for
    int cacheSkin = -1;       // and the skin and the night it was drawn in (the skins draw a mask paint() colours)
    bool cacheNight = false;
    juce::Image glow;         // purple (and black at night): the sample's glow, a mask
    // (0.7.0) purple's glass (a gradient) and what lies over the picture (the scan lines and the vignette): the same for
    // every paint at one size and scale, so drawn once (they took most of purple's repaint)
    juce::Image purpleGlass, purpleOver;
    juce::Rectangle<float> purpleFor;
    float purpleScale = 0.0f;
    juce::Colour purpleGlassColour;
    void makePurple (juce::Rectangle<float> screen, float scale);
    struct Tiles
    {
        juce::Image grid, dither, scan;  // grey's LCD grid, the skipped parts' dither, purple's scanlines
        float scale = 0.0f;
        int skin = -1;
        bool night = false, sfc = false;
    } tiles;
    double landAt = -1.0;     // when the landing started (ms; -1 = none)

    Drag drag = Drag::none;
    int dragMarker = -1;
    int pendingKeep = -1;      // a click on "×" or "skip" brings the part back on mouse up (unless it drags)
    bool keptThisClick = false;  // the double-click that follows such a click does nothing more
    bool moved = false, inGesture = false;
    double spanFrom = 0.0, spanTo = 0.0;
    float scrollGrab = 0.0f;  // where on the thumb the mouse holds it
    std::set<int> selectedMarkers;
    uint32_t revisionSeen = 0;  // the marker selection is dropped when the chop changes elsewhere
    uint64_t shownSeen = 0;     // sync()'s digest when it last asked for a repaint
    std::vector<uint8_t> marksSeen;
    juce::Rectangle<int> needleSeen;  // (0.7.4) the needle's area when it was last drawn, and its place
    float needleSeenX = -1.0f;
    juce::Rectangle<int> needleArea() const;  // (0.7.4) each slice picked (or shown) then; the selection repaints its columns alone
    int shownSliceSeen = -1;
    std::vector<float> headsSeen;  // (0.7.0) the playheads' x then: a playhead moving repaints its strips, not the view
    float previewTickX (double frame) const;  // (0.7.1) the preview's tick on the scroll bar
public:
    std::vector<float> playheadXs() const;  // the playheads' x (the slices sounding, the preview and its tick)
private:
    bool recordMode = false;
    int shownSlice() const;
    bool marked (int slice) const;
public:
    juce::Rectangle<float> flagBoxForTests (const juce::String& text) const
    {
        for (const auto& f : flags())
            if (f.text == text && ! f.skip)
                return f.box;
        return {};
    }
    bool markedForTests (int slice) const { return marked (slice); }
    // (0.7.2) one slice's cell as the band draws it (the fx screen's chips too); picked: the slice on the record
    static void paintSliceCell (juce::Graphics&, juce::Rectangle<float> cell, juce::Colour, const juce::String& label, bool picked,
                                juce::Rectangle<float> visibleArea = {});
    // (레네, after 0.7.2: "123456789 까지만 아래에 나오는데 ... 나머지는 왜 안나오는거야?") the slices' numbers over their cells: all
    // where they fit, else every step-th (2, 4, 8, 16: the least at which each fits the room of that many cells round its
    // own), across its neighbours, never cut. cells[k] is slice k's (empty: none), numbered k + 1
    struct SliceCell
    {
        juce::Rectangle<float> box;
        juce::Colour colour;
        bool picked = false;
    };
    static int sliceLabelStep (const std::vector<SliceCell>&, juce::Rectangle<float> visibleArea);
    static juce::Font bandFontForTests();
    static void paintSliceLabels (juce::Graphics&, const std::vector<SliceCell>&, juce::Rectangle<float> visibleArea);
private:
    bool hintDone = false;      // the record was played or scratched: the hint has done its job (this window)
    float scratchX = 0.0f;      // the scratch's last mouse x

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformView)
};
