// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The FX screen's side of the editor (0.5.0, plan 04 §06–08): the tab, the rack's ten tiles in their four groups,
// the picked slot's detail row, the fx pads' settings in the drawer and the fx pads over the slice pads. The parts
// themselves (tiles, lamps, pads, icons, panels) are in FxScreen.h; this file binds them to the parameters and the
// processor's fx pad settings, lays them out, words them and paints what lies under them.
#include "Format.h"
#include "PluginEditor.h"
#include "I18n.h"

using i18n::tr;
using theme::Weight;
using Target = flipperplug::midi::Target;

namespace
{
namespace midi = flipperplug::midi;
namespace fx = flipper::fx;

juce::String u (const char* utf8) { return juce::String::fromUTF8 (utf8); }
juce::String trUtf8 (const char* english) { return tr (juce::String::fromUTF8 (english)); }
using numfmt::noteName;  // (0.7.2, #52: Format.h; 60 = C3)
const juce::String enDash = u ("\xe2\x80\x93"), dot = u (" \xc2\xb7 ");

// what each slot's detail row holds, in order: the target names the parameter (and the control's kind); a knob's or a
// switch's words, a seg's labels (translated when `words`; else names: LP, soft, room …), a tip in help mode
struct ItemDef
{
    int slot;
    Target target;
    const char* caption;
    std::vector<const char*> labels;
    bool words = false;
    bool bipolar = false;
    const char* tip = nullptr;
};

namespace tip
{
const char* const mix = "<b>mix</b> blends the original and processed signals. At 100% you hear only the effect.";
const char* const flux = "<b>variation</b> adds subtle changes in time with the beat.";
const char* const tone = "<b>tone</b> darker (-) or brighter (+)";
} // namespace tip

const std::vector<ItemDef>& itemDefs()
{
    static const std::vector<ItemDef> defs {
        { 0, Target::fxFilterType, nullptr, { "LP", "BP", "HP" }, false, false,
          "<b>LP</b> keeps the lows \xc2\xb7 <b>BP</b> keeps a band in the middle \xc2\xb7 <b>HP</b> keeps the highs" },
        { 0, Target::fxFilterSlope, nullptr, { "12 dB", "24 dB" }, false, false, "<b>12 dB</b> a gentle slope \xc2\xb7 <b>24 dB</b> a steep one" },
        { 0, Target::fxFilterReso, "resonance", {}, false, false, "<b>resonance</b> boosts frequencies near the cutoff." },
        { 0, Target::fxFilterCircuit, nullptr, { "clean", "warm" }, true, false,
          "<b>clean</b> filters without saturation<br><b>warm</b> adds saturation, using a ladder for 24 dB LP" },
        { 0, Target::fxFilterPlace, nullptr, { "rack order", "after FX" }, true, false,
          "<b>rack order</b> follows the filter tile as you move it<br><b>after FX</b> filters the entire rack including echo and space, before master" },
        { 1, Target::fxPunchMode, nullptr, { "classic", "feedback" }, true, false,
          "<b>classic</b> responds to the input level.<br><b>feedback</b> responds to the compressed signal." },
        { 1, Target::fxPunchSnap, "snap", {}, false, false, "<b>snap</b> turn up for a slower attack to let more of the initial hit through." },
        { 1, Target::fxPunchMix, "mix", {}, false, false, tip::mix },
        { 2, Target::fxDistortType, nullptr, { "soft", "tube", "fuzz", "clip", "fold" }, true, false,
          "<b>soft</b> round, brings the sound forward \xc2\xb7 <b>tube</b> sweet and thick \xc2\xb7 <b>fuzz</b> nearly square \xc2\xb7 "
          "<b>clip</b> cuts the peaks off: hard, loud drums \xc2\xb7 <b>fold</b> folds them back: metallic" },
        { 2, Target::fxDistortTone, "tone", {}, false, true, tip::tone },
        { 2, Target::fxDistortFocus, "focus", {}, false, false, "<b>focus</b> targets a frequency range. Turn off to distort the full signal." },
        { 2, Target::fxDistortMix, "mix", {}, false, false, tip::mix },
        { 2, Target::fxDistortFlux, "variation", {}, false, false, tip::flux },
        { 3, Target::fxCrushMode, nullptr, { "bit", "lossy" }, true, false,
          "<b>bit</b> reduces rate and depth. <b>lossy</b> strips spectral detail.<br>Light both to run bit first. Click one again to remove it.<br>Use the lamp to bypass crush." },
        { 3, Target::fxCrushRate, "rate", {}, false, false, "<b>rate</b> turn up to reduce the sample rate." },
        { 3, Target::fxCrushSmooth, nullptr, { "steps", "smooth" }, true, false,
          "<b>steps</b> hard steps, gritty \xc2\xb7 <b>smooth</b> softer between them" },
        { 3, Target::fxCrushBits, "bits", {}, false, false, "<b>bits</b> lower values add grain and noise." },
        { 3, Target::fxCrushOutput, nullptr, { "normal", "delta" }, true, false,
          "<b>normal</b> plays the processed sound.<br><b>delta</b> isolates what lossy removes. Set mix to 100% to hear it alone." },
        { 3, Target::fxCrushMix, "mix", {}, false, false, tip::mix },
        { 3, Target::fxCrushFlux, "variation", {}, false, false, tip::flux },
        { 4, Target::fxTapeFlux, "drive mod", {}, false, false, "<b>drive mod</b> varies the tape drive in time with the beat." },
        { 4, Target::fxTapeWow, "wow", {}, false, false, "<b>wow</b> slow pitch drift from changes in tape speed" },
        { 4, Target::fxTapeFlutter, "flutter", {}, false, false, "<b>flutter</b> fast, fine pitch fluctuations" },
        { 5, Target::fxChorusSpeed, "speed", {}, false, false, "<b>speed</b> how fast the copies move" },
        { 5, Target::fxChorusRange, "range", {}, false, false, "<b>range</b> how far they move" },
        { 5, Target::fxChorusMix, "mix", {}, false, false, tip::mix },
        { 6, Target::fxNoiseType, nullptr, { "wear", "cassette", "vinyl" }, true, false,
          "<b>wear</b> roughens transients.<br><b>cassette</b> softens peaks with slight dropouts and hiss.<br><b>vinyl</b> rounds the highs and adds groove noise and crackle." },
        { 6, Target::fxNoiseTone, "tone", {}, false, true, tip::tone },
        { 6, Target::fxNoiseFlux, "variation", {}, false, false, tip::flux },
        { 7, Target::fxEchoMode, nullptr, { "tape", "digital", "grain", "chip" }, true, false,
          "<b>tape</b> warm repeats that wear away \xc2\xb7 <b>digital</b> clean, left and right in turn \xc2\xb7 <b>grain</b> repeats "
          "in small broken pieces \xc2\xb7 <b>chip</b> warm 16-bit console FIR echo" },
        // (0.6.3) the time on the DAW's beat, or in ms (one of the two knobs shows, in the same place)
        { 7, Target::fxEchoSync, nullptr, { "sync", "ms" }, true, false,
          "<b>sync</b> the time on the DAW's beat \xc2\xb7 <b>ms</b> the time in milliseconds, whatever the tempo" },
        { 7, Target::fxEchoTime, "time", {}, false, false, "<b>time</b> on the DAW's beat (. dotted, T triplet)" },
        // (0.7.0 sweep) the shortest time each echo plays (the knob shows the time that plays)
        { 7, Target::fxEchoMs, "time", {}, false, false,
          "<b>time</b> in milliseconds (1 to 2000)<br>shortest: digital, grain and chip 20 ms, tape about 75 ms (shorter plays twice as long)" },
        { 7, Target::fxEchoRepeats, "repeats", {}, false, false, "<b>repeats</b> how many times it comes back" },
        // (0.6.4) the digital echo's ping-pong (digital only: dimmed in the others)
        { 7, Target::fxEchoPingPong, "ping-pong", {}, false, false,
          "<b>ping-pong</b> digital echo: the repeats go left and right in turn (off: each side echoes itself)<br>digital only" },
        { 7, Target::fxEchoTone, "tone", {}, false, true, tip::tone },
        // (0.6.0) the grain echo's grains: their pitch and direction
        { 7, Target::fxEchoGrainPitch, "grain pitch", {}, false, true, "<b>grain pitch</b> grain echo: each grain up or down by semitones (+12: an octave up)<br>grain only" },
        { 7, Target::fxEchoGrainRev, nullptr, { "forward", "reverse" }, true, false,
          "<b>forward</b> grains as they were \xc2\xb7 <b>reverse</b> each grain backwards<br>grain only" },
        { 8, Target::fxSpaceModel, nullptr, { "room", "hall", "galaxy", "light", "tiny" }, true, false,
          "<b>room</b> a small wooden room · <b>hall</b> a big bright hall · <b>galaxy</b> huge and floating · <b>light</b> light and airy · <b>tiny</b> a tiny space" },
        { 8, Target::fxSpaceDecay, "decay", {}, false, false, "<b>decay</b> how long the space rings" },
        { 8, Target::fxSpacePredelay, "pre-delay", {}, false, false, "<b>pre-delay</b> a moment before the space starts: the hit stays clear" },
        { 8, Target::fxSpaceTone, "tone", {}, false, true, "<b>tone</b> shapes the reverb tail: left cuts highs for a dark warm space, right trims lows for airy shimmer" },
        { 8, Target::fxSpaceStereo, "stereo", {}, false, true, "<b>stereo</b> how wide the space is (100 %: as it is)" },
        { 8, Target::fxSpaceFlux, "variation", {}, false, false, tip::flux },
        { 9, Target::fxAllInput, "input", {}, false, false, "<b>input</b> pushes the whole rack harder into a soft clipper" },
        { 9, Target::fxAllWidth, "width", {}, false, true, "<b>width</b> 0 % one speaker's worth, 100 % as it is, 200 % wider" },
        { 9, Target::fxAllTone, "tone", {}, false, true, tip::tone },
        // (0.6.1) no output level on the master any more: the header's volume is the one level (fx_all_output stays a
        // parameter and still sounds, for projects and automation from before); the limiter's mode is here instead
    };
    return defs;
}

// a tile's tip: what the slot does, then how a tile works
const char* const slotTips[] {
    "<b>filter</b> turn up for a darker (LP), thinner (HP) or narrower (BP) sound. At zero, the filter is bypassed.",
    "<b>punch</b> controls peaks and brings out the body of each hit.",
    "<b>distort</b> adds harmonics. Choose a distortion type below.",
    "<b>crush</b> turn up for more bit reduction, spectral loss or both.",
    "<b>tape</b> turn up the drive for fuller lows and softer peaks.",
    "<b>chorus</b> blends in gently detuned copies for a wider sound.",
    "<b>texture</b> colors playback. Right-click the waveform to print vinyl or cassette into the sample.",
    "<b>echo</b> adds repeats in sync with the beat or at a fixed delay time.",
    "<b>space</b> adds reverb. Choose the space and adjust its decay below.",
    "<b>master</b> the end of the chain: every slot goes through it. Its knob: how much of the rack you hear (0 %: the sound as it "
    "goes in). Its lamp: the whole rack on or off; the slots keep their own lamps (faint while it is off). The fx pads always work.",
};
const char* const tileTip = "<b>click</b> a slot for its knobs below \xc2\xb7 the <b>lamp</b> takes it out (its knob stays) \xc2\xb7 at <b>0</b> it is off "
                            "and costs nothing";

const char* const pressTip = "<b>while held</b> a pad works while you hold it \xc2\xb7 <b>latch</b> one press turns it on, the next one off";
const char* const kicksTip = "<b>now</b> starts repeats and tape effects immediately. Choose <b>1/16</b> or <b>beat</b> to wait for the next sixteenth note or beat.";
const char* const rowsTip = "<b>top row</b> 16 fx pads over a row of slices \xc2\xb7 <b>2 rows</b> bigger fx pads with their notes (play the "
                            "slices from a controller)";
const char* const notesTip = "the fx pads' MIDI notes: <b>cut</b> takes the first, the others go up from it. A red mark: slices play some of "
                             "them too (the slice wins)";
// (0.6.1) the master's row: the safety limiter
const char* const limitTip = "<b>limiter</b> the last step before the volume, always working (the rack off too): <b>safe</b> catches only what would go over -0.3 dBFS, the rest stays as it is · <b>vintage</b> squeezes the loud parts and rounds them off: push the master's input for more · <b>off</b> does nothing · each output on its own: outputs added together in the DAW can still go over";
const char* const listenTip = "<b>listen</b> the next note you play becomes cut's";
const char* const padsTip = "<b>fx pads</b> <b>teal</b> the tape (stop, back, half, rev) · <b>violet</b> echo and crush · <b>red</b> cut and a 1/16 gate. You can combine effects. The last tape move wins.";

// "2.4k", "800", "12k"
juce::String hzText (double hz)
{
    if (hz < 1000.0)
        return juce::String (juce::roundToInt (hz));
    if (hz < 9950.0)
        return juce::String (hz / 1000.0, 1) + "k";
    return juce::String (juce::roundToInt (hz / 1000.0)) + "k";
}

void show (juce::Component& c, bool on)
{
    if (c.isVisible() != on)
        c.setVisible (on);
}

int choiceIndex (juce::AudioProcessorValueTreeState& s, const char* id)
{
    const auto* v = s.getRawParameterValue (id);
    return v != nullptr ? juce::roundToInt (v->load()) : 0;
}

float rawValue (juce::AudioProcessorValueTreeState& s, const juce::String& id)
{
    const auto* v = s.getRawParameterValue (id);
    return v != nullptr ? v->load() : 0.0f;
}
} // namespace

