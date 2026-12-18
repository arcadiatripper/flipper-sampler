// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The FX page combines a six-program XY pad, strips, pads, presets and a scratch card.
// The waveform still scratches on drag and moves the needle on double-click. The original
// transport and fader remain bound to project parameters but have no on-screen controls.
#include "PluginEditor.h"
#include "I18n.h"
#include "Deck.h"
#include "Format.h"

using i18n::tr;
using i18n::iconTip;
using theme::Weight;

namespace
{
juce::String trUtf8 (const char* english) { return tr (juce::String::fromUTF8 (english)); }
using numfmt::noteName;

// (레네, after 0.7.2) the zone in the scratch zone's way (FlipperProcessor::Zone), in the window's words
juce::String zoneName (int zone)
{
    switch ((FlipperProcessor::Zone) zone)
    {
        case FlipperProcessor::Zone::keyswitch: return tr ("keyswitches");
        case FlipperProcessor::Zone::fx: return tr ("fx pads");
        case FlipperProcessor::Zone::drum: return tr ("drum cells");
        case FlipperProcessor::Zone::sampler: break;
        case FlipperProcessor::Zone::scratch: break;
    }
    return tr ("pads");
}

// (0.5.1) a scratch pattern's name in the window's words (the DJs' own words; in Hangul in Korean: the table's
// "pattern|…")
juce::String patternName (int shape)
{
    return tr (flipper::scratch::name ((flipper::scratch::Shape) juce::jlimit (0, flipper::scratch::numShapes - 1, shape)), "pattern");
}

void show (juce::Component& c, bool on)
{
    if (c.isVisible() != on)
        c.setVisible (on);
}

// the longest pattern name in the window's words (the picker is as wide as it)
juce::String widestPattern();

// "at once", "1/16 beat" … "4 beats" (the parameters' items, in the window's words)
juce::String beatText (double beats)
{
    if (beats <= 0.0)
        return tr ("at once");
    if (beats < 1.0)
        return tr ("1/%d beat").replace ("%d", juce::String (juce::roundToInt (1.0 / beats)));
    const int n = juce::roundToInt (beats);
    return n == 1 ? tr ("1 beat") : tr ("%d beats").replace ("%d", juce::String (n));
}

// a scratch pattern's length: "1/2 beat", "1 beat", "2 beats", "1 bar"
juce::String lengthText (int i)
{
    return i >= flipper::scratch::numLengths - 1 ? tr ("1 bar") : beatText (flipper::scratch::lengthBeats (i));
}

// "pattern · 1 beat" over the pattern's name
juce::String patternCaption (int length) { return tr ("pattern") + " " + juce::String::fromUTF8 ("\xc2\xb7") + " " + lengthText (length); }

juce::String curveText (float x)
{
    if (x <= 0.0005f)
        return tr ("smooth");
    if (x >= 0.9995f)
        return tr ("sharp");
    return juce::String (juce::roundToInt (x * 100.0f)) + " %";
}

namespace tip
{
const char* const platter = "<b>XY FX pad</b> pick one of 6 macro programs above, then drag across the pad to morph multiple FX at once (resets cleanly when you let go). <b>hold</b> latches the position \xc2\xb7 <b>reset</b> clears hold and restores the rack";
const char* const play = "<b>play</b> the record turns from the needle, in the sound's mode and engine (keep tempo: on the DAW's tempo), "
                         "the DAW stopped or not. Press again to stop";
const char* const stop = "<b>stop</b> it slows down like a tape and stops, over the stop time";
const char* const hold = "<b>hold</b> while you hold it, the record and the pads slow to a stop like a hand on the record; let go and they spin back up (following the song: back on the song). How fast: the settings' record stop time and record start time. A host can automate it (record hold), MIDI can learn it";
const char* const stopTime = "<b>stop</b> how long the record takes to stop (at once: a quick halt)";
const char* const startTime = "<b>start</b> how long it takes to reach full speed (at once: on the beat)";
const char* const withDaw = "<b>with DAW</b> the record turns while the DAW plays and stops with it; each start takes the needle back to where "
                            "you put it. Off: play and stop alone";
const char* const cue = "<b>follow the song</b> on: when the DAW plays, the record plays with it from its cue and keeps in time with the song. A hand, a pattern or the hold takes it off the song for a moment; back at full speed it is in time again. When the DAW stops, it stops too (when the DAW stops). Off: only \xe2\x96\xb6 and \xe2\x96\xa0 turn it";
const char* const spin = "<b>when the DAW stops</b> <b>slowly</b>: the record slows to a stop like a turntable switched off \xc2\xb7 <b>at once</b>: it stops there. \xe2\x96\xb6, \xe2\x96\xa0 and the hold use the settings' record start time and record stop time";
const char* const spinUp = "<b>when the DAW plays</b> <b>slowly</b>: the record comes up to speed like a turntable switched on (under half a second), then it is in time with the song \xc2\xb7 <b>at once</b>: it starts on the beat";
const char* const hear = "<b>scratch!</b> hold to scratch the selected slice with the picked pattern (starts on the DAW's next 16th). Right-click: MIDI learn";
const char* const keys = "<b>play it on the keyboard</b> 16 keys in a row scratch slices 1 to 16 with the pattern picked (or a slice's own pattern), over and over while held, harder hits pushing further. On a computer, the DAW's on-screen keyboard plays it too. <b>on | off</b>: the keyboard plays scratches or not. MIDI can learn it";
const char* const zoneStart = "<b>from</b> the first of the 16 keys: \xe2\x80\xb9 \xe2\x80\xba a key (shift: an octave), drag or the wheel, a click types \"C-1\" or \"24\". It never goes over the other keys' places (the keyswitches, the fx pads, the drum cells, the pads)";
const char* const cueSet = "<b>set cue</b> the needle's place now becomes the cue, where the record starts: following the song, every DAW start plays the record from here, in time with the bar you set it on. Picking a slice under the waveform sets the cue too";
const char* const cueBack = "<b>back to cue</b> the needle jumps back to the cue at once (the cue stays where it is). Following the song while the DAW plays, it runs on from there";
// (0.6.3) the strips, the cut key, the drawer
const char* const repeatStrip = "<b>repeat</b> hold it: the sound repeats at the step under your finger, 1 bar at the left to 1/64 at the right. "
                                "Slide while you hold it to change the step at once; let go and it plays on. The notes C1 \xc2\xb7 C#1 \xc2\xb7 D1 \xc2\xb7 D#1 \xc2\xb7 E1 "
                                "(1/2, 1/4, 1/8, 1/16, 1/32) hold it too. A host can automate it; right-click: MIDI learn";
const char* const filterStrip = "<b>filter</b> hold it: the middle is open, to the left a low-pass closes, to the right a high-pass. Let go and it "
                                "opens again. F#1 and G1 hold it half way. A host can automate it; right-click: MIDI learn";
const char* const triplets = "<b>triplets</b> the repeat strip's steps in threes (1/8T: three in a quarter note)";
const char* const cut = "<b>cut</b> the fader shut while you hold it (D2 by default)";
const char* const more = "<b>more</b> every scratch pattern, how long one goes, the selected slice's own pattern and MIDI learn";
const char* const sliceOwn = "<b>this slice's own</b> the selected slice can scratch with a pattern of its own; \xe2\x80\xb9 \xe2\x80\xba pick it";
const char* const fader = "<b>fader</b> lets the record's sound through: open at the left (the turntable's side), closed at the right (the settings can "
                          "swap it). Cut it while you scratch for chirps and transformer sounds";
const char* const curve = "<b>curve</b> how the fader opens: <b>smooth</b> for mixing, <b>sharp</b> for scratching (a small move opens it all)";
// scratch patterns (0.5.0 step 7): the picker's tip is the pattern's own line, then how it works
const char* const pattern = "<b>pattern</b> sets the scratch shape and length (1/2 beat to 1 bar) for <b>scratch!</b> and the scratch zone keys. Hit harder on MIDI keys to push further";
const char* const shapes[] {
    "<b>baby</b> push the record and pull it back with the fader open: you hear both ways",
    "<b>forward</b> the fader is open on the push only: you hear it go forward, the pull goes back in silence",
    "<b>chirp</b> the fader shuts just before the push ends and opens again for the end of the pull: short, clipped \"chirps\"",
    "<b>tear</b> the push in two with a stop between, then one pull: two sounds for one push",
    "<b>transformer</b> a slow, even push and pull while the fader clicks open on every 16th: a robot sound",
    "<b>flare</b> the fader open, clicked shut once in the middle of each stroke: two sounds a stroke",
    "<b>2-click flare</b> two quick clicks shut in each stroke: three sounds a stroke",
    "<b>crab</b> four very fast taps open on the push (four fingers on the fader), the pull silent",
};
static_assert (std::size (shapes) == (size_t) flipper::scratch::numShapes);
} // namespace tip

juce::String u8 (const char* s) { return juce::String::fromUTF8 (s); }

juce::String widestPattern()
{
    juce::String widest;
    for (int i = 0; i < flipper::scratch::numShapes; ++i)
        if (const auto n = patternName (i); n.length() > widest.length())
            widest = n;
    return widest;
}
} // namespace

