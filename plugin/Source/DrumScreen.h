// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The drum screen (the drum branch): under the header, the kit's 16 cells 4 x 4 at the left (cell 1 bottom left, as the
// sampler's pads count, the drum zone up from C3), the picked cell's controls at the right: its sample (load, clear), volume, pan, pitch,
// attack, release, engine (clean · grey · black · purple), choke group, output. A file dropped on a cell loads it (several
// files fill the cells from there on); a click plays the cell and picks it; a hit (a note, the screen) lights it like
// the sampler's pads. It follows the skin as the rest of the window does.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "Widgets.h"
#include "FxScreen.h"
#include <bitset>
#include <map>

// (0.6.4, 레네) the picked cell's sample in the panel: the whole of it, start and end as two markers (a press moves the
// nearer one there, a drag carries it on), what plays bright, the rest dimmed
class CellWave final : public juce::Component
{
public:
    CellWave (FlipperProcessor& p, std::function<int()> cell) : proc (p), cellNow (std::move (cell)) {}
    ~CellWave() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void visibilityChanged() override;
    float xOf (int64_t frame) const;
    int64_t frameAt (float x) const;
    double framesPerPixel() const;

private:
    void moveTo (float x);
    FlipperProcessor& proc;
    std::function<int()> cellNow;
    int dragging = -1;  // 0 start, 1 end
    uint64_t peaksSampleId = 0;
    int peaksWidth = 0;
    std::vector<std::pair<float, float>> peaksCache;
};

class DrumScreen final : public juce::Component, public juce::FileDragAndDropTarget, public juce::SettableTooltipClient
{
public:
    explicit DrumScreen (FlipperProcessor&);
    ~DrumScreen() override;
    void endActiveDrags();