// --- the tiles' places ------------------------------------------------------------------------------------------

juce::Rectangle<int> FlipperView::tileBounds (int slot) { return tileBoundsIn (rackRow, slot); }

juce::Rectangle<int> FlipperView::tileBoundsIn (juce::Rectangle<int> row, int slot)
{
    // ten tiles across the rack row in their four groups: 6 px between two tiles of a group, 16 between groups (0.7.2,
    // #64: the spacing steps; they were 5 and 14). (0.7.2, #73) in whole pixels: every tile one width, the pixels left
    // over shared by the gaps between groups (rounding each edge made tiles 84 and 85 wide, pitches 90 and 91)
    constexpr int gap = theme::space::group, groupGap = theme::space::cluster, groupCount = 4;
    const int room = row.getWidth() - (fxui::numSlots - groupCount) * gap - (groupCount - 1) * groupGap;
    const int w = room / fxui::numSlots, spare = room - w * fxui::numSlots;
    const int s = juce::jlimit (0, fxui::numSlots - 1, slot), group = fxui::groupOf (s);
    int x = row.getX() + s * w + (s - group) * gap + group * groupGap;
    for (int g = 0; g < group; ++g)  // the spare pixels: the first gaps between groups one more each
        x += spare / (groupCount - 1) + (g < spare % (groupCount - 1) ? 1 : 0);
    return { x, tileTop, w, RackTile::height };
}

