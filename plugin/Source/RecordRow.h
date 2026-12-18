// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The record row's own parts (0.5.0 step 6, plan 04 §09): on the FX screen the chop bar's room holds the record row
// (EditorRecord.cpp lays it out), and these are the two pieces no other row has:
//   Platter  the turntable at the row's left: a record in each skin's material that turns as the engine's platter
//            turns (a white line shows it: 33 1/3 rpm while it plays, slowing like a tape when it stops). Turned with
//            the mouse it scratches: the hand grabs the record where it is and moves it as far as the mouse goes
//            round (a whole turn = 1.8 s of the groove), so the needle never jumps. A right-click learns MIDI for it
//            or for its hold (the editor's menu).
//   Fader    the scratch fader under the fx pads: a slider, open at the left end (the turntable's side) and closed at
//            the right (0.6.3; the other way round with the settings' "reversed", the hamster style). A press jumps the
//            cap there (or takes it where it is held) and a drag moves it; a double-click opens it. It is the rec_fader
//            parameter (how open it is, 1 = open, in either style): the host records what it does.
//            While a scratch pattern plays (0.5.0 step 7) the cap shows the pattern's hand on the fader instead.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "Widgets.h"

namespace recui
{
// (0.6.2) the deck's turntable (the deck page round 2, deck_spec.md 1.3 - 6): the 368 x 338 zone at the deck's left,
// a direct-drive platter seen from above with its strobe rim and lamp, the slipmat, the record (a 12-inch at 33 1/3, a
// 7-inch at 45 with its adapter, a 10-inch shellac at 78) and the tonearm. The record turns as the engine's record
// does (the hand, the hold and the patterns too); the mat and the strobe dots turn with the motor, so while the record
// is held the mat ring around it keeps turning. The tonearm sits on the groove of the slice on the platter (or fixed
// at 35 %) and only glides when that slice or the setting changes: never with the playhead. It repaints only itself,
// at the display's rate while something moves (a VBlank attachment, stopped when idle); its still parts are a cached
// image. Turned with the mouse it scratches: the hand grabs the record where it is and moves it as far as the mouse
// goes round (a whole turn = 1.8 s of the groove), so the needle never jumps. A right-click learns MIDI for it or for
// its hold (the editor's menu).
// (0.7.1, 레네: the mouse scrub too quick and harsh) the mouse's hand on the record, shaped: a gentle curve from how
// fast the mouse goes round to how fast the record turns (about half for a small move, rounding off towards a cap
// under the engine's 4x), the speed rising to that cap over 0.35 s at the soonest (slowing down, at once: the hand stops
// the record), shift for fine moves (a quarter, half the cap). The scrub sensitivity (settings, this computer's)
// picks the gain and the cap. MIDI keeps its own (each binding's sensitivity)
struct ScrubFeel
{
    static constexpr double secondsPerTurn = 1.8;  // a turn of the record at 1x
    static constexpr double riseSeconds = 0.35;    // from still to the cap at the soonest
    static double gainOf (int level) { return level <= 0 ? 0.35 : (level >= 2 ? 0.7 : 0.5); }
    static double capOf (int level) { return level <= 0 ? 1.5 : (level >= 2 ? 3.0 : 2.0); }
    static int levelNow();          // the setting (0 low, 1 medium, 2 high)
    static void setLevel (int);

    int level = 1;
    double speed = 0.0;  // the hand's speed now, in x (1 = the record at its own speed)
    void reset() { speed = 0.0; }
    // the turns the mouse drew round the rim over dt seconds -> the turns the hand moves the record
    double move (double drawnTurns, double dt, bool fine)
    {
        if (! std::isfinite (drawnTurns))
            return 0.0;
        dt = juce::jlimit (0.001, 0.1, std::isfinite (dt) ? dt : 0.016);
        const double gain = gainOf (level) * (fine ? 0.25 : 1.0), cap = capOf (level) * (fine ? 0.5 : 1.0);
        const double drawn = drawnTurns / dt * secondsPerTurn;
        const double want = cap * std::tanh (gain * drawn / cap);
        const double rise = capOf (level) / riseSeconds * dt;
        if (want * speed < 0.0)
            speed = juce::jlimit (-rise, rise, want);  // turned back: from still, the other way
        else if (std::abs (want) > std::abs (speed))
            speed += juce::jlimit (-rise, rise, want - speed);
        else
            speed = want;
        return speed / secondsPerTurn * dt;
    }
};

class Platter final : public juce::Component
{
public:
    static constexpr int size = 38;  // (the old small platter's box; the deck's is 368 x 338)
    explicit Platter (FlipperProcessor&);
    ~Platter() override;
    void releasePress();