// --- binding ------------------------------------------------------------------------------------------------------

void FlipperView::bindRecord()
{
    auto& s = proc.apvts;
    platter.onTouched = [this] { waveform.repaint(); };
    // (0.6.1) ▶ plays and stops (a second press stops); with nothing to play it says so
    auto hasRecord = [this] { return proc.sample() != nullptr && proc.sliceCount() > 0; };
    recPlayKey.setGlyph (widgets::Key::Glyph::play);
    recPlayKey.onClick = [this, hasRecord] {
        if (! hasRecord() && ! proc.isRecordPlaying())
            platter.flashHint (tr ("load a sample first"));
        else
            proc.setRecordPlay (! proc.isRecordPlaying());
        refresh();
    };
    recStopKey.setGlyph (widgets::Key::Glyph::stop);
    recStopKey.onClick = [this] {
        proc.setRecordPlay (false);
        refresh();
    };
    // the hold (0.6.1, 판 잡기): while the key is held
    holdKey.setGlyph (widgets::Key::Glyph::hold);
    holdKey.onPress = [this] (bool down) { proc.setRecordHold (down); };
    recStopKnob.setSmall (true);
    recStopKnob.bind (s.getParameter ("rec_stop"));
    recStopKnob.format = [] (float v) { return beatText (FlipperProcessor::recordStopBeats (juce::roundToInt (v))); };
    recStartKnob.setSmall (true);
    recStartKnob.bind (s.getParameter ("rec_start"));
    recStartKnob.format = [] (float v) { return beatText (FlipperProcessor::recordStartBeats (juce::roundToInt (v))); };
    // (0.7.1) typed: beats ("1/4", "0.25", "2"), the nearest step (a number alone went to no step at all)
    auto beatsTyped = [] (int steps, double (*beatsOf) (int)) {
        return [steps, beatsOf] (const juce::String& typed) -> std::optional<float> {
            const auto t = typed.trim();
            if (! t.containsAnyOf ("0123456789"))
                return std::nullopt;
            double want = t.contains ("/") ? t.upToFirstOccurrenceOf ("/", false, false).getDoubleValue()
                                                 / std::max (1.0, t.fromFirstOccurrenceOf ("/", false, false).getDoubleValue())
                                           : t.retainCharacters ("0123456789.").getDoubleValue();
            int best = 0;
            for (int i = 1; i < steps; ++i)
                if (std::abs (beatsOf (i) - want) < std::abs (beatsOf (best) - want))
                    best = i;
            return (float) best;
        };
    };
    recStartKnob.parse = beatsTyped (FlipperProcessor::recStarts, &FlipperProcessor::recordStartBeats);
    recStopKnob.parse = beatsTyped (FlipperProcessor::recStops, &FlipperProcessor::recordStopBeats);
    recCurveKnob.setSmall (true);
    recCurveKnob.bind (s.getParameter ("rec_curve"));
    recCurveKnob.format = [] (float v) { return curveText (v); };
    recDawToggle.setCompact (true);
    recDawToggle.bind ([this] { return proc.getRecordWithDaw(); },
                       [this] (bool on) {
                           proc.setRecordWithDaw (on);
                           refresh();
                       });
    fader.bind (s.getParameter ("rec_fader"));
    // the scratch pattern (0.5.0 step 7): ‹ › step through the patterns (round), the name opens the list
    recPatternField.setArrows (true);
    recPatternField.setSteps (true);
    recPatternField.setEditable (false);
    {
        recPatternField.setSizingText (widestPattern());
    }
    auto stepPattern = [this] (int by) {
        constexpr int n = flipper::scratch::numShapes;
        setParamWithGesture ("rec_pattern", (float) ((proc.recordPattern() + by + n) % n));
        refresh();
    };
    recPatternField.onPrev = [stepPattern] { stepPattern (-1); };
    recPatternField.onNext = [stepPattern] { stepPattern (1); };
    recPatternField.onClick = [this] { showPatternMenu(); };
    recordTitle.setInterceptsMouseClicks (false, false);
    faderTitle.setInterceptsMouseClicks (false, false);
    // the deck (0.6.0): the slices to put on the record, follow the song (cue mode and with DAW in one), how it stops
    // with the DAW, the cue's keys
    chips.count = [this] { return proc.sample() != nullptr ? proc.sliceCount() : 0; };
    chips.colourOf = [this] (int slice) { return pads.sliceColour (slice); };
    chips.current = [this] { return proc.getPlatterSlice(); };
    chips.onPick = [this] (int slice) {
        proc.putSliceOnRecord (slice);
        refresh();
    };
    syncLamp.get = [this] { return proc.apvts.getRawParameterValue ("rec_cue")->load() >= 0.5f; };
    syncLamp.set = [this] (bool on) {
        setParamWithGesture ("rec_cue", on ? 1.0f : 0.0f);
        proc.setRecordWithDaw (on);
        refresh();
    };
    spinSeg.bind (s.getParameter ("rec_spin"), { 1, 0 });
    spinUpSeg.bind (s.getParameter ("rec_spinup"), { 1, 0 });  // (slowly | at once, as the stop's)
    // (레네, after 0.7.2) the pattern heard while held: the slice on the platter, the pattern picked, as a zone note
    hearKey.onPress = [this] (bool down) { proc.hearPattern (down); };
    // the keyboard's part of the drawer: the zone on or off, where it starts (‹ › a note, shift an octave; a drag or
    // the wheel steps it; a click types "C-1" or "24"); a start in another zone's notes is skipped, and said why
    zoneKey.onClick = [this] {
        proc.setScratchZone (! proc.getScratchZone());
        zoneWhy = {};
        refresh();
    };
    zoneField.setArrows (true);
    zoneField.setSteps (true);
    zoneField.setCentred (true);
    zoneField.onPrev = [this] { stepZone (juce::ModifierKeys::currentModifiers.isShiftDown() ? -12 : -1); };
    zoneField.onNext = [this] { stepZone (juce::ModifierKeys::currentModifiers.isShiftDown() ? 12 : 1); };
    zoneField.textToEdit = [this] { return noteName (proc.getZoneStart (FlipperProcessor::Zone::scratch)); };
    zoneField.onSubmit = [this] (const juce::String& t) {
        const auto n = widgets::parseNote (t);
        if (! n.has_value() || *n < 0 || *n > 112)
        {
            refresh();
            return;
        }
        if (const int in = proc.scratchZoneBlocker (*n); in >= 0)
            zoneWhy = noteName (*n) + ": " + tr ("taken by the %s").replace ("%s", zoneName (in));
        else
        {
            proc.setZoneStart (FlipperProcessor::Zone::scratch, *n);
            zoneWhy = {};
        }
        refresh();
    };
    // the cue's keys (0.6.1): their answer over the platter (nothing to cue: they say so). They are deck keys: their
    // icons are the deck's (↓ to a line, a hooked arrow); the key glyphs set here once were never drawn (0.7.2, #20)
    cueSetKey.onClick = [this, hasRecord] {
        if (! hasRecord())
            platter.flashHint (tr ("load a sample first"));
        else
        {
            proc.cueHere();
            platter.flashHint (tr ("cue set"));
        }
    };
    cueBackKey.onClick = [this, hasRecord] {
        if (! hasRecord())
            platter.flashHint (tr ("load a sample first"));
        else
        {
            proc.backToCue();
            platter.flashHint (tr ("back to the cue"));
        }
    };
    // the pattern's length as a seg under it (0.6.1: it was the field's menu alone)
    lengthSeg.setCompact (true);
    lengthSeg.setEven (true);
    lengthSeg.setDeck (false);
    lengthSeg.bind (s.getParameter ("rec_length"));
    // (0.6.2) the deck page's side column: the scratch gesture (the record row's pattern: baby, chirp, transformer, flare),
    // the fader's curve as a toggle (smooth 0 | sharp 1; a value in between picks neither)
    {
        using flipper::scratch::Shape;
        static const int shapes[] { (int) Shape::baby, (int) Shape::chirp, (int) Shape::transformer, (int) Shape::flare };
        gestureSeg.bind ([this] {
            const int now = proc.recordPattern();
            for (int i = 0; i < 4; ++i)
                if (shapes[i] == now)
                    return i;
            return -1;
        }, [this] (int i) {
            setParamWithGesture ("rec_pattern", (float) shapes[juce::jlimit (0, 3, i)]);
            refresh();
        });
        curveSeg.bind ([this] {
            // (0.6.3) a value in between (automation) lights the nearer side
            const float c = proc.apvts.getRawParameterValue ("rec_curve")->load();
            return c < 0.5f ? 0 : 1;
        }, [this] (int i) {
            setParamWithGesture ("rec_curve", i == 1 ? 1.0f : 0.0f);
            refresh();
        });
    }
    gestureSeg.setDeck (false);
    curveSeg.setDeck (true);
    for (auto* seg : { &fxPressSeg, &fxKicksSeg, &spinSeg })
        seg->setDeck (false);
    for (auto* cap : { &fxPresetCap, &gestureCap, &fxPressCap, &fxKicksCap, &spinCap, &curveCap })
        cap->setDeck (true);
    recPlayKey.setDeck ((int) deck::Icon::play, true, false, false);
    recStopKey.setDeck ((int) deck::Icon::stop, false, false, false);
    holdKey.setDeck ((int) deck::Icon::hand, true, true, false);
    cueSetKey.setDeck ((int) deck::Icon::cueSet, false, false, true);
    cueBackKey.setDeck ((int) deck::Icon::cueBack, false, false, true);
    gestureCap.setInterceptsMouseClicks (false, false);
    curveCap.setInterceptsMouseClicks (false, false);
    for (auto* seg : { &fxPressSeg, &fxKicksSeg, &spinSeg })
        seg->setCompact (true);  // (0.6.1: the right column holds the pattern's length too)
    for (auto* c : std::initializer_list<juce::Component*> { &chips, &syncLamp, &spinCap, &spinSeg, &cueSetKey, &cueBackKey, &holdKey, &patternCap,
                                                              &lengthSeg, &spinUpCap, &spinUpSeg, &hearKey, &keysCap, &keysLine, &zoneStartCap,
                                                              &zoneKey, &zoneField })
        addChildComponent (c);
    spinUpSeg.setCompact (true);
    spinUpSeg.setDeck (false);
    for (auto* cap : { &spinUpCap, &keysCap, &keysLine, &zoneStartCap })
    {
        cap->setDeck (true);
        cap->setInterceptsMouseClicks (false, false);
    }
    const std::pair<juce::Component*, const char*> deckNames[] { { &chips, "slice chips" }, { &syncLamp, "follow the song" },
                                                                 { &spinCap, "when the DAW stops caption" }, { &spinSeg, "when the DAW stops" },
                                                                 { &cueSetKey, "set cue" }, { &cueBackKey, "back to cue" }, { &holdKey, "record hold" },
                                                                 { &patternCap, "pattern caption" }, { &lengthSeg, "pattern length" },
                                                                 { &spinUpCap, "when the DAW plays caption" }, { &spinUpSeg, "when the DAW plays" },
                                                                 { &hearKey, "hear pattern" }, { &keysCap, "keyboard caption" }, { &keysLine, "keyboard notes" },
                                                                 { &zoneStartCap, "zone start caption" }, { &zoneKey, "scratch zone" },
                                                                 { &zoneField, "zone start" } };
    for (auto& [c, n] : deckNames)
        c->setName (n);
    for (auto* c : std::initializer_list<juce::Component*> { &platter, &recordTitle, &recPlayKey, &recStopKey, &recStopKnob, &recStartKnob,
                                                              &recDawToggle, &recPatternField, &faderTitle, &fader, &recCurveKnob })
        addChildComponent (c);
    platter.onLearnMenu = [this] {
        using T = flipperplug::midi::Target;
        juce::PopupMenu m;
        m.addSectionHeader (tr ("MIDI learn XY FX"));
        m.addItem (1, tr ("xy fx x"));
        m.addItem (2, tr ("xy fx y"));
        m.addItem (3, tr ("xy fx active"));
        m.addItem (4, tr ("xy fx program"));
        juce::Component::SafePointer<FlipperView> safe (this);
        showMenu (m, menuAtMouse (platter), [safe] (int item) {
            constexpr T choices[] { T::xyX, T::xyY, T::xyActive, T::xyProgram };
            if (safe != nullptr && item >= 1 && item <= 4)
                safe->showLearnMenu (choices[item - 1]);
        });
    };
    const std::pair<juce::Component*, const char*> names[] { { &platter, "platter" }, { &recordTitle, "record title" },
                                                             { &recPlayKey, "record play" }, { &recStopKey, "record stop" },
                                                             { &recStopKnob, "record stop time" }, { &recStartKnob, "record start time" },
                                                             { &recDawToggle, "record with DAW" }, { &recPatternField, "record pattern" },
                                                             { &faderTitle, "fader title" }, { &fader, "fader" }, { &recCurveKnob, "fader curve" } };
    for (auto& [c, n] : names)
        c->setName (n);
    // (0.6.2) over the fader panel: its curve; the gesture in the side column
    for (auto* c : std::initializer_list<juce::Component*> { &gestureCap, &gestureSeg, &curveCap, &curveSeg })
        addChildComponent (c);
    gestureCap.setName ("scratch gesture caption");
    gestureSeg.setName ("scratch gesture");
    curveCap.setName ("fader curve caption");
    curveSeg.setName ("fader curve toggle");

    // (0.6.3) the strips, the cut key on the fader panel, the gesture's drawer
    for (auto* strip : { &repeatStrip, &filterStrip })
        addChildComponent (*strip);
    repeatStrip.setName ("repeat strip");
    filterStrip.setName ("filter strip");
    repeatStrip.tripletKey().setName ("repeat triplets");
    cutKey.setFamily (0);
    cutKey.onPress = [this] (bool down) {
        if (down)
            proc.fxPadDown (0);
        else
            proc.fxPadUp (0);
    };
    moreKey.onClick = [this] { setGestureDrawer (! gestureDrawer); };
    drawerMidiKey.onClick = [this] { showLearnMenuFor (flipperplug::midi::Target::recPattern, drawerShapesA); };
    {
        // (0.7.2, #70) two patterns a row, four rows: the names whole; each cell's tip its own pattern's
        auto row = [this] (widgets::Seg& seg, int first) {
            seg.bind ([this, first] {
                const int now = proc.recordPattern();
                return now >= first && now < first + 2 ? now - first : -1;
            }, [this, first] (int i) {
                setParamWithGesture ("rec_pattern", (float) (first + juce::jlimit (0, 1, i)));
                refresh();
            });
            seg.setDeck (false);
            seg.onHover = [this, &seg, first] (int i) {
                tips.watch (seg, (i >= 0 ? patternTip (first + i) + "<br>" : juce::String()) + trUtf8 (tip::pattern), true);
                if (i >= 0)
                {
                    auto plain = patternTip (first + i).replace ("<b>", "").replace ("</b>", "");
                    seg.setTooltip (plain);
                }
                else
                    seg.setTooltip ({});
            };
        };
        row (drawerShapesA, 0);
        row (drawerShapesB, 2);
        row (drawerShapesC, 4);
        row (drawerShapesD, 6);
    }
    drawerLengthSeg.bind (s.getParameter ("rec_length"));
    drawerLengthSeg.setDeck (false);
    hearKey.setVinylIcon (true);
    drawerSliceField.setArrows (true);
    drawerSliceField.setSteps (true);
    drawerSliceField.setEditable (false);
    drawerSliceField.setCentred (true);
    auto stepOwn = [this] (int by) {
        if (proc.sample() == nullptr || proc.sliceCount() <= 0)
            return;
        const int slice = juce::jlimit (0, proc.sliceCount() - 1, proc.getPlatterSlice());
        constexpr int n = flipper::scratch::numShapes;
        const int own = proc.sliceSettings (slice).scratch;  // -1: the gesture above
        const int next = ((own + 1 + by) % (n + 1) + (n + 1)) % (n + 1) - 1;
        proc.setPadPattern (slice, next);
        refresh();
    };
    drawerSliceField.onPrev = [stepOwn] { stepOwn (-1); };
    drawerSliceField.onNext = [stepOwn] { stepOwn (1); };
    drawerSliceField.onClick = [stepOwn] { stepOwn (1); };
    for (auto* c : std::initializer_list<juce::Component*> { &cutKey, &moreKey, &drawerMidiKey, &drawerShapesCap, &drawerLengthCap, &drawerSliceCap,
                                                              &drawerShapesA, &drawerShapesB, &drawerShapesC, &drawerShapesD, &drawerLengthSeg, &drawerSliceField })
        addChildComponent (c);
    for (auto* cap : { &drawerShapesCap, &drawerLengthCap, &drawerSliceCap })
    {
        cap->setDeck (true);
        cap->setInterceptsMouseClicks (false, false);
    }
    const std::pair<juce::Component*, const char*> drawerNames[] { { &cutKey, "cut key" }, { &moreKey, "gesture more" },
                                                                   { &drawerMidiKey, "gesture MIDI learn" }, { &drawerShapesCap, "gestures caption" },
                                                                   { &drawerLengthCap, "gesture length caption" }, { &drawerSliceCap, "slice gesture caption" },
                                                                   { &drawerShapesA, "gestures 1" }, { &drawerShapesB, "gestures 2" },
                                                                   { &drawerShapesC, "gestures 3" }, { &drawerShapesD, "gestures 4" },
                                                                   { &drawerLengthSeg, "gesture length" }, { &drawerSliceField, "slice gesture" } };
    for (auto& [c, n] : drawerNames)
        c->setName (n);
}