juce::Rectangle<int> FlipperView::tilePlace (int slot) const
{
    if (slot >= fxui::numSlots - 1)
        return tileBounds (fxui::numSlots - 1);  // the master: always at the end
    const auto order = proc.getFxOrder();
    for (int i = 0; i < (int) order.size(); ++i)
        if (order[(size_t) i] == slot)
            return tileBounds (i);
    return tileBounds (slot);
}

std::vector<juce::Component*> FlipperView::fxDetailControls (int slot) const
{
    std::vector<juce::Component*> out;
    for (auto& item : fxItems)
        if (item.slot == slot)
            out.push_back (item.control.get());
    if (slot == fxui::numSlots - 1)
        out.push_back (const_cast<widgets::Seg*> (&limitSeg));  // (0.6.1) the limiter's mode, last in the master's row
    return out;
}

// --- binding ------------------------------------------------------------------------------------------------------

void FlipperView::bindFx()
{
    fxView = proc.getFxView();
    fxLaid = fxView && ! drumShown && ! startChoices.isVisible();
    fxSlotShown = proc.getFxSlot();
    syncHeaderTabs();
    soundTab.onClick = [this] {
        proc.setDrumView (false);
        setFxView (false);
        showDrum (false);
    };
    fxTab.onClick = [this] { setFxView (true); };
    drumTab.onClick = [this] {
        proc.setDrumView (true);
        setFxView (false);
        showDrum (true);
    };

    for (int k = 0; k < fxui::numSlots; ++k)
    {
        auto tile = std::make_unique<RackTile> (k);
        const auto id = juce::String ("fx_") + fxui::slotName (k);
        tile->dial.bind (proc.apvts.getParameter (id));
        tile->lamp.bind (proc.apvts.getParameter (k == fxui::numSlots - 1 ? juce::String ("fx_on") : id + "_on"));
        tile->onPick = [this, k] { pickFxSlot (k); };
        // (0.6.0) dragged across the row: the slot goes to the place its middle was let go over (the master stays last)
        tile->onDrop = [this] (int slot, int centreX) {
            auto order = proc.getFxOrder();
            int best = 0, bestD = 1 << 30;
            for (int i = 0; i < (int) order.size(); ++i)
                if (const int d = std::abs (tileBounds (i).getCentreX() - centreX); d < bestD)
                {
                    bestD = d;
                    best = i;
                }
            std::vector<int> v (order.begin(), order.end());
            v.erase (std::remove (v.begin(), v.end(), slot), v.end());
            v.insert (v.begin() + best, slot);
            for (size_t i = 0; i < order.size(); ++i)
                order[i] = v[i];
            proc.setFxOrder (order);
            layoutFx();
            badges.toFront (false);
            tips.toFront (false);
            repaint (rackRow.getUnion (detailRow).expanded (6));
        };
        // the big knob turned up puts its slot in (its lamp on), and shows its row
        tile->dial.onChange = [this, k, id] {
            auto& t = *tiles[(size_t) k];
            if (! t.lamp.isOn() && t.dial.getValue() > 0.0f)
                setParamWithGesture (k == fxui::numSlots - 1 ? juce::String ("fx_on") : id + "_on", 1.0f);
            if (fxSlotShown != k)
                pickFxSlot (k);
        };
        tile->setName ("rack " + juce::String (fxui::slotName (k)));
        tile->dial.setName ("rack " + juce::String (fxui::slotName (k)) + " knob");
        tile->lamp.setName ("rack " + juce::String (fxui::slotName (k)) + " lamp");
        addChildComponent (*tile);
        tiles[(size_t) k] = std::move (tile);
    }

    for (auto& d : itemDefs())
    {
        const auto& in = midi::info (d.target);
        auto* param = proc.apvts.getParameter (in.param);
        jassert (param != nullptr);
        std::unique_ptr<juce::Component> c;
        switch (in.kind)
        {
            case midi::Kind::knob:
            {
                auto k = std::make_unique<widgets::Knob>();
                k->setSmall (true);
                k->bind (param);
                k->setBipolar (d.bipolar);
                // (0.7.0 sweep) the echo's ms: the time that plays (digital and grain 20 ms at least, tape halved or
                // doubled into its reach), not the time asked
                if (d.target == Target::fxEchoMs)
                    k->format = [this] (float ms) {
                        const auto mode = rawValue (proc.apvts, "fx_echo_chip") >= 0.5f
                                              ? fx::EchoMode::chip
                                              : (fx::EchoMode) juce::jlimit (0, 2, juce::roundToInt (rawValue (proc.apvts, "fx_echo_mode")));
                        const double rate = proc.getSampleRate() > 0.0 ? proc.getSampleRate() : 48000.0;
                        return juce::String (juce::roundToInt (1000.0 * fx::echoPlayedSeconds (mode, (double) ms / 1000.0, rate))) + " ms";
                    };
                k->fitRange();  // the widest value it can show: a turn never moves the row
                c = std::move (k);
                break;
            }
            case midi::Kind::seg:
            {
                auto sg = std::make_unique<widgets::Seg>();
                if (d.target == Target::fxCrushMode) sg->setStagePair();
                if (d.target == Target::fxEchoMode)
                {
                    sg->bind ([this] {
                        if (rawValue (proc.apvts, "fx_echo_chip") >= 0.5f)
                            return 3;
                        return juce::jlimit (0, 2, juce::roundToInt (rawValue (proc.apvts, "fx_echo_mode")));
                    }, [this] (int i) {
                        tripper::History::Scope one (proc.history);
                        if (auto* chipP = proc.apvts.getParameter ("fx_echo_chip"))
                        {
                            const float cv = i == 3 ? 1.0f : 0.0f;
                            if (std::abs (chipP->getValue() - cv) > 1.0e-5f)
                            {
                                chipP->beginChangeGesture();
                                chipP->setValueNotifyingHost (cv);
                                chipP->endChangeGesture();
                            }
                        }
                        if (i >= 0 && i < 3)
                            if (auto* modeP = proc.apvts.getParameter ("fx_echo_mode"))
                            {
                                const float mv = modeP->convertTo0to1 ((float) i);
                                if (std::abs (modeP->getValue() - mv) > 1.0e-5f)
                                {
                                    modeP->beginChangeGesture();
                                    modeP->setValueNotifyingHost (mv);
                                    modeP->endChangeGesture();
                                }
                            }
                        refresh();
                    });
                }
                else
                    sg->bind (param);
                // (0.6.3) echo's row holds sync | ms too: its two small switches take 7 px each side of their words
                if (d.slot == 3 || d.target == Target::fxEchoSync || d.target == Target::fxEchoGrainRev || d.target == Target::fxEchoMode)
                    sg->setTight (true);
                c = std::move (sg);
                break;
            }
            case midi::Kind::toggle:
            {
                auto t = std::make_unique<widgets::Toggle>();
                t->bind (param);
                c = std::move (t);
                break;
            }
            case midi::Kind::key: break;
        }
        if (c == nullptr)
            continue;
        c->setName ("fx " + juce::String::fromUTF8 (in.name));  // the layout check's messages
        addChildComponent (*c);
        fxItems.push_back ({ d.slot, d.target, std::move (c) });
    }
    // (0.6.1) the master's row: the safety limiter's mode (not a MIDI target: a host automates it, undo has it)
    limitSeg.bind (proc.apvts.getParameter ("limit_mode"));
    limitSeg.setName ("fx limiter");
    addChildComponent (limitSeg);
    fxTitle.setInterceptsMouseClicks (false, false);
    addChildComponent (fxTitle);

    // the drawer: the fx pads' settings (this plugin's, saved with the project)
    fxPressSeg.bind ([this] { return proc.getFxLatch() ? 1 : 0; },
                     [this] (int i) {
                         proc.setFxLatch (i == 1);
                         refresh();
                     });
    fxKicksSeg.bind ([this] { return proc.getFxKicksIn(); },
                     [this] (int i) {
                         proc.setFxKicksIn (i);
                         refresh();
                     });
    fxRowsSeg.bind ([this] { return proc.getFxTwoRows() ? 1 : 0; },
                    [this] (int i) {
                        proc.setFxTwoRows (i == 1);
                        refresh();
                    });
    fxNotesField.setArrows (true);
    fxNotesField.setSteps (true);
    fxNotesField.setEditable (false);
    fxNotesField.setCentred (true);
    auto stepNotes = [this] (int dir) {
        const int by = juce::ModifierKeys::currentModifiers.isShiftDown() ? 12 * dir : dir;
        proc.setFxNote (proc.getFxNote() + by);
        refresh();
    };
    fxNotesField.onPrev = [stepNotes] { stepNotes (-1); };
    fxNotesField.onNext = [stepNotes] { stepNotes (1); };
    fxNotesField.onClick = [this] {
        proc.listenFxNote (! proc.isListeningFxNote());
        refresh();
    };
    fxListenToggle.bind ([this] { return proc.isListeningFxNote(); },
                         [this] (bool on) {
                             proc.listenFxNote (on);
                             refresh();
                         });
    fxPadsTitle.setInterceptsMouseClicks (false, false);
    for (auto* c : std::initializer_list<juce::Component*> { &fxPadsTitle, &fxPressCap, &fxPressSeg, &fxKicksCap, &fxKicksSeg, &fxRowsCap,
                                                              &fxRowsSeg, &fxNotesCap, &fxNotesField, &fxListenToggle })
        addChildComponent (c);
    for (auto* c : { &fxPressCap, &fxKicksCap, &fxRowsCap, &fxNotesCap })
        tips.watch (*c);
    fxNotesCap.setTipAlignRight (true);
    addChildComponent (fxPads);

    const std::pair<juce::Component*, const char*> names[] { { &fxTitle, "rack detail title" },
                                                             { &fxPadsTitle, "fx pads title" }, { &fxPressCap, "fx press caption" },
                                                             { &fxPressSeg, "fx press" }, { &fxKicksCap, "fx kicks in caption" },
                                                             { &fxKicksSeg, "fx kicks in" }, { &fxRowsCap, "fx pads caption" },
                                                             { &fxRowsSeg, "fx pads placement" }, { &fxNotesCap, "fx notes caption" },
                                                             { &fxNotesField, "fx notes" }, { &fxListenToggle, "fx listen" },
                                                             { &fxPads, "fx pads" } };
    for (auto& [c, n] : names)
        c->setName (n);
}

