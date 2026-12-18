// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The 0.2.2 screen, 960 × 639 since 0.5.1 (645 before; the editor scales it 75–150 %), laid out as the design mock (SPEC §4)
// and, since 0.6.1, as the approved draft v2 of the sampler screen:
//   header      logo, undo / redo, the flip ‹ name ›, the screen switch sampler | fx (one segment of two cells), the
//               engine chip (its colour dot and name; the engine list opens from it, and from the plate at the bottom),
//               the pond, stop all, volume, help, settings, night (standalone: a tempo field before the pond)
//   top row     open, name and facts, one-shot | loop, original tempo (▾ suggestions); repitch | keep tempo, key, speed,
//               for drums, follow DAW tempo (repitch: a tempo to match, DAW tempo). It folds its words where a skin's
//               are wider (layoutTopRow)
//   chop        in the waveform box: auto | grid | lazy, slices / division / start, re-chop, magnet, dice, the count,
//               the detected key (0.6.1: the key of the range from S to E, at the bar's end)
//   drawer      the selected slices, one 38 px row: colour, slice N | all slices, start, end (0.5.0), pitch, reverse,
//               volume, fades, skip this slice (0.4.1: centred in the drawer, its two captions left of their controls)
//   play        pads | melody, pages (or scale and root), chop to MIDI (0.5.0: drag the chop out as a MIDI clip),
//               voices, pad plays
//   pads        16 big pads, 8 × 2 per page (0.6.1; pages for more slices), pad 1 bottom left; footer
// Every control sits on its row's bottom edge with its caption above it (the chop bar and the drawer: centred, their
// captions left of them); help mode ("?") underlines the captions
// and shows their tips. Controls come from Widgets.h; the waveform, the pads and the pond are their own components.
// A right-click on a knob, a switch, a key or a seg learns MIDI for it (0.5.0); the controls MIDI moves wear a badge.
// The FX tab (0.5.0, FxScreen.h) swaps the sample and sound rows for the effect rack and its detail row, the drawer
// for the fx pads' settings and the top row of pads for the fx pads; the chop bar's room holds the record row (0.5.0
// step 6, EditorRecord.cpp: the platter, play, stop, their times, with DAW, the scratch pattern (step 7), the fader and
// its curve) and the waveform is the record (its needle; a drag scratches). Play as scratch (0.5.0 step 7): a pad
// scratches its slice with the record row's pattern (a right-click on a pad: its own).
#pragma once

#include "ReportPanel.h"
#include "StallWatch.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <map>
#include "Controls.h"
#include "LevelMeter.h"
#include "EngineOptions.h"
#include "FxScreen.h"
#include "PadGrid.h"
#include "PluginProcessor.h"
#include "Pond.h"
#include "RecordRow.h"
#include "WinDrop.h"
#include "AboutCard.h"
#include "Settings.h"
#include "TouchStrip.h"
#include "UpdateCheck.h"
#include "DrumScreen.h"
#include "WaveformView.h"
#include "Widgets.h"
#include "StartChoices.h"

// A line or two of text the screen shows (the logo, row titles, the sample's name, the slice count, the footer):
// runs of text, each in its own font and colour role, left, right or centre aligned and centred vertically. A line too long
// for the box ends in "…" when ellipsis is on (the sample's name); otherwise it should fit (the layout check).
class TextBlock final : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Ink { ink, soft, led, logo, logoDot, footer, waveGuide };  // logo, footer: the skin's (black's bands, grey's palm rest)
    struct Run
    {
        juce::String text;
        juce::Font font;
        Ink ink = Ink::ink;
        bool operator== (const Run& o) const { return text == o.text && font == o.font && ink == o.ink; }
    };
    struct Line
    {
        std::vector<Run> runs;
        float height = 16.0f;  // the CSS line box
        bool operator== (const Line& o) const { return runs == o.runs && juce::exactlyEqual (height, o.height); }
    };

    TextBlock();
    void setLines (std::vector<Line>);  // repaints only when they change
    const std::vector<Line>& getLines() const { return lines; }
    void setRightAligned (bool);
    void setCentred (bool);  // each line centred in the box
    void setEllipsis (bool);
    // (0.7.2, #23) a cut line shortened the readable way: the first loses its middle ("dusty keys…90 bpm": the end
    // holds the tempo and the key), the others their last " · " parts whole before any "…"
    void setShortenSmartly (bool s) { smart = s; repaint(); }
    void useWaveTitle() { waveTitle = true; ++linesRevision; repaint(); }
    juce::String shownLine (int line) const;
    juce::String shownForTests (int line) const { return shownLine (line); }  // a line as it is drawn at the width now
    void setOffset (juce::Point<float>);  // the words drawn moved by this (grey's palm rest holds the footer lower)
    juce::Point<float> getOffset() const { return offset; }
    void setItalic (bool i) { italic = i; repaint(); }  // (0.6.3) slanted (the faces have no italic: a shear)
    void setOnDarkDeck (bool on)
    {
        if (darkDeck == on)
            return;
        darkDeck = on;
        repaint();
    }
    bool hasEllipsis() const { return ellipsis; }
    bool isCut() const;  // (0.7.1) a line too long for the box (drawn ending in "…")
    juce::String getTooltip() override;  // (0.7.1, 레네) cut: the lines whole (the sample's name and facts); else its own tip
    int getIdealWidth() const;   // the widest line
    int getIdealHeight() const;  // the lines' boxes
    std::function<void()> onClick;

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    std::vector<Line> lines;
    bool waveTitle = false;
    static constexpr float titleGap = 18.0f;
    bool right = false, centred = false, ellipsis = false, italic = false, smart = false, darkDeck = false;
    juce::Point<float> offset;
    uint64_t linesRevision = 0;   // setLines
    widgets::WidthMemo widthMemo;  // getIdealWidth, measured again when the lines change
};

// The waveform box's ring, drawn over the waveform body (whose bottom corners are rounded to the ring's inside).
class BoxFrame final : public juce::Component
{
public:
    BoxFrame() { setInterceptsMouseClicks (false, false); }
    void paint (juce::Graphics&) override;
};