void FlipperView::setGestureDrawer (bool open)
{
    if (open == gestureDrawer)
        return;
    gestureDrawer = open;
    tips.hide();
    relabelDrawer();
    layoutDeck();
    repaint (inDeck (deck::side).expanded (8));
}

// the drawer's words: the key's, the slice on the platter's own gesture
void FlipperView::relabelDrawer()
{
    moreKey.setText (gestureDrawer ? (juce::String::fromUTF8 ("\xe2\x80\xb9 ") + tr ("back")) : tr ("more"));
    moreKey.setCaret (gestureDrawer ? 0 : 1);
    moreKey.setLit (false);
    moreKey.setTooltip (gestureDrawer ? tr ("close scratch setup and return to FX controls (Esc)")
                                      : tr ("open all 8 scratch patterns, speed, per-slice overrides & MIDI scratch keys"));
    const bool any = proc.sample() != nullptr && proc.sliceCount() > 0;
    const int slice = any ? juce::jlimit (0, proc.sliceCount() - 1, proc.getPlatterSlice()) : 0;
    drawerSliceCap.setText (any ? tr ("slice %d's pattern").replace ("%d", juce::String (slice + 1)) : tr ("selected slice's pattern"));
    const int own = any ? proc.sliceSettings (slice).scratch : -1;
    const auto text = own < 0 ? tr ("follow default (%s)").replace ("%s", patternName (proc.recordPattern())) : patternName (own);
    if (drawerSliceField.getText() != text)
        drawerSliceField.setText (text);
    const bool zoneOn = proc.getScratchZone();
    zoneKey.setText (zoneOn ? tr ("on") : tr ("off"));
    zoneKey.setLit (zoneOn);
    if (keysLine.getText() != zoneWords())
        keysLine.setText (zoneWords());
    const auto start = noteName (proc.getZoneStart (FlipperProcessor::Zone::scratch));
    if (zoneField.getText() != start)
        zoneField.setText (start);
    zoneField.setDimmed (! zoneOn);
}