// --- words --------------------------------------------------------------------------------------------------------

void FlipperView::relabelFx()
{
    for (int k = 0; k < fxui::numSlots; ++k)
    {
        auto& t = *tiles[(size_t) k];
        t.setTitle (fxui::slotTitle (k));
        tips.watch (t, trUtf8 (slotTips[k]) + "<br>" + trUtf8 (tileTip), fxui::groupOf (k) >= 2);
    }
    const auto& defs = itemDefs();
    for (size_t i = 0; i < fxItems.size() && i < defs.size(); ++i)
    {
        const auto& d = defs[i];
        auto* c = fxItems[i].control.get();
        if (auto* k = dynamic_cast<widgets::Knob*> (c))
        {
            k->setCaption (tr (d.caption));
            if (d.target == Target::fxTapeFlux)
                k->setTooltip (tr ("vary tape drive with the beat"));
            if (d.target == Target::fxTapeWow)
                k->setTooltip (tr ("slow pitch drift"));
            if (d.target == Target::fxTapeFlutter)
                k->setTooltip (tr ("fast pitch fluctuations"));
        }
        else if (auto* sg = dynamic_cast<widgets::Seg*> (c))
        {
            juce::StringArray labels;
            for (auto* l : d.labels)
                labels.add (d.words ? tr (l, "rack") : juce::String (l));
            sg->setLabels (labels);
        }
        else if (auto* t = dynamic_cast<widgets::Toggle*> (c))
            t->setText (tr (d.caption));
        if (d.tip != nullptr)
            tips.watch (*c, trUtf8 (d.tip), d.slot >= 7);
    }
    tips.watch (fxPads, trUtf8 (padsTip));
    limitSeg.setLabels ({ tr ("safe", "limiter"), tr ("vintage", "limiter"), tr ("off", "limiter") });
    tips.watch (limitSeg, trUtf8 (limitTip), true);

    fxPressCap.setText (tr ("pad mode", "deck"));  // (0.6.2: the deck's side column words; 0.7.2, #50: how the pads press, not the pads)
    fxPressCap.setTip (trUtf8 (pressTip));
    tips.watch (fxPressSeg, fxPressCap.getTip(), true);
    fxPressSeg.setLabels ({ tr ("while held"), tr ("latch") });
    fxKicksCap.setText (tr ("start timing", "deck"));
    fxKicksCap.setTip (trUtf8 (kicksTip));
    tips.watch (fxKicksSeg, fxKicksCap.getTip(), true);
    fxKicksSeg.setLabels ({ tr ("now", "deck"), "1/16", tr ("beat") });
    fxRowsCap.setText (tr ("pads"));
    fxRowsCap.setTip (trUtf8 (rowsTip));
    fxRowsSeg.setLabels ({ tr ("top row"), tr ("2 rows") });
    fxNotesCap.setText (tr ("MIDI notes"));
    fxNotesCap.setTip (trUtf8 (notesTip));
    fxNotesField.setSizingText (u ("C#-2\xe2\x80\x93" "D#-1"));
    fxListenToggle.setText (tr ("listen"));
    tips.watch (fxListenToggle, trUtf8 (listenTip), true);
    fxShownKey.clear();  // the titles again in the new words (updateFx)
}