// The MIDI marks (0.5.0): a small pill with its source ("CC 21", "C1") on each control MIDI moves, and the control
// being learned outlined, blinking. It lies over the screen, under the tips, and never takes the mouse.
class MidiBadges final : public juce::Component
{
public:
    struct Badge;
    const std::vector<Badge>& badgesForTests() const { return badges; }
    struct Badge
    {
        juce::Rectangle<int> control;  // the control's bounds (in this layer)
        juce::String text;
        int dial = 0;  // a knob: its dial's size (the badge sits under the dial); 0: at the control's top right
        bool bottom = false;  // at the control's bottom right instead (the die's chaos, under its roll's badge)
        bool learn = false;   // the one being learned ("MIDI", blinking)
        int shift = 0;        // (0.7.0) moved left this far so it does not cover the badge of the control after it
        bool operator== (const Badge&) const = default;
    };
    MidiBadges() { setInterceptsMouseClicks (false, false); }
    void set (std::vector<Badge>, juce::Rectangle<int> learning, bool blinkOn);  // repaints only what changed
    // (0.7.2, #72) the blinking ring's shape: around this box (in this layer), its corner (< 0: a circle: a knob's
    // dial, the record); unset: the learning control's box with a key's corner
    void setRing (juce::Rectangle<float> box, float corner);
    std::pair<juce::Rectangle<float>, float> ringForTests() const { return { ringBox, ringCorner }; }
    const std::vector<Badge>& getBadges() const { return badges; }
    juce::Rectangle<int> getLearning() const { return learning; }
    static juce::Rectangle<float> boxFor (const Badge&);  // where a badge is drawn
    static juce::Font font();
    void paint (juce::Graphics&) override;

private:
    std::vector<Badge> badges;
    juce::Rectangle<int> learning;
    juce::Rectangle<float> ringBox;
    float ringCorner = 0.0f;
    bool blink = false;
};

// (0.6.3) the update notice's dot by the logo and its card (or, for an important one, a band across the top once):
// EditorUpdate.cpp
class UpdateDot final : public juce::Component, public juce::SettableTooltipClient
{
public:
    UpdateDot();
    std::function<void()> onClick;
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
};

class UpdatePanel final : public juce::Component
{
public:
    UpdatePanel();
    void setNotice (const flipperplug::update::Notice&, bool asBand);
    bool isBand() const { return band; }
    juce::String headline() const;  // "a new version 0.7.0 is out", in the window's words
    juce::String notes() const;     // the notes in the window's language (the other one when it has none)
    widgets::Key getKey, quietKey, closeKey;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    flipperplug::update::Notice notice;
    bool band = false;
};