    // the editor's tick: reads the record and starts the frames when something moves
    void sync();
    double getTurns() const { return turns; }       // the record's turns shown (the engine's, in turns of an LP)
    juce::Point<float> centreForTests() const { return centre(); }
    juce::Rectangle<float> recordBounds() const;  // (0.7.2, #72) the record's well as drawn: the MIDI learn ring's circle
    bool isHolding() const { return holding; }      // the mouse has the record
    void showTurnsForTests (double t);              // pictures: this turn, every animation settled (sync() leaves it)
    std::function<void()> onTouched;                // the mouse took the record (the hint goes)
    void setLabel (const juce::String&);            // (kept for callers: the label is drawn from setDeck)
    void setLabelColour (juce::Colour);             // the slice on the platter's pad colour (its label's pip)
    // a short word over the platter for two seconds ("load a sample first", "cue set"): the key's answer
    void flashHint (const juce::String&);
    juce::String hintShown() const;                 // the word shown now ("" = none; tests)
    // the record follows the sample's record speed: 0 a 12-inch at 33 1/3, 1 a 7-inch at 45, 2 a 10-inch shellac at 78
    void setRecordKind (int);
    int getRecordKind() const { return kind; }
    // what the deck shows (the editor's tick): a sample on it, the slice on the platter (0-based), where that slice and
    // every 4th slice start in the record's grooves (0 = the outer edge = the range's start), the needle's setting
    void setDeck (bool hasSample, int slice, double cuePos, std::vector<float> gaps, int needleMode);
    // tests
    double getArmAngle() const { return armA; }
    double getArmLift() const { return lift; }
    bool isAnimating() const { return vblank != nullptr; }
    double getMatAngle() const { return platAng; }
    double getRecordAngle() const { return recAng; }
    void advanceForTests (double seconds);          // runs the frames that long (no display needed)
    void animateForTests (bool on) { animating = on; }  // animates as if it were on the screen (glides, size changes)

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void visibilityChanged() override;

    enum class PadMode : uint8_t { scratch, xyFx };
    void setPadMode (PadMode m);
    PadMode getPadMode() const { return padMode; }
    std::function<void()> onLearnMenu;

    // mouse travel along the rim for one turn of the record (0.5.2): a 30 cm record's rim at about 1 px a mm
    static constexpr double pixelsPerTurn = 900.0;

    struct Rec  // a record's sizes (deck_spec 1.3), lerped during a size change
    {
        float R, g0, g1, lab, hole, r0, r1, turn;
    };

private:
    void tick();                 // one frame
    void step (double dt);       // the animation, dt seconds on
    void startFrames();
    bool idle() const;
    Rec recNow() const;          // the record as drawn (lerped while it changes size)
    double armTarget() const;
    void startGlide (double seconds);
    juce::Point<float> centre() const;  // the record's middle as drawn (0.7.2: the drawing scaled from the well's top)
    bool shown() const { return animating || isShowing(); }
    bool animating = false;
    double clock = 0.0;  // seconds of frames run (the glides' and the size change's time)

    FlipperProcessor& proc;
    std::unique_ptr<juce::VBlankAttachment> vblank;
    // what it shows
    int kind = 0;
    bool hasSample = false;
    int slice = 0;
    double cuePos = 0.0;
    std::vector<float> gaps;
    int needleMode = 0;
    juce::Colour labelColour { 0x00000000 };
    juce::String hintText;
    double hintUntil = 0.0;  // ms
    // the animation
    double lastTime = 0.0, lastFrame = 0.0;
    double turns = 0.0;       // the engine's record (turns of an LP, as read)
    double recAng = 0.0, platAng = 0.0, flashAng = 0.0, tf = 0.0;
    double vMat = 0.0, vRec = 0.0;
    double recA = 0.0;
    int sizeFrom = 0;
    Rec sizeFromRec {};
    double sizeT0 = -1.0;     // the size change's start (s; < 0: none)
    double armA = 1.64, lift = 0.0;
    struct Glide
    {
        bool on = false;
        double from = 0.0, t0 = 0.0, dur = 0.45, l0 = 0.0;
    } glide;
    bool started = false;     // the first frame put everything where it belongs
    bool held = false, hand = false, holding = false, playing = false, lock = false, fixed = false, aimed = false;
    float lastAngle = 0.0f;
    ScrubFeel feel;          // (0.7.1) the mouse's hand, shaped
    juce::Time lastDrag;     // the last mouse event's time (the shaping's dt)

    // Dedicated 6-Macro Studio XY FX Pad (Flipper 2.0: DJ turntable/fader removed)
    PadMode padMode = PadMode::xyFx;
    int xyMacro = 0;         // 0 Dub Throw, 1 Stutter, 2 Lo-Fi, 3 Shimmer, 4 Acid, 5 Chip Dub
    bool xyFxDragging = false;
    bool localXyPress = false;  // true ONLY while a local mouse drag owns a momentary xy_active=1 press
    bool xyFxHold = false;
    bool xyFxSaved = false;
    float xyX = 0.5f, xyY = 0.72f;          // normalised cursor position inside XY OLED (0..1)
    float lastDragX = 0.0f;
    float scratchFader = 1.0f;
    float savedFader = 1.0f;
    bool faderTouched = false;
    int auditionBtn = -1;
    int hoverBtn = -1;
    double lastXyWriteMs = 0.0;
    uint64_t lastXyInvalidationRev = 0;
    std::vector<juce::Point<float>> xyTrail;
    std::vector<juce::String> activeXyGestures;

