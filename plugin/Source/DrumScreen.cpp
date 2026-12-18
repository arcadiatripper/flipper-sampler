// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Format.h"
#include "DrumScreen.h"
#include "Controls.h"
#include "KitImport.h"
#include <map>

#include "I18n.h"
#include "Theme.h"
#include "SheetDialog.h"

using i18n::tr;
using i18n::iconTip;
using theme::Weight;
using Kit = flipperplug::DrumKit;

namespace
{
juce::String tu (const char* utf8) { return tr (juce::String::fromUTF8 (utf8)); }
using numfmt::noteName;  // (0.7.2, #52: Format.h; 60 = C3)
// (0.7.0 sweep) a line of the screen's own words, through the widgets' text spy (the fit tests read it) as theirs are
void drawLine (juce::Graphics& g, const juce::String& t, juce::Rectangle<float> box, juce::Justification j, bool ellipsis)
{
    g.drawText (t, box, j, ellipsis);
    if (widgets::textSpy)
        widgets::textSpy (t, g.getCurrentFont(), box, ellipsis);
}
juce::Colour engineColour (int e) { return theme::engineDot (e); }
} // namespace

DrumScreen::DrumScreen (FlipperProcessor& p) : proc (p)
{
    setOpaque (true);
    setMouseClickGrabsKeyboardFocus (false);
    for (int c = 0; c < Kit::numCells; ++c)
        names.add ({});
    for (auto* k : { &volume, &pan, &pitch, &attack, &release })
    {
        k->setSmall (false);
        addAndMakeVisible (*k);
    }
    for (auto* knob : { &volume, &pan, &pitch })
        knob->setSmall (true);
    pan.setBipolar (true);
    pitch.setBipolar (true);
    addAndMakeVisible (engine);
    addAndMakeVisible (choke);
    choke.setTight (true);
    engine.setEven (true);
    addChildComponent (output);  // (0.6.4) the output is in the cell's menu now (a "→3" on a cell not on 1)
    kitMenuKey.setCompact (true);
    kitMenuKey.onClick = [this] { showKitMenu(); };
    kitMenuKey.setName ("kit menu");
    addAndMakeVisible (kitMenuKey);
    allKey.setCompact (true);
    allKey.onClick = [this] { selectAll(); };
    allKey.setName ("cell select all");
    addAndMakeVisible (allKey);
    // (Flipper 2.0) 1-click import: send up to 16 current sampler chops straight into drum pads
    fromChopsKey.setCompact (true);
    fromChopsKey.onClick = [this] {
        if (proc.copySamplerChopsToKit() > 0)
        {
            sync();
            pick (0);
            repaint();
        }
    };
    fromChopsKey.setName ("cell from chops");
    addAndMakeVisible (fromChopsKey);
    // (0.7.1, 레네) before the title: held, the picked cell's whole file plays as it is (not its start to its end)
    previewKey.setSmall (true);
    previewKey.setGlyph (widgets::Key::Glyph::play);
    previewKey.onPress = [this] (bool down) {
        if (down && proc.cellSample (picked) != nullptr)
            proc.startPreview (proc.cellSample (picked));
        else
            proc.stopPreview();
    };
    previewKey.setName ("cell preview");
    addChildComponent (previewKey);
    // (0.6.4) the fx dials (their words under them, painted) and the row of the one shown
    static const char* const dialNames[] { "cell filter", "cell punch", "cell distort", "cell crush", "cell tape", "cell echo send", "cell space send" };
    // (0.6.4, 레네) the five inserts as the fx screen's tiles (colour, sign, LED, value, a dial); the two sends as knobs
    // with their words, under a heading that says where they go
    for (int k = 0; k < 5; ++k)
    {
        fxTile[(size_t) k] = std::make_unique<RackTile> (k);
        auto& t = *fxTile[(size_t) k];
        t.setName (dialNames[k]);
        t.lamp.setVisible (false);  // (its LED: lit while the insert is on, drawn by the tile)
        t.onPick = [this, k] { showFx (k); };
        addAndMakeVisible (t);
    }
    for (int k = 5; k < 7; ++k)
    {
        fxDial[(size_t) k].setSmall (true);
        fxDial[(size_t) k].setName (dialNames[k]);
        addAndMakeVisible (fxDial[(size_t) k]);
    }
    fxSeg.setTight (true);
    fxSeg.setFill (true);
    fxSeg.setName ("cell fx type");
    addChildComponent (fxSeg);
    fxSeg2.setCompact (true);
    fxSeg2.setTight (true);
    fxSeg2.setFill (true);
    fxSeg2.setName ("cell fx mode 2");
    addChildComponent (fxSeg2);
    fxToggle.setCompact (true);
    fxToggle.setName ("cell fx toggle");
    addChildComponent (fxToggle);
    for (int k = 0; k < 5; ++k)
    {
        fxKnob[(size_t) k].setSmall (true);
        fxKnob[(size_t) k].setName ("cell fx knob " + juce::String (k + 1));
        addChildComponent (fxKnob[(size_t) k]);
    }
    for (int k = 0; k < 5; ++k)  // (0.7.1: the inserts' dials by name, as the MIDI list and the tests see them)
        fxTile[(size_t) k]->dial.setName (juce::String ("cell ") + juce::String (FlipperProcessor::cellInsertIds[k]).fromFirstOccurrenceOf ("_", false, false) + " knob");
    for (int k = 0; k < 7; ++k)
        (k < 5 ? fxTile[(size_t) k]->dial : fxDial[(size_t) k]).onChange = [this, k] {
            if (fxShown != k)
                showFx (k);  // (a dial turned shows its own row)
        };
    for (int k : { 5, 6 })
    {
        auto& send = fxDial[(size_t) k];
        send.onPress = [this, k] {
            if (fxShown != k)
                showFx (k);
        };
    }
    chosen.set (0);
    setWantsKeyboardFocus (true);
    output.setArrows (true);
    output.setSteps (true);
    output.setEditable (false);
    output.setCentred (true);
    output.onPrev = [this] {
        if (auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (picked, "output")))
            q->setValueNotifyingHost (q->convertTo0to1 ((float) juce::jmax (0, proc.cellSettings (picked).output - 1)));
        sync();
    };
    output.onNext = [this] {
        if (auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (picked, "output")))
            q->setValueNotifyingHost (q->convertTo0to1 ((float) juce::jmin (Kit::numOutputs - 1, proc.cellSettings (picked).output + 1)));
        sync();
    };
    for (auto* k : { &loadKey, &clearKey, &prevSampleKey, &nextSampleKey })
    {
        k->setCompact (true);
        addAndMakeVisible (*k);
    }
    prevSampleKey.setSmall (true);
    nextSampleKey.setSmall (true);
    prevSampleKey.setText (juce::String::fromUTF8 ("\xe2\x80\xb9"));
    nextSampleKey.setText (juce::String::fromUTF8 ("\xe2\x80\xba"));
    prevSampleKey.setName ("cell prev sample");
    nextSampleKey.setName ("cell next sample");
    prevSampleKey.onClick = [this] {
        juce::Component::SafePointer<DrumScreen> safe (this);
        proc.stepCellInFolder (picked, -1,
                               [safe] (const juce::String& err) {
                                   if (safe != nullptr && safe->onError)
                                       safe->onError (err);
                               },
                               [safe] {
                                   if (safe != nullptr)
                                       safe->sync();
                               });
    };
    nextSampleKey.onClick = [this] {
        juce::Component::SafePointer<DrumScreen> safe (this);
        proc.stepCellInFolder (picked, +1,
                               [safe] (const juce::String& err) {
                                   if (safe != nullptr && safe->onError)
                                       safe->onError (err);
                               },
                               [safe] {
                                   if (safe != nullptr)
                                       safe->sync();
                               });
    };
    loadKey.onClick = [this] { chooseFile (picked); };
    // (0.6.4) the sample's start and end: the wave and the two numbers
    addAndMakeVisible (wave);
    for (auto* f : { &startField, &endField })
    {
        const bool isEnd = f == &endField;
        widgets::SampleField::Binding b;
        b.get = [this, isEnd] {
            if (proc.cellSample (picked) == nullptr)
                return (int64_t) -1;
            const auto t = proc.cellTrim (picked);
            return isEnd ? t.second : t.first;
        };
        auto set = [this, isEnd] (int64_t v) {
            const auto t = proc.cellTrim (picked);
            proc.setCellTrim (picked, isEnd ? t.first : v, isEnd ? v : t.second);
            sync();
        };
        b.set = set;
        b.setExact = set;
        b.begin = [this] { proc.beginCellTrimGesture(); };
        b.end = [this] { proc.endCellTrimGesture(); };
        b.framesPerPixel = [this] { return wave.framesPerPixel(); };
        b.sampleRate = [this] {
            const auto s = proc.cellSample (picked);
            return s != nullptr ? s->audio.sampleRate : 0.0;
        };
        f->bind (b);
        addAndMakeVisible (*f);
    }
    reverseToggle.setCompact (true);
    reverseToggle.setGlyph ((int) widgets::Key::Glyph::reverse);
    reverseToggle.setName ("cell reverse");
    reverseToggle.bind ([this] { return proc.isCellReverse (picked); },
                        [this] (bool on) {
                            for (const int c : selection())
                                proc.setCellReverse (c, on);
                            reverseToggle.repaint();
                            repaint();
                        });
    addAndMakeVisible (reverseToggle);
    truncateKey.setGlyph (widgets::Key::Glyph::scissors);
    normalizeKey.setGlyph (widgets::Key::Glyph::normalize);
    for (auto* k : { &truncateKey, &normalizeKey })
    {
        k->setCompact (true);
        k->setSmall (true);
        addAndMakeVisible (*k);
    }
    // (0.7.0) with several cells picked: each of them, one undo step
    truncateKey.onClick = [this] {
        tripper::History::Scope one (proc.history);
        for (const int c : selection())
            proc.truncateCell (c);
        sync();
        repaint();
    };
    normalizeKey.onClick = [this] {
        tripper::History::Scope one (proc.history);
        for (const int c : selection())
            proc.normalizeCell (c);
        sync();
    };
    clearKey.onClick = [this] {
        tripper::History::Scope one (proc.history);
        for (const int c : selection())
            proc.clearCell (c);
        sync();
        repaint();
    };
    const std::pair<juce::Component*, const char*> named[] { { &volume, "cell volume" }, { &pan, "cell pan" }, { &pitch, "cell pitch" },
                                                             { &attack, "cell attack" }, { &release, "cell release" }, { &engine, "cell engine" },
                                                             { &choke, "cell choke" }, { &output, "cell output" }, { &loadKey, "cell load" },
                                                             { &clearKey, "cell clear" }, { &wave, "cell wave" }, { &startField, "cell start" },
                                                             { &endField, "cell end" }, { &truncateKey, "cell truncate" }, { &normalizeKey, "cell normalize" } };
    for (auto& [c, n] : named)
        c->setName (n);
    for (int c = 0; c < Kit::numCells; ++c)
        hitsSeen[(size_t) c] = proc.cellHits (c);
    bindGroup();
    relabel();
    showFx (0);
    bindPicked();
}

DrumScreen::~DrumScreen()
{
    endActiveDrags();
    for (auto* k : { &volume, &pan, &pitch, &attack, &release, &fxDial[5], &fxDial[6], &fxKnob[0], &fxKnob[1], &fxKnob[2], &fxKnob[3], &fxKnob[4] })
        k->unbind();
    for (auto& t : fxTile)
        if (t != nullptr)
            t->dial.unbind();
}

void DrumScreen::endActiveDrags()
{
    previewKey.releasePress();
    if (pressed >= 0)
    {
        proc.kitPadUp (pressed);
        pressed = -1;
    }
    if (waveGain.active)
    {
        if (auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (waveGain.cell, "volume")))
        {
            const float norm = q->convertTo0to1 (waveGain.lastDb);
            if (std::abs (q->getValue() - norm) > 1.0e-6f)
                q->setValueNotifyingHost (norm);
            q->endChangeGesture();
        }
        proc.endCellTrimGesture();
    }
    waveGain = {};
    cellDrag = {};
}

void DrumScreen::visibilityChanged()
{
    if (! isShowing())
        endActiveDrags();
}

void DrumScreen::relabel()
{
    volume.setCaption (tr ("volume"));
    pan.setCaption (tr ("pan"));
    pitch.setCaption (tr ("pitch"));
    attack.setCaption (tr ("fade in"));
    release.setCaption (tr ("fade out"));
    engine.setLabels ({ "clean", "m60", "1200", "e16+", "spc" });  // (0.8.0: e16+ before spc; rows 3 and 4 swap with the kinds)
    choke.setItems ({ { tr ("choke off"), {} }, { tr ("choke 1"), {} }, { tr ("choke 2"), {} },
                      { tr ("choke 3"), {} }, { tr ("choke 4"), {} } });
    choke.setMixedText (tr ("choke -"));
    choke.setTitle (tr ("choke group"));
    loadKey.setText (tu ("load…"));
    kitMenuKey.setText (tr ("kit") + juce::String::fromUTF8 (" \xe2\x96\xbe"));
    kitMenuKey.setTooltip (exportingSeen ? tu ("exporting WAV kit…") : tr ("new kit, open, save or export WAV kit"));
    allKey.setText (tr ("select all"));
    fromChopsKey.setText (tr ("copy chops to pads"));
    fromChopsKey.setTooltip (tr ("replace pads from 1 with up to 16 slices in choke group 1"));
    prevSampleKey.setTooltip (tr ("previous sample in folder"));
    nextSampleKey.setTooltip (tr ("next sample in folder"));
    reverseToggle.setText (tr ("reverse"));
    reverseToggle.setDoes (tr ("this cell plays backwards"));
   #if JUCE_MAC
    allKey.setTooltip (tr ("all cells") + " (cmd + A)");  // (0.7.0 sweep: the Mac's key, as the sampler's tips say)
   #else
    allKey.setTooltip (tr ("all cells") + " (ctrl + A)");
   #endif
    clearKey.setText (tr ("clear", "cell"));
    startField.setCaption (tr ("start"));
    endField.setCaption (tr ("end"));
    truncateKey.setText ({});
    normalizeKey.setText ({});
    pan.setTooltip (tr ("a stereo balance: all the way to one side, the other side of a stereo sample is gone"));
    choke.setTooltip (tr ("a cell hit again rings over itself (louder); cells in the same choke group cut each other off"));
    for (auto* f : { &startField, &endField })
        f->setUnitWord (tr ("samples"));
    engineCaption = tr ("engine");
    outputCaption = tr ("output");
    emptyWord = tr ("drop a sample");
    hint = tu ("Drum mode plays cells 1–16 from C3 (MIDI 60). Drop samples onto the cells. Enable outputs 2–16 in the DAW for multi-output. Output 1 carries echo and space sends.");
    for (auto* k : { &volume, &pan, &pitch, &attack, &release })
        k->fitRange();
    bindFxRow();  // (its captions and choices in the window's words)
    for (int k = 0; k < 5; ++k)
        fxTile[(size_t) k]->setTitle (fxui::slotTitle (k));
    fxDial[5].setCaption (tr ("echo send"));
    fxDial[6].setCaption (tr ("space send"));
    // (0.7.0, 레네's words) per-cell sends into the one echo and the one space every cell shares; their returns on out 1
    fxDial[5].setTooltip (tr ("how much of this cell goes to the echo. There is one echo for all cells, to save CPU. The echo plays on the main output (output 1)."));
    fxDial[6].setTooltip (tr ("how much of this cell goes to the space. There is one space for all cells, to save CPU. The space plays on the main output (output 1)."));
    for (int k = 5; k < 7; ++k)
        fxDial[(size_t) k].fitRange();
    resized();
    repaint();
}