// --- words --------------------------------------------------------------------------------------------------------

void FlipperView::relabelRecord()
{
    const auto titleFont = theme::font (theme::Role::ui, theme::text::blockTitle, Weight::bold);  // (0.7.2, #47: a block's title; record was 13.5, the fader 12.5)
    recordTitle.setLines ({ { { { theme::cased (theme::Role::ui, tr ("record")), titleFont, TextBlock::Ink::ink } }, 18.0f } });
    faderTitle.setLines ({ { { { theme::cased (theme::Role::ui, tr ("fader")), titleFont,
                                 TextBlock::Ink::ink } },
                             18.0f } });
    // ▶ and ■ alone (0.5.0 step 7: the room went to the scratch pattern; their tips say play and stop)
    recPlayKey.setText ({});
    recStopKey.setText ({});
    // (0.7.1: they had none; ▶'s name the record's own word, 재생, not the pads' 치기)
    recPlayKey.setTooltip (tr ("play", "record") + ": " + tr ("the record spins; press again to stop"));
    recStopKey.setTooltip (iconTip ("stop", "the record stops"));
    recStopKnob.setCaption (tr ("stop"));
    recStartKnob.setCaption (tr ("start"));
    holdKey.setText (tr ("record hold"));
    patternCap.setText (tr ("pattern"));
    lengthSeg.setLabels ({ "1/2", "1", "2", tr ("bar") });
    recCurveKnob.setCaption (tr ("curve"));
    for (auto* k : { &recStopKnob, &recStartKnob, &recCurveKnob })
        k->fitRange();  // the widest value in these words: a turn never moves the row
    recDawToggle.setText (tr ("with DAW"));
    syncLamp.setTexts (tr ("follow the song"), tr ("the DAW plays it from the cue"));
    // (레네, after 0.7.2: the two side by side, each half as wide) short words, Korean's as before
    spinCap.setText (tr ("DAW stops", "deck"));
    spinSeg.setLabels ({ tr ("slow", "deck"), tr ("now") });  // (after 0.7.2: each half as wide, English short; Korean 천천히 | 바로)
    spinUpCap.setText (tr ("DAW starts", "deck"));
    spinUpSeg.setLabels ({ tr ("slow", "deck"), tr ("now") });
    hearKey.setText (tr ("scratch!"));
    hearKey.setTooltip (trUtf8 ("hold to scratch the active slice on beat \xc2\xb7 tap a pad to pick which slice gets scratched"));
    keysCap.setText (tr ("MIDI scratch keys"));
    zoneStartCap.setText (tr ("from"));
    // (0.6.2) the side column's words (the deck page): the fx pads' press and kicks-in captions in the deck's words
    gestureCap.setText (tr ("scratch pattern"));
    gestureSeg.setLabels ({ tr ("baby", "gesture"), tr ("chirp", "gesture"), tr ("trans", "gesture"), tr ("flare", "gesture") });
    curveCap.setText (tr ("curve"));
    curveSeg.setLabels ({ tr ("smooth"), tr ("sharp") });
    tips.watch (gestureSeg, trUtf8 ("<b>scratch pattern</b> sets what <b>scratch!</b> and the scratch zone keys do with the selected slice, over and over while held. More: every pattern, length and per-slice pattern"),
                true);
    tips.watch (curveSeg, trUtf8 (tip::curve), true);
    tips.watch (gestureCap, trUtf8 ("<b>scratch pattern</b> sets what <b>scratch!</b> and the scratch zone keys do with the selected slice, over and over while held. More: every pattern, length and per-slice pattern"));
    tips.watch (curveCap, trUtf8 (tip::curve), true);
    cueSetKey.setText (tr ("set cue"));
    cueBackKey.setText (tr ("back to cue"));
    // (0.6.3) the strips, the cut key, the drawer
    {
        juce::StringArray straight, three;
        for (int i = 0; i < flipper::fx::numRepeatSteps; ++i)
        {
            straight.add (i == 0 ? tr ("1 bar") : juce::String (flipper::fx::repeatStepName (i, false)));
            three.add (flipper::fx::repeatStepName (i, true));
        }
        // (0.7.2, #40) no note line: the repeat's notes are not one run (C#1 D1 D#1, G#1 A1: the fx pads' E1 .. G1
        // between), "C#1 …" read as cut, and the line went stale when the notes moved. Their notes are in the help
        repeatStrip.setTitle (tr ("repeat", "strip"), {});
        repeatStrip.setLabels (straight, three);
        filterStrip.setTitle (tr ("filter", "strip"), {});  // (as the repeat's)
        filterStrip.setLabels ({ "LP", tr ("open", "filter"), "HP" }, {});
        tips.watch (repeatStrip, trUtf8 (tip::repeatStrip));
        tips.watch (filterStrip, trUtf8 (tip::filterStrip));
        tips.watch (repeatStrip.tripletKey(), trUtf8 (tip::triplets), true);
        cutKey.setText (tr ("cut"));
        tips.watch (cutKey, trUtf8 (tip::cut));
        drawerShapesCap.setText (tr ("all 8 scratch patterns"));
        drawerLengthCap.setText (tr ("speed"));
        drawerMidiKey.setText (tr ("MIDI"));
        drawerMidiKey.setTooltip (tr ("bind a MIDI knob/button to switch scratch patterns"));
        drawerSliceField.setTip (tr ("give this slice its own dedicated scratch style, or follow the main pattern"));
        zoneKey.setTooltip (tr ("play scratches live on 16 MIDI keyboard notes (one key per slice)"));
        // (0.7.2, #70 and #44) the drawer is the list: every name whole ("transformer"; the row above keeps "trans")
        widgets::Seg* rows[] { &drawerShapesA, &drawerShapesB, &drawerShapesC, &drawerShapesD };
        for (int r = 0; r < 4; ++r)
            rows[r]->setLabels ({ patternName (2 * r), patternName (2 * r + 1) });
        drawerLengthSeg.setLabels ({ "1/2", "1", "2", tr ("bar") });
        tips.watch (moreKey, trUtf8 (tip::more));
        tips.watch (drawerSliceField, trUtf8 (tip::sliceOwn), true);
        for (auto* seg : rows)
            tips.watch (*seg, trUtf8 (tip::pattern), true);
        relabelDrawer();
    }
    tips.watch (syncLamp, trUtf8 (tip::cue));
    tips.watch (spinSeg, trUtf8 (tip::spin), true);
    tips.watch (spinUpSeg, trUtf8 (tip::spinUp), true);
    tips.watch (hearKey, trUtf8 (tip::hear));
    tips.watch (zoneKey, trUtf8 (tip::keys));
    tips.watch (keysCap, trUtf8 (tip::keys));
    tips.watch (keysLine, trUtf8 (tip::keys));
    tips.watch (zoneField, trUtf8 (tip::zoneStart), true);
    tips.watch (zoneStartCap, trUtf8 (tip::zoneStart));
    tips.watch (cueSetKey, trUtf8 (tip::cueSet));
    tips.watch (cueBackKey, trUtf8 (tip::cueBack));
    tips.watch (platter, trUtf8 (tip::platter));
    tips.watch (recPlayKey, trUtf8 (tip::play));
    tips.watch (recStopKey, trUtf8 (tip::stop));
    tips.watch (holdKey, trUtf8 (tip::hold));
    tips.watch (lengthSeg, trUtf8 (tip::pattern), true);
    tips.watch (drawerLengthSeg, trUtf8 (tip::pattern), true);
    tips.watch (drawerMidiKey, drawerMidiKey.getTooltip(), true);
    tips.watch (patternCap, trUtf8 (tip::pattern), true);
    tips.watch (recStopKnob, trUtf8 (tip::stopTime));
    tips.watch (recStartKnob, trUtf8 (tip::startTime));
    tips.watch (recDawToggle, trUtf8 (tip::withDaw));
    tips.watch (fader, trUtf8 (tip::fader), true);
    tips.watch (recCurveKnob, trUtf8 (tip::curve), true);
    recPatternField.setSizingCaptions ({});  // (0.6.1: its caption is the column's, over it; the length a seg under it)
    recPatternField.setSizingText (widestPattern());  // (the names in these words, 0.5.1)
    patternShown = -1;  // (the pattern's words and tip: updateRecord)
    updatePatternField();
}