// --- state --------------------------------------------------------------------------------------------------------

void FlipperView::setFxView (bool on)
{
    proc.setFxView (on);
    if (on == fxView)
        return;
    fxView = on;
    const bool showKit = proc.getDrumView() && ! on;
    if (drumShown != showKit)
        showDrum (showKit);
    else
    {
        // Do not leave the empty Chop card intercepting hits until the next timer tick.
        syncStartChoices();
        syncLaidScreen();
    }
    syncHeaderTabs();
    if (engine.isListShowing())
        engine.hideList();
    tips.hide();
    repaint();
}

void FlipperView::pickFxSlot (int slot)
{
    slot = juce::jlimit (0, fxui::numSlots - 1, slot);
    proc.setFxSlot (slot);
    if (slot == fxSlotShown)
        return;
    fxSlotShown = slot;
    tips.hide();
    refresh();
    repaint (detailRow.getUnion (rackRow).expanded (4));
}

void FlipperView::updateFx()
{
    fxTab.setBadge ((proc.fxPadsLit() != 0u) || proc.isXyFxHeld());
    // the view and the slot follow the project (one opened while the window is open)
    if (proc.getFxView() != fxView)
    {
        fxView = proc.getFxView();
        syncStartChoices();
        syncLaidScreen();  // (0.7.1: the screen laid out follows, when nothing covers it)
        repaint();
    }
    syncHeaderTabs();
    if (proc.getFxSlot() != fxSlotShown)
    {
        fxSlotShown = proc.getFxSlot();
        repaint (detailRow.getUnion (rackRow).expanded (4));
    }
    if (! fxLaid)
        return;

    // the tiles: the big knob's value (filter: its type and where it cuts), live while the slot sounds, the picked one
    auto& s = proc.apvts;
    const bool on = rawValue (s, "fx_on") >= 0.5f;
    const float masterAmt = rawValue (s, "fx_all");
    const bool masterMod = std::abs (rawValue (s, "fx_all_input")) > 0.001f || std::abs (rawValue (s, "fx_all_width") - 1.0f) > 0.01f
                           || std::abs (rawValue (s, "fx_all_tone")) > 0.01f || std::abs (rawValue (s, "fx_all_output")) > 0.05f;
    juce::String key;
    for (int k = 0; k < fxui::numSlots; ++k)
    {
        const auto id = juce::String ("fx_") + fxui::slotName (k);
        const float amount = rawValue (s, id);
        const bool lamp = k == fxui::numSlots - 1 || rawValue (s, id + "_on") >= 0.5f;
        juce::String value;
        if (k == 0)
        {
            const int type = juce::jlimit (0, 2, choiceIndex (s, "fx_filter_type"));
            const char* names[] { "LP ", "BP ", "HP " };
            value = juce::String (names[type])
                    + (amount <= 0.0f ? tr ("open", "filter") : hzText (fx::filterCutoffHz ((fx::FilterType) type, amount)));
        }
        else
            value = juce::String (juce::roundToInt (amount * 100.0f)) + " %";
        if (k == fxui::numSlots - 1 && ! on)
            value = tr ("rack off");  // (0.5.1) the master's lamp is the rack's one switch: off says so on the tile
        const bool isLive = k == fxui::numSlots - 1 ? (on && (amount > 0.0f || masterMod)) : (on && masterAmt > 0.0f && lamp && amount > 0.0f);
        tiles[(size_t) k]->setState (value, isLive, k == fxSlotShown);
        tiles[(size_t) k]->lamp.setStandby (k < fxui::numSlots - 1 && (! on || masterAmt <= 0.0f || amount <= 0.0f));
    }

    // the detail row's title, the fx pads' drawer (cached by fxShownKey so dragging dials never rebuilds TextBlocks)
    const int first = proc.getFxNote();
    const auto range = noteName (first) + enDash + noteName (std::min (127, first + fxui::numPads - 1));
    const juce::String nextTitleKey = juce::String (fxSlotShown) + "|" + range + "|" + juce::String ((int) theme::skin)
                                      + "|" + juce::String ((int) theme::night) + "|" + juce::String ((int) i18n::korean());
    if (nextTitleKey != fxShownKey)
    {
        fxShownKey = nextTitleKey;
        fxTitle.setLines ({ { { { theme::cased (theme::Role::ui, fxui::slotTitle (fxSlotShown)),
                                  theme::font (theme::Role::ui, theme::text::blockTitle, Weight::bold), TextBlock::Ink::ink } },  // (0.7.2, #47: was 14.5 semibold)
                              20.0f } });
        fxPadsTitle.setLines ({ { { { theme::cased (theme::Role::ui, tr ("fx pads")), theme::font (theme::Role::ui, theme::text::blockTitle, Weight::bold),  // (0.7.2, #47: was 14 semibold)
                                      TextBlock::Ink::ink } },
                                  19.0f },
                                { { { "16" + dot + range, theme::font (theme::text::small, Weight::medium), TextBlock::Ink::soft } }, 16.0f } });
    }
    if (fxNotesField.getText() != range)
        fxNotesField.setText (range);
    fxPads.setTwoRows (proc.getFxTwoRows());
    fxPads.sync();
    repaintWhenChanged (fxPressSeg, (uint64_t) proc.getFxLatch());
    repaintWhenChanged (fxKicksSeg, (uint64_t) proc.getFxKicksIn());
    repaintWhenChanged (fxRowsSeg, (uint64_t) proc.getFxTwoRows());
    repaintWhenChanged (fxListenToggle, (uint64_t) proc.isListeningFxNote());
    repaintWhenChanged (fxNotesField, (uint64_t) proc.fxNotesCollide());
}