void DrumScreen::pick (int cell)
{
    cell = juce::jlimit (0, Kit::numCells - 1, cell);
    for (int c = 0; c < Kit::numCells; ++c)  // (a hit the screen had not shown yet never takes the pick back)
        hitsAtPick[(size_t) c] = proc.cellHits (c);
    if (! chosen[(size_t) cell] || chosen.count() <= 1)
    {
        chosen.reset();
        chosen.set ((size_t) cell);
        anchor = cell;
    }
    if (cell == picked)
    {
        repaint();
        return;
    }
    // the cell left and the cell picked, and the panel (a roll's follow picks a cell a frame: not the whole screen)
    const int was = picked;
    picked = cell;
    bindPicked();
    for (int c : { was, cell })
        if (c >= 0 && c < Kit::numCells)
            repaint (cellBounds (c).expanded (5.0f).getSmallestIntegerContainer());
    repaint (panelArea().expanded (8));
}

std::vector<std::pair<juce::Component*, flipperplug::midi::Target>> DrumScreen::learnables()
{
    using T = flipperplug::midi::Target;
    const T inserts[] { T::cellFilter, T::cellPunch, T::cellDistort, T::cellCrush, T::cellTape };
    std::vector<std::pair<juce::Component*, T>> out;
    for (int k = 0; k < 5; ++k)  // (an insert's dial, then its tile: a right-click on either learns its knob)
        out.emplace_back (&fxTile[(size_t) k]->dial, inserts[k]);
    for (auto& e : std::vector<std::pair<juce::Component*, T>> { { &choke, T::cellChoke }, { &reverseToggle, T::cellReverse },
             { &prevSampleKey, T::cellPrevious }, { &nextSampleKey, T::cellNext }, { &volume, T::cellVolume }, { &pan, T::cellPan }, { &pitch, T::cellPitch }, { &attack, T::cellAttack },
             { &release, T::cellRelease }, { &engine, T::cellEngine }, { fxTile[0].get(), T::cellFilter }, { fxTile[1].get(), T::cellPunch },
             { fxTile[2].get(), T::cellDistort }, { fxTile[3].get(), T::cellCrush }, { fxTile[4].get(), T::cellTape },
             { &fxDial[5], T::cellEcho }, { &fxDial[6], T::cellSpace }, { &previewKey, T::cellPreview },
             { &normalizeKey, T::cellNormalize }, { &truncateKey, T::cellTruncate } })
        out.push_back (e);
    return out;
}

std::vector<int> DrumScreen::selection() const
{
    std::vector<int> out;
    for (int c = 0; c < Kit::numCells; ++c)
        if (chosen[(size_t) c] || c == picked)
            out.push_back (c);
    return out;
}

void DrumScreen::selectAll()
{
    if (chosen.all())
    {
        chosen.reset();
        chosen.set ((size_t) juce::jlimit (0, Kit::numCells - 1, picked));
    }
    else
        chosen.set();
    sync();
    repaint();
}

void DrumScreen::clickCellForTests (int cell, juce::ModifierKeys mods)
{
    const auto at = cellBounds (cell).getCentre();
    const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, this, this,
                              juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), 1, false);
    mouseDown (e);
    mouseUp (e);
}

void DrumScreen::showFx (int k)
{
    fxShown = juce::jlimit (0, 6, k);
    bindFxRow();
    sync();
    resized();
    repaint();
}

// the shown dial's own row: a choice and up to three knobs, as the fx screen's detail row has them
void DrumScreen::bindFxRow()
{
    using S = flipper::fx::Settings;
    struct KnobDef
    {
        const char* caption;
        float lo, hi, step, def;
        std::function<float (const S&)> get;
        std::function<void (S&, float)> set;
        std::function<juce::String (float)> text;
        std::function<std::optional<float> (const juce::String&)> parse;
        float skewCentre = 0.0f;
    };
    auto pctParse = [] (const juce::String& t) -> std::optional<float> {
        const auto s = t.trim().retainCharacters ("0123456789.-+");
        if (! s.containsAnyOf ("0123456789"))
            return std::nullopt;
        return s.getFloatValue() * 0.01f;
    };
    auto hzParse = [] (const juce::String& t) -> std::optional<float> {
        auto s = t.trim().toLowerCase();
        if (s == "off" || s == tr ("off").toLowerCase())
            return 0.0f;
        const bool k = s.containsChar ('k');
        const auto n = s.retainCharacters ("0123456789.");
        if (! n.containsAnyOf ("0123456789"))
            return std::nullopt;
        const double hz = n.getDoubleValue() * (k ? 1000.0 : 1.0);
        if (hz <= 80.0)
            return 0.0f;
        return (float) juce::jlimit (0.0, 1.0, std::log10 (hz / 80.0) / 2.0);
    };
    auto numParse = [] (const juce::String& t) -> std::optional<float> {
        const auto s = t.trim().retainCharacters ("0123456789.-+");
        if (! s.containsAnyOf ("0123456789"))
            return std::nullopt;
        return s.getFloatValue();
    };
    auto pct = [] (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + " %"; };
    auto signedPct = [] (float v) { const int x = juce::roundToInt (v * 100.0f); return (x > 0 ? "+" : "") + juce::String (x); };
    auto hzText = [] (float v) {
        if (v <= 0.001f)
            return tr ("off");
        const double hz = 80.0 * std::pow (100.0, (double) v);
        return hz < 1000.0 ? juce::String (juce::roundToInt (hz)) + " Hz" : juce::String (hz / 1000.0, 1) + "k";
    };
    const bool kitWide = fxShown >= 5;
    auto read = [this, kitWide] () -> const S& { return kitWide ? proc.kitReturns() : proc.cellFx (picked); };
    auto write = [this, kitWide] (std::function<void (S&)> f) {
        if (kitWide)
            proc.setKitReturns (f);
        else
            proc.setCellFx (selection(), f);
    };
    juce::StringArray segLabels, seg2Labels;
    std::function<int (const S&)> segGet, seg2Get;
    std::function<void (S&, int)> segSet, seg2Set;
    juce::String toggleText;
    std::function<bool (const S&)> toggleGet;
    std::function<void (S&, bool)> toggleSet;
    bool toggleEnabled = true;
    std::vector<KnobDef> knobs;
    switch (fxShown)
    {
        case 0:  // filter: full parity (type, 12/24 dB, clean/ladder, resonance)
            segLabels = { "LP", "BP", "HP" };
            segGet = [] (const S& s) { return (int) s.filterType; };
            segSet = [] (S& s, int i) { s.filterType = (flipper::fx::FilterType) i; };
            seg2Labels = { "12 dB", "24 dB" };
            seg2Get = [] (const S& s) { return s.filter24 ? 1 : 0; };
            seg2Set = [] (S& s, int i) { s.filter24 = i == 1; };
            toggleText = tr ("warm", "rack");
            toggleGet = [] (const S& s) { return s.filterCircuit == flipper::fx::Circuit::ladder; };
            toggleSet = [] (S& s, bool on) { s.filterCircuit = on ? flipper::fx::Circuit::ladder : flipper::fx::Circuit::clean; };
            knobs.push_back ({ "resonance", 0.0f, 1.0f, 0.01f, 0.2f, [] (const S& s) { return s.filterReso; }, [] (S& s, float v) { s.filterReso = v; }, pct, pctParse });
            break;
        case 1:  // punch: full parity (classic/feedback, snap, mix)
            segLabels = { tr ("classic", "rack"), tr ("feedback", "rack") };
            segGet = [] (const S& s) { return (int) s.punchMode; };
            segSet = [] (S& s, int i) { s.punchMode = (flipper::fx::PunchMode) i; };
            knobs.push_back ({ "snap", 0.0f, 1.0f, 0.01f, 0.4f, [] (const S& s) { return s.punchSnap; }, [] (S& s, float v) { s.punchSnap = v; }, pct, pctParse });
            knobs.push_back ({ "mix", 0.0f, 1.0f, 0.01f, 1.0f, [] (const S& s) { return s.punchMix; }, [] (S& s, float v) { s.punchMix = v; }, pct, pctParse });
            break;
        case 2:  // distort: full parity (type, tone, focus, mix, flux)
            segLabels = { tr ("soft", "rack"), tr ("tube", "rack"), tr ("fuzz", "rack"), tr ("clip", "rack"), tr ("fold", "rack") };
            segGet = [] (const S& s) { return (int) s.distortType; };
            segSet = [] (S& s, int i) { s.distortType = (flipper::fx::DistortType) i; };
            knobs.push_back ({ "tone", -1.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.distortTone; }, [] (S& s, float v) { s.distortTone = v; }, signedPct, pctParse });
            knobs.push_back ({ "focus", 0.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.distortFocus; }, [] (S& s, float v) { s.distortFocus = v; }, hzText, hzParse });
            knobs.push_back ({ "mix", 0.0f, 1.0f, 0.01f, 1.0f, [] (const S& s) { return s.distortMix; }, [] (S& s, float v) { s.distortMix = v; }, pct, pctParse });
            knobs.push_back ({ "variation", 0.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.distortFlux; }, [] (S& s, float v) { s.distortFlux = v; }, pct, pctParse });
            break;
        case 3:  // crush: full parity (steps/smooth, rate, bits, mix, flux)
            segLabels = { tr ("steps", "rack"), tr ("smooth", "rack") };
            segGet = [] (const S& s) { return s.crushSmooth ? 1 : 0; };
            segSet = [] (S& s, int i) { s.crushSmooth = i == 1; };
            knobs.push_back ({ "rate", 0.0f, 1.0f, 0.01f, 0.5f, [] (const S& s) { return s.crushRate; }, [] (S& s, float v) { s.crushRate = v; }, pct, pctParse });
            knobs.push_back ({ "bits", 1.0f, 16.0f, 1.0f, 8.0f, [] (const S& s) { return s.crushBits; }, [] (S& s, float v) { s.crushBits = v; },
                               [] (float v) { return juce::String (juce::roundToInt (v)) + " " + tr ("bits"); }, numParse });
            knobs.push_back ({ "mix", 0.0f, 1.0f, 0.01f, 1.0f, [] (const S& s) { return s.crushMix; }, [] (S& s, float v) { s.crushMix = v; }, pct, pctParse });
            knobs.push_back ({ "variation", 0.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.crushFlux; }, [] (S& s, float v) { s.crushFlux = v; }, pct, pctParse });
            break;
        case 4:  // tape
            knobs.push_back ({ "drive mod", 0.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.tapeFlux; }, [] (S& s, float v) { s.tapeFlux = v; }, pct, pctParse });
            knobs.push_back ({ "wow", 0.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.tapeWow; }, [] (S& s, float v) { s.tapeWow = v; }, pct, pctParse });
            knobs.push_back ({ "flutter", 0.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.tapeFlutter; }, [] (S& s, float v) { s.tapeFlutter = v; }, pct, pctParse });
            break;
        case 5:  // echo: full parity (tape|digital|grain|chip, sync|ms, time/ms, repeats, tone, grain pitch, ping-pong / grain rev)
        {
            const auto& cur = read();
            echoModeSeen = (int) cur.echoMode;
            echoSyncSeen = cur.echoSync ? 1 : 0;
            segLabels = { tr ("tape", "rack"), tr ("digital", "rack"), tr ("grain", "rack"), tr ("chip", "rack") };
            segGet = [] (const S& s) { return (int) s.echoMode; };
            segSet = [] (S& s, int i) { s.echoMode = (flipper::fx::EchoMode) i; };
            seg2Labels = { tr ("sync", "rack"), "ms" };
            seg2Get = [] (const S& s) { return s.echoSync ? 0 : 1; };
            seg2Set = [] (S& s, int i) { s.echoSync = i == 0; };
            if (cur.echoSync)
                knobs.push_back ({ "time", 0.0f, (float) flipper::fx::numEchoTimes - 1.0f, 1.0f, 5.0f, [] (const S& s) { return (float) s.echoTime; },
                                   [] (S& s, float v) { s.echoTime = juce::roundToInt (v); }, [] (float v) { return juce::String (flipper::fx::echoTimeName (juce::roundToInt (v))); }, {} });
            else
                knobs.push_back ({ "time", flipper::fx::echoMsMin, flipper::fx::echoMsMax, 1.0f, 375.0f, [] (const S& s) { return s.echoMs; },
                                   [] (S& s, float v) { s.echoMs = v; }, [] (float v) { return juce::String (juce::roundToInt (v)) + " ms"; }, numParse, 250.0f });
            knobs.push_back ({ "repeats", 0.0f, 1.0f, 0.01f, 0.4f, [] (const S& s) { return s.echoRepeats; }, [] (S& s, float v) { s.echoRepeats = v; }, pct, pctParse });
            knobs.push_back ({ "tone", -1.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.echoTone; }, [] (S& s, float v) { s.echoTone = v; }, signedPct, pctParse });
            if (cur.echoMode == flipper::fx::EchoMode::grain)
            {
                knobs.push_back ({ "grain pitch", -24.0f, 24.0f, 1.0f, 0.0f, [] (const S& s) { return s.echoGrainPitch; },
                                   [] (S& s, float v) { s.echoGrainPitch = std::round (v); },
                                   [] (float v) { const int st = juce::roundToInt (v); return (st > 0 ? "+" : "") + juce::String (st) + " st"; }, numParse });
                toggleText = tr ("reverse");
                toggleGet = [] (const S& s) { return s.echoGrainReverse; };
                toggleSet = [] (S& s, bool on) { s.echoGrainReverse = on; };
            }
            else if (cur.echoMode == flipper::fx::EchoMode::digital)
            {
                toggleText = tr ("ping-pong");
                toggleGet = [] (const S& s) { return s.echoPingPong; };
                toggleSet = [] (S& s, bool on) { s.echoPingPong = on; };
            }
            break;
        }
        case 6:  // space: full parity (model, decay, pre-delay, tone, stereo, flux)
            segLabels = { tr ("room", "rack"), tr ("hall", "rack"), tr ("galaxy", "rack"), tr ("light", "rack"), tr ("tiny", "rack") };
            segGet = [] (const S& s) { return (int) s.spaceModel; };
            segSet = [] (S& s, int i) { s.spaceModel = (flipper::fx::SpaceModel) i; };
            knobs.push_back ({ "decay", 0.0f, 1.0f, 0.01f, 0.5f, [] (const S& s) { return s.spaceDecay; }, [] (S& s, float v) { s.spaceDecay = v; }, pct, pctParse });
            knobs.push_back ({ "pre-delay", 0.0f, 250.0f, 1.0f, 0.0f, [] (const S& s) { return s.spacePredelay; }, [] (S& s, float v) { s.spacePredelay = v; },
                               [] (float v) { return juce::String (juce::roundToInt (v)) + " ms"; }, numParse });
            knobs.push_back ({ "tone", -1.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.spaceTone; }, [] (S& s, float v) { s.spaceTone = v; }, signedPct, pctParse });
            knobs.push_back ({ "stereo", 0.0f, 2.0f, 0.01f, 1.0f, [] (const S& s) { return s.spaceStereo; }, [] (S& s, float v) { s.spaceStereo = v; }, pct, pctParse });
            knobs.push_back ({ "variation", 0.0f, 1.0f, 0.01f, 0.0f, [] (const S& s) { return s.spaceFlux; }, [] (S& s, float v) { s.spaceFlux = v; }, pct, pctParse });
            break;
        default: break;
    }
    fxSeg.setVisible (segLabels.size() > 0);
    if (segLabels.size() > 0)
    {
        fxSeg.setLabels (segLabels);
        fxSeg.bind ([read, segGet] { return segGet (read()); },
                    [this, write, segSet] (int i) {
                        write ([segSet, i] (S& s) { segSet (s, i); });
                        if (fxShown == 5)
                        {
                            bindFxRow();
                            resized();
                        }
                        repaint();
                    });
    }
    fxSeg2.setVisible (seg2Labels.size() > 0);
    if (seg2Labels.size() > 0)
    {
        fxSeg2.setLabels (seg2Labels);
        fxSeg2.bind ([read, seg2Get] { return seg2Get (read()); },
                     [this, write, seg2Set] (int i) {
                         write ([seg2Set, i] (S& s) { seg2Set (s, i); });
                         if (fxShown == 5)
                         {
                             bindFxRow();
                             resized();
                         }
                         repaint();
                     });
    }
    const bool showToggle = toggleText.isNotEmpty();
    fxToggle.setVisible (showToggle);
    if (showToggle)
    {
        fxToggle.setText (toggleText);
        fxToggle.bind ([read, toggleGet] { return toggleGet (read()); },
                       [this, write, toggleSet] (bool on) {
                           write ([toggleSet, on] (S& s) { toggleSet (s, on); });
                           fxToggle.repaint();
                       });
        fxToggle.setEnabled (toggleEnabled);
    }
    for (int k = 0; k < 5; ++k)
    {
        auto& kn = fxKnob[(size_t) k];
        kn.setVisible (k < (int) knobs.size());
        if (k >= (int) knobs.size())
            continue;
        const auto d = knobs[(size_t) k];
        widgets::Knob::Custom c;
        c.range = juce::NormalisableRange<float> (d.lo, d.hi, d.step);
        if (d.skewCentre > d.lo && d.skewCentre < d.hi)
            c.range.setSkewForCentre (d.skewCentre);
        c.defaultValue = d.def;
        c.get = [read, d] { return d.get (read()); };
        c.begin = [this] { proc.beginCellTrimGesture(); };
        c.end = [this] { proc.endCellTrimGesture(); };
        c.set = [write, d] (float v) { write ([d, v] (S& s) { d.set (s, v); }); };
        c.setExact = c.set;
        kn.bind (c);
        kn.setBipolar (d.lo < 0.0f && d.hi > 0.0f);
        kn.setCaption (tr (d.caption));
        kn.setTooltip (fxShown != 4 ? juce::String() : tr (k == 0 ? "vary tape drive with the beat"
                                                                 : k == 1 ? "slow pitch drift" : "fast pitch fluctuations"));
        kn.format = d.text;
        kn.parse = d.parse;
        kn.fitRange();
    }
}