    juce::Rectangle<float> padRect() const;
    juce::Rectangle<float> modeTabRect (int idx) const;
    juce::Rectangle<float> macroBtnRect (int idx) const;
    juce::Rectangle<float> bottomBtnRect (int idx) const;
    juce::Rectangle<float> holdBtnRect() const;
    juce::Rectangle<float> resetBtnRect() const;
    bool canResetXy() const;
    bool currentXyDrag();
    void applyScratchFader (float openVal);
    void releaseScratchFader();
    void saveXyParamOnce (const char* id, bool insideDrag);
    void endActiveXyGestures();
    void applyXyFx (float nx, float ny, bool insideDrag);
    void releaseXyFx (bool forceReset = false);
    void releaseAudition();

    // the caches (deck_spec 8.1): the still parts, the labels per slice, the paths per skin and record
    struct Caches;
    std::unique_ptr<Caches> caches;
};

class Fader final : public juce::Component
{
public:
    static constexpr int capWidth = 13, capHeight = 26, trackHeight = 8;
    static constexpr int minWidth = 70, idealWidth = 130, height = 34;  // the cap and its drop inside
    Fader();
    ~Fader() override;

    void bind (juce::RangedAudioParameter*);  // rec_fader (0 closed .. 1 open)
    void setReversed (bool);                  // the "hamster" setting: open at the right end (0.6.3; normal: the left)
    bool isReversed() const { return reversed; }
    float getValue() const { return value; }
    // a scratch pattern's fader (0 closed .. 1 open), shown in place of the parameter while it plays; < 0: none
    void showPattern (float open);
    float getShown() const;  // where the cap is drawn (0 .. 1 along the track, from its left end)
    float placeOf (float open) const;  // (0.6.3) how open as a place along the track
    juce::Rectangle<float> trackArea() const;
    juce::Rectangle<float> capArea() const;
    float xOf (float v) const;
    float valueAt (float x) const;
    std::function<void()> onTouched;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    void set (float v);  // as part of the gesture that is going on
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    float value = 1.0f, grab = 0.0f, pattern = -1.0f;
    bool reversed = false, inGesture = false;
    widgets::WheelSteps wheel;
};
// The fx screen's slices (0.6.0, the design page's 5): a chip for each slice in its pad colour, under the thin
// waveform. A click puts that slice on the record (the needle and the cue at its start); the one on it is ringed
class Chips final : public juce::Component
{
public:
    std::function<int()> count;                       // how many slices
    std::function<juce::Colour (int)> colourOf;       // a slice's pad colour
    std::function<int()> current;                     // the slice on the record (-1: none)
    std::function<void (int)> onPick;
    juce::Rectangle<float> chipBounds (int slice) const;
    int chipAt (juce::Point<float>) const;
    void sync();  // repaints when the count or the one on the record changed
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    int shownCount = -1, shownCurrent = -2;
};

// "곡 따라 돌기" (0.6.0, the design page's 9: was "with DAW"): a lamp, the words and a line under them; a click flips it
class SyncLamp final : public juce::Component
{
public:
    SyncLamp() { setPaintingIsUnclipped (true); }  // (0.6.2: clean's card drop hangs 2 x 3 px past it)
    std::function<bool()> get;
    std::function<void (bool)> set;
    void setTexts (const juce::String& title, const juce::String& line);
    void sync();
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    static constexpr int height = 42;

private:
    juce::String title, line;
    int shown = -1;
};
// (0.6.3) a small pill key on the deck: the fader panel's cut (held while pressed), the gesture's "more ▾", the
// drawer's MIDI learn. lit: held, or its drawer open; family: its colour (fxslots::Family; -1 none)
class PillKey final : public juce::Component, public juce::SettableTooltipClient
{
public:
    PillKey();
    void releasePress();
    void enablementChanged() override;
    void visibilityChanged() override { if (! isVisible()) releasePress(); }
    void setText (const juce::String&);
    const juce::String& getText() const { return text; }
    void setLit (bool);
    bool isLit() const { return lit; }
    void setFamily (int f) { family = f; repaint(); }
    void setCaret (int c) { caret = c; repaint(); }  // (0.7.2) 1: ▾ after the words, 2: ▴
    void setVinylIcon (bool on) { vinylIcon = on; repaint(); }
    int getIdealWidth() const;
    std::function<void()> onClick;
    std::function<void (bool down)> onPress;
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::String text;
    bool lit = false, down = false, vinylIcon = false;
    int family = -1, caret = 0;
};
} // namespace recui