// the pattern's name (in English in every language), its length over it, its tip: its own line, then how it works
void FlipperView::updatePatternField()
{
    const int shape = proc.recordPattern(), length = proc.recordPatternLength();
    if (shape * 16 + length == patternShown)
        return;
    patternShown = shape * 16 + length;
    recPatternField.setText (patternName (shape));
    recPatternField.setCaption ({});
    juce::ignoreUnused (length);
    tips.watch (recPatternField, trUtf8 (tip::shapes[(size_t) shape]) + "<br>" + trUtf8 (tip::pattern) + "<br>" + trUtf8 (tip::cue), true);
}

// what has the record now, first what overrules the rest: a pattern, the hold, a hand, the motor coming up or going
// down, stopped; then, running as it should, with the song (or off it for now) or on its own
FlipperView::DeckState FlipperView::deckStateOf (const flipper::Engine::RecordStatus& st)
{
    if (st.scratching)
        return DeckState::pattern;
    if (st.held)
        return DeckState::held;
    if (st.hand)
        return DeckState::hand;
    if (st.playing && st.motor < 0.98)
        return DeckState::spinningUp;
    if (! st.playing)
        return std::abs (st.speed) > 0.02 ? DeckState::slowing : DeckState::stopped;
    if (st.following)
        return st.synced ? DeckState::following : DeckState::offSong;
    return DeckState::spinning;
}