// --- layout -------------------------------------------------------------------------------------------------------

void FlipperView::layoutFx()
{
    using namespace widgets;
    const bool fx = fxLaid;
    // the sound screen's sample and sound rows, chop bar and drawer: hidden here (their layout runs when they show)
    for (auto* c : std::initializer_list<juce::Component*> {
             &folderKey, &recordKey, &tempoField, &modeSeg, &keyKnob, &chopSeg, &magnetToggle, &diceKey, &editSeg,
             &startKnob, &endKnob, &pitchKnob, &reverseToggle, &levelKnob, &sliceFilterKnob, &attackKnob, &releaseKnob, &skipToggle })
        show (*c, ! fx);
    // Keep fixed-anchor Sampler controls visible (dimmed when unavailable) so switching tabs/samples never punches holes
    show (loopSeg, ! fx && proc.sampleInfo().mode != flipper::Mode::grain);
    show (samplePrevKey, ! fx);
    show (sampleNextKey, ! fx);
    show (keyChip, ! fx);
    show (truncateKey, ! fx);
    show (previewKey, ! fx);
    show (stereoKey, false);
    show (countText, ! fx && ! countHidden);
    show (chopCap, false);  // (0.7.3, 레네: the chop bar has no "chop by" caption)
    show (channelKey, ! fx);
    if (fx)
        for (auto* c : std::initializer_list<juce::Component*> { &grainPosition, &grainSize, &grainDensity, &grainRate, &grainDepth, &speedKnob, &drumsCap, &drumsToggle, &syncToggle, &targetCap,
                                                                  &dawTempoKey, &slicesKnob, &gridModeKey, &divisionKey, &splitKey, &lazyModeKey, &lazyKey, &lazyHelpKey, &lazyGuide, &reChopKey, &melodyEnvelopeKey, &editCap })
            show (*c, false);

    // the pads (0.6.0): the sampler screen's slice pads; the fx screen's fx pads 4 x 4 in its deck
    pads.setOneRow (false);
    pads.setBounds (padRow.expanded (PadGrid::reach));  // (0.7.1: its margin holds the shadows and outlines)
    show (pads, ! fx);
    fxPads.setTwoRows (false);
    fxPads.setGrid (true);
    fxPads.setBounds (fxGridBox);
    show (fxPads, fx);
    // the play row is the sampler screen's; (0.7.2) the footer is both screens': the credit, the plate, the bug report
    for (auto* c : std::initializer_list<juce::Component*> { &playAsCap, &playAsSeg, &pagesCap, &pagesSeg, &voicesCap,
                                                              &voicesSeg, &padPlaysCap, &padPlaysSeg, &scaleCap, &scaleDropdown, &rootCap, &rootValue,
                                                              &glideKnob, &chopMidiKey, &gainCap, &gainKnob, &normalizeKey })
        if (fx)
            show (*c, false);
    for (auto* c : std::initializer_list<juce::Component*> { &footerLogo, &reportLink })
        show (*c, true);
    show (footerText, false);
    show (handleText, false);
    if (! fx)
        for (auto* c : std::initializer_list<juce::Component*> { &playAsCap, &playAsSeg, &voicesCap, &voicesSeg, &padPlaysCap,
                                                                  &padPlaysSeg })
            show (*c, true);  // (back from the fx screen; the pages or the scale and root, and chop to MIDI: layoutPlayRow)

    for (int k = 0; k < fxui::numSlots; ++k)
    {
        if (! tiles[(size_t) k]->isDragged())
            tiles[(size_t) k]->setBounds (tilePlace (k));
        show (*tiles[(size_t) k], fx);
    }

    // the detail row: the slot's icon and name, then its controls spread over the row (at most 32 px apart)
    std::vector<juce::Component*> row;
    const bool echoMs = rawValue (proc.apvts, "fx_echo_sync") >= 0.5f;  // (0.6.3: the time knob for the mode)
    // Chip overrides the remembered mode. The optional controls never move the common row.
    const auto echoMode = rawValue (proc.apvts, "fx_echo_chip") >= 0.5f ? fx::EchoMode::chip
                        : (fx::EchoMode) juce::roundToInt (rawValue (proc.apvts, "fx_echo_mode"));
    for (auto& item : fxItems)
    {
        const bool grainPair = item.target == Target::fxEchoGrainPitch || item.target == Target::fxEchoGrainRev;
        const bool shown = fx && item.slot == fxSlotShown && ! (item.target == Target::fxEchoTime && echoMs)
                           && ! (item.target == Target::fxEchoMs && ! echoMs) && ! (grainPair && echoMode != fx::EchoMode::grain)
                           && ! (item.target == Target::fxEchoPingPong && echoMode != fx::EchoMode::digital);
        show (*item.control, shown);
        if (shown)
            row.push_back (item.control.get());
        if (item.target == Target::fxEchoMs)
            item.control->repaint();  // (0.7.0 sweep: its text follows the echo's mode)
    }
    const bool master = fx && fxSlotShown == fxui::numSlots - 1;
    show (limitSeg, master);
    if (master)
        row.push_back (&limitSeg);
    show (fxTitle, fx);
    auto idealOf = [] (juce::Component* c) -> juce::Point<int> {
        if (auto* k = dynamic_cast<Knob*> (c))
            return { k->getIdealWidth(), k->getIdealHeight() };
        if (auto* sg = dynamic_cast<Seg*> (c))
            return { sg->getIdealWidth(), sg->getIdealHeight() };
        if (auto* t = dynamic_cast<Toggle*> (c))
            return { t->getIdealWidth(), size::control };
        if (auto* tb = dynamic_cast<TextBlock*> (c))
            return { tb->getIdealWidth() + 2, tb->getIdealHeight() };
        return { c->getWidth(), c->getHeight() };
    };
    if (fx)
    {
        const auto inner = detailPanel.reduced (12, 0);
        constexpr int iconRoom = 24;
        const int titleW = fxTitle.getIdealWidth() + 2;
        fxTitle.setBounds (inner.getX() + iconRoom, inner.getCentreY() - 10, titleW, 20);
        const int x0 = fxTitle.getRight() + 22;
        const int cy = inner.getCentreY();
        if (fxSlotShown == 7)
        {
            // Fixed zero-jump slot layout for Echo detail row: toggling tape/digital/grain/chip or sync/ms
            // NEVER shifts mode, sync, time/ms, repeats, or tone!
            auto placeByTarget = [&] (Target tg, int x, int maxW) {
                for (auto& item : fxItems)
                    if (item.target == tg && item.control->isVisible())
                    {
                        const auto sz = idealOf (item.control.get());
                        const int w = std::min (sz.x, maxW);
                        item.control->setBounds (x, cy - sz.y / 2, w, sz.y);
                        break;
                    }
            };
            const int modeX = x0;
            const int syncX = modeX + 200;
            const int timeX = syncX + 90;
            const int repX = timeX + 94;
            const int toneX = repX + 94;
            const int optX = toneX + 80;
            placeByTarget (Target::fxEchoMode, modeX, 194);
            placeByTarget (Target::fxEchoSync, syncX, 84);
            placeByTarget (Target::fxEchoTime, timeX, 88);
            placeByTarget (Target::fxEchoMs, timeX, 88);
            placeByTarget (Target::fxEchoRepeats, repX, 88);
            placeByTarget (Target::fxEchoTone, toneX, 74);
            placeByTarget (Target::fxEchoPingPong, optX, 110);
            placeByTarget (Target::fxEchoGrainPitch, optX, 102);
            placeByTarget (Target::fxEchoGrainRev, optX + 106, std::max (60, inner.getRight() - (optX + 106)));
        }
        else
        {
            int sum = 0;
            for (auto* c : row)
                sum += idealOf (c).x;
            const int n = (int) row.size();
            const int room = inner.getRight() - x0;
            const int gap = n > 1 ? juce::jlimit (8, 32, (room - sum) / (n - 1)) : 0;
            int x = x0;
            for (auto* c : row)
            {
                const auto size = idealOf (c);
                c->setBounds (x, cy - size.y / 2, size.x, size.y);
                x += size.x + gap;
            }
        }
    }

    // (0.6.0) the fx pads' drawer of 0.5 is gone: press and kicks in sit in the deck's right column (layoutDeck), the
    // notes in the settings, the two rows went with the grid
    for (auto* c : std::initializer_list<juce::Component*> { &fxPadsTitle, &fxRowsCap, &fxRowsSeg, &fxNotesCap, &fxNotesField, &fxListenToggle })
        show (*c, false);
    show (chips, fx);
    if (fx)
        chips.setBounds (chipsRow);
    layoutDeck();
}