juce::Rectangle<int> DrumScreen::fxDialBox (int k) const
{
    return k < 5 ? fxTile[(size_t) k]->getBounds() : sendBounds[(size_t) (k - 5)];
}

bool DrumScreen::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
    {
        if (cellDrag.on)
        {
            cellDrag = {};  // (the drag let go: nothing moves)
            repaint();
            return true;
        }
        if (chosen.count() > 1)
        {
            chosen.reset();
            chosen.set ((size_t) juce::jlimit (0, Kit::numCells - 1, picked));
            sync();
            repaint();
            return true;
        }
    }
    if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'A' || k.getKeyCode() == 'a'))
    {
        selectAll();
        return true;
    }
    return false;
}

void DrumScreen::setOutput (int cell, int output)
{
    if (auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (cell, "output")))
    {
        q->beginChangeGesture();
        q->setValueNotifyingHost (q->convertTo0to1 ((float) juce::jlimit (0, Kit::numOutputs - 1, output)));
        q->endChangeGesture();
    }
}

// the panel's controls edit every picked cell: the knobs by as much as the shown cell moves (each from where it was), a
// typed value or a double-click sets them all; the engine and the choke group set them all alike
void DrumScreen::bindGroup()
{
    auto paramOf = [this] (int cell, const char* what) { return proc.apvts.getParameter (FlipperProcessor::cellParamId (cell, what)); };
    auto value = [paramOf] (int cell, const char* what) {
        auto* q = paramOf (cell, what);
        return q != nullptr ? q->convertFrom0to1 (q->getValue()) : 0.0f;
    };
    for (auto [k, what] : std::initializer_list<std::pair<widgets::Knob*, const char*>> { { &volume, "volume" }, { &pan, "pan" }, { &pitch, "pitch" },
                                                                                          { &attack, "attack" }, { &release, "release" },
                                                                                          { &fxTile[0]->dial, "fx_filter" }, { &fxTile[1]->dial, "fx_punch" },
                                                                                          { &fxTile[2]->dial, "fx_distort" }, { &fxTile[3]->dial, "fx_crush" },
                                                                                          { &fxTile[4]->dial, "fx_tape" }, { &fxDial[5], "send_echo" },
                                                                                          { &fxDial[6], "send_space" } })
    {
        auto* q0 = paramOf (0, what);
        if (q0 == nullptr)
            continue;
        widgets::Knob::Custom c;
        c.range = q0->getNormalisableRange();
        c.defaultValue = q0->convertFrom0to1 (q0->getDefaultValue());
        c.get = [this, value, what] { return value (picked, what); };
        c.begin = [this, paramOf, value, what] {
            proc.beginCellTrimGesture();  // (one undo step for the group)
            groupFrom.clear();
            groupPicked = picked;
            lastGroupWriteMs = 0.0;
            groupValDirty = false;
            for (int cell : selection())
            {
                groupFrom.emplace_back (cell, value (cell, what));
                if (auto* q = paramOf (cell, what))
                    q->beginChangeGesture();
            }
        };
        auto applyGroup = [this, paramOf, value, what] (float v) {
            const auto shown = std::find_if (groupFrom.begin(), groupFrom.end(), [this] (const auto& e) { return e.first == groupPicked; });
            const float by = v - (shown != groupFrom.end() ? shown->second : value (groupPicked, what));
            for (const auto& [cell, from] : groupFrom)
                if (auto* q = paramOf (cell, what))
                {
                    const auto r = q->getNormalisableRange();
                    const float to = cell == groupPicked ? v : r.snapToLegalValue (juce::jlimit (r.start, r.end, from + by));
                    const float norm = q->convertTo0to1 (to);
                    if (std::abs (q->getValue() - norm) > 1.0e-6f)
                        q->setValueNotifyingHost (norm);
                }
        };
        c.end = [this, paramOf, what, applyGroup] {
            if (groupValDirty)
            {
                applyGroup (lastGroupVal);
                groupValDirty = false;
            }
            for (auto& [cell, from] : groupFrom)
                if (auto* q = paramOf (cell, what))
                    q->endChangeGesture();
            groupFrom.clear();
            proc.endCellTrimGesture();
        };
        c.set = [this, applyGroup] (float v) {
            lastGroupVal = v;
            const double nowMs = juce::Time::getMillisecondCounterHiRes();
            if (groupFrom.size() > 1 && nowMs - lastGroupWriteMs < 12.0)
            {
                groupValDirty = true;
                return;
            }
            lastGroupWriteMs = nowMs;
            groupValDirty = false;
            applyGroup (v);
        };
        // (a typed value or a double-click: every picked cell to it)
        c.setExact = [this, paramOf, what] (float v) {
            for (int cell : selection())
                if (auto* q = paramOf (cell, what))
                {
                    const float norm = q->convertTo0to1 (v);
                    if (std::abs (q->getValue() - norm) > 1.0e-6f)
                        q->setValueNotifyingHost (norm);
                }
        };
        k->bind (c);
        auto* q = q0;
        k->format = [q] (float v) {
            const auto label = q->getLabel();
            return q->getText (q->convertTo0to1 (v), 32) + (label.isNotEmpty() ? " " + label : juce::String());
        };
        k->formatKey = "param text and label: " + q->getParameterID();  // (the parameter's own words: measureFit keeps its widest)
        k->parse = [q] (const juce::String& t) -> std::optional<float> {
            if (! t.containsAnyOf ("0123456789") && ! t.containsIgnoreCase ("inf") && t.trim() != "C")
                return std::nullopt;
            return q->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, q->getValueForText (t)));
        };
        k->fitRange();
    }
    engine.bind (
        [this] {
            // the picked cells' common choice; none shown when they differ. Rows: clean, m60, 1200, a10, spc (kinds
            // 0, 1, 2, 4, 3: rows 3 and 4 swap)
            const int v = proc.cellSettings (picked).engine;
            for (int cell : selection())
                if (proc.cellSettings (cell).engine != v)
                    return -1;
            return v == 3 ? 4 : (v == 4 ? 3 : v);
        },
        [this, paramOf] (int row) {
            const int i = row == 3 ? 4 : (row == 4 ? 3 : row);
            proc.beginCellTrimGesture();
            for (int cell : selection())
            {
                if (i == 4)
                    proc.setCellE16 (cell, true);
                else
                {
                    proc.setCellE16 (cell, false);
                    if (auto* q = paramOf (cell, "engine"))
                    {
                        q->beginChangeGesture();
                        q->setValueNotifyingHost (q->convertTo0to1 ((float) i));
                        q->endChangeGesture();
                    }
                }
            }
            proc.endCellTrimGesture();
            sync();
            repaint();
        });
    choke.bind (
        [this, value] {
            const int v = juce::roundToInt (value (picked, "choke"));
            for (int cell : selection())
                if (juce::roundToInt (value (cell, "choke")) != v)
                    return -1;
            return v;
        },
        [this, paramOf] (int i) {
            proc.beginCellTrimGesture();
            for (int cell : selection())
                if (auto* q = paramOf (cell, "choke"))
                {
                    q->beginChangeGesture();
                    q->setValueNotifyingHost (q->convertTo0to1 ((float) i));
                    q->endChangeGesture();
                }
            proc.endCellTrimGesture();
            sync();
            repaint();
        });
}

void DrumScreen::bindPicked()
{
    // (0.6.4) the controls follow the shown cell by themselves (bindGroup); they only show it anew
    for (auto* c : std::initializer_list<juce::Component*> { &volume, &pan, &pitch, &attack, &release, &engine, &choke })
        c->repaint();
    sync();
}