juce::String FlipperView::deckStateWords (DeckState s, int pattern) const
{
    switch (s)
    {
        case DeckState::stopped: return tr ("stopped", "deck");
        case DeckState::following: return tr ("with the song", "deck");
        case DeckState::spinning: return tr ("playing", "deck");
        case DeckState::hand: return tr ("scratching by hand");
        case DeckState::pattern: return tr ("pattern: %s").replace ("%s", patternName (juce::jmax (0, pattern)));
        case DeckState::held: return tr ("stopped", "deck");
        case DeckState::slowing: return tr ("slowing down");
        case DeckState::spinningUp: return tr ("spinning up");
        case DeckState::offSong: return tr ("off the song for now");
    }
    return {};
}

void FlipperView::updateDeckState (const flipper::Engine::RecordStatus& st, double now)
{
    const auto want = deckStateOf (st);
    const int pattern = want == DeckState::pattern ? st.pattern : -1;
    if (((int) want != deckStateShown || pattern != deckStatePattern) && deckStateShown >= 0 && now - deckStateSince < deckStateHoldMs)
        return;  // (the one shown stays its 150 ms)
    if ((int) want != deckStateShown || pattern != deckStatePattern)
    {
        deckStateShown = (int) want;
        deckStatePattern = pattern;
        deckStateSince = now;
    }
    // the place as wide as the longest of them in these words (every pattern's name too): it never moves
    if (const int lang = i18n::korean() ? 1 : 0; lang != deckStateEveryLang)
    {
        deckStateEveryLang = lang;
        deckStateEvery.clear();
        for (int i = 0; i <= (int) DeckState::offSong; ++i)
            if ((DeckState) i != DeckState::pattern)
                deckStateEvery.add (deckStateWords ((DeckState) i, -1));
        for (int p = 0; p < flipper::scratch::numShapes; ++p)
            deckStateEvery.add (deckStateWords (DeckState::pattern, p));
    }
    const auto shown = (DeckState) deckStateShown;
    const bool normal = shown == DeckState::following || shown == DeckState::spinning;
    waveform.setDeckState (deckStateWords (shown, deckStatePattern), ! normal, deckStateEvery);
}

// the keys' line: which notes play which slices, or why a step did not go there, or that the zone is off
juce::String FlipperView::zoneWords() const
{
    if (zoneWhy.isNotEmpty())
        return zoneWhy;
    if (! proc.getScratchZone())
        return tr ("the keyboard plays no scratches");
    if (proc.isKeysMode() && proc.getMelodyYields())
        return trUtf8 ("melody uses these keys (Settings \xe2\x86\x92 MIDI)");
    const int s = proc.getZoneStart (FlipperProcessor::Zone::scratch);
    return trUtf8 ("keys %a\xe2\x80\x93%b = slices 1\xe2\x80\x93" "16").replace ("%a", noteName (s)).replace ("%b", noteName (s + FlipperProcessor::zoneNotes - 1));
}

void FlipperView::stepZone (int dir)
{
    const int from = proc.getZoneStart (FlipperProcessor::Zone::scratch);
    const int to = proc.scratchZoneStep (from, dir);
    if (to == from)
    {
        const int would = juce::jlimit (0, 112, from + dir);
        const int in = proc.scratchZoneBlocker (would);
        zoneWhy = in >= 0 ? noteName (would) + ": " + tr ("taken by the %s").replace ("%s", zoneName (in)) : juce::String();
    }
    else
    {
        proc.setZoneStart (FlipperProcessor::Zone::scratch, to);
        zoneWhy = {};
    }
    refresh();
}

juce::String FlipperView::patternTip (int shape) { return trUtf8 (tip::shapes[(size_t) juce::jlimit (0, flipper::scratch::numShapes - 1, shape)]); }

// the name: every pattern (the one picked ticked) and the lengths
void FlipperView::showPatternMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader (tr ("pattern"));
    const int shape = proc.recordPattern(), length = proc.recordPatternLength();
    for (int i = 0; i < flipper::scratch::numShapes; ++i)
        m.addItem (1 + i, patternName (i), true, i == shape);
    m.addSectionHeader (tr ("length"));
    for (int i = 0; i < flipper::scratch::numLengths; ++i)
        m.addItem (101 + i, lengthText (i), true, i == length);
    juce::Component::SafePointer<FlipperView> safe (this);
    showMenu (m, juce::PopupMenu::Options().withTargetComponent (recPatternField), [safe] (int r) {
        if (safe == nullptr || r <= 0)
            return;
        if (r > 100)
            safe->setParamWithGesture ("rec_length", (float) (r - 101));
        else
            safe->setParamWithGesture ("rec_pattern", (float) (r - 1));
        safe->refresh();
    });
}

// scratch mode: a right-click on a pad gives it its own pattern ("this pad uses this shape"), or the record row's again
void FlipperView::showPadPatternMenu (int slice)
{
    if (slice < 0 || slice >= proc.sliceCount())
        return;
    juce::PopupMenu m;
    m.addSectionHeader (tr ("this pad uses this shape"));
    const int own = proc.sliceSettings (slice).scratch;
    m.addItem (1, tr ("the record row's (%s)").replace ("%s", patternName (proc.recordPattern())), true, own < 0);
    m.addSeparator();
    for (int i = 0; i < flipper::scratch::numShapes; ++i)
        m.addItem (10 + i, patternName (i), true, i == own);
    juce::Component::SafePointer<FlipperView> safe (this);
    // at the mouse (a right-click), else under the pad (its page shown); the pads give the menu its scale (0.6.3)
    auto options = menuAtMouse (pads);
    if (! pads.getLocalBounds().contains (pads.getMouseXYRelative()))
        if (const int index = slice - pads.getPage() * pads.perPage(); index >= 0 && index < pads.perPage() && ! pads.padBounds (index).isEmpty())
            options = options.withTargetScreenArea (pads.localAreaToGlobal (pads.padBounds (index).getSmallestIntegerContainer()));
    showMenu (m, options, [safe, slice] (int r) {
        if (safe == nullptr || r <= 0)
            return;
        safe->proc.setPadPattern (slice, r >= 10 ? r - 10 : -1);
        safe->refresh();
    });
}

// --- layout -------------------------------------------------------------------------------------------------------

void FlipperView::layoutRecord()
{
    // (Flipper 2.0) DJ turntable/fader removed: only the dedicated 6-Macro Studio XY FX Pad (`platter`) shows on FX
    const bool on = fxLaid;
    show (platter, on);
    for (auto* c : std::initializer_list<juce::Component*> { &recPlayKey, &recStopKey, &fader, &recordTitle, &recDawToggle, &recStopKnob, &recStartKnob,
                                                              &recPatternField, &faderTitle, &recCurveKnob, &patternCap })
        show (*c, false);
    waveform.setRecordMode (on);
}