// --- painting -----------------------------------------------------------------------------------------------------

void FlipperView::paintFx (juce::Graphics& g)
{
    // the groups' captions over their tiles, each with a rule to the group's end (0.6.0: in the rack's own order only;
    // moved, the groups mean nothing: the master's "end" stays)
    if (g.clipRegionIntersects (rackRow.expanded (4)))
    {
        const auto order = proc.getFxOrder();
        bool plain = true;
        for (int i = 0; i < (int) order.size(); ++i)
            plain = plain && order[(size_t) i] == i;
        for (int i = plain ? 0 : 3; i < 4; ++i)
        {
            const auto& grp = fxui::groups[i];
            const auto a = tileBounds (grp.first), b = tileBounds (grp.first + grp.count - 1);
            // (0.6.1: 3 px lower, off the header; in the skin's caption ink)
            const juce::Rectangle<float> span ((float) a.getX() - 4.0f, (float) (rackRow.getY() + groupCaptionTop), (float) (b.getRight() - a.getX()) + 4.0f, 12.0f);
            fxui::paintGroupCaption (g, span, fxui::groupTitle (i));
        }
    }
    // the picked slot's row: its colour, a tab up to its tile, its icon before its name
    if (g.clipRegionIntersects (detailPanel.expanded (4, 14)))
    {
        fxui::paintDetailPanel (g, detailPanel.toFloat(), fxSlotShown, (float) tilePlace (fxSlotShown).getCentreX());
        const auto title = fxTitle.getBounds().toFloat();
        fxui::slotIcon (g, fxSlotShown, { title.getX() - 23.0f, title.getCentreY() - 9.0f, 18.0f, 18.0f }, true, theme::ink);
    }
    // the deck (0.6.0)
    if (g.clipRegionIntersects (deckArea.expanded (4)))
        paintDeck (g);
}