void DrumScreen::sync()
{
    bool any = false;
    {
        // (0.7.1) the preview's playhead on the cell's wave: drawn again when it moved a pixel
        const double pf = proc.previewFrame (proc.cellSample (picked).get());
        const float x = pf >= 0.0 ? std::round (wave.xOf ((int64_t) pf)) : -1.0f;
        if (x != previewXSeen)
        {
            previewXSeen = x;
            wave.repaint();
        }
    }
    {
        uint32_t cells = 0;  // (0.7.1) MIDI learn's cell controls move these
        for (int c : selection())
            cells |= 1u << c;
        proc.setDrumSelection (cells, picked);
    }
    if (const bool has = proc.cellSample (picked) != nullptr; previewKey.isVisible() != has)
    {
        previewKey.setVisible (has);
        any = true;
    }
    if (const auto tip = iconTip ("preview", "hold to hear the whole file"); previewKey.getTooltip() != tip)
        previewKey.setTooltip (tip);
    // (레네, after 0.7.2: "드럼킷에서 연주를 하면 좀 버벅거리는데 ... 프레임이 떨어지는게 보이고") a hit and its flash going out
    // repaint that cell alone (every hit and every frame of a flash repainted the whole screen: the panel, the wave,
    // every cell); a name that changed, the cell too
    repaintedForTests = {};
    if (exportingSeen != proc.exportingWavKit())
    {
        exportingSeen = proc.exportingWavKit();
        kitMenuKey.setTooltip (exportingSeen ? tu ("exporting WAV kit…") : tr ("new kit, open, save or export WAV kit"));
        repaintedForTests = exportStatusBounds();
        repaint (repaintedForTests);
    }
    int lastHit = -1;
    for (int c = 0; c < Kit::numCells; ++c)
    {
        bool cellChanged = false;
        const auto h = proc.cellHits (c);
        if (h != hitsSeen[(size_t) c])
        {
            hitsSeen[(size_t) c] = h;
            flash[(size_t) c] = 1.0f;
            cellChanged = true;
            if (h != hitsAtPick[(size_t) c])
                lastHit = c;
        }
        else if (flash[(size_t) c] > 0.0f)
        {
            flash[(size_t) c] = std::max (0.0f, flash[(size_t) c] - 0.12f);
            cellChanged = true;
        }
        const auto s = proc.cellSample (c);
        const auto n = s != nullptr ? s->name : juce::String();
        if (n != names[c])
        {
            names.set (c, n);
            cellChanged = true;
        }
        if (cellChanged)
        {
            const auto area = cellBounds (c).expanded (5.0f).getSmallestIntegerContainer();  // (its pick ring and drop)
            repaintedForTests = repaintedForTests.getUnion (area);
            repaint (area);
        }
    }
    const auto set = proc.cellSettings (picked);
    // (0.7.0) an output the DAW has off: said (the cell plays on output 1); (0.7.1) an AU: how to get outputs 2 - 16
    {
        const auto tip = proc.outputsUnknown() ? tr ("outputs 2 to 16 need flipper inserted as a multi-output instrument in the DAW, and \"inserted as multi-output\" on "
                                                     "(the settings, or a cell's output menu); off, every cell plays on output 1")
                                               : tr ("outputs 2 to 16: connect that output in the DAW (to a mixer track, or as another track's input); "
                                                     "a cell on an output the DAW has off plays on output 1");
        if (output.getTip() != tip)
            output.setTip (tip);
    }
    const auto out = tr ("output %d").replace ("%d", juce::String (set.output + 1))
                     + (! proc.outputOn (set.output) ? " " + tr ("(off: on 1)")
                        : (set.output > 0 && proc.outputsUnknown() ? " " + tr ("(multi-output insert only)") : juce::String()));
    if (output.getText() != out)
        output.setText (out);
    allKey.setOn (chosen.all());
    const int many = (int) selection().size();
    const auto t = many > 1 ? tr ("%d cells").replace ("%d", juce::String (many)) + juce::String::fromUTF8 (" \xc2\xb7 ")
                                  + tr ("cell %d").replace ("%d", juce::String (picked + 1)) + " " + tr ("shown")
                            : tr ("edit cell %d").replace ("%d", juce::String (picked + 1)) + juce::String::fromUTF8 (" \xc2\xb7 ")
                                  + noteName (proc.getZoneStart (FlipperProcessor::Zone::drum) + picked) + " ("
                                  + juce::String (proc.getZoneStart (FlipperProcessor::Zone::drum) + picked) + ")"
                                  + (names[picked].isNotEmpty() ? juce::String::fromUTF8 (" \xc2\xb7 ") + names[picked] : juce::String());
    const float nd = proc.cellNormDb (picked);
    const auto nt = std::abs (nd) >= 0.05f ? (nd > 0.0f ? "+" : "") + juce::String (nd, 1) + " dB" : juce::String();
    // (the panel's title and the normalize words: the panel's own repaint)
    bool panel = false;
    if (nt != normText)
    {
        normText = nt;
        panel = true;
    }
    if (t != title)
    {
        title = t;
        panel = true;
    }
    {
        // (0.7.0) the keys and knobs say how many cells they change when several are picked
        const auto sel = selection();
        bool anyHas = false;
        for (const int c : sel)
            anyHas = anyHas || names[c].isNotEmpty();
        clearKey.setEnabled (anyHas);
        const auto cells = [&] (const juce::String& what) {
            return many > 1 ? what + " (" + tr ("%d cells").replace ("%d", juce::String (many)) + ")" : what;
        };
        const auto tips = std::array<juce::String, 3> { cells (tr ("truncate") + ": " + tr ("keeps only start to end")),
                                                        cells (tr ("normalize") + ": " + tr ("the loudest point from start to end up to 0 dB")),
                                                        many > 1 ? cells (tr ("clear", "cell")) : juce::String() };
        if (truncateKey.getTooltip() != tips[0])
            truncateKey.setTooltip (tips[0]);
        if (normalizeKey.getTooltip() != tips[1])
            normalizeKey.setTooltip (tips[1]);
        if (clearKey.getTooltip() != tips[2])
            clearKey.setTooltip (tips[2]);
        const auto knobTip = many > 1 ? tr ("%d cells: dragging moves them all by the same amount, a typed number sets them all to it").replace ("%d", juce::String (many))
                                      : juce::String();
        for (auto* k : { &volume, &pitch, &attack, &release })
            if (k->getTooltip() != knobTip)
                k->setTooltip (knobTip);
        uint32_t loads = 0;
        for (int c = 0; c < Kit::numCells; ++c)
            loads |= proc.cellLoading (c) ? 1u << c : 0u;
        if (loads != loadingSeen)
        {
            loadingSeen = loads;
            any = true;
        }
    }
    for (int k = 0; k < 5; ++k)
    {
        auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (picked, FlipperProcessor::cellInsertIds[k]));
        const float v = q != nullptr ? q->convertFrom0to1 (q->getValue()) : 0.0f;
        juce::String lbl;
        if (k == 0)
        {
            const auto ftype = proc.cellFx (picked).filterType;
            const char* fnames[] { "LP ", "BP ", "HP " };
            const double hz = flipper::fx::filterCutoffHz (ftype, v);
            const auto hzStr = hz < 1000.0 ? juce::String (juce::roundToInt (hz))
                             : (hz < 9950.0 ? juce::String (hz / 1000.0, 1) + "k" : juce::String (juce::roundToInt (hz / 1000.0)) + "k");
            lbl = juce::String (fnames[(int) ftype]) + (v <= 0.0f ? tr ("open", "filter") : hzStr);
        }
        else
            lbl = juce::String (juce::roundToInt (v * 100.0f)) + " %";
        fxTile[(size_t) k]->setState (lbl, v > 0.0f, k == fxShown);
    }
    // Keep Echo detail row synced when Undo/Redo or project load flips echoSync or echoMode
    if (fxShown == 5)
    {
        const auto& ret = proc.kitReturns();
        if ((int) ret.echoMode != echoModeSeen || (ret.echoSync ? 1 : 0) != echoSyncSeen)
        {
            bindFxRow();
            resized();
            repaint();
        }
    }
    {
        // the wave and the numbers follow the cell's sample and its start and end
        const auto s = proc.cellSample (picked);
        const auto t = proc.cellTrim (picked);
        const uint64_t id = s != nullptr ? s->id : 0;
        const std::pair<float, float> fades { set.attackMs, set.releaseMs };
        if (t != trimSeen || id != sampleSeen || fades != fadeSeen)
        {
            trimSeen = t;
            sampleSeen = id;
            fadeSeen = fades;
            wave.repaint();
            startField.repaint();
            endField.repaint();
        }
        const bool hasChops = proc.sample() != nullptr && proc.sliceCount() > 0;
        fromChopsKey.setEnabled (hasChops);
        FlipperTooltips::setWhyOff (fromChopsKey, tr ("chop a sample on the sampler screen first."));
        const bool has = s != nullptr;
        truncateKey.setEnabled (has && (t.first > 0 || t.second < s->audio.frames()));
        normalizeKey.setEnabled (has);
        reverseToggle.setEnabled (has);
        const bool canStep = proc.canStepCellInFolder (picked);
        prevSampleKey.setEnabled (canStep);
        nextSampleKey.setEnabled (canStep);
        const auto stepWhy = has ? tr ("no other audio files in this sample's folder.") : tr ("load a sample first.");
        FlipperTooltips::setWhyOff (prevSampleKey, stepWhy);
        FlipperTooltips::setWhyOff (nextSampleKey, stepWhy);
        // (0.7.1 sweep) off: why, in their tips
        FlipperTooltips::setWhyOff (truncateKey, has ? tr ("set a start or an end first: it keeps only start to end.") : tr ("load a sample first."));
        FlipperTooltips::setWhyOff (normalizeKey, tr ("load a sample first."));
        startField.setEnabled (has);
        endField.setEnabled (has);
        // Disable cell-scoped sound & insert/send controls when the selected cell is empty
        for (auto* ctrl : std::initializer_list<juce::Component*> { &volume, &pan, &pitch, &attack, &release, &engine, &choke,
                                                                    fxTile[0].get(), fxTile[1].get(), fxTile[2].get(), fxTile[3].get(), fxTile[4].get(),
                                                                    &fxDial[5], &fxDial[6] })
            ctrl->setEnabled (has);
        const bool detailOn = fxShown >= 5 || has;  // kit-wide Echo/Space returns stay inspectable anytime
        fxSeg.setEnabled (detailOn);
        fxSeg2.setEnabled (detailOn);
        fxToggle.setEnabled (detailOn);
        for (auto& kn : fxKnob)
            kn.setEnabled (detailOn);
    }
    // (0.7.0 sweep) the knobs, the detail row and the cells' dots and tags as they are now (undo, automation, MIDI)
    auto bits = [] (float v) { return (uint64_t) std::bit_cast<uint32_t> (v) | ((uint64_t) 1 << 40); };
    for (auto* k : { &volume, &pan, &pitch, &attack, &release, &fxDial[5], &fxDial[6], &fxKnob[0], &fxKnob[1], &fxKnob[2], &fxKnob[3], &fxKnob[4] })
        repaintWhenChanged (*k, bits (k->getValue()));
    for (auto& t : fxTile)
        repaintWhenChanged (t->dial, bits (t->dial.getValue()));
    repaintWhenChanged (fxSeg, (uint64_t) (fxSeg.getSelected() + 2));
    repaintWhenChanged (fxSeg2, (uint64_t) (fxSeg2.getSelected() + 2));
    repaintWhenChanged (fxToggle, (uint64_t) (fxToggle.isOn() ? 2 : 1));
    repaintWhenChanged (reverseToggle, (uint64_t) (proc.isCellReverse (picked) ? 2 : 1));
    repaintWhenChanged (engine, (uint64_t) (engine.getSelected() + 2));  // (they were drawn again every tick)
    repaintWhenChanged (choke, (uint64_t) (choke.getSelected() + 2));
    for (int k = 5; k < 7; ++k)
    {
        auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (picked, k == 5 ? "send_echo" : "send_space"));
        const int on = q != nullptr && q->getValue() > 0.0f ? 1 : 0;
        auto& seen = sendOnSeen[(size_t) (k - 5)];
        if (seen >= 0 && seen != on)
        {
            const auto& kn = fxDial[(size_t) k];
            repaint (kn.getX() - sendIcon, kn.getY(), sendIcon, kn.getHeight());  // (its icon, painted here)
        }
        seen = on;
    }
    const uint16_t muteBits = proc.kitMuteBits();
    const uint16_t soloBits = proc.kitSoloBits();
    for (int c = 0; c < Kit::numCells; ++c)
    {
        const auto cs = proc.cellSettings (c);
        const uint64_t mBit = (muteBits & (1u << c)) != 0 ? 1ull : 0ull;
        const uint64_t sBit = (soloBits & (1u << c)) != 0 ? 1ull : 0ull;
        const uint64_t anySolo = soloBits != 0 ? 1ull : 0ull;
        const uint64_t volQ = (uint64_t) juce::jlimit (0, 2000, juce::roundToInt ((cs.volumeDb + 60.0f) * 10.0f));
        const uint64_t shows = ((uint64_t) cs.engine + 1) | ((uint64_t) (cs.output + 1) << 8) | ((uint64_t) (cs.choke + 1) << 16)
                               | (mBit << 24) | (sBit << 25) | (anySolo << 26) | (volQ << 28);
        if (cellSeen[(size_t) c] != 0 && cellSeen[(size_t) c] != shows && ! any)
            repaint (cellBounds (c).expanded (4.0f).getSmallestIntegerContainer());
        cellSeen[(size_t) c] = shows;
    }
    // (레네, after 0.7.2: "c3을 누르면 c3 샘플, c#3을 누르면 c#3샘플로 나오게") the panel follows the cell played, a note
    // or a click, once a frame (the last of a roll); several cells picked stay picked
    if (! proc.isHostPlaying() && groupFrom.empty() && lastHit >= 0 && lastHit != picked
        && chosen.count() <= 1 && names[lastHit].isNotEmpty())
        pick (lastHit);
    if (any)
    {
        repaintedForTests = getLocalBounds();
        repaint();
    }
    else if (panel)
    {
        repaintedForTests = repaintedForTests.getUnion (panelArea().expanded (8));
        repaint (panelArea().expanded (8));
    }
}

void DrumScreen::repaintWhenChanged (juce::Component& c, uint64_t shows)
{
    const auto [it, added] = shownSeen.try_emplace (&c, shows);
    if (added || it->second == shows)
        return;  // (the first time: it was drawn as it is now)
    it->second = shows;
    c.repaint();
}

juce::Rectangle<int> DrumScreen::panelArea() const { return getLocalBounds().withTrimmedLeft (gridWidth + 16).withTrimmedRight (18).reduced (0, 6); }  // (0.6.4: the window's right margin)

juce::Rectangle<float> DrumScreen::cellBounds (int cell) const
{
    // 4 x 4, cell 1 at the bottom left, sitting cleanly below the 24 px Kit Bar
    const auto g = getLocalBounds().withWidth (gridWidth).withTrimmedLeft (18).withTrimmedTop (40).withTrimmedBottom (10).toFloat();
    constexpr float gap = 8.0f;
    const float w = (g.getWidth() - 3.0f * gap) / 4.0f, h = (g.getHeight() - 3.0f * gap) / 4.0f;
    const int col = cell % 4, row = 3 - cell / 4;
    return { std::round (g.getX() + (float) col * (w + gap)), std::round (g.getY() + (float) row * (h + gap)), std::round (w), std::round (h) };
}

int DrumScreen::cellAt (juce::Point<float> p) const
{
    for (int c = 0; c < Kit::numCells; ++c)
        if (cellBounds (c).contains (p))
            return c;
    return -1;
}

juce::Colour DrumScreen::cellColour (int cell) const { return theme::sliceColour (cell, 0.5f, theme::PadColours::sixteen); }

juce::Rectangle<float> DrumScreen::mutePillBounds (int cell) const
{
    const auto inner = cellBounds (cell).reduced (9.0f, 11.0f);
    return { inner.getRight() - 37.0f, inner.getY() + 1.0f, 17.0f, 15.0f };
}

juce::Rectangle<float> DrumScreen::soloPillBounds (int cell) const
{
    const auto inner = cellBounds (cell).reduced (9.0f, 11.0f);
    return { inner.getRight() - 17.0f, inner.getY() + 1.0f, 17.0f, 15.0f };
}

juce::Rectangle<float> DrumScreen::waveHitBounds (int cell) const
{
    const auto inner = cellBounds (cell).reduced (9.0f, 11.0f);
    const float waveTop = inner.getY() + 42.0f;
    const float waveBot = inner.getBottom() - 23.0f;  // leave room for both routing lines
    if (waveBot - waveTop < 12.0f)
        return {};
    return { inner.getX(), waveTop, inner.getWidth(), waveBot - waveTop };
}

void DrumScreen::resized()
{
    // (0.6.4) one column: title, keys, wave, numbers, sound, machine, choke group, fades, the insert tiles and the
    // picked one's row, then the sends. (레네: no dead band at the bottom) laid out once tight, then again with the
    // room left spread over the gaps between the groups and a taller wave; the room counts the tallest detail row
    // (two lines), so switching tiles never moves what is above them
    const auto p = panelArea();
    const int x = p.getX();
    int y = 0, detailH = 0;
    auto row = [&] (std::initializer_list<widgets::Knob*> knobs) {
        int kx = x;
        int h = 0;
        for (auto* k : knobs)
        {
            k->setBounds (kx, y, k->getIdealWidth(), k->getIdealHeight());
            kx += std::max (96, k->getIdealWidth() + 12);
            h = std::max (h, k->getIdealHeight());
        }
        y += h + 4;
    };
    // the shown one's row: compact 2-row budget so Echo (4 modes + sync + toggle + 4 knobs) and Space (5 models + 5 knobs)
    // NEVER wrap onto a 3rd row outside panelArea() or overlap hintBox
    auto detailRow = [&] {
        const int from = y;
        const int maxW = p.getWidth();
        int fx = x;
        int lineH = 0;

        // Row 1: choice segs + optional mode toggle (e.g. Echo: [tape|digital|grain|chip] [sync|ms] [reverse/ping-pong])
        const bool hasSeg1 = fxSeg.isVisible();
        const bool hasSeg2 = fxSeg2.isVisible();
        const bool hasToggle = fxToggle.isVisible();
        if (hasSeg1 || hasSeg2 || hasToggle)
        {
            int w1 = hasSeg1 ? fxSeg.getIdealWidth() : 0;
            int w2 = hasSeg2 ? fxSeg2.getIdealWidth() : 0;
            int wt = hasToggle ? fxToggle.getIdealWidth() : 0;
            const int count1 = (hasSeg1 ? 1 : 0) + (hasSeg2 ? 1 : 0) + (hasToggle ? 1 : 0);
            constexpr int g1 = 6;
            const int total1 = w1 + w2 + wt + std::max (0, count1 - 1) * g1;
            if (total1 > maxW && hasSeg1)
            {
                const int overflow = total1 - maxW;
                const int minSeg1 = std::max (120, w1 - overflow);
                w1 = std::min (w1, minSeg1);
            }
            auto put1 = [&] (juce::Component& c, int w, int h) {
                const int cw = std::min (w, std::max (0, p.getRight() - fx));
                c.setBounds (fx, y, cw, h);
                fx += cw + g1;
                lineH = std::max (lineH, h);
            };
            if (hasSeg1)
                put1 (fxSeg, w1, widgets::size::compact);
            if (hasSeg2)
                put1 (fxSeg2, w2, widgets::size::compact);
            if (hasToggle)
                put1 (fxToggle, wt, widgets::size::compact);
        }

        // Collect visible knobs; if Space (5 knobs) has room on Row 1 next to fxSeg, place the 1st knob on Row 1
        // so the remaining 4 knobs sit cleanly on Row 2 (always <= 2 rows!)
        std::vector<widgets::Knob*> visKnobs;
        for (auto& kn : fxKnob)
            if (kn.isVisible())
                visKnobs.push_back (&kn);

        size_t knobStart = 0;
        if (! visKnobs.empty())
        {
            const int rem1 = p.getRight() - fx;
            const int firstW = visKnobs[0]->getIdealWidth();
            // Place first knob(s) on Row 1 when there are 5 knobs (Space) or when all knobs fit on Row 1 (e.g. Tape/Punch)
            int allW = 0;
            for (size_t i = 0; i < visKnobs.size(); ++i)
                allW += visKnobs[i]->getIdealWidth() + (i > 0 ? 8 : 0);
            if (fx == x || allW <= rem1 || (visKnobs.size() >= 5 && rem1 >= std::min (firstW, 68)))
            {
                const size_t limit = (fx == x || allW <= rem1) ? visKnobs.size() : 1;
                for (size_t i = 0; i < limit; ++i)
                {
                    const int kw = std::min (visKnobs[i]->getIdealWidth(), std::max (0, p.getRight() - fx));
                    const int kh = visKnobs[i]->getIdealHeight();
                    visKnobs[i]->setBounds (fx, y + (std::max (lineH, kh) - kh) / 2, kw, kh);
                    fx += kw + 8;
                    lineH = std::max (lineH, kh);
                    ++knobStart;
                }
            }
        }

        // Row 2: remaining knobs (at most 4) — adaptive gap (4..10 px) + gentle width cap so they ALWAYS fit on 1 row!
        if (knobStart < visKnobs.size())
        {
            if (lineH > 0)
            {
                y += lineH + 4;
                lineH = 0;
            }
            const size_t n2 = visKnobs.size() - knobStart;
            int sumW = 0;
            for (size_t i = knobStart; i < visKnobs.size(); ++i)
                sumW += visKnobs[i]->getIdealWidth();
            const int gap2 = n2 > 1 ? juce::jlimit (4, 10, (maxW - sumW) / (int) (n2 - 1)) : 0;
            const int availForKnobs = maxW - (int) (n2 > 1 ? (n2 - 1) * (size_t) gap2 : 0);
            fx = x;
            for (size_t i = knobStart; i < visKnobs.size(); ++i)
            {
                int kw = visKnobs[i]->getIdealWidth();
                if (sumW > availForKnobs && sumW > 0)
                    kw = std::max (52, (kw * availForKnobs) / sumW);
                kw = std::min (kw, std::max (0, p.getRight() - fx));
                const int kh = visKnobs[i]->getIdealHeight();
                visKnobs[i]->setBounds (fx, y, kw, kh);
                fx += kw + gap2;
                lineH = std::max (lineH, kh);
            }
        }

        y += lineH;
        detailH = y - from;
    };
    auto lay = [&] (int sp, int waveH, bool keepRoom) {
        // (Flipper 2.0) Top-down Kit Bar above the 4x4 grid frees the entire right cell title row!
        const int kitY = 8;
        kitMenuKey.setBounds (18, kitY, kitMenuKey.getIdealWidth(), 24);
        allKey.setBounds (gridWidth - allKey.getIdealWidth(), kitY, allKey.getIdealWidth(), 24);
        fromChopsKey.setBounds (allKey.getX() - 6 - fromChopsKey.getIdealWidth(), kitY, fromChopsKey.getIdealWidth(), 24);

        y = p.getY() + 24 + 3 + 6;
        loadKey.setBounds (x, y, loadKey.getIdealWidth(), widgets::size::compact);
        prevSampleKey.setBounds (loadKey.getRight() + 4, y, 22, widgets::size::compact);
        nextSampleKey.setBounds (prevSampleKey.getRight() + 2, y, 22, widgets::size::compact);
        clearKey.setBounds (nextSampleKey.getRight() + 6, y, clearKey.getIdealWidth(), widgets::size::compact);
        previewKey.setBounds (p.getX(), p.getY(), 30, 24);
        const int toolW = widgets::size::compact;
        normalizeKey.setBounds (p.getRight() - toolW, y, toolW, widgets::size::compact);
        truncateKey.setBounds (normalizeKey.getX() - 5 - toolW, y, toolW, widgets::size::compact);
        reverseToggle.setBounds (truncateKey.getX() - 5 - toolW, y, toolW, widgets::size::compact);
        y += widgets::size::compact + 4 + sp;
        wave.setBounds (x, y, p.getWidth(), waveH);
        y += waveH + 4;
        startField.setBounds (x, y, startField.getIdealWidth(), startField.getIdealHeight());
        endField.setBounds (startField.getRight() + 24, y, endField.getIdealWidth(), endField.getIdealHeight());
        y += startField.getIdealHeight() + 8 + sp;
        // One fixed row, including mixed selections. Leave the recovered height to the trim display.
        const int h = volume.getIdealHeight();
        volume.setBounds (x, y, 92, h);
        pan.setBounds (x + 96, y, 72, h);
        pitch.setBounds (x + 172, y, p.getWidth() - 268, h);
        choke.setBounds (p.getRight() - 92, y, 92, h);
        y += h + 4;
        y += 17 + sp;  // (the machine's caption)
        engine.setBounds (x, y, p.getWidth(), engine.getIdealHeight());
        y += engine.getIdealHeight() + 6 + sp;
        row ({ &attack, &release });
        output.setBounds (x, y, 0, 0);
        y += 17 + sp;  // (fx: its caption)
        // (Flipper 2.0 ZERO-JUMP layout) Fixed 5 insert tiles -> Fixed 2 sends -> ONE fixed-height unified FX detail panel below!
        // Clicking between filter..tape and echo/space NEVER moves a single button vertically.
        constexpr int gap = 5;
        const int tw = (p.getWidth() - 4 * gap) / 5, th = RackTile::height + 10;
        for (int k = 0; k < 5; ++k)
            fxTile[(size_t) k]->setBounds (x + k * (tw + gap), y, tw, th);
        y += th + 8;
        sendsRule = y;
        y += 4 + 16;  // (the sends' heading)
        constexpr int sendPad = 5;
        const int column = p.getWidth() / 2;
        const int sendW = std::min (column - 6, std::max (fxDial[5].getIdealWidth(), fxDial[6].getIdealWidth()) + sendIcon + 2 * sendPad);
        const int sendH = std::max (fxDial[5].getIdealHeight(), fxDial[6].getIdealHeight()) + 4;
        for (int i = 0; i < 2; ++i)
        {
            auto& kn = fxDial[(size_t) (5 + i)];
            const auto box = juce::Rectangle<int> (x + i * column, y - 2, sendW, sendH);
            sendBounds[(size_t) i] = box;
            const auto controls = box.reduced (sendPad, 0).withTrimmedLeft (sendIcon);
            kn.setBounds (controls.withSizeKeepingCentre (controls.getWidth(), kn.getIdealHeight()));
        }
        y += sendH + 4;
        const int detailTop = y;
        detailH = 0;
        detailRow();
        // Fixed 2-row detail height reserve so switching between filter/distort/echo/space NEVER shifts the waveform or knobs above!
        const int reserve = keepRoom ? std::max (detailH, widgets::size::compact + 4 + fxKnob[0].getIdealHeight()) : detailH;
        y = detailTop + reserve;
        return y;
    };
    // (short of room, a smaller window: the wave gives it up first, down to 28 px; then the sends follow the row
    // instead of keeping room for its second line)
    // (0.7.0 sweep) the hint's lines kept first (below everything, 12 px under it), so it shows whole or not at all
    constexpr int hintGap = 12;
    const int hintH = hintHeight (p.getWidth());
    int room = p.getBottom() - lay (0, 44, true);
    tightRoom = room;
    const bool hintFits = hintH > 0 && room >= hintH + hintGap;
    if (hintFits)
        room -= hintH + hintGap;
    hintBox = {};
    if (room >= 0)
    {
        const int waveMore = std::min (64, room * 3 / 4);
        const int end = lay ((room - waveMore) / 8, 44 + waveMore, true);
        if (hintFits)
            hintBox = { x, end + hintGap, p.getWidth(), hintH };
    }
    else if (44 + room >= 28)
        lay (0, 44 + room, true);
    else
    {
        const int left = p.getBottom() - lay (0, 44, false);
        lay (0, juce::jlimit (28, 44, 44 + left), false);
    }
}