// (Flipper 2.0) Top-down FX Deck Layout:
//   Left   (368 x 314): Dedicated 6-Macro Studio XY FX Pad (`platter`) with HOLD & RESET
//   Middle (328 x 304): Repeat & Filter touch strips + expanded tall 4x2 Performance FX Pads (fader removed!)
//   Right  (214 x 304): FX Presets menu, Pad Press, Kicks In, and compact One-Shot Scratch Sound Generator card
namespace
{
// The frame and its controls must use the same inset from the last switch.
juce::Rectangle<int> scratchCardIn (juce::Rectangle<int> side, int timingBottom)
{
    return side.withTop (timingBottom + 10).withTrimmedBottom (4);
}
} // namespace

void FlipperView::layoutDeck()
{
    const bool on = fxLaid;
    const bool drawer = on && gestureDrawer;
    // Permanently hide removed DJ turntable / crossfader / cue / spin clutter
    for (auto* c : std::initializer_list<juce::Component*> { &cueSetKey, &cueBackKey, &holdKey, &curveCap, &curveSeg, &cutKey,
                                                              &syncLamp, &spinCap, &spinSeg, &spinUpCap, &spinUpSeg })
        show (*c, false);
    for (auto* c : std::initializer_list<juce::Component*> { &repeatStrip, &filterStrip, &moreKey, &hearKey })
        show (*c, on);
    show (gestureCap, on && ! drawer);
    show (fxPresetCap, on && ! drawer);
    show (fxPresetKey, on && ! drawer);
    show (fxPresetPrevKey, on && ! drawer);
    show (fxPresetNextKey, on && ! drawer);
    show (gestureSeg, on && ! drawer);
    show (lengthSeg, on && ! drawer);
    for (auto* c : std::initializer_list<juce::Component*> { &fxPressCap, &fxPressSeg, &fxKicksCap, &fxKicksSeg })
        show (*c, on && ! drawer);
    for (auto* c : std::initializer_list<juce::Component*> { &drawerShapesCap, &drawerShapesA, &drawerShapesB, &drawerShapesC, &drawerShapesD, &drawerLengthCap, &drawerLengthSeg,
                                                              &drawerSliceCap, &drawerSliceField, &drawerMidiKey, &keysCap, &keysLine, &zoneStartCap, &zoneKey, &zoneField })
        show (*c, drawer);
    if (! on)
    {
        proc.setRecordHold (false);
        return;
    }
    // Middle column: Repeat & Filter strips + tall expanded FX pads
    for (auto [strip, place] : { std::pair { &repeatStrip, deck::stripRepeat }, std::pair { &filterStrip, deck::stripFilter } })
    {
        strip->setBounds (inDeck (place));
        strip->setDeckOrigin ({ (float) (deckArea.getX() - strip->getX()), (float) (deckArea.getY() - strip->getY()) });
    }
    // Left column: Full-height 6-Macro Studio XY FX Pad
    platter.setBounds (inDeck ({ 0, 0, 368, 310 }));  // clear the footer divider

    // Right column: Clean 4-block vertical stack with generous spacing
    const auto side = inDeck (deck::side);
    int sy = side.getY();
    fxPresetCap.setBounds (side.getX(), sy, side.getWidth(), deck::captionHeight);
    {
        const int py = sy + deck::captionHeight + 4;
        constexpr int stepW = 24, gap = 4;
        fxPresetPrevKey.setBounds (side.getX(), py, stepW, 26);
        fxPresetNextKey.setBounds (side.getRight() - stepW, py, stepW, 26);
        fxPresetKey.setBounds (side.getX() + stepW + gap, py, side.getWidth() - 2 * (stepW + gap), 26);
    }
    sy += deck::captionHeight + 4 + 26 + 8;

    fxPressCap.setBounds (side.getX(), sy, side.getWidth(), deck::captionHeight);
    fxPressSeg.setBounds (side.getX(), sy + deck::captionHeight + 4, side.getWidth(), deck::segHeight);
    sy += deck::captionHeight + 4 + deck::segHeight + 8;

    fxKicksCap.setBounds (side.getX(), sy, side.getWidth(), deck::captionHeight);
    fxKicksSeg.setBounds (side.getX(), sy + deck::captionHeight + 4, side.getWidth(), deck::segHeight);

    const auto card = scratchCardIn (side, fxKicksSeg.getBottom()).reduced (8, 6);
    if (! drawer)
    {
        gestureSeg.setTight (true);
        gestureSeg.setFill (true);
        lengthSeg.setTight (true);
        lengthSeg.setFill (true);
        const int mw = std::max (48, moreKey.getIdealWidth());
        moreKey.setBounds (card.getRight() - mw, card.getY(), mw, 18);
        gestureCap.setBounds (card.getX(), card.getY() + 2, moreKey.getX() - card.getX() - 4, deck::captionHeight);
        int cy = card.getY() + 20;
        const int segH = gestureSeg.getIdealHeight();
        gestureSeg.setBounds (card.getX(), cy, card.getWidth(), segH);
        cy += segH + 4;
        lengthSeg.setBounds (card.getX(), cy, card.getWidth(), segH);
        cy += segH + 5;
        hearKey.setBounds (card.getX(), cy, card.getWidth(), std::max (24, card.getBottom() - cy));
    }
    else
    {
        // Full Scratch Setup Drawer (220 x 300): prominent ‹ back header, 8 patterns, in-drawer scratch! audition,
        // speed, per-slice override, and MIDI scratch keyboard zone.
        const auto d = deck::drawer.translated (side.getX(), side.getY()).reduced (10, 8);
        int y = d.getY();
        const int bw = std::max (58, moreKey.getIdealWidth());
        const int dmw = std::max (44, drawerMidiKey.getIdealWidth());
        moreKey.setBounds (d.getX(), y, bw, 20);
        moreKey.toFront (false);
        drawerMidiKey.setBounds (d.getRight() - dmw, y, dmw, 20);
        y += 25;
        drawerShapesCap.setBounds (d.getX(), y, d.getWidth(), deck::captionHeight);
        y += 14;
        for (auto* seg : { &drawerShapesA, &drawerShapesB, &drawerShapesC, &drawerShapesD })
        {
            seg->setBounds (d.getX(), y, d.getWidth(), 20);
            y += 22;
        }
        y += 3;
        hearKey.setBounds (d.getX(), y, d.getWidth(), 24);
        hearKey.toFront (false);
        y += 28;
        drawerLengthCap.setBounds (d.getX(), y + 4, 48, deck::captionHeight);
        drawerLengthSeg.setBounds (d.getX() + 50, y, d.getWidth() - 50, 20);
        y += 25;
        drawerSliceCap.setBounds (d.getX(), y, d.getWidth(), deck::captionHeight);
        drawerSliceField.setBounds (d.getX(), y + deck::captionHeight + 3, d.getWidth(), 21);
        {
            int k = d.getBottom() - 55;
            const int zw = std::max (44, zoneKey.getIdealWidth());
            keysCap.setBounds (d.getX(), k + 2, d.getWidth() - zw - 6, deck::captionHeight);
            zoneKey.setBounds (d.getRight() - zw, k, zw, 18);
            k += 20;
            keysLine.setBounds (d.getX(), k, d.getWidth(), deck::captionHeight + 2);
            k += 15;
            const int cw = std::max (28, zoneStartCap.getIdealWidth());
            zoneStartCap.setBounds (d.getX(), k + 4, cw, deck::captionHeight);
            zoneField.setBounds (d.getX() + cw + 6, k, d.getWidth() - cw - 6, 20);
        }
    }
}

