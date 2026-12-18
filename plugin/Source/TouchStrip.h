// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The fx screen's two touch strips (0.6.3, in place of the stutter and LP · HP pads):
//   repeat   held, the sound repeats at the step under the finger: 1 bar at the left end … 1/64 at the right, seven
//            snapped steps; sliding while held changes it at once; let go, the sound goes on. A small key at its right
//            end switches the steps to triplets (1T … 1/64T)
//   filter   one strip: the centre open, to the left a low-pass closing, to the right a high-pass; let go, the centre
// Both are parameters (strip_*: held, the step or the place, the triplets) a host records and automates, and MIDI
// learns them by a right-click as everywhere else. The fx pads' "while held | latch" applies: latched, a strip stays
// where it was let go until it is tapped again. A note (C#1 … B1) drives them too: the strip shows where.
// No marker under the finger: where it is touched, the strip lights up and an effect spreads in the skin's own
// material, and when it is let go the light fades over half a second while the sound comes back at once:
//   clean    ink and paper: the pond's ink blooms from the finger and paper confetti pops out (the pond's own looks)
//   black    a red LED ladder: the segments light from the finger outwards and glow on after it
//   grey     the sage LCD: its pixels invert in rings that sweep out from the finger, an orange caret at the finger
//   purple   16-bit sparkle: pixel stars burst from the finger and the palette shimmers around it
// It repaints only itself (opaque: it draws the deck's background under it), at the display's rate while something
// moves, and not at all when still.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "PondCanvas.h"

class TouchStrip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Kind : uint8_t { repeat, filter };
    TouchStrip (FlipperProcessor&, Kind);
    ~TouchStrip() override;
    Kind getKind() const { return kind; }

    void setTitle (const juce::String& title, const juce::String& sub);  // "repeat" and a line under it (none: 0.7.2)
    const juce::String& subForTests() const { return sub; }
    void setLabels (const juce::StringArray& straight, const juce::StringArray& triplet);  // the words along the bar
    void setDeckOrigin (juce::Point<float> o) { deckOrigin = o; }  // the deck's corner in this strip (its background)
    void sync();  // the editor's tick: what the processor plays now; starts the frames when something moves

    // places (this strip's pixels)
    juce::Rectangle<float> barArea() const;
    float xOfStep (int step) const;   // the repeat strip: a step's middle
    int stepAt (float x) const;
    float xOfPos (float pos) const;   // the filter strip: a place -1 .. 1
    float posAt (float x) const;

    // the triplet key at the repeat strip's right end (a child; MIDI learns it apart)
    class TripletKey final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit TripletKey (TouchStrip& s) : strip (s) {}
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        bool isOn() const;
    private:
        TouchStrip& strip;
    };
    TripletKey& tripletKey() { return triplet; }

    // tests and pictures
    bool isLit() const { return light > 0.001f; }
    float getLight() const { return light; }
    bool isAnimating() const { return vblank != nullptr; }
    float shownPlace() const { return touchX; }  // 0 .. 1 along the bar
    bool shownHeld() const { return held; }
    void pressForTests (float place01);   // as if held there (the processor's state is left alone)
    void releaseForTests();
    void advanceForTests (double seconds);
    static constexpr double fadeSeconds = 0.5;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void visibilityChanged() override;
    void releasePress();

private:
    friend class TripletKey;
    void bindParams();
    void setFromMouse (float x);
    void show (bool heldNow, float place01, bool fromTouch);
    void startFrames();
    void frame();
    void step (double dt);
    void spark (float x01, bool press);  // a press (or a new step): the skin's effect bursts here
    void paintBody (juce::Graphics&);
    void paintEffect (juce::Graphics&, juce::Rectangle<float> bar);
    void paintWords (juce::Graphics&, juce::Rectangle<float> bar);
    juce::Colour hue() const;
    bool tripletOn() const;

    FlipperProcessor& proc;
    Kind kind;
    TripletKey triplet { *this };
    juce::String title, sub;
    juce::StringArray words, wordsT;
    juce::Point<float> deckOrigin;

    juce::RangedAudioParameter* holdParam = nullptr, * placeParam = nullptr, * tripParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> holdAtt, placeAtt, tripAtt;
    bool mouseHolds = false, ignoreDrag = false, inGesture = false;
    double lastHostWriteMs = 0.0;
    float lastSentPlace = -999.0f;

    // what it shows
    bool held = false;
    float touchX = 0.5f;   // 0..1 along the bar
    int stepShown = -1;
    float light = 0.0f;    // the glow, 1 while held, fading over fadeSeconds after
    double clock = 0.0, lastFrame = 0.0, sparkAt = -1.0, moveSparkAt = -1.0;
    std::unique_ptr<juce::VBlankAttachment> vblank;

    // the effects (fixed sizes: nothing is allocated per frame)
    static constexpr int maxSegs = 64, maxRings = 6, maxStars = 48;
    std::array<float, maxSegs> segLevel {};     // black: each LED's afterglow
    struct Ring { double t0 = -1.0; float x = 0.0f; };
    std::array<Ring, maxRings> rings {};        // grey: inverted rings sweeping out
    int ringNext = 0;
    struct Star { float x = 0, y = 0, vx = 0, vy = 0, life = 0, age = 0; int hueIndex = 0; };
    std::array<Star, maxStars> stars {};        // purple: pixel stars
    int starNext = 0;
    uint32_t rng = 0x2545f491u;
    float nextRand();
    // clean: the pond's ink and paper, laid out for the bar's size
    std::unique_ptr<pond::Look> ink, paper;
    float looksW = 0.0f, looksH = 0.0f;
    pond::Theme pondTheme() const;
};