class TakePanel;
class FlipperView final : public juce::Component,
                          public juce::FileDragAndDropTarget,
                          private juce::ChangeListener,
                          private juce::Timer
{
public:
    static constexpr int width = 960, height = 639;  // (0.5.1: 645 before the header lost 6 px)

    explicit FlipperView (FlipperProcessor&);
    ~FlipperView() override;
    void setWindowActive (bool);
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;

    void selectSlice (int slice, juce::ModifierKeys = {});  // shift: a range from the last pick; cmd (ctrl): add or take out one
    void setNight (bool night);
    void setKorean (bool korean);
    // the skin this window wears: the engine's (black, grey, purple), or 버터 when the settings say "always butter"
    // (per computer). The theme is global, so each window puts its own skin on before it paints or lays out.
    theme::Skin wantedSkin() const;
    bool wantedSfc() const;
    static int skinSetting();          // -1 follows the engine, 0..5 always clean, m60, 1200, spc, sfc, e16+
    static void setSkinSetting (int);
    static bool sfcSetting();          // when following engine (spc), use Japan Super Famicom 4-color palette
    static void setSfcSetting (bool);
    theme::Skin getSkin() const { return skin; }
    void wearSkin();  // the theme in this window's skin, night, and sfc variant
    void setPadsPerPage (int);
    void setHelp (bool);  // the "?" key: captions underlined, tips on hover, how-to lines (not saved)
    bool isHelp() const { return help; }
    void showChopTab (int tab);  // 0 auto, 1 grid, 2 lazy
    void refresh();  // one UI tick (the snapshot tool calls it directly)
    std::function<void (float)> onScaleChange;

    // the rows (the layout check: every control lies inside one of them); the FX screen's (0.5.0)
    static std::vector<juce::Rectangle<int>> rowBands();
    static std::vector<juce::Rectangle<int>> fxRowBands();
    static juce::Rectangle<int> deckBounds();  // the fx screen's deck (0.6.0)

    // the FX screen (0.5.0): the tab, the picked slot (its detail row shows), the tiles, the fx pads
    void setFxView (bool);
    bool isFxView() const { return fxView; }
    void pickFxSlot (int slot);
    int getFxSlotShown() const { return fxSlotShown; }
    static juce::Rectangle<int> tileBounds (int slot);  // a place in the rack row (the slot's own in the default order)
    static juce::Rectangle<int> tileBoundsIn (juce::Rectangle<int> row, int slot);  // (0.7.2, #73) the same in another row's width
    juce::Rectangle<int> tilePlace (int slot) const;    // where a slot's tile is in the rack's order (0.6.0)
    RackTile& tileForTests (int slot) { return *tiles[(size_t) juce::jlimit (0, fxui::numSlots - 1, slot)]; }
    FxPads& fxPadsForTests() { return fxPads; }
    PadGrid& padsForTests() { return pads; }
    static std::function<void (juce::Graphics&)> paintSpy;  // tests: each paint's clip (0.5.2, the drag hitches)
    static bool directBackgroundForTests;  // tests: the window's background painted as it was (no cache), to compare
    Pond& pondForTests() { return pond; }
    WaveformView& waveformForTests() { return waveform; }
    recui::Chips& chipsForTests() { return chips; }
    std::vector<juce::Component*> fxDetailControls (int slot) const;  // the detail row's controls of a slot
    widgets::Field& fxNotesForTests() { return fxNotesField; }
    widgets::Toggle& fxListenForTests() { return fxListenToggle; }
    // the record row (0.5.0 step 6)
    recui::Platter& platterForTests() { return platter; }
    recui::Fader& faderForTests() { return fader; }
    // scratch patterns (0.5.0 step 7): the record row's picker, its list, a pad's own (scratch mode: right-click)
    widgets::Field& patternFieldForTests() { return recPatternField; }
    void showPatternMenu();
    void showPadPatternMenu (int slice);
    static juce::String patternTip (int shape);  // a pattern's line in the window's words

    // for the snapshot tool and the layout check
    enum class Tip { kind, tempo, mode, engine, target, chop, edit, skip, playAs, pages, voices, padPlays, drums, root };
    void showTip (Tip);
    void openEngineList();
    // the menus (settings, tempo suggestions, scale, flips); with menuParentForTests set, a menu window opens
    // inside that component instead of on the desktop (offscreen pictures, the menu check)
    // keyHand: the key menu's "set by hand" list alone, over the chip (a submenu opens on hover: pictures and checks);
    // pattern: the record row's patterns and lengths; padPattern: the selected pad's own pattern (scratch mode)
    enum class Menu { tempo, settings, scale, flips, chopMidi, key, keyHand, pattern, padPattern };
    void openMenu (Menu);
    // (0.7.0 sweep) the current flip's place in the folder's list (-1: not there), also when the two spell its path
    // differently (composed or not, as an older project holds it): the menu's tick and ‹ ›
    static int flipIndex (const std::vector<juce::File>& all, const juce::File& cur);
    juce::Component* menuParentForTests = nullptr;
    // (0.7.1) set: a menu is handed here instead of opening (its items read, an item picked through done)
    std::function<void (juce::PopupMenu&, std::function<void (int)>)> menuCaptureForTests;
    SettingsPanel* settingsForTests() const { return settingsPanel.get(); }  // the settings window, when open
    BlackOptions& blackOptionsForTests() { return blackOptions; }
    GreyOptions& greyOptionsForTests() { return greyOptions; }
    PurpleOptions& purpleOptionsForTests() { return purpleOptions; }
    CyanOptions& cyanOptionsForTests() { return cyanOptions; }
    void closeSettings();
    widgets::TipLayer& tipLayerForTests() { return tips; }
    widgets::Dropdown& engineForTests() { return engine; }
    juce::Component& plateForTests() { return plateKey; }
    struct PlateInks
    {
        juce::Colour words, line, dots;     // an outlined plate's (clean's, black's) print, outline, middle dots
        juce::Colour fill, onFill, onFillDots;  // a filled plate's (grey's, purple's)
    };
    PlateInks plateInks() const;  // the kept skin's inks for whichever engine's plate
    widgets::Tab& samplerTabForTests() { return soundTab; }
    widgets::Tab& fxTabForTests() { return fxTab; }
    widgets::Tab& drumTabForTests() { return drumTab; }
    StartChoices& startChoicesForTests() { return startChoices; }
    // save (as a new flip) / rename (an alert window; the flips menu opens it); then: after a save that worked
    void flipNameDialog (bool rename, std::function<void()> then = {});
    void openFlipAskingForTests (const juce::File& f) { openFlipAsking (f); }
    void showFlipErrorForTests (const juce::String& e) { showFlipError (e); }
    void newFlipAsking();  // (0.6.4) "new flip": asks save | discard | cancel when what is on screen is not saved
    void showTakePanel();  // (0.6.4) the record key's panel
    juce::CallOutBox* takeBoxForTests() const { return takeBox.get(); }
    flipperplug::Recorder::Setup& takeSetupForTests() { return takeSetup; }
    void loadTakeAsking (const juce::File&, int cell);  // a take that ended: the new sample (save | discard | cancel first, as new flip), or cell >= 0
    juce::String chopMidiGridHint() const;  // (0.6.4) repitch: the DAW tempo chop to MIDI lands on the grid at ("" none)
    // MIDI learn (0.5.0): the control on the screen each target is (nullptr: none; the rack's are on the FX screen), the
    // right-click menu for one, and the badges. The die is two: its roll (a key) and its chaos (a knob); its menu
    // learns either
    juce::Component* controlOf (flipperplug::midi::Target) const;
    flipperplug::midi::Target targetOf (const juce::Component*) const;  // the control or one of its parents (the first)
    std::vector<flipperplug::midi::Target> targetsOf (const juce::Component*) const;  // every target it is
    void showLearnMenu (flipperplug::midi::Target);  // every target of its control, a section each
    // the dice chop (0.5.0): the die tumbles, then the chop lands and a light sweeps the pads (animation off: at once)
    void rollDie();
    widgets::Dice& diceForTests() { return diceKey; }
    widgets::Key& undoKeyForTests() { return undoKey; }
    // (0.7.1) the footer's band (black's, grey's drawn ones; else the row), where a footer part's words are centred,
    // where the footer starts
    juce::Rectangle<float> footerBandForTests() const;
    float footerWordsCentreForTests (const juce::Component&) const;
    int footerTopForTests() const { return footerRow.getY(); }
    TextBlock& footerTextForTests() { return footerText; }
    TextBlock& handleTextForTests() { return handleText; }
    TextBlock& midiTextForTests() { return midiText; }
    widgets::Key& stereoKeyForTests() { return stereoKey; }
    widgets::StepperValue& rootValueForTests() { return rootValue; }
    void showChopTabForTests (int t) { showChopTab (t); }
    int chopFoldForTests() const { return chopFold; }
    juce::Rectangle<int> chopBarForTests() const { return chopBar; }
    // (0.7.2, #15) the words that stay the same in every skin and width
    bool drawerUnitsForTests() const { return drawerUnits; }
    juce::StringArray fixedWordsForTests() const
    {
        return { modeSeg.getLabels().joinIntoString (" | "), editSeg.getLabels()[1], editCap.isVisible() ? "apply to shown" : "", juce::String (sampleName.getWidth()) };
    }
    // (0.7.1) what a MIDI move of the screen's own controls changed: the stereo view, the chop method showing, the page
    // (0.7.1) a right-click on c at a point of its own (the learn menu it opens, as a mouse's)
    void rightClickForTests (juce::Component& c, juce::Point<float> at)
    {
        const auto now = juce::Time::getCurrentTime();
        const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys (juce::ModifierKeys::popupMenuClickModifier),
                                  0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, at, now, 1, false);
        learnClicks.mouseDown (e);
    }
    juce::String screenStateForTests() const { return juce::String ((int) stereoView) + "|" + juce::String (chopTab) + "|" + juce::String (pads.getPage()); }
    widgets::Dropdown& channelKeyForTests() { return channelKey; }
    void pickChannels (int mode);  // (0.7.1) as the channel menu's pick
    // (0.7.1, 레네) the bug report: its window opened over the screen, with these facts (empty: this flipper's now)
    void openReport (const juce::String& facts = {});
    ReportPanel* reportForTests() const { return reportPanel.get(); }
    ReportLink& reportLinkForTests() { return reportLink; }
    void askAboutCrash();  // the past session's question, when there is one to ask (the view's start)
    TextBlock& sampleNameForTests() { return sampleName; }
    juce::TooltipWindow& iconTipsForTests() { return iconTips; }  // (0.7.1)
    juce::TooltipWindow& wordTipsForTests() { return tooltips; }
    std::pair<int, int> tipDelaysForTests() const { return { iconTips.ms, tooltips.ms }; }
    // chop to MIDI (0.5.0): dragged out, the key writes the chop's .mid into a folder of its own and hands it to the
    // operating system's file drag (onto a DAW track); a click opens a menu that says so and offers to save the file
    // where the person picks. The tests and pictures: the key, its menu, the drag's file (instead of a real drag)
    void dragChopMidi();
    void showChopMidiMenu();
    juce::PopupMenu chopMidiMenu() const;     // the click's menu: the tip as its heading, then "save as a MIDI file..." (1)
    void saveChosenChopMidi (const juce::File& chosen, const juce::MemoryBlock& clip);
    bool saveChopMidiTo (const juce::File&);  // the fallback's file, once picked; false: not written (an alert says so)
    static juce::File chopMidiDragFolder();   // <temp>/flipper chop to MIDI (a folder per drag inside it)
    widgets::ClipKey& chopMidiForTests() { return chopMidiKey; }
    std::function<void (const juce::File&)> externalDragForTests;  // set: called with the file instead of the drag
    // key detection (0.5.0): the chip shows the range's key ("Fm", "Fm → D#m" with the key knob turned, the cents
    // small: "−22 c"; "…" while it is found, "—" with none); a click opens its menu: the three candidates (the best
    // marked, the key in use ticked), set by hand (12 tonics, major and minor), detect again
    struct KeyShown
    {
        juce::String line, value, cents;
        bool soft = false;  // "…" or "—"
    };
    KeyShown keyShown() const;        // what the chip shows now
    void showKeyMenu (bool handOnly = false);
    juce::PopupMenu keyMenu() const;      // a candidate: 1 + key; set by hand: keyMenuHand + key; detect again: keyMenuAgain
    juce::PopupMenu keyHandMenu() const;  // its "set by hand" list: major, then minor in a column of its own
    void pickFromKeyMenu (int id);    // (key: tonic + 12 for minor)
    static constexpr int keyMenuHand = 100, keyMenuAgain = 200;
    widgets::KeyChip& keyChipForTests() { return keyChip; }
    MidiBadges& badgesForTests() { return badges; }
    int drawerFoldsForTests() const { return drawerFolds; }
    void openFlipAsking (const juce::File&);  // asks first when what is on screen is not saved

    WaveformView waveform;
    PadGrid pads;
    Pond pond;