void DrumScreen::paintBackgroundCached (juce::Graphics& g)
{
    const float s = g.getInternalContext().getPhysicalPixelScaleFactor();
    const int w = (int) std::ceil ((float) getWidth() * s), h = (int) std::ceil ((float) getHeight() * s);
    const int totalH = getParentComponent() != nullptr ? getParentHeight() : getY() + getHeight();
    if (s <= 0.0f || w <= 0 || h <= 0 || w > 8192 || h > 8192)
    {
        theme::paintBackground (g, getLocalBounds().withY (-getY()).withHeight (totalH));
        return;
    }
    auto mix = [] (uint64_t k, uint64_t v) { return (k ^ v) * 0x100000001b3ull; };
    uint64_t key = mix (mix (0xcbf29ce484222325ull, (uint64_t) w << 32 | (uint64_t) h), (uint64_t) getWidth() << 32 | (uint64_t) getHeight());
    key = mix (key, ((uint64_t) getY() << 32) | (uint64_t) totalH);
    key = mix (key, ((uint64_t) (int) theme::skin << 2) | ((uint64_t) (theme::night ? 1 : 0) << 1) | (uint64_t) (theme::sfcVariant ? 1 : 0));
    key = mix (key, (uint64_t) juce::roundToInt (s * 1000.0f));
    key = mix (key, (uint64_t) theme::skin + 1);
    key = mix (key, theme::night ? 2ull : 1ull);
    key = mix (key, theme::sfcVariant ? 4ull : 3ull);
    for (auto c : { theme::paper.getARGB(), theme::dot.getARGB(), theme::mat.texLight, theme::mat.texDark, theme::mat.caseC })
        key = mix (key, (uint64_t) c);
    if (key != bgKey || ! bgCache.isValid())
    {
        bgKey = key;
        bgCache = juce::Image (juce::Image::RGB, w, h, true);
        juce::Graphics bg (bgCache);
        bg.addTransform (juce::AffineTransform::scale (s));
        theme::paintBackground (bg, getLocalBounds().withY (-getY()).withHeight (totalH));
    }
    g.drawImageTransformed (bgCache, juce::AffineTransform::scale (1.0f / s));
}

juce::Rectangle<int> DrumScreen::exportStatusBounds() const
{
    const int left = kitMenuKey.getRight() + 12;
    return { left, kitMenuKey.getY(), std::max (0, fromChopsKey.getX() - 8 - left), kitMenuKey.getHeight() };
}