void FlipperView::syncHeaderTabs()
{
    const bool drum = proc.getDrumView();
    soundTab.setOn (! fxView && ! drum);
    drumTab.setOn (! fxView && drum);
    fxTab.setOn (fxView);
    soundTab.setBadge (! drum);
    drumTab.setBadge (drum);
}

void FlipperView::showDrum (bool on)
{
    if (on && ! drumShown)
    {
        // The kit covers the sampler without changing its children's visibility.
        pads.releasePress();
        previewKey.releasePress();
        rootValue.cancelInteraction();
    }
    drumShown = on;
    syncHeaderTabs();
    if (on)
        drumScreen.sync();
    if (drumScreen.isVisible() != on)
        drumScreen.setVisible (on);
    // (0.6.4, 레네: the fx screen's deck showed under the drum screen) the drum screen over every row of the other two
    // screens, only the layers (MIDI badges, tips) over it
    if (on)
    {
        drumScreen.toFront (false);
        badges.toFront (false);
        tips.toFront (false);
    }
    syncStartChoices();
    syncLaidScreen();
    tips.hide();
    repaint (headerRow.expanded (4));
}

void FlipperView::syncLaidScreen()
{
    const bool want = fxView && ! drumShown && ! startChoices.isVisible();
    if (want == fxLaid)
        return;
    fxLaid = want;
    resized();
    updateTexts();
    repaint();
}

// Only empty Chop needs the two start choices. Drum and FX are interactive even without a sample.
void FlipperView::syncStartChoices()
{
    const bool want = ! drumShown && ! fxView && proc.sample() == nullptr && ! proc.kitHasSample();
    if (want)  // (0.6.4) a file loading, or why the last one would not load, on the sample's card
    {
        const bool loading = proc.isLoading();
        const auto err = proc.lastError();
        startChoices.setStatus (loading ? tr ("loading...") : (err.isNotEmpty() ? tr (err) : juce::String()), ! loading && err.isNotEmpty());
    }
    if (startChoices.isVisible() != want)
    {
        if (want)  // cell 1's note may have moved in the settings
            startChoices.relabel();
        startChoices.setVisible (want);
        syncLaidScreen();
    }
}