    // (레네, after 0.7.2: the cell's menu "juce 기본 ui") its menus through the window's (FlipperView::showMenu: the skin's
    // look, day or night, the tests' capture); none set: the window's look
    std::function<void (juce::PopupMenu&, juce::PopupMenu::Options, std::function<void (int)>)> showMenuVia;
    void openMenu (juce::PopupMenu&, juce::PopupMenu::Options, std::function<void (int)>);
    void sync();   // the editor's tick: hits, names, the picked cell's controls
    void relabel();  // the window's words
    int getPicked() const { return picked; }
    void pick (int cell);
    juce::Rectangle<float> cellBounds (int cell) const;  // in this component
    static inline bool drawAllForTests = false;  // (0.7.5) every cell drawn, wherever the repaint (partialpaint)
    int cellAt (juce::Point<float>) const;
    std::function<void (const juce::String& error)> onError;  // a file that would not load (the editor says so)
    void loadFiles (const juce::StringArray&, int firstCell);
    juce::Rectangle<int> repaintedForTestsArea() const { return repaintedForTests; }  // (the last sync's repaints)
    void flashForTests (int cell, float level);  // a hit's light, for pictures
    CellWave& waveForTests() { return wave; }
    widgets::SampleField& startForTests() { return startField; }
    widgets::SampleField& endForTests() { return endField; }
    juce::Rectangle<int> hintBoxForTests() const { return hintBox; }
    juce::PopupMenu kitMenuForTests() const { return kitMenu(); }
    juce::PopupMenu cellMenuForTests (int cell) const { return cellMenu (cell); }
    void newKitAskingForTests() { newKitAsking(); }
    const juce::String& hintForTests() const { return hint; }
    int hintRoomForTests() const { return tightRoom; }
    int hintHeightForTests() const { return hintHeight (panelArea().getWidth()); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void visibilityChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    // (레네, after 0.7.2) a cell dragged onto another: moved (swapped with a full one), with alt copied; Escape lets go
    struct CellDrag
    {
        int from = -1, over = -1;
        bool on = false, copy = false;
        juce::Point<float> at;
    };
    const CellDrag& cellDragForTests() const { return cellDrag; }
    void dragCellForTests (int from, int to, bool copy);
    void holdDragForTests (int from, int over, bool copy, juce::Point<float> at) { cellDrag = { from, over, true, copy, at }; repaint(); }  // (pictures: mid-drag)
    // (0.6.4) the cells picked together: shift-click a run, ctrl (cmd) one more or one less, ctrl (cmd) + A or "all"
    // every cell; the panel's edits go to all of them (volume, pan, pitch and the fades by as much as the shown one
    // moves, the engine and the choke group set alike). The shown cell is always one of them
    juce::Component& hintAnchor() { return loadKey; }
    const juce::String& titleForTests() const { return title; }  // (0.7.0) the one-time hint about the cells' right-click menu
    std::vector<int> selection() const;
    widgets::Field& outputForTests() { return output; }
    juce::Rectangle<int> panelAreaForTests() const { return panelArea(); }
    // (0.7.1) the panel's controls MIDI learn moves (the picked cells), each with its target
    std::vector<std::pair<juce::Component*, flipperplug::midi::Target>> learnables();
    void selectAll();
    void showFx (int k);  // (0.6.4) 0 filter … 4 tape, 5 echo, 6 space: its row under the dials
    int getFxShown() const { return fxShown; }
    void clickCellForTests (int cell, juce::ModifierKeys mods);
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;
    void importKit (const juce::File&, std::function<void()> then, const juce::String& entry = {});  // (kits) a kit from elsewhere (KitImport)
    void showProgramsMenu (const juce::File& xpn);  // (kits) an expansion file's programs to pick from
    void exportWavKit (bool asHeard, bool withSends);  // (kits) the kit as WAV files for other apps
    void showLibraryMenu (const juce::File&);  // (kits) a library's (an expansion's) kits to pick from
    juce::PopupMenu libraryMenu (const juce::File&, juce::Array<juce::File>& kits);  // (its words, read by the tests)

    static constexpr int gridWidth = 564;

private:
    CellDrag cellDrag;
    void dropCell();
    juce::Rectangle<int> repaintedForTests;
    void bindPicked();
    void showCellMenu (int cell);
    juce::PopupMenu cellMenu (int cell) const;
    void chooseFile (int cell);
    void chooseKit (bool save, std::function<void()> then = {});  // then: after a save that worked
    void newKitAsking();  // (0.6.4) save | discard | cancel while the kit holds a sample
    juce::Rectangle<int> panelArea() const;
    juce::Colour cellColour (int cell) const;
    juce::Rectangle<float> mutePillBounds (int cell) const;
    juce::Rectangle<float> soloPillBounds (int cell) const;
    juce::Rectangle<float> waveHitBounds (int cell) const;
    struct WaveGainDrag
    {
        int cell = -1;
        bool active = false;
        float startY = 0.0f;
        float startDb = 0.0f;
        bool fine = false;
        float lastDb = 0.0f;
        double lastWriteMs = 0.0;
    };
    WaveGainDrag waveGain;
    struct MiniWave
    {
        uint64_t sampleId = 0;
        int64_t a = -1, b = -1;
        std::array<float, 28> bars {};
    };
    mutable std::array<MiniWave, flipperplug::DrumKit::numCells> miniWaves;

    FlipperProcessor& proc;
    int picked = 0, pressed = -1, dropOver = -1;
    float previewXSeen = -1.0f;  // (0.7.1) the preview's playhead on the wave as drawn
    std::array<uint32_t, flipperplug::DrumKit::numCells> hitsSeen {};
    std::array<uint32_t, flipperplug::DrumKit::numCells> hitsAtPick {};  // (0.7.3) the hits when a cell was last picked: only a later one moves the pick
    std::array<float, flipperplug::DrumKit::numCells> flash {};
    juce::StringArray names;  // each cell's sample's name ("" = empty)
    // Declared BEFORE knobs/tiles so C++ reverse destruction never destroys groupFrom before ~Knob() -> endEdit()!
    std::bitset<flipperplug::DrumKit::numCells> chosen;
    int anchor = 0, groupPicked = 0;
    std::vector<std::pair<int, float>> groupFrom;
    double lastGroupWriteMs = 0.0;
    float lastGroupVal = 0.0f;
    bool groupValDirty = false;
    widgets::Knob volume, pan, pitch, attack, release;
    widgets::Seg engine;
    widgets::Dropdown choke;
    widgets::Field output;
    widgets::Key loadKey, clearKey, prevSampleKey, nextSampleKey;
    // (0.6.4) the cell's sample: its wave with start and end, the two numbers, reverse, truncate and normalize
    CellWave wave { proc, [this] { return picked; } };
    widgets::SampleField startField, endField;
    widgets::Toggle reverseToggle;
    widgets::Key truncateKey, normalizeKey;
    std::pair<int64_t, int64_t> trimSeen { -1, -1 };
    std::pair<float, float> fadeSeen { -1.0f, -1.0f };
    uint64_t sampleSeen = 0;
    uint32_t loadingSeen = 0;  // the cells with a file on its way in, as last drawn
    int echoModeSeen = -1, echoSyncSeen = -1;
    widgets::Key kitMenuKey, allKey, fromChopsKey;
    bool exportingSeen = false;
    juce::Rectangle<int> exportStatusBounds() const;
    juce::PopupMenu kitMenu() const;
    void showKitMenu();
    widgets::Key previewKey;  // (0.7.1, 레네) held: the picked cell's whole file as it is
    // (0.6.4, item 7) the cell's fx: its inserts' big knobs and its sends (dials, parameters), the picked one's own row
    // under them (a cell's inserts: for every picked cell; echo and space: the kit's one)
    std::array<widgets::Knob, 7> fxDial;  // (0.6.4: 0 - 4 the tiles' dials stand in for these; 5, 6 the sends)
    std::array<std::unique_ptr<RackTile>, 5> fxTile;
    int sendsRule = 0;  // (0.6.4) the rule over the sends' heading
    std::array<juce::Rectangle<int>, 2> sendBounds;
    static constexpr int sendIcon = 21;  // (0.6.4) the room for a send's icon before its knob  // (0.6.4, 레네) the inserts as the fx screen's tiles
    int fxShown = 0;
    widgets::Seg fxSeg, fxSeg2;
    widgets::Toggle fxToggle;
    std::array<widgets::Knob, 5> fxKnob;
    void bindFxRow();
    juce::Rectangle<int> fxDialBox (int k) const;
    void bindGroup();
    void setOutput (int cell, int output);
    juce::String normText;
    // (0.7.0 sweep) what each control and cell showed when last drawn: undo, the host's automation or MIDI change a
    // value without a click here, so sync repaints what changed (as the sampler's repaintWhenChanged)
    void repaintWhenChanged (juce::Component&, uint64_t shows);
    std::map<const juce::Component*, uint64_t> shownSeen;
    std::array<uint64_t, flipperplug::DrumKit::numCells> cellSeen {};
    std::array<int, 2> sendOnSeen { -1, -1 };
    // (0.7.0 sweep) the hint: its box (empty: no room for all its lines), the room the tight layout left, its lines at
    // a width
    juce::Rectangle<int> hintBox;
    int tightRoom = 0;
    std::vector<std::pair<juce::String, juce::Rectangle<float>>> hintLines (int width) const;
    int hintHeight (int width) const;
    juce::String title, hint, engineCaption, outputCaption, emptyWord;
    juce::Image bgCache;
    uint64_t bgKey = 0;
    void paintBackgroundCached (juce::Graphics&);
    std::unique_ptr<juce::FileChooser> chooser;
};