void DrumScreen::paint (juce::Graphics& g)
{
    // the window's background in the window's phase (its dots line up with the header's)
    paintBackgroundCached (g);
    const auto ink = theme::ink, soft = theme::soft;
    const auto clip = g.getClipBounds().toFloat();
    if (exportingSeen && clip.intersects (exportStatusBounds().toFloat()))
    {
        g.setColour (ink);
        g.setFont (theme::font (theme::text::base, Weight::semibold));
        drawLine (g, tu ("exporting WAV kit…"), exportStatusBounds().toFloat(), juce::Justification::centredLeft, true);
    }
    for (int c = 0; c < Kit::numCells; ++c)
    {
        const auto r = cellBounds (c);
        // (0.7.5, 레네: "heavy in Logic") a cell wholly outside the repaint is not drawn (what it draws reaches 5 px past
        // it: the shadow, the picked rings): a hit's flash repainted its cell, and every frame of it drew all 16
        if (! drawAllForTests && ! clip.intersects (r.expanded (8.0f)))
            continue;
        const bool has = names[c].isNotEmpty();
        const auto col = cellColour (c);
        const bool dark = theme::isDark();
        const bool muted = proc.isCellMuted (c);
        const bool soloed = proc.isCellSolo (c);
        const bool audible = proc.isCellAudible (c);
        constexpr float rad = 6.0f;
        if (has)
        {
            const float fl = flash[(size_t) c];
            const float dimA = audible ? 1.0f : 0.48f;
            g.setColour (juce::Colours::black.withAlpha (dark ? 0.42f : 0.10f));
            theme::fillFace (g, r.translated (0.0f, 1.5f), rad);
            g.setGradientFill (juce::ColourGradient (theme::c (fl > 0.1f ? theme::mat.padPlayHi : theme::mat.padHi), 0.0f, r.getY(),
                                                     theme::c (fl > 0.1f ? theme::mat.padPlayLo : theme::mat.padLo), 0.0f, r.getBottom(), false));
            theme::fillFace (g, r, rad);
            {
                juce::Graphics::ScopedSaveState s (g);
                g.reduceClipRegion (theme::faceShape (r.reduced (0.5f), rad - 0.5f));
                const float washA = ((c == picked ? 0.14f : 0.07f) + 0.24f * fl) * dimA;
                g.setGradientFill (juce::ColourGradient (col.withAlpha (washA), 0.0f, r.getY(), col.withAlpha (0.0f), 0.0f, r.getY() + r.getHeight() * 0.52f, false));
                g.fillRect (r);
            }
            theme::insetShadow (g, r, rad, 1.0f, 0.0f, juce::Colours::white.withAlpha (dark ? 0.07f : 0.85f));
            const juce::Rectangle<float> strip (r.getX() + 8.0f, r.getY() + 5.0f, r.getWidth() - 16.0f, 3.5f);
            g.setColour (col.withAlpha ((0.85f + 0.15f * fl) * dimA));
            theme::fillFace (g, strip, 1.5f);
            g.setColour (c == picked ? (dark ? ink : col.darker (0.35f)) : theme::c (theme::mat.keyEdge));
            theme::strokeFace (g, r.reduced (c == picked ? 0.75f : 0.5f), rad - 0.5f, c == picked ? 1.6f : 1.0f);
            if (chosen[(size_t) c] && chosen.count() > 1)
            {
                g.setColour (theme::pick);
                theme::strokeFace (g, r.expanded (2.0f), rad + 2.0f, 1.5f);
            }
        }
        else
        {
            g.setColour (theme::track);
            theme::fillFace (g, r, rad);
            g.setColour ((c == picked || c == dropOver ? theme::pick : ink).withAlpha (c == picked || c == dropOver ? 0.75f : theme::emptyLineAlpha()));
            theme::strokeFace (g, r.reduced (0.5f), rad - 0.5f, c == picked || c == dropOver ? 1.5f : 1.0f);
        }
        if (c == dropOver)
        {
            g.setColour (theme::pick.withAlpha (0.28f));
            theme::fillFace (g, r, rad);
        }
        const auto inner = r.reduced (9.0f, 11.0f);
        const auto print = ink;
        const float textDim = (! has || audible) ? 1.0f : 0.50f;
        g.setFont (theme::font (theme::text::base, Weight::bold));
        g.setColour (has ? print.withMultipliedAlpha (textDim) : soft.withAlpha (dark ? 0.72f : 0.55f));
        drawLine (g, juce::String (c + 1), inner.withHeight (17.0f).withWidth (24.0f), juce::Justification::centredLeft, false);
        const bool loading = proc.cellLoading (c);
        g.setFont (theme::font (theme::text::small, Weight::medium));
        g.setColour (has ? soft.withMultipliedAlpha (textDim) : soft.withAlpha (dark ? 0.62f : 0.45f));
        drawLine (g, noteName (proc.getZoneStart (FlipperProcessor::Zone::drum) + c), inner.withHeight (17.0f).withTrimmedLeft (24.0f).withTrimmedRight (has ? 40.0f : 0.0f),
                  juce::Justification::centredLeft, false);
        if (has)
        {
            // (Flipper 2.0) Compact Mute (M) and Solo (S) corner pills
            auto drawPill = [&] (juce::Rectangle<float> pr, const char* letter, bool active, juce::Colour activeBg, juce::Colour activeInk) {
                g.setColour (active ? activeBg : ink.withAlpha (dark ? 0.10f : 0.07f));
                g.fillRoundedRectangle (pr, 3.0f);
                g.setColour (active ? activeBg.brighter (0.15f) : theme::c (theme::mat.keyEdge).withMultipliedAlpha (0.75f));
                g.drawRoundedRectangle (pr.reduced (0.4f), 3.0f, 0.8f);
                g.setFont (theme::font (9.5f, Weight::bold));
                g.setColour (active ? activeInk : soft.withAlpha (0.72f));
                g.drawText (letter, pr, juce::Justification::centred, false);
            };
            drawPill (mutePillBounds (c), "M", muted, juce::Colour (0xffe04a42), juce::Colours::white);
            drawPill (soloPillBounds (c), "S", soloed, theme::pick, theme::pick.getPerceivedBrightness() > 0.6f ? juce::Colour (0xff0e1116) : juce::Colours::white);
        }
        auto stripAudioExt = [] (const juce::String& n) -> juce::String {
            const int dot = n.lastIndexOfChar ('.');
            if (dot > 0)
            {
                const auto ext = n.substring (dot + 1).toLowerCase();
                for (const char* k : { "wav", "wave", "aif", "aiff", "flac", "mp3", "ogg", "m4a", "caf", "opus" })
                    if (ext == k)
                        return n.substring (0, dot);
            }
            return n;
        };
        g.setFont (theme::font (has ? 12.2f : theme::text::small, has ? Weight::semibold : Weight::medium));
        g.setColour (has ? print.withAlpha (0.94f * textDim) : soft.withAlpha (dark ? 0.62f : 0.45f));
        g.drawFittedText (loading ? tr ("loading...") : (has ? stripAudioExt (names[c]) : emptyWord),
                          inner.withTrimmedTop (20.0f).withHeight (has ? 22.0f : inner.getHeight() - 34.0f).toNearestInt(), juce::Justification::topLeft, has ? 1 : 2, 0.85f);
        if (has)
        {
            // (Flipper 2.0) Cached mini one-shot waveform silhouette inside the pad (zero per-frame resampling)
            if (const auto samplePtr = proc.cellSample (c); samplePtr != nullptr && samplePtr->audio.frames() > 0)
            {
                const auto [ta, tb] = proc.cellTrim (c);
                auto& mw = miniWaves[(size_t) c];
                if (mw.sampleId != samplePtr->id || mw.a != ta || mw.b != tb)
                {
                    mw.sampleId = samplePtr->id;
                    mw.a = ta;
                    mw.b = tb;
                    const int64_t span = std::max<int64_t> (1, tb - ta);
                    float peakMax = 0.001f;
                    for (int b = 0; b < (int) mw.bars.size(); ++b)
                    {
                        const int64_t f0 = ta + (span * b) / (int64_t) mw.bars.size();
                        const int64_t f1 = std::max (f0 + 1, ta + (span * (b + 1)) / (int64_t) mw.bars.size());
                        const auto [lo, hi] = samplePtr->peaks.range (f0, f1, samplePtr->audio);
                        const float mag = std::max (std::abs (lo), std::abs (hi));
                        mw.bars[(size_t) b] = mag;
                        peakMax = std::max (peakMax, mag);
                    }
                    const float inv = 1.0f / peakMax;
                    for (float& v : mw.bars)
                        v = juce::jlimit (0.08f, 1.0f, v * inv);
                }
                const auto wr = waveHitBounds (c);
                if (! wr.isEmpty())
                {
                    const auto csNow = proc.cellSettings (c);
                    const float gainVis = csNow.volumeDb <= -59.5f
                                              ? 0.06f
                                              : juce::jlimit (0.14f, 1.32f, std::pow (10.0f, juce::jlimit (-28.0f, 12.0f, csNow.volumeDb) / 36.0f));
                    const float cy = wr.getCentreY();
                    const float halfH = wr.getHeight() * 0.48f;
                    const float step = wr.getWidth() / (float) mw.bars.size();
                    const float barW = std::max (1.5f, step - 1.3f);
                    const float fl = flash[(size_t) c];
                    const bool draggingThis = waveGain.active && waveGain.cell == c;
                    if (draggingThis)
                    {
                        g.setColour (col.withAlpha (dark ? 0.14f : 0.10f));
                        g.fillRoundedRectangle (wr.expanded (2.0f, 1.0f), 3.0f);
                    }
                    g.setColour (col.withAlpha ((draggingThis ? 0.72f : (0.28f + 0.34f * fl)) * textDim));
                    for (int b = 0; b < (int) mw.bars.size(); ++b)
                    {
                        const float scaled = std::min (1.0f, mw.bars[(size_t) b] * gainVis);
                        const float bh = std::max (1.8f, scaled * halfH * 2.0f);
                        g.fillRoundedRectangle (wr.getX() + (float) b * step, cy - bh * 0.5f, barW, bh, 0.75f);
                    }
                    if (draggingThis)
                    {
                        const juce::String dbStr = csNow.volumeDb <= -59.5f
                                                       ? "-inf"
                                                       : ((csNow.volumeDb > 0.05f ? "+" : "") + juce::String (csNow.volumeDb, 1) + " dB");
                        const auto pill = wr.withSizeKeepingCentre (std::min (wr.getWidth(), 54.0f), 16.0f);
                        g.setColour (theme::c (theme::mat.disp).withAlpha (0.90f));
                        g.fillRoundedRectangle (pill, 4.0f);
                        g.setColour (col.withAlpha (0.85f));
                        g.drawRoundedRectangle (pill.reduced (0.4f), 4.0f, 0.9f);
                        g.setFont (flipperfonts::get (flipperfonts::Family::greyLcd, 9.5f, Weight::semibold));
                        g.setColour (theme::c (theme::mat.dispInk));
                        g.drawText (dbStr, pill, juce::Justification::centred, false);
                    }
                }
            }
            // (Flipper 2.0) Sleek Y2K dot-matrix engine chip badge (clean / m60 / 1200 / spc / sfc)
            const auto set = proc.cellSettings (c);
            const auto ec = engineColour (set.engine);
            const char* const engName = set.engine == 0 ? "clean"
                                      : set.engine == 1 ? "m60"
                                      : set.engine == 2 ? "1200"
                                      : set.engine == 3 ? "spc"
                                                        : "e16+";
            const juce::Rectangle<float> badge (std::round (inner.getX()), std::round (inner.getBottom() - 14.0f), 40.0f, 14.0f);
            g.setColour (ec.withAlpha ((dark ? 0.24f : 0.16f) * textDim));
            g.fillRoundedRectangle (badge, 3.5f);
            g.setColour (ec.withAlpha (0.60f * textDim));
            g.drawRoundedRectangle (badge.reduced (0.4f), 3.5f, 0.85f);
            g.setFont (theme::font (9.5f, Weight::semibold));
            g.setColour (dark ? ec.interpolatedWith (juce::Colours::white, 0.35f).withMultipliedAlpha (textDim)
                              : ec.darker (0.28f).withMultipliedAlpha (textDim));
            g.drawText (engName, badge, juce::Justification::centred, false);
            // An output with its fallback plus a choke group cannot fit beside the engine on one line.
            juce::String routing;
            if (set.output > 0)
            {
                routing << (i18n::korean() ? tr ("output") : juce::String ("OUT")) << " " << (set.output + 1);
                if (! proc.outputOn (set.output)) routing << juce::String::fromUTF8 (" → 1");
                else if (proc.outputsUnknown()) routing << "?";
            }
            const auto tag = inner.withTop (inner.getBottom() - 15.0f).withTrimmedLeft (42.0f);
            g.setFont (theme::font (theme::text::small, Weight::semibold));
            g.setColour (soft.withMultipliedAlpha (textDim));
            const bool stacked = set.choke > 0 && routing.isNotEmpty();
            if (routing.isNotEmpty())
                drawLine (g, routing, tag.translated (0.0f, stacked ? -7.0f : 0.0f), juce::Justification::centredRight, false);
            if (set.choke > 0)
                drawLine (g, tr ("group %d").replace ("%d", juce::String (set.choke)), tag.translated (0.0f, stacked ? 6.0f : 0.0f),
                          juce::Justification::centredRight, false);
        }
    }
    // the panel: the picked cell's name, the captions of the switches, the hint (skip on unrelated left-grid cell flashes)
    const auto p = panelArea().toFloat();
    if (drawAllForTests || clip.intersects (p.expanded (10.0f, 6.0f)))
    {
        const auto pr = p.expanded (8.0f, 2.0f);
        g.setColour (theme::track);
        theme::fillFace (g, pr, 8.0f);
        g.setColour (theme::c (theme::mat.keyEdge).withMultipliedAlpha (0.75f));
        theme::strokeFace (g, pr.reduced (0.5f), 7.5f, 1.0f);
        g.setFont (theme::font (theme::text::blockTitle, Weight::bold));  // (0.7.2, #47: a block's title)
        g.setColour (ink);
        drawLine (g, title, p.withHeight (24.0f).withTrimmedLeft (previewKey.isVisible() ? 36.0f : 0.0f),
                  juce::Justification::centredLeft, true);
        if (normText.isNotEmpty())
        {
            g.setFont (theme::font (theme::text::small, Weight::semibold));
            g.setColour (soft);
            drawLine (g, normText, juce::Rectangle<float> ((float) clearKey.getRight() + 4.0f, (float) reverseToggle.getY(), (float) reverseToggle.getX() - (float) clearKey.getRight() - 8.0f,
                                                          (float) reverseToggle.getHeight()),
                        juce::Justification::centredRight, false);
        }
        g.setFont (theme::font (theme::text::caption, Weight::medium));
        g.setColour (soft);
        auto caption = [&] (const juce::Component& c, const juce::String& t) {
            drawLine (g, t, juce::Rectangle<float> (p.getX(), (float) c.getY() - 17.0f, p.getWidth(), 15.0f), juce::Justification::centredLeft, false);
        };
        caption (engine, engineCaption);
        // (0.6.4) fx: its caption over the tiles; the sends' heading (they go to the kit's one echo and one space)
        caption (*fxTile[0], tr ("fx"));
        {
            g.setColour (soft.withMultipliedAlpha (0.35f));  // (a thin rule between the inserts and the sends)
            g.fillRect (juce::Rectangle<float> (p.getX(), (float) sendsRule, p.getWidth(), 1.0f));
            g.setFont (theme::font (theme::text::caption, Weight::medium));
            g.setColour (soft);
            drawLine (g, tr ("sends"),
                        juce::Rectangle<float> (p.getX(), (float) fxDial[5].getY() - 17.0f, p.getWidth(), 15.0f), juce::Justification::centredLeft, true);
            for (int k = 5; k < 7; ++k)  // (0.6.4, 레네) clickable kit send tiles (echo / space)
            {
                const auto& kn = fxDial[(size_t) k];
                const bool pickedSend = fxShown == k;
                const auto pill = fxDialBox (k).toFloat();
                const auto col = fxui::slotColour (k == 5 ? 7 : 8);
                auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (picked, k == 5 ? "send_echo" : "send_space"));
                const bool on = q != nullptr && q->getValue() > 0.0f;
                if (pickedSend)
                {
                    g.setColour (col.withAlpha (theme::isDark() ? 0.18f : 0.12f));
                    theme::fillFace (g, pill, 5.5f);
                    g.setColour (col.withAlpha (0.85f));
                    theme::strokeFace (g, pill.reduced (0.5f), 5.0f, 1.35f);
                }
                else
                {
                    g.setColour (theme::c (theme::mat.keyHi).withAlpha (theme::isDark() ? 0.35f : 0.55f));
                    theme::fillFace (g, pill, 5.5f);
                    g.setColour (on ? col.withAlpha (0.45f) : theme::c (theme::mat.keyEdge).withMultipliedAlpha (0.65f));
                    theme::strokeFace (g, pill.reduced (0.5f), 5.0f, 0.9f);
                }
                fxui::slotIcon (g, k == 5 ? 7 : 8, { (float) kn.getX() - (float) sendIcon, pill.getCentreY() - 7.5f, 15.0f, 15.0f },
                                on || pickedSend, ink);
            }
        }
        // (0.7.0 sweep) the hint where resized kept room for all its lines (never cut), else not at all
        if (! hintBox.isEmpty())
        {
            g.setColour (soft);
            const auto f = theme::font (theme::text::small, Weight::medium);
            g.setFont (f);
            for (auto& [line, box] : hintLines (hintBox.getWidth()))
                drawLine (g, line, box.translated ((float) hintBox.getX(), (float) hintBox.getY()), juce::Justification::centredLeft, false);
        }
    }
    // (레네, after 0.7.2) a cell dragged: the cell it would land on lit in the pick colour, the cell's ghost under the
    // mouse (a "+" while alt copies it)
    if (cellDrag.on && cellDrag.from >= 0)
    {
        const float rad = theme::skin == theme::Skin::purple ? 4.0f : 10.0f;
        if (cellDrag.over >= 0)
        {
            const auto t = cellBounds (cellDrag.over);
            g.setColour (theme::pick.withAlpha (0.16f));
            theme::fillFace (g, t, rad);
            g.setColour (theme::pick);
            theme::strokeFace (g, t.expanded (3.0f), rad + 3.0f, 3.0f);
        }
        const auto from = cellBounds (cellDrag.from);
        const auto ghost = from.withSizeKeepingCentre (from.getWidth() * 0.7f, from.getHeight() * 0.7f).withCentre (cellDrag.at);
        g.setColour (cellColour (cellDrag.from).withAlpha (0.6f));
        theme::fillFace (g, ghost, rad);
        g.setColour (theme::ink.withAlpha (0.55f));
        theme::strokeFace (g, ghost.reduced (0.75f), rad, 1.5f);
        g.setColour (theme::ink);
        g.setFont (theme::font (theme::text::small, theme::Weight::semibold));
        g.drawText (names[cellDrag.from], ghost.reduced (8.0f, 4.0f), juce::Justification::centred, true);
        if (cellDrag.copy)
        {
            const juce::Rectangle<float> plus (ghost.getRight() - 16.0f, ghost.getY() - 6.0f, 20.0f, 20.0f);
            g.setColour (theme::pick);
            g.fillEllipse (plus);
            g.setColour (theme::paper);
            g.fillRect (plus.withSizeKeepingCentre (10.0f, 2.0f));
            g.fillRect (plus.withSizeKeepingCentre (2.0f, 10.0f));
        }
    }
}

// the hint broken into lines as wide as the panel: each line's words and its box (from 0, 0)
std::vector<std::pair<juce::String, juce::Rectangle<float>>> DrumScreen::hintLines (int w) const
{
    const auto f = theme::font (theme::text::small, Weight::medium);
    juce::GlyphArrangement ga;
    ga.addJustifiedText (f, hint, 0.0f, f.getAscent(), (float) w, juce::Justification::left);
    std::vector<std::pair<juce::String, juce::Rectangle<float>>> out;
    float baseline = -1.0f;
    for (auto& gl : ga)
    {
        if (out.empty() || std::abs (gl.getBaselineY() - baseline) > 0.5f)
        {
            baseline = gl.getBaselineY();
            out.push_back ({ {}, { 0.0f, baseline - f.getAscent(), (float) w, f.getHeight() } });
        }
        out.back().first += juce::String::charToString (gl.getCharacter());
    }
    for (auto& l : out)
        l.first = l.first.trimEnd();
    return out;
}

int DrumScreen::hintHeight (int w) const
{
    const auto lines = hintLines (w);
    return lines.empty() ? 0 : (int) std::ceil (lines.back().second.getBottom());
}

void DrumScreen::mouseDown (const juce::MouseEvent& e)
{
    for (int k = 5; k < 7; ++k)
        if (fxDialBox (k).contains (e.getPosition()))
        {
            showFx (k);
            return;
        }
    const int c = cellAt (e.position);
    if (c < 0)
        return;
    // (Flipper 2.0) Intercept top-right M (Mute) / S (Solo) pill clicks BEFORE grabbing keyboard focus
    // so simple Mute/Solo toggles never steal Cmd+A / Cmd+Z / DAW keyboard shortcuts.
    if (! e.mods.isPopupMenu() && names[c].isNotEmpty() && ! e.mods.isShiftDown() && ! e.mods.isCommandDown())
    {
        if (mutePillBounds (c).expanded (2.0f).contains (e.position))
        {
            proc.setCellMuted (c, ! proc.isCellMuted (c));
            repaint();
            return;
        }
        if (soloPillBounds (c).expanded (2.0f).contains (e.position))
        {
            proc.setCellSolo (c, ! proc.isCellSolo (c));
            repaint();
            return;
        }
    }
    grabKeyboardFocus();
    if (e.mods.isPopupMenu())
    {
        if (! chosen[(size_t) c])
            pick (c);
        showCellMenu (c);
        return;
    }
    if (e.mods.isShiftDown())
    {
        chosen.reset();
        for (int k = std::min (anchor, c); k <= std::max (anchor, c); ++k)
            chosen.set ((size_t) k);
        picked = c;
        bindPicked();
        repaint();
        return;
    }
    if (e.mods.isCommandDown())
    {
        chosen.flip ((size_t) c);
        anchor = c;
        if (chosen[(size_t) c])
            picked = c;
        else if (c == picked)
            for (int k = 0; k < Kit::numCells; ++k)
                if (chosen[(size_t) k])
                {
                    picked = k;
                    break;
                }
        if (chosen.none())
            chosen.set ((size_t) picked);
        bindPicked();
        repaint();
        return;
    }
    chosen.reset();
    pick (c);
    cellDrag = {};
    waveGain = {};
    // (Flipper 2.0) Grabbing the mini-waveform arms vertical drag-to-gain without firing an unintended loud pad hit
    if (names[c].isNotEmpty() && waveHitBounds (c).expanded (0.0f, 2.0f).contains (e.position))
    {
        pressed = -1;
        const float curDb = proc.cellSettings (c).volumeDb;
        waveGain = { c, false, e.position.y, curDb, e.mods.isShiftDown(), curDb, 0.0 };
    }
    else
    {
        pressed = c;
        proc.kitPadDown (c);
        cellDrag.from = names[c].isNotEmpty() ? c : -1;  // (a full cell can be dragged onto another)
    }
}

void DrumScreen::mouseMove (const juce::MouseEvent& e)
{
    const int c = cellAt (e.position);
    const bool has = c >= 0 && names[c].isNotEmpty();
    const bool onMute = has && mutePillBounds (c).expanded (2.0f).contains (e.position);
    const bool onSolo = has && soloPillBounds (c).expanded (2.0f).contains (e.position);
    const bool onWave = has && ! onMute && ! onSolo && waveHitBounds (c).expanded (0.0f, 2.0f).contains (e.position);
    setMouseCursor (onWave ? juce::MouseCursor::UpDownResizeCursor : ((onMute || onSolo || c >= 0) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor));
    const juce::String tip = onMute ? tr ("mute this pad")
                           : onSolo ? tr ("solo this pad")
                           : onWave ? tu ("drag up or down to adjust pad gain · double-click to reset to 0.0 dB")
                                    : juce::String();
    if (getTooltip() != tip)
        setTooltip (tip);
}