private:
    void releaseMouseHolds();
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    int blackFilterStep() const
    {
        const auto* v = proc.apvts.getRawParameterValue ("black_filter_step");
        return v != nullptr && v->load() >= 0.5f ? 1 : 0;
    }
    void timerCallback() override
    {
        if (stallWatch != nullptr)
            stallWatch->beat();  // (0.7.1) a gap since the last tick over 50 ms: written as a stall
        const flipperplug::StallWatch::Scope stall (stallWatch.get(), "the window's tick");
        followWindow();
        refresh();
        // (0.7.0 sweep) as JUCE's own call-out boxes: the take panel closes when the app goes to the background (the
        // Mac only: on Windows a host that runs plug-ins in a process of their own is never the foreground one)
       #if JUCE_MAC
        if (takeBox != nullptr && takeBox->isVisible() && ! juce::Process::isForegroundProcess())
            takeBox->dismiss();
       #endif
    }
    // a right-click anywhere on the screen: on a control MIDI can move, the learn menu
    struct LearnClicks final : public juce::MouseListener
    {
        explicit LearnClicks (FlipperView& v) : view (v) {}
        void mouseDown (const juce::MouseEvent&) override;
        FlipperView& view;
    };
    LearnClicks learnClicks { *this };
    void showLearnMenuFor (flipperplug::midi::Target, juce::Component&);
    std::unique_ptr<flipperplug::StallWatch> stallWatch;  // (0.7.1) the message thread's stalls, in the event log
public:
    bool uiTimerRunningForTests() const { return isTimerRunning(); }
    flipperplug::StallWatch* stallWatchForTests() { return stallWatch.get(); }
private:
    std::vector<std::pair<juce::Component*, flipperplug::midi::Target>> learnables;
    void updateBadges();
    bool handleMidiCommand (flipperplug::midi::Target, int op, float value);  // the screen's own actions MIDI presses
    void addMidiSettings (SettingsPanel&);
    juce::String midiSettingsKey() const;  // what the MIDI rows show: built again when it changes
    juce::String settingsBuiltFor;
    bool settingsRebuildPending = false;
    // the menus are windows of their own: when the plugin window moves (by the host's title bar, which a menu never
    // sees), an open menu would stay behind, so it closes
    void followWindow();
    juce::Point<int> lastScreenPos;
    bool screenPosKnown = false;
    void relabel();
    void layoutHeader();
    void layoutSampleName();
    void layoutTopRow();  // (0.6.1) the sample and the sound in one row
    void layoutChopBar();
    bool layoutChopBarOnce();  // (0.6.1) false: the count does not fit
    void layoutDrawer();
    void layoutPlayRow();
    void layoutFx();        // the FX screen's rows (and the sound screen's hidden, or the other way round)
    void bindFx();
    void relabelFx();
    void updateFx();        // the tiles' values and looks, the fx pads, the drawer's words
    void paintFx (juce::Graphics&);
    void bindRecord();      // the record row (0.5.0 step 6, EditorRecord.cpp)
    void relabelRecord();
    void layoutRecord();
    void updateRecord();
    void updatePatternField();
    juce::String layoutKey() const;  // what the layout depends on: laid out again when it changes
    void repaintWhenChanged (juce::Component&, uint64_t shows);  // shows: a digest of what the control shows
    void updateTexts();
    void updateEnablement();
    void updateColours();
    void feedPond();

    uint64_t lastDisplayFrame = 0;
    void feedMeter();  // (0.6.1) the header's meter: what left the plugin since the last tick
    void showMenu (juce::PopupMenu&, juce::PopupMenu::Options, std::function<void (int)> done);  // drawn by our look
public:
    static juce::PopupMenu::Options menuAtMouse (juce::Component&);  // (0.6.3) at the click, in the component's scale