void FlipperView::paintDeck (juce::Graphics& g)
{
    const auto d = deckArea.toFloat();
    deck::paintBackground (g, d);
    deck::paintRules (g, d);
    // Clean subtle frame around the One-Shot Scratch card in the right column
    const auto side = inDeck (deck::side);
    const auto scratchCard = scratchCardIn (side, fxKicksSeg.getBottom()).toFloat();
    if (! gestureDrawer && g.clipRegionIntersects (scratchCard.expanded (8.0f).getSmallestIntegerContainer()))
    {
        g.setColour (juce::Colour (0xff0e111a).withAlpha (0.52f));
        theme::fillFace (g, scratchCard, 7.0f);
        g.setColour (juce::Colour (0xffffffff).withAlpha (0.11f));
        theme::strokeFace (g, scratchCard.reduced (0.5f), 6.5f, 1.0f);
    }
    if (gestureDrawer)
    {
        const auto drawerBox = deck::drawer.translated (side.getX(), side.getY()).toFloat();
        if (g.clipRegionIntersects (drawerBox.expanded (24.0f).getSmallestIntegerContainer()))
            deck::paintDrawer (g, drawerBox);
    }
}

juce::String FlipperView::beatWords (double beats) { return beatText (beats); }
juce::String FlipperView::lengthWords (int i) { return lengthText (i); }

// a right-click on the scratch gesture (0.6.2): the slice on the platter's own gesture (0.6.1 left that menu without a
// place), the record row's gesture among every one, its length, and MIDI
void FlipperView::showGestureMenu()
{
    juce::PopupMenu m;
    const bool any = proc.sample() != nullptr && proc.sliceCount() > 0;
    const int slice = any ? juce::jlimit (0, proc.sliceCount() - 1, proc.getPlatterSlice()) : -1;
    if (slice >= 0)
    {
        m.addSectionHeader (tr ("slice %d's own").replace ("%d", juce::String (slice + 1)));
        const int own = proc.sliceSettings (slice).scratch;
        m.addItem (1, tr ("follow scratch pattern (%s)").replace ("%s", patternName (proc.recordPattern())), true, own < 0);
        for (int i = 0; i < flipper::scratch::numShapes; ++i)
            m.addItem (10 + i, patternName (i), true, i == own);
    }
    m.addSectionHeader (tr ("scratch pattern"));
    const int shape = proc.recordPattern(), length = proc.recordPatternLength();
    for (int i = 0; i < flipper::scratch::numShapes; ++i)
        m.addItem (100 + i, patternName (i), true, i == shape);
    m.addSectionHeader (tr ("length"));
    for (int i = 0; i < flipper::scratch::numLengths; ++i)
        m.addItem (200 + i, lengthText (i), true, i == length);
    m.addSeparator();
    m.addItem (300, "MIDI" + juce::String::fromUTF8 ("\xe2\x80\xa6"));
    juce::Component::SafePointer<FlipperView> safe (this);
    showMenu (m, menuAtMouse (gestureSeg), [safe, slice] (int r) {
        if (safe == nullptr || r <= 0)
            return;
        if (r == 300)
            safe->showLearnMenu (flipperplug::midi::Target::recPattern);
        else if (r >= 200)
            safe->setParamWithGesture ("rec_length", (float) (r - 200));
        else if (r >= 100)
            safe->setParamWithGesture ("rec_pattern", (float) (r - 100));
        else if (slice >= 0)
            safe->proc.setPadPattern (slice, r >= 10 ? r - 10 : -1);
        safe->refresh();
    });
}

// --- state --------------------------------------------------------------------------------------------------------

void FlipperView::updateRecord()
{
    if (! fxLaid)
        return;
    // (0.6.0) the record follows the sample's record speed (the machines'; the clean engine plays it as it is)
    platter.setRecordKind (proc.sampleInfo().machine.kind != flipper::machine::Kind::clean
                               ? juce::jlimit (0, 2, (int) std::lround (proc.apvts.getRawParameterValue ("record_speed")->load()))
                               : 0);
    {
        // (0.6.2) what the deck shows: the slice on the platter, where it and every 4th slice start in the grooves (the
        // grooves are the range, the outer edge its start), the needle's setting
        const bool any = proc.sample() != nullptr && proc.sliceCount() > 0;
        const int on = any ? juce::jlimit (0, proc.sliceCount() - 1, proc.getPlatterSlice()) : 0;
        const auto& c = proc.chop();
        const double len = (double) std::max<int64_t> (1, c.rangeEnd - c.rangeStart);
        auto posOf = [&] (int i) { return juce::jlimit (0.0, 1.0, (double) (c.sliceStart (i) - c.rangeStart) / len); };
        std::vector<float> gaps;
        if (any)
            for (int i = 4; i < proc.sliceCount(); i += 4)
                gaps.push_back ((float) posOf (i));
        platter.setDeck (any, on, any ? posOf (on) : 0.0, std::move (gaps), proc.getNeedleMode());
        platter.setLabelColour (any ? pads.sliceColour (on) : juce::Colour (0x00000000));
        // Show active target slice + exact MIDI note right on the scratch generator card (respects white-keys & drum-zone skip)
        hearKey.setEnabled (any);
        FlipperTooltips::setWhyOff (hearKey, any ? juce::String() : tr ("load and chop a sample first"));
        if (any)
        {
            const int midiKey = proc.noteOfPad (on);
            const auto cap = tr ("scratch") + juce::String::fromUTF8 (" \xc2\xb7 #") + juce::String (on + 1) + " (" + noteName (midiKey) + ")";
            gestureCap.setText (cap);
        }
        else
            gestureCap.setText (tr ("scratch pattern"));
    }
    platter.sync();
    chips.sync();
    syncLamp.sync();
    repeatStrip.sync();
    filterStrip.sync();
    cutKey.setLit ((proc.fxPadsLit() & 1u) != 0);
    if (gestureDrawer)
    {
        relabelDrawer();
        repaintWhenChanged (drawerShapesA, (uint64_t) (drawerShapesA.getSelected() + 1));
        repaintWhenChanged (drawerShapesB, (uint64_t) (drawerShapesB.getSelected() + 1));
        repaintWhenChanged (drawerShapesC, (uint64_t) (drawerShapesC.getSelected() + 1));
        repaintWhenChanged (drawerShapesD, (uint64_t) (drawerShapesD.getSelected() + 1));
        repaintWhenChanged (drawerLengthSeg, (uint64_t) (drawerLengthSeg.getSelected() + 1));
    }
    repaintWhenChanged (spinSeg, (uint64_t) spinSeg.getSelected());
    repaintWhenChanged (spinUpSeg, (uint64_t) spinUpSeg.getSelected());
    hearKey.setLit (proc.isHearing());
    if (gestureDrawer)
    {
        const bool zoneOn = proc.getScratchZone();
        zoneKey.setText (zoneOn ? tr ("on") : tr ("off"));
        zoneKey.setLit (zoneOn);
        if (keysLine.getText() != zoneWords())
            keysLine.setText (zoneWords());
        const auto start = noteName (proc.getZoneStart (FlipperProcessor::Zone::scratch));
        if (zoneField.getText() != start)
            zoneField.setText (start);
        zoneField.setDimmed (! zoneOn);
    }
    repaintWhenChanged (gestureSeg, (uint64_t) (gestureSeg.getSelected() + 1));
    repaintWhenChanged (curveSeg, (uint64_t) (curveSeg.getSelected() + 1));
    recPlayKey.setOn (proc.isRecordPlaying());
    holdKey.setOn (proc.isRecordHeld());
    fader.setReversed (proc.getFaderReverse());
    // a scratch pattern playing: the cap shows its hand on the fader (the platter turns with it by itself)
    const auto st = proc.recordStatus();
    fader.showPattern (st.scratching ? (float) st.cap : -1.0f);
    updateDeckState (st, juce::Time::getMillisecondCounterHiRes());
    updatePatternField();
    repaintWhenChanged (recDawToggle, (uint64_t) proc.getRecordWithDaw());
}