void DrumScreen::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    const int c = cellAt (e.position);
    if (c < 0 || names[c].isEmpty() || ! waveHitBounds (c).expanded (0.0f, 2.0f).contains (e.position))
        return;
    const auto targets = chosen[(size_t) c] && chosen.count() > 1 ? selection() : std::vector<int> { c };
    proc.beginCellTrimGesture();
    for (int cell : targets)
        if (auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (cell, "volume")))
        {
            const float norm = q->convertTo0to1 (0.0f);
            if (std::abs (q->getValue() - norm) > 1.0e-6f)
            {
                q->beginChangeGesture();
                q->setValueNotifyingHost (norm);
                q->endChangeGesture();
            }
            repaint (cellBounds (cell).expanded (4.0f).getSmallestIntegerContainer());
        }
    proc.endCellTrimGesture();
    volume.repaint();
}

void DrumScreen::mouseDrag (const juce::MouseEvent& e)
{
    if (waveGain.cell >= 0)
    {
        const bool shiftNow = e.mods.isShiftDown();
        if (waveGain.active && shiftNow != waveGain.fine)
        {
            // Re-anchor smoothly on Shift press/release so there is zero dB jump mid-drag
            waveGain.fine = shiftNow;
            waveGain.startY = e.position.y;
            waveGain.startDb = waveGain.lastDb;
        }
        const float dy = waveGain.startY - e.position.y;
        if (! waveGain.active)
        {
            if (std::abs (dy) < 5.5f)
                return;
            waveGain.active = true;
            waveGain.fine = shiftNow;
            waveGain.startY = e.position.y;
            proc.beginCellTrimGesture();
            if (auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (waveGain.cell, "volume")))
                q->beginChangeGesture();
        }
        const float rate = shiftNow ? 0.03f : 0.15f;  // dB per pixel (Shift: ultra-fine)
        float nextDb = juce::jlimit (-60.0f, 12.0f, std::round ((waveGain.startDb + (waveGain.startY - e.position.y) * rate) * 10.0f) / 10.0f);
        if (! shiftNow && std::abs (nextDb) <= 0.55f)
            nextDb = 0.0f;  // gentle unity detent at 0.0 dB
        waveGain.lastDb = nextDb;
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (nowMs - waveGain.lastWriteMs >= 12.0)
        {
            waveGain.lastWriteMs = nowMs;
            if (auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (waveGain.cell, "volume")))
            {
                const float norm = q->convertTo0to1 (nextDb);
                if (std::abs (q->getValue() - norm) > 1.0e-6f)
                    q->setValueNotifyingHost (norm);
            }
        }
        repaint (cellBounds (waveGain.cell).expanded (4.0f).getSmallestIntegerContainer());
        volume.repaint();
        return;
    }
    if (cellDrag.from < 0)
        return;
    if (! cellDrag.on)
    {
        if (e.getDistanceFromDragStart() < 6)
            return;
        cellDrag.on = true;  // (a drag, not a press: the cell's sound lets go)
        if (pressed >= 0)
            proc.kitPadUp (pressed);
        pressed = -1;
    }
    cellDrag.at = e.position;
    const int over = cellAt (e.position);
    cellDrag.over = over != cellDrag.from ? over : -1;
    cellDrag.copy = e.mods.isAltDown();
    repaint();
}

void DrumScreen::mouseUp (const juce::MouseEvent& e)
{
    if (pressed >= 0)
        proc.kitPadUp (pressed);
    pressed = -1;
    if (waveGain.active)
    {
        if (auto* q = proc.apvts.getParameter (FlipperProcessor::cellParamId (waveGain.cell, "volume")))
        {
            const float norm = q->convertTo0to1 (waveGain.lastDb);
            if (std::abs (q->getValue() - norm) > 1.0e-6f)
                q->setValueNotifyingHost (norm);
            q->endChangeGesture();
        }
        proc.endCellTrimGesture();
        const int c = waveGain.cell;
        waveGain = {};
        repaint (cellBounds (c).expanded (4.0f).getSmallestIntegerContainer());
    }
    else
    {
        // A clean single tap on the mini-waveform auditions once (double-click resets gain cleanly without loud double hits)
        if (waveGain.cell >= 0 && e.getNumberOfClicks() == 1 && ! e.mods.isPopupMenu() && cellBounds (waveGain.cell).contains (e.position))
        {
            proc.kitPadDown (waveGain.cell);
            proc.kitPadUp (waveGain.cell);
        }
        waveGain = {};
    }
    if (cellDrag.on)
        dropCell();
    cellDrag = {};
}

void DrumScreen::dropCell()
{
    const int to = cellDrag.over;
    const bool copy = cellDrag.copy;
    const int from = cellDrag.from;
    cellDrag = {};
    if (to >= 0 && proc.moveCell (from, to, copy))
    {
        sync();
        pick (to);
    }
    repaint();
}

void DrumScreen::dragCellForTests (int from, int to, bool copy)
{
    cellDrag.from = from;
    cellDrag.over = to;
    cellDrag.copy = copy;
    cellDrag.on = true;
    dropCell();
}

juce::PopupMenu DrumScreen::cellMenu (int cell) const
{
    juce::PopupMenu m;
    m.addSectionHeader (tr ("cell %d").replace ("%d", juce::String (cell + 1)));
    m.addItem (1, tu ("load…"));
    m.addItem (2, tr ("clear", "cell"), names[cell].isNotEmpty());
    // (0.6.4) the output, here instead of on the panel (for every picked cell when this is one of them)
    {
        juce::PopupMenu outs;
        if (proc.outputsUnknown())
        {
            // (0.7.1) an AU: first, whether flipper was inserted as a multi-output instrument
            outs.addItem (6, tr ("inserted as multi-output"), true, proc.getMultiOut());
            outs.addSeparator();
        }
        const int now = proc.cellSettings (cell).output;
        for (int o = 0; o < Kit::numOutputs; ++o)
            outs.addItem (100 + o, tr ("output %d").replace ("%d", juce::String (o + 1)), true, o == now);
        m.addSubMenu (tr ("output"), outs);
    }
    // (0.6.91) the whole kit in a file of its own, for another project
    m.addSeparator();
    m.addItem (5, tr ("new kit"), proc.kitHasSample());  // (0.6.4)
    m.addItem (3, tr ("save kit only..."), proc.kitHasSample());
    m.addItem (4, tu ("open a kit…"));
    // (kits) for other apps: a folder of WAV files and one WAV of 16 slices
    {
        const bool canExport = ! proc.exportingWavKit() && proc.kitHasSample();
        juce::PopupMenu wav;
        wav.addItem (7, tr ("as heard"), canExport);
        wav.addItem (8, tr ("as heard, with the echo and space"), canExport);
        wav.addItem (9, tr ("the samples as they are"), canExport);
        m.addSubMenu (tu ("WAV kit for Logic · FL · Ableton…"), wav, canExport);
    }
    return m;
}

void DrumScreen::openMenu (juce::PopupMenu& m, juce::PopupMenu::Options o, std::function<void (int)> done)
{
    if (showMenuVia)
    {
        showMenuVia (m, std::move (o), std::move (done));
        return;
    }
    if (auto* look = dynamic_cast<FlipperLook*> (&getLookAndFeel()))
        look->useCurrentTheme();
    m.setLookAndFeel (&getLookAndFeel());
    m.showMenuAsync (o, std::move (done));
}

juce::PopupMenu DrumScreen::kitMenu() const
{
    juce::PopupMenu m;
    m.addItem (5, tr ("new kit"), proc.kitHasSample());
    m.addItem (4, tu ("open a kit…"));
    m.addItem (3, tr ("save kit only..."), proc.kitHasSample());
    m.addSeparator();
    const bool canExport = ! proc.exportingWavKit() && proc.kitHasSample();
    m.addItem (7, tu ("export WAV kit (as heard)…"), canExport);
    m.addItem (8, tu ("export WAV kit (with sends)…"), canExport);
    m.addItem (9, tu ("export WAV kit (raw)…"), canExport);
    return m;
}

void DrumScreen::showKitMenu()
{
    auto m = kitMenu();
    juce::Component::SafePointer<DrumScreen> safe (this);
    openMenu (m, juce::PopupMenu::Options().withTargetComponent (&kitMenuKey),
              [safe] (int r) {
                  if (safe == nullptr)
                      return;
                  if (r == 3 || r == 4)
                      safe->chooseKit (r == 3);
                  else if (r == 5)
                      safe->newKitAsking();
                  else if (r >= 7 && r <= 9)
                      safe->exportWavKit (r != 9, r == 8);
              });
}

void DrumScreen::showCellMenu (int cell)
{
    auto m = cellMenu (cell);  // (0.7.0 sweep: its words read by the tests)
    juce::Component::SafePointer<DrumScreen> safe (this);
    const auto at = getMouseXYRelative();
    openMenu (m, juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (juce::Rectangle<int> (at.x, at.y, 1, 1))),
                     [safe, cell] (int r) {
                         if (safe == nullptr)
                             return;
                         if (r == 1)
                             safe->chooseFile (cell);
                         else if (r == 2)
                         {
                             safe->proc.clearCell (cell);
                             safe->sync();
                         }
                         else if (r == 3 || r == 4)
                             safe->chooseKit (r == 3);
                         else if (r == 5)
                             safe->newKitAsking();
                         else if (r >= 7 && r <= 9)
                             safe->exportWavKit (r != 9, r == 8);
                         else if (r == 6)
                         {
                             safe->proc.setMultiOut (! safe->proc.getMultiOut());
                             safe->sync();
                             safe->repaint();
                         }
                         else if (r >= 100 && r < 100 + Kit::numOutputs)
                         {
                             const auto sel = safe->selection();
                             const bool inSel = std::find (sel.begin(), sel.end(), cell) != sel.end();
                             safe->proc.beginCellTrimGesture();
                             for (int k : inSel ? sel : std::vector<int> { cell })
                                 safe->setOutput (k, r - 100);
                             safe->proc.endCellTrimGesture();
                             safe->sync();
                             safe->repaint();
                         }
                     });
}

// (0.6.91) save the kit (in flipper's kits folder by default) or open one; a failure is said, never silent
void DrumScreen::newKitAsking()
{
    juce::Component::SafePointer<DrumScreen> safe (this);
    auto fresh = [safe] {
        if (safe == nullptr)
            return;
        safe->proc.newKit();
        safe->sync();
    };
    if (! proc.kitHasSample())
    {
        fresh();
        return;
    }
    // three buttons: save 1, discard 2, cancel 0
    SheetDialog::show (*safe, { tr ("new kit"), tr ("save this kit first?"), { tr ("save"), tr ("discard"), tr ("cancel") } }, [safe, fresh] (int b) {
        if (safe == nullptr)
            return;
        if (b == 2)
            fresh();
        else if (b == 1)
            safe->chooseKit (true, fresh);
    });
}

void DrumScreen::chooseKit (bool save, std::function<void()> then)
{
    const auto folder = proc.kitFolder();
    folder.createDirectory();
    const auto ext = juce::String (FlipperProcessor::kitExtension);
    // (kits) open: a kit of flipper's, or one from elsewhere (an SFZ, one WAV of 16 slices, a folder of samples)
    chooser = std::make_unique<juce::FileChooser> (tr (save ? "save the kit" : "open a kit"), save ? folder.getChildFile (tr ("my kit") + ext) : folder,
                                                   save ? "*" + ext : "*" + ext + ";*.sfz;*.mxgrp;*.nicnt;*.xpm;*.xtd;*.xpn;*.adg;*.wav");
    juce::Component::SafePointer<DrumScreen> safe (this);
    const int flags = save ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting
                           : juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories;
    chooser->launchAsync (flags, [safe, save, ext, then] (const juce::FileChooser& fc) {
        if (safe == nullptr || fc.getResult() == juce::File())
            return;
        auto f = fc.getResult();
        if (save && ! f.hasFileExtension (ext))
            f = f.withFileExtension (ext);
        if (! save && f.hasFileExtension (".xpn"))
        {
            safe->showProgramsMenu (f);
            return;
        }
        if (! save && flipperplug::kitimport::isLibrary (f))
        {
            safe->showLibraryMenu (f);
            return;
        }
        if (! save && flipperplug::kitimport::isKit (f, true))
        {
            safe->importKit (f, then);
            return;
        }
        const auto err = save ? safe->proc.saveKit (f) : safe->proc.openKit (f);
        safe->sync();
        if (err.isNotEmpty() && safe->onError)
            safe->onError (tr (err));
        else if (err.isEmpty() && then)
            then();
    });
}

void DrumScreen::chooseFile (int cell)
{
    chooser = std::make_unique<juce::FileChooser> (tr ("a sample for cell %d").replace ("%d", juce::String (cell + 1)), juce::File(),
                                                   "*.wav;*.wave;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a;*.caf;*.opus");  // (0.6.91: every kind flipper reads)
    juce::Component::SafePointer<DrumScreen> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe, cell] (const juce::FileChooser& fc) {
        if (safe == nullptr || fc.getResult() == juce::File())
            return;
        safe->loadFiles ({ fc.getResult().getFullPathName() }, cell);
    });
}

void DrumScreen::loadFiles (const juce::StringArray& files, int firstCell)
{
    // (0.7.0) decoded on the processor's worker: the window never waits for a long file
    // (0.7.0) a drop's errors said once, file by file, when it is done
    juce::Component::SafePointer<DrumScreen> safe (this);
    auto errors = std::make_shared<juce::StringArray>();
    proc.loadCellsAsync (files, firstCell, [errors] (const juce::String& err) {
        errors->add (FlipperProcessor::cellErrorText (err, [] (const juce::String& s) { return tr (s); }));
    }, [safe, errors] {
        if (safe == nullptr)
            return;
        if (! errors->isEmpty() && safe->onError)
            safe->onError (errors->joinIntoString ("\n"));
        safe->sync();
        safe->repaint();
    });
    pick (juce::jlimit (0, Kit::numCells - 1, firstCell));
    sync();
    repaint();
}

juce::PopupMenu DrumScreen::libraryMenu (const juce::File& library, juce::Array<juce::File>& kits)
{
    // (kits) the library's kits by their folder (Kits, Loops, ...): one submenu each
    kits = flipperplug::kitimport::kitsIn (library);
    const auto root = library.existsAsFile() ? library.getParentDirectory() : library;
    juce::PopupMenu m;
    m.addSectionHeader (root.getFileName());
    juce::String shelfNow;
    juce::PopupMenu shelf;
    auto close = [&] {
        if (shelfNow.isNotEmpty())
            m.addSubMenu (shelfNow, shelf);
        shelf = {};
    };
    for (int i = 0; i < kits.size(); ++i)
    {
        const auto here = kits[i].getParentDirectory().getRelativePathFrom (root).replaceCharacter ('\\', '/').fromFirstOccurrenceOf ("Groups/", false, false);
        const auto name = here.isNotEmpty() ? here : kits[i].getParentDirectory().getFileName();
        if (name != shelfNow)
        {
            close();
            shelfNow = name;
        }
        shelf.addItem (1 + i, kits[i].getFileNameWithoutExtension());
    }
    close();
    if (kits.isEmpty())
        m.addItem (-1, tr ("no kits in it"), false);
    return m;
}

void DrumScreen::showLibraryMenu (const juce::File& library)
{
    auto kits = std::make_shared<juce::Array<juce::File>>();
    auto m = libraryMenu (library, *kits);
    juce::Component::SafePointer<DrumScreen> safe (this);
    openMenu (m, juce::PopupMenu::Options().withTargetComponent (this), [safe, kits] (int r) {
        if (safe != nullptr && r >= 1 && r <= kits->size())
            safe->importKit ((*kits)[r - 1], {});
    });
}