private:
    bool saveChopMidiTo (const juce::File&, const juce::MemoryBlock&);
    void showTempoMenu();
    void showSettingsMenu();  // the settings window (0.2.6: no longer a menu)
    std::unique_ptr<SettingsPanel> settingsPanel;
    // (0.7.0 sweep) the take panel's box (its panel holds the processor and a timer: gone with the window) and what
    // the panel was last set to in this window
    std::unique_ptr<TakePanel> takePanel;
    std::unique_ptr<juce::CallOutBox> takeBox;
    void closeTakePanel();
    flipperplug::Recorder::Setup takeSetup;
    void showScaleMenu();
    void showFlipMenu();
    void stepFlip (int delta);  // ‹ › the previous / next flip in the folder
    void chooseFlip();
    void showFlipError (const juce::String&);
    void chooseFile();
    void setParamWithGesture (const juce::String& id, float realValue);
    void applyTargetTempo (const juce::String& typed);
    void applyTypedTempo (const juce::String& typed);
    void bindSound();
    void bindChop();
    void bindDrawer();
    void bindPlay();
    juce::String sampleMessage() const;
    juce::String sliceCountText() const;
    bool countShort = false;  // (0.6.3) the chop bar's last fold: the count's number alone
    juce::String editLabel() const;
    juce::Colour colourOf (int slice) const;
    bool keysMode() const { return proc.isKeysMode(); }
    bool tempoKnown() const;
    bool selectionHoldsEverySlice() const;  // skipping it would leave nothing to play
    widgets::Caption& captionFor (Tip);

    FlipperProcessor& proc;
    FlipperLook look;
    bool night = false, dropping = false, help = false;
    theme::Skin skin = theme::Skin::clean;
    bool sfc = false;
    void skinChanged (bool land);  // words, widths, colours and the screen again in the new skin
    // (0.7.0, 레네: a click froze the screen a moment) the window's background (the skin's paper, its sheen and the
    // clean skin's dot grid: some 700 dots under the pads alone) is drawn once into an image at the screen's pixels and
    // copied from it for each repaint; drawn again when the size, the skin, the night or the screen's scale changes
    juce::Image backgroundCache;
    uint64_t backgroundKey = 0;
    void paintBackgroundCached (juce::Graphics&);
    void paintSkinParts (juce::Graphics&, bool top, bool bottom);  // the skin's bands (0.7.2: the header's, the footer's)
    std::shared_ptr<const flipperplug::SampleData> shown;
    uint32_t revisionSeen = 0, playedSeen = 0;
    juce::String keyChipSeen;  // what the key chip was last worked out from (the answer, the key knob, the language)
    std::vector<int> selectionSeen;
    int pageSeen = -1;
    int plateEngine = -1;  // the engine whose words the plate last showed
    juce::String laidOut;  // layoutKey() of the last layout
    uint64_t wholeShownFor = 0;  // changeListenerCallback: what the last whole-window repaint showed (0.5.2)
    // a drawer knob's gesture: each picked slice's settings when it began, and the shown slice's, so a drag moves
    // every picked slice by the same amount from where it was (레네, 2026-10-15: as a popular groove box does)
    std::vector<std::pair<int, flipperplug::SliceSettings>> editStart;
    flipperplug::SliceSettings editShown;
    std::vector<std::pair<int, double>> trimFrom;  // start and end: each picked slice's ms when the gesture began
    double trimShown = 0.0;
    int drawerFolds = 0;  // what the drawer folded to fit (layoutDrawer)
    std::map<const juce::Component*, uint64_t> shownSeen;  // repaintWhenChanged
    std::unique_ptr<juce::FileChooser> chooser;
    // (0.7.1, 레네) an icon key's tip sooner (400 ms); words' tips as before (700 ms). Each window shows only its own;
    // both say why an off control is off (0.7.1 sweep)
    struct Tips final : FlipperTooltips
    {
        Tips (juce::Component* parent, int delay, bool icons) : FlipperTooltips (parent, delay), ms (delay), forIcons (icons) {}
        juce::String getTipFor (juce::Component& c) override
        {
            // (0.7.1, 레네: a tip drew over the open channels' list) none while a list or a menu is open
            if (widgets::Dropdown::anyListShowing() || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
                return {};
            // (0.7.1: a component marked "iconTip", the pads' reverse mark, takes the icons' window too)
            const bool icon = widgets::isIconOnly (c) || (bool) c.getProperties().getWithDefault ("iconTip", false);
            return icon == forIcons ? FlipperTooltips::getTipFor (c) : juce::String();
        }
        const int ms;
        const bool forIcons;
    };
    Tips tooltips { this, 700, false }, iconTips { this, 400, true };

    // pad colours, worked out again when the chop, the sample or the colour setting changes
    std::array<juce::Colour, FlipperProcessor::maxSlices> colours {};
    uint32_t coloursRevision = 0;
    const void* coloursSample = nullptr;
    int coloursMode = -1;
    theme::Skin coloursSkin = theme::Skin::clean;
    bool coloursValid = false;
    // the pond: note-ons per slice seen so far
    std::array<uint32_t, FlipperProcessor::maxSlices> hitsSeen {};
    std::array<uint32_t, flipperplug::DrumKit::numCells> drumHitsSeen {};

    // header
    TextBlock logo;
    widgets::Key undoKey, redoKey, panicKey, helpKey, gearKey, nightKey;
    widgets::Field presetField, standaloneTempo;
    widgets::Tab soundTab, fxTab, drumTab;  // (drum: the third screen)
    widgets::VolumeMeter volumeMeter;  // (0.6.1) the volume as a meter and slider, in place of the knob

    // row 1: the sample
    TextBlock sampleName;
    widgets::Key folderKey, samplePrevKey, sampleNextKey;
    widgets::Key recordKey;  // (0.6.4) record a take (TakePanel)
    widgets::Key previewKey;  // (0.7.1, 레네) held: the whole sample as it is
    widgets::Caption kindCap, tempoCap;
    widgets::Seg loopSeg;
    widgets::Field tempoField;
    double scrubBpm = 0.0;
    bool scrubbingTempo = false;
    widgets::KeyChip keyChip;  // the range's key (0.5.0)

    // row 2: the sound
    widgets::Caption modeCap, engineCap, targetCap, drumsCap;
    widgets::Seg modeSeg;
    widgets::Dropdown engine;
    BlackOptions blackOptions;  // under black in the engine list
    GreyOptions greyOptions;    // under grey
    PurpleOptions purpleOptions;  // under purple
    CyanOptions cyanOptions;      // under e16 (ES5505/ES5506)
    widgets::Knob keyKnob, speedKnob, grainPosition, grainSize, grainDensity, grainRate, grainDepth;
    widgets::Toggle drumsToggle, syncToggle;
    widgets::Key dawTempoKey;
    // (0.6.1) the tempo the sample lands on ("→ 67.5 BPM"): the knobs' tooltip (it was their under-line)
    std::function<juce::String()> landsOn;
    // the top row's folds (layoutTopRow): follow DAW tempo and for drums in short words, measured on these (never shown)
    widgets::Toggle syncFull, syncShort, syncTiny, drumsFull, drumsShort;  // (0.6.4 syncTiny: "DAW")
    widgets::Knob keyFull, keyFolded;
    widgets::Seg modeFull, modeShort;  // (0.6.4) the mode's words, measured: "keep tempo" or "tempo" (never shown)
    int topFolds = 0;
    // (0.6.1) the plate at the bottom ("BLACK · 12-BIT SAMPLING · 26.04 kHz"): a click opens the engine list
    struct PlateKey final : public juce::Component, public juce::SettableTooltipClient
    {
        PlateKey() { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (onClick && getLocalBounds().contains (e.getPosition()) && ! e.mods.isPopupMenu())
                onClick();
        }
        std::function<void()> onClick;
    };
    PlateKey plateKey;
    juce::Rectangle<float> plateBounds() const;  // where the skin's plate is drawn (empty: none)
public:
    juce::String plateTextForTests() const;  // the plate's words (the sounding engine's, in the skin's plate)
    int soundingEngine() const;               // sample_engine: 0 clean, 1 grey, 2 black, 3 purple
    juce::String plateText() const;
    float plateStripTop() const;
    void paintPlate (juce::Graphics&);  // the window's bottom strip every skin's plate sits in
private:
    float plateRight() const;

    // the waveform box: chop bar and body
    BoxFrame boxFrame;
    widgets::Caption chopCap, countCap;
    widgets::Seg chopSeg;
    widgets::Dropdown gridModeKey, divisionKey, splitKey, lazyModeKey;
    TextBlock lazyGuide;
    juce::String lazyShortcuts (bool detailed) const;
    bool gridHasTempo = false;
    int chopTab = 0;  // the method showing: the chop's own, unless another was clicked
    widgets::Knob slicesKnob;
    widgets::Key lazyKey, lazyHelpKey, reChopKey;
    class MelodyEnvelopePanel;
    std::unique_ptr<MelodyEnvelopePanel> melodyEnvelopePanel;
    widgets::Key melodyEnvelopeKey;
    widgets::Key magnetToggle;  // (0.6.4, 레네: a key as its neighbours, lit while on; after the slice count)
    // (0.7.1, 레네) the stereo view ("oo": the stored left and right as two lanes) and which channels are heard
    // (stereo, left, right, mid, side: a list as the engine's, each with what it does)
    widgets::Key stereoKey;
    widgets::Dropdown channelKey;
    bool stereoView = false, countHidden = false, stereoFolded = false;
    bool drawerUnits = true;  // (0.7.2, #41) the start and end captions say "(samples)": the drawer has room for it
    int chopFold = 2;  // (0.7.2) the chop bar's fold step reached (layoutChopBar)
    void labelChopBar();               // (0.7.2) its words in the language now (the chop bar's folds: layoutChopBar)

public:
    void chooseFlipperFolder();                  // (after 0.7.3) the settings' flipper folder: a chooser, then setFlipperFolder
    void setFlipperFolder (const juce::File&);   // the setting at once; the old folder's files moved if the card says so
private:
    juce::Rectangle<int> colourDotArea() const;  // (0.7.4) what the dot's repaint covers
    int chopGap = 10;  // (0.7.1) the chop bar's gaps (7 where it is full)
    std::shared_ptr<const flipperplug::SampleData> shownStored;  // the stored sample the waveform shows (heard otherwise: no new zoom)
    void setChannelItems();
    int channelKeyWidth() const;
    void syncChannels();
    widgets::Dice diceKey;  // the die (0.5.0)
    widgets::Key truncateKey;  // (0.6.1) the sample cut to S..E (one undo step)
    TextBlock countText;

    // drawer: the selected slices
    widgets::Caption editCap, skipCap;
    widgets::Seg editSeg;
    widgets::SampleField startKnob, endKnob;  // (0.6.4) whole frames of the sample, MPC style (were ms knobs)
    widgets::Knob pitchKnob, levelKnob, sliceFilterKnob, attackKnob, releaseKnob;
    widgets::Toggle reverseToggle, skipToggle;
    // the drawer's folds (layoutDrawer): what the row takes with and without them, measured on these (never shown)
    widgets::Knob pitchFull, pitchFolded;
    widgets::Seg editFull, editShort;
    juce::Component switchSlot;  // the third fold: reverse over skip, in this room (never shown)
    void applyDrawerFolds();

    // row 3: play
    widgets::Caption playAsCap, pagesCap, scaleCap, rootCap, voicesCap, padPlaysCap, gainCap;
    widgets::Seg playAsSeg, pagesSeg, voicesSeg, padPlaysSeg;
    // (0.6.1) the sample's gain and normalize, in the play row's right group
    widgets::Knob gainKnob;
    widgets::Key normalizeKey;
    widgets::Dropdown scaleDropdown;
    widgets::StepperValue rootValue { widgets::StepperValue::Style::dragField };
    widgets::Knob glideKnob;          // (Flipper 2.0) melody mode portamento glide (0..500 ms)
    widgets::ClipKey chopMidiKey;  // chop to MIDI (0.5.0; a "soon" slot before)

    // footer: bottom-left dot-matrix tripper logo (main screen only; @arcadiatripper stays in settings AboutCard);
    // bottom-right stays the bug report link, with engine plate / MIDI range to its left.
    struct TripperFooterLogo final : public juce::Component
    {
        static constexpr float logoHeight = 17.0f;
        juce::Point<float> offset;
        bool darkDeck = false;
        TripperFooterLogo() { setInterceptsMouseClicks (false, false); }
        void setOnDarkDeck (bool on)
        {
            if (darkDeck == on)
                return;
            darkDeck = on;
            repaint();
        }
        void paint (juce::Graphics& g) override
        {
            const float w = tripperlogo::widthFor (logoHeight);
            const float y = ((float) getHeight() - logoHeight) * 0.5f + offset.y;
            const auto col = darkDeck ? juce::Colour (0xffe2e8f5).withAlpha (0.86f)
                                      : theme::ink.withAlpha (theme::isDark() ? 0.80f : 0.76f);
            tripperlogo::draw (g, { offset.x, y, w, logoHeight }, col);
        }
    };
    TripperFooterLogo footerLogo;
    TextBlock footerText, midiText, handleText;
    ReportLink reportLink;                     // (0.7.1, 레네) the footer's bottom right
    std::unique_ptr<ReportPanel> reportPanel;  // the bug report's window, while open
    std::unique_ptr<juce::FileChooser> folderChooser;
    int footerRight = 0;  // (0.7.1) the footer's right part starts here (layout)

    // the FX screen (0.5.0)
    bool fxView = false;  // the screen picked (the header's tabs, the processor's)
    // (0.7.1, 레네) the screen laid out: the fx screen only while nothing covers it (the drum screen, an empty
    // flipper's two choices); covered, the sound screen's, whose bottom is the footer alone (the fx deck's keys under
    // the cover showed and took clicks)
    bool fxLaid = false;
    void syncLaidScreen();
    int fxSlotShown = 0;
    std::array<std::unique_ptr<RackTile>, fxui::numSlots> tiles;
    TextBlock fxTitle;
    struct FxItem
    {
        int slot;
        flipperplug::midi::Target target;
        std::unique_ptr<juce::Component> control;  // a Knob, Seg or Toggle bound to the target's parameter
    };
    std::vector<FxItem> fxItems;
    widgets::Seg limitSeg;  // (0.6.1) the master's row: the safety limiter's mode (protect · machine · off)
    TextBlock fxPadsTitle;
    widgets::Caption fxPresetCap, fxPressCap, fxKicksCap, fxRowsCap, fxNotesCap;
    widgets::Key fxPresetKey, fxPresetPrevKey, fxPresetNextKey;
    void showFxPresetMenu();
    void saveFxPresetAs();
    void finishFxPresetLoad (bool loaded);
    widgets::Seg fxPressSeg, fxKicksSeg, fxRowsSeg;
    widgets::Field fxNotesField;
    widgets::Toggle fxListenToggle;
    FxPads fxPads;
    juce::String fxShownKey;  // the tiles' looks last set (updateFx)

    // the fx screen's deck (0.6.0, the design page): the slices to put on the record, "follow the song", how the record
    // stops with the DAW, the cue's keys (the record row's parts below sit in it too: the platter big at its left, the
    // fader under the fx pads, the rest in its right column)
    recui::Chips chips;
    recui::SyncLamp syncLamp;
    widgets::Caption spinCap;
    widgets::Seg spinSeg;
    // (레네, after 0.7.2) its mirror, the DAW starting (spin-up), beside it; the scratch pattern heard while held, at the
    // pattern row's end; in the drawer the keyboard's part: what it plays, the zone on or off, where it starts
    widgets::Caption spinUpCap;
    widgets::Seg spinUpSeg;
    recui::PillKey hearKey;  // (in the pattern's caption row, left of more: the row under it holds the four names)
    widgets::Caption keysCap, keysLine, zoneStartCap;
    recui::PillKey zoneKey;
    widgets::Field zoneField;
    juce::String zoneWhy;  // (why the last step or typed note did not move the zone: shown on the keys' line)
    juce::String zoneWords() const;
    void stepZone (int dir);
    widgets::Key cueSetKey, cueBackKey;
    // (0.6.1) the hold under the platter (판 잡기: held, the record and the pads slow to a stop), the pattern's caption and
    // its length as a seg in the right column
    widgets::Key holdKey;
    widgets::Caption patternCap;
    widgets::Seg lengthSeg;
    // the fx screen's rows (0.6.0): the thin waveform, the slices under it, the deck to the window's bottom; in the deck
    // the platter, its keys and times under it, the fx pads 4 x 4, the fader under them, the right column's card
    // (0.6.2, the deck page round 2) the deck is 960 x 338 at the window's bottom (deck_spec 1): its parts' places are
    // Deck.h's, from the deck's corner
    // (0.7.2, #42: the chips 4 px under the waveform box's shadow and 4 px over the deck: they sat 1 px under it)
    static inline const juce::Rectangle<int> fxWaveBox { 18, 180, 924, 88 }, chipsRow { 18, 275, 924, 22 }, deckArea { 0, 301, 960, 338 };
    static juce::Rectangle<int> inDeck (juce::Rectangle<int> r) { return r.translated (deckArea.getX(), deckArea.getY()); }
    // (0.7.2: deck::pads and deck::faderPanel, 20 px taller and lower)
    static inline const juce::Rectangle<int> platterBox = inDeck ({ 0, 0, 368, 314 }), fxGridBox = inDeck ({ 380, 114, 328, 194 }),
                                             faderBox = inDeck ({ 380, 256, 328, 54 }), sideCard = inDeck ({ 728, 12, 220, 320 });
    void layoutDeck();
    void paintDeck (juce::Graphics&);
    // (0.6.2) the side column's scratch gesture (baby, chirp, trans, flare: the record row's pattern) and the fader's
    // curve as a small toggle
    widgets::Caption gestureCap, curveCap;
    widgets::Seg gestureSeg, curveSeg;
    // (0.6.3) the touch strips over the eight pads, the fader panel's cut key, the gesture's drawer ("more ▾": every
    // gesture, the length, the slice on the platter's own, MIDI learn; it covers the side column's three switches)
    TouchStrip repeatStrip, filterStrip;
    recui::PillKey cutKey, moreKey, drawerMidiKey;
    bool gestureDrawer = false;
    widgets::Caption drawerShapesCap, drawerLengthCap, drawerSliceCap;
    widgets::Seg drawerShapesA, drawerShapesB, drawerShapesC, drawerShapesD, drawerLengthSeg;  // (0.7.2, #70: 2 x 4, whole names)
    widgets::Field drawerSliceField;
    void relabelDrawer();
    // (레네, after 0.7.2: "현재 이 fx가 어떤 상태인지 알려주는 인디케이터") the deck's state, from the record's status: its
    // words on the record's strip (WaveformView::setDeckState); each held 150 ms at least, so it never flickers
public:
    enum class DeckState : uint8_t { stopped, following, spinning, hand, pattern, held, slowing, spinningUp, offSong };
    static DeckState deckStateOf (const flipper::Engine::RecordStatus&);
    juce::String deckStateWords (DeckState, int pattern) const;
    DeckState deckStateShownForTests() const { return (DeckState) deckStateShown; }
    void deckStateForTests (const flipper::Engine::RecordStatus& st, double nowMs) { updateDeckState (st, nowMs); }
private:
    void updateDeckState (const flipper::Engine::RecordStatus&, double nowMs);
    int deckStateShown = -1, deckStatePattern = -1;
    double deckStateSince = 0.0;
    juce::StringArray deckStateEvery;  // (every state's words in the window's language, for the place's width)
    int deckStateEveryLang = -1;
    static constexpr double deckStateHoldMs = 150.0;
public:
    void setGestureDrawer (bool open);
    bool isGestureDrawerOpen() const { return gestureDrawer; }
    TouchStrip& repeatStripForTests() { return repeatStrip; }
    TouchStrip& filterStripForTests() { return filterStrip; }
    recui::PillKey& cutKeyForTests() { return cutKey; }
    recui::PillKey& moreKeyForTests() { return moreKey; }
    widgets::Field& drawerSliceForTests() { return drawerSliceField; }
    void showGestureMenu();  // a right-click on the gesture: the slice on the platter's own, and every gesture
    static juce::String beatWords (double beats);  // "at once", "1/16 beat" … "4 beats"
    static juce::String lengthWords (int index);   // a scratch pattern's length: "1/2 beat" … "1 bar"
private:

    // the record row (0.5.0 step 6): in the chop bar's room on the FX screen (0.6.0: in the fx screen's deck)
    recui::Platter platter;
    TextBlock recordTitle, faderTitle;
    widgets::Key recPlayKey, recStopKey;
    widgets::Knob recStopKnob, recStartKnob, recCurveKnob;
    widgets::Toggle recDawToggle;
    widgets::Field recPatternField;  // scratch patterns (0.5.0 step 7): ‹ baby ›, its length over it
    int patternShown = -1;           // the pattern and length it shows (shape * 16 + length)
    recui::Fader fader;

    MidiBadges badges;
    // (drum) the drum screen over the sampler's rows (under the header, over the footer's line)
    DrumScreen drumScreen;
    StartChoices startChoices;  // (drum) an empty flipper's two choices
    void syncStartChoices();
    bool drumShown = false;
    void showDrum (bool);
    void syncHeaderTabs();
public:
    DrumScreen& drumScreenForTests() { return drumScreen; }
private:
    // (0.6.3) the update notice (EditorUpdate.cpp)
    juce::SharedResourcePointer<flipperplug::update::Service> updates;
    UpdateDot updateDot;
    UpdatePanel updatePanel;
    void bindUpdates();
    void updateUpdates();
public:
    void showUpdatePanel (bool);
    UpdatePanel& updatePanelForTests() { return updatePanel; }
    UpdateDot& updateDotForTests() { return updateDot; }
    flipperplug::update::Service& updatesForTests() { return *updates; }
private:
    widgets::TipLayer tips;

    // the mock's rows are 49.5 px tall (its sound row starts at 127.5 and ends at 177, the play row ends at 512): the
    // sound and play rows sit 1 px higher than 8 px gaps would put them, so their controls land where the mock's do
    // (0.5.1, 레네: too much room at the top: the margin over the header 6 px less, 14 -> 8; every row 6 px up. 0.5.1 took
    // the 6 px from the header itself, which squeezed the logo and the FX screen's rack; 0.5.2 gives them back)
    static constexpr int headerTrim = 6;
    // (0.6.1, the approved draft v2: the sample and sound rows are one row, the waveform box under it and much taller,
    // the drawer one 38 px row, the play row, then 16 big pads 8 x 2 down to the credit line)
    // (0.7.2, 레네: grey's hold key "palm rest 부분을 침범"; the sampler's pads too: their drops reached 614, the band's
    // first line) the pad row 1 px higher and 2 px shorter, 427 .. 609 (the pads keep the draft's 88 px): every pad's drop
    // 3 px over the footer's band
    static inline const juce::Rectangle<int> headerRow { 18, 5, 924, 42 }, topRow { 18, 57, 924, 32 },
        waveBox { 18, 95, 924, 239 }, chopBar { 30, 101, 896, 30 }, waveBody { 20, 140, 920, 192 }, drawerRow { 18, 337, 924, 38 },
        drawerContent { 30, 339, 900, 34 }, playRow { 18, 378, 924, 47 }, padRow { 18, 427, 924, 182 }, footerRow { 18, 615, 924, 20 };
    // The play row leaves space between the slice editor and its captions. The pads stay at 88 px.
    // (0.7.2: the chop bar's divider is on the waveform's edge, 2 px over it: the controls 100 .. 130, their drops to
    // 133, 4 px clear of the ring above and of the divider)
    // (0.7.1, 레네: the channels' and the key's boxes on the waveform's edge) the chop bar 2 px taller, the waveform under it
    // 7 px lower, its right end 2 px in (the ring's corner): every control 4 px or more clear of the ring and the waveform, its
    // drop counted (selftest chopbargap)
    // the old rows' names (the sample row and the sound row are the top row's two halves now)
    static inline const juce::Rectangle<int> sampleRow = topRow, soundRow = topRow;
    // the FX screen (0.5.0): the rack (the groups' captions over the tiles), the picked slot's detail row (its panel and
    // the tab up to the tile), the fx pads over the slice pads' bottom row (top row) or in the whole pad row (2 rows)
    // (0.6.1: the groups' captions 3 px lower, off the header; the rows under them follow)
    static inline const juce::Rectangle<int> rackRow { 18, 62 - headerTrim, 924, 70 }, detailRow { 18, 135 - headerTrim, 924, 48 },
        detailPanel { 18, 138 - headerTrim, 924, 44 }, fxPadRow { 18, 520 - headerTrim, 924, 38 }, slicePadRow { 18, 565 - headerTrim, 924, 38 };
    static constexpr int tileTop = 80 - headerTrim, groupCaptionTop = 4;
    static inline const juce::Rectangle<float> colourDot { 30.0f, 349.0f, 14.0f, 14.0f };  // on the drawer's middle line

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FlipperView)
};

class FlipperEditor final : public juce::AudioProcessorEditor
{
public:
    explicit FlipperEditor (FlipperProcessor&);
    void visibilityChanged() override { if (! isVisible()) view.setWindowActive (false); }
    void resized() override {}
    void paint (juce::Graphics&) override;
    void setUiScale (float);
    FlipperView view;

private:
    FlipperProcessor& proc;
    flipperplug::windrop::Installer drops { *this };  // (Windows) drops a DAW offers as file contents too (WinDrop.h)
    // A DAW can hide or detach an ancestor while the editor's own visible flag stays set.
    struct Visibility final : juce::ComponentMovementWatcher
    {
        explicit Visibility (FlipperView& v) : ComponentMovementWatcher (&v), owner (v) {}
        void componentMovedOrResized (bool, bool) override {}
        void componentPeerChanged() override {}
        void componentVisibilityChanged() override { owner.setWindowActive (owner.isShowing()); }
        FlipperView& owner;
    };
    Visibility visibility { view };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FlipperEditor)
};