void DrumScreen::exportWavKit (bool asHeard, bool withSends)
{
    if (proc.exportingWavKit())
        return;
    // (kits) a folder picked; the kit goes in a new folder inside it, and the window says where
    proc.kitFolder().createDirectory();  // (after 0.7.3: it starts in the flipper folder's kits/)
    chooser = std::make_unique<juce::FileChooser> (tr ("a folder for the WAV kit"), proc.kitFolder());
    juce::Component::SafePointer<DrumScreen> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [safe, asHeard, withSends] (const juce::FileChooser& fc) {
        if (safe == nullptr || fc.getResult() == juce::File())
            return;
        auto into = fc.getResult();
        if (! into.isDirectory())
            into = into.getParentDirectory();
        const auto name = safe->proc.currentFlip().getFileNameWithoutExtension();
        safe->proc.exportKitAsync (into, name, asHeard, withSends, [safe] (const juce::String& error, const juce::File& made) {
            if (safe == nullptr || safe->onError == nullptr)
                return;
            if (error.isNotEmpty())
                safe->onError (tr (error));
            else
                safe->onError (tr ("the WAV kit is in %s").replace ("%s", made.getFullPathName()));
        });
    });
}

void DrumScreen::showProgramsMenu (const juce::File& xpn)
{
    // (kits) the programs by their folder in the file, one submenu each
    auto programs = std::make_shared<juce::StringArray> (flipperplug::kitimport::programsIn (xpn));
    juce::PopupMenu m;
    m.addSectionHeader (xpn.getFileNameWithoutExtension());
    std::map<juce::String, juce::PopupMenu> shelves;
    juce::StringArray order;
    for (int i = 0; i < programs->size(); ++i)
    {
        const auto& n = (*programs)[i];
        const auto shelf = n.containsChar ('/') ? n.upToLastOccurrenceOf ("/", false, false) : juce::String();
        if (! order.contains (shelf))
            order.add (shelf);
        shelves[shelf].addItem (1 + i, n.fromLastOccurrenceOf ("/", false, false).upToLastOccurrenceOf (".", false, false));
    }
    for (auto& shelf : order)
    {
        if (shelf.isEmpty())
            for (auto it = juce::PopupMenu::MenuItemIterator (shelves[shelf]); it.next();)
                m.addItem (it.getItem());
        else
            m.addSubMenu (shelf, shelves[shelf]);
    }
    if (programs->isEmpty())
        m.addItem (-1, tr ("no kits in it"), false);
    juce::Component::SafePointer<DrumScreen> safe (this);
    openMenu (m, juce::PopupMenu::Options().withTargetComponent (this), [safe, xpn, programs] (int r) {
        if (safe != nullptr && r >= 1 && r <= programs->size())
            safe->importKit (xpn, {}, (*programs)[r - 1]);
    });
}

void DrumScreen::importKit (const juce::File& file, std::function<void()> then, const juce::String& entry)
{
    // (kits) what was left out said once, when it is in (or why nothing changed)
    juce::Component::SafePointer<DrumScreen> safe (this);
    proc.importKitAsync (file, [safe, then] (const juce::String& error, const juce::StringArray& notes) {
        if (safe == nullptr)
            return;
        juce::StringArray lines;
        if (error.isNotEmpty())
            lines.add (tr (error));
        for (auto& n : notes)
            lines.add (FlipperProcessor::cellErrorText (n, [] (const juce::String& w) { return tr (w); }));
        safe->sync();
        safe->repaint();
        if (! lines.isEmpty() && safe->onError)
            safe->onError (lines.joinIntoString ("\n"));
        if (error.isEmpty() && then)
            then();
    }, entry);
}

void DrumScreen::flashForTests (int cell, float level)
{
    if (cell >= 0 && cell < Kit::numCells)
        flash[(size_t) cell] = level;
    repaint();
}

// (0.7.0 sweep) the cells take audio files only (the ones flipper reads); a .flip, a .flipkit or a folder goes on to
// the window behind
static bool isAudioFile (const juce::String& path)
{
    static const juce::StringArray exts { "wav", "wave", "aif", "aiff", "flac", "mp3", "ogg", "m4a", "caf", "opus" };
    return exts.contains (juce::File (path).getFileExtension().trimCharactersAtStart (".").toLowerCase()) && ! juce::File (path).isDirectory();
}

bool DrumScreen::isInterestedInFileDrag (const juce::StringArray& files)
{
    return std::any_of (files.begin(), files.end(), [] (const juce::String& f) {
        return isAudioFile (f) || juce::File (f).hasFileExtension (FlipperProcessor::kitExtension)  // (0.7.0 sweep: a kit too)
               || flipperplug::kitimport::isKit (juce::File (f))                                    // (kits: an SFZ, a folder)
               || flipperplug::kitimport::isLibrary (juce::File (f))                                // (an expansion)
               || juce::File (f).hasFileExtension (".mxsnd;.xpn");                                  // (one of its sounds; an expansion file)
    });
}

void DrumScreen::fileDragMove (const juce::StringArray&, int x, int y)
{
    const int c = cellAt ({ (float) x, (float) y });
    if (c != dropOver)
    {
        dropOver = c;
        repaint();
    }
}

void DrumScreen::fileDragExit (const juce::StringArray&)
{
    dropOver = -1;
    repaint();
}

void DrumScreen::filesDropped (const juce::StringArray& files, int x, int y)
{
    const int c = cellAt ({ (float) x, (float) y });
    dropOver = -1;
    // (0.7.0 sweep) a kit dropped opens as "open a kit…" does (one undo step); audio files go into the cells
    for (auto& f : files)
        if (juce::File (f).hasFileExtension (FlipperProcessor::kitExtension))
        {
            const auto err = proc.openKit (juce::File (f));
            sync();
            if (err.isNotEmpty() && onError)
                onError (tr (err));
            return;
        }
    // (kits) an expansion file: its programs to pick from
    for (auto& f : files)
        if (juce::File (f).hasFileExtension (".xpn"))
        {
            showProgramsMenu (juce::File (f));
            return;
        }
    // (kits) a library (an expansion): its kits to pick from
    for (auto& f : files)
        if (flipperplug::kitimport::isLibrary (juce::File (f)))
        {
            showLibraryMenu (juce::File (f));
            return;
        }
    // (kits) an SFZ or a folder of samples: the whole kit, as "open a kit…" does
    for (auto& f : files)
        if (flipperplug::kitimport::isKit (juce::File (f)))
        {
            importKit (juce::File (f), {});
            return;
        }
    juce::StringArray audio;
    juce::StringArray said;
    for (auto& f : files)
    {
        if (isAudioFile (f))
            audio.add (f);
        else if (juce::File (f).hasFileExtension (".mxsnd"))
        {
            // (kits) a sound of a library: its sample (its first zone) into the cell, as a file dropped there
            const auto r = flipperplug::kitimport::read (juce::File (f));
            if (! r.pads.empty())
                audio.add (r.pads.front().file.getFullPathName());
            else
                said.add (juce::File (f).getFileName() + ": " + tr (r.error.isNotEmpty() ? r.error : juce::String ("no samples in that kit")));
            for (auto& n : r.notes)
                if (r.pads.empty())
                    said.add (FlipperProcessor::cellErrorText (n, [] (const juce::String& w) { return tr (w); }));
        }
    }
    if (! said.isEmpty() && onError)
        onError (said.joinIntoString ("\n"));
    loadFiles (audio, c >= 0 ? c : picked);
}

// --- the cell's wave (0.6.4) -----------------------------------------------------------------------------------

double CellWave::framesPerPixel() const
{
    const auto s = proc.cellSample (cellNow());
    return s != nullptr && getWidth() > 0 ? (double) s->audio.frames() / (double) getWidth() : 1.0;
}

float CellWave::xOf (int64_t frame) const
{
    const auto s = proc.cellSample (cellNow());
    const auto n = s != nullptr ? s->audio.frames() : 0;
    return n > 0 ? (float) ((double) frame / (double) n * (double) getWidth()) : 0.0f;
}

int64_t CellWave::frameAt (float x) const
{
    const auto s = proc.cellSample (cellNow());
    const auto n = s != nullptr ? s->audio.frames() : 0;
    return juce::jlimit<int64_t> (0, n, (int64_t) std::llround ((double) x / std::max (1, getWidth()) * (double) n));
}

void CellWave::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    // (Flipper 2.0) Recessed Dark OLED waveform display
    const auto oledBg = theme::c (theme::mat.disp);
    const auto oledInk = theme::c (theme::mat.dispInk);
    g.setColour (oledBg);
    theme::fillFace (g, b, 6.0f);
    g.setColour (theme::c (theme::mat.keyEdge).withMultipliedAlpha (0.75f));
    theme::strokeFace (g, b.reduced (0.5f), 5.5f, 1.0f);
    const int cell = cellNow();
    const auto s = proc.cellSample (cell);
    const float mid = b.getCentreY();
    // Subtle OLED center reference line
    g.setColour (oledInk.withAlpha (0.14f));
    g.fillRect (b.getX() + 4.0f, std::round (mid), b.getWidth() - 8.0f, 1.0f);
    if (s == nullptr || s->audio.frames() <= 0)
        return;
    const auto [a, e] = proc.cellTrim (cell);
    const float xa = xOf (a), xe = xOf (e), half = b.getHeight() * 0.5f - 4.0f;
    const int w = getWidth();
    if (peaksSampleId != s->id || peaksWidth != w)
    {
        peaksSampleId = s->id;
        peaksWidth = w;
        peaksCache.resize ((size_t) std::max (0, w));
        const double per = (double) s->audio.frames() / std::max (1.0f, b.getWidth());
        for (int x = 0; x < w; ++x)
        {
            const auto f0 = (int64_t) ((double) x * per), f1 = std::max (f0 + 1, (int64_t) ((double) (x + 1) * per));
            peaksCache[(size_t) x] = s->peaks.range (f0, f1, s->audio);
        }
    }
    juce::RectangleList<float> inRects, outRects;
    inRects.ensureStorageAllocated (w);
    outRects.ensureStorageAllocated (w);
    for (int x = 0; x < w; ++x)
    {
        const auto [lo, hi] = peaksCache[(size_t) x];
        const bool in = (float) x + 0.5f >= xa && (float) x + 0.5f <= xe;
        const float y0 = mid - juce::jlimit (-1.0f, 1.0f, hi) * half, y1 = mid - juce::jlimit (-1.0f, 1.0f, lo) * half;
        (in ? inRects : outRects).addWithoutMerging ({ (float) x, std::min (y0, y1), 1.0f, std::max (1.0f, std::abs (y1 - y0)) });
    }
    if (! outRects.isEmpty())
    {
        g.setColour (oledInk.withAlpha (0.24f));
        g.fillRectList (outRects);
    }
    if (! inRects.isEmpty())
    {
        const auto waveCol = theme::sliceColour (cell, 0.55f, theme::PadColours::sixteen).interpolatedWith (oledInk, 0.42f);
        g.setColour (waveCol);
        g.fillRectList (inRects);
    }
    // the parts that do not play, dimmed
    g.setColour (oledBg.withAlpha (0.58f));
    g.fillRect (b.withRight (xa));
    g.fillRect (b.withLeft (xe));
    // (Flipper 2.0) Real-time fade-in / fade-out envelope curve overlay
    {
        const auto cs = proc.cellSettings (cell);
        const double sr = s->audio.sampleRate > 0.0 ? s->audio.sampleRate : 44100.0;
        const double fpp = std::max (1.0, framesPerPixel());
        const float activeSpan = std::max (0.0f, xe - xa);
        const float fiPx = std::min (activeSpan, (float) ((cs.attackMs / 1000.0) * sr / fpp));
        const float foPx = std::min (activeSpan, (float) ((cs.releaseMs / 1000.0) * sr / fpp));
        const float topY = b.getY() + 2.5f, botY = b.getBottom() - 2.5f;
        const auto envCol = theme::pick.interpolatedWith (juce::Colours::white, 0.25f);
        if (fiPx > 1.5f)
        {
            juce::Path shade, curve;
            shade.startNewSubPath (xa, botY);
            shade.lineTo (xa, topY);
            shade.lineTo (xa + fiPx, topY);
            shade.quadraticTo (xa + fiPx * 0.35f, topY + (botY - topY) * 0.35f, xa, botY);
            shade.closeSubPath();
            g.setColour (oledBg.withAlpha (0.45f));
            g.fillPath (shade);
            curve.startNewSubPath (xa, botY);
            curve.quadraticTo (xa + fiPx * 0.35f, topY + (botY - topY) * 0.35f, xa + fiPx, topY);
            g.setColour (envCol.withAlpha (0.90f));
            g.strokePath (curve, juce::PathStrokeType (1.5f));
        }
        if (foPx > 1.5f)
        {
            juce::Path shade, curve;
            shade.startNewSubPath (xe, botY);
            shade.lineTo (xe, topY);
            shade.lineTo (xe - foPx, topY);
            shade.quadraticTo (xe - foPx * 0.35f, topY + (botY - topY) * 0.35f, xe, botY);
            shade.closeSubPath();
            g.setColour (oledBg.withAlpha (0.45f));
            g.fillPath (shade);
            curve.startNewSubPath (xe - foPx, topY);
            curve.quadraticTo (xe - foPx * 0.35f, topY + (botY - topY) * 0.35f, xe, botY);
            g.setColour (envCol.withAlpha (0.90f));
            g.strokePath (curve, juce::PathStrokeType (1.5f));
        }
    }
    // markers with a handle at the top
    for (const float x : { xa, xe })
    {
        g.setColour (theme::pick);
        g.fillRect (juce::jlimit (0.0f, b.getRight() - 2.0f, x - 1.0f), b.getY(), 2.0f, b.getHeight());
        juce::Path tab;
        const float tx = juce::jlimit (5.0f, b.getRight() - 5.0f, x);
        tab.addTriangle (tx - 5.0f, b.getY(), tx + 5.0f, b.getY(), tx, b.getY() + 7.0f);
        g.fillPath (tab);
    }
    // (0.7.1) the preview (▶ held): where it plays the cell's whole file, the led's line
    if (const double pf = proc.previewFrame (s.get()); pf >= 0.0)
    {
        g.setColour (theme::skin == theme::Skin::purple ? juce::Colours::white : theme::led);
        g.fillRect (juce::Rectangle<float> (std::round (xOf ((int64_t) pf)) - 1.0f, b.getY(), 2.0f, b.getHeight()));
    }
}

void CellWave::moveTo (float x)
{
    const int cell = cellNow();
    const auto [a, e] = proc.cellTrim (cell);
    const auto f = frameAt (x);
    proc.setCellTrim (cell, dragging == 0 ? f : a, dragging == 1 ? f : e);
    repaint();
}

void CellWave::mouseDown (const juce::MouseEvent& m)
{
    const int cell = cellNow();
    if (proc.cellSample (cell) == nullptr || m.mods.isPopupMenu())
        return;
    const auto [a, e] = proc.cellTrim (cell);
    // the nearer marker goes there (and on with a drag)
    dragging = std::abs (m.position.x - xOf (a)) <= std::abs (m.position.x - xOf (e)) ? 0 : 1;
    proc.beginCellTrimGesture();
    moveTo (m.position.x);
}

void CellWave::mouseDrag (const juce::MouseEvent& m)
{
    if (dragging >= 0)
        moveTo (m.position.x);
}

void CellWave::mouseUp (const juce::MouseEvent&)
{
    if (dragging >= 0)
        proc.endCellTrimGesture();
    dragging = -1;
}

void CellWave::mouseMove (const juce::MouseEvent&)
{
    setMouseCursor (proc.cellSample (cellNow()) != nullptr ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

CellWave::~CellWave()
{
    if (dragging >= 0)
    {
        proc.endCellTrimGesture();
        dragging = -1;
    }
}

void CellWave::visibilityChanged()
{
    if (! isShowing() && dragging >= 0)
    {
        proc.endCellTrimGesture();
        dragging = -1;
    }
}
