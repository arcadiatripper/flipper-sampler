// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// MIDI learn (0.5.0): which control on the screen a controller's knob (a CC) or pad (a note) moves. A right-click on
// a knob, a switch, a key or a seg learns the next CC or note; "8 knobs in a row" learns eight knobs one after the
// other (start · end · pitch · volume · fade in · fade out · chaos · filter by default, the order can be changed).
// One control has one source and one source moves one control. A bound note or CC never plays a pad.
//   knob    absolute (0..127 over the knob's range) or relative (an endless knob: steps, three kinds told apart when it
//           is learned, or picked by hand); a note puts it back to its default
//   switch  a note flips it on note-on; a CC turns it on at 64 and up
//   seg     a CC picks the item across its range; a note steps to the next item
//   key     a note-on, or a CC rising through 64, presses it
// Pickup ("catch when passing", the default, or "jump"): an absolute knob moves its control only once it has
// passed the control's value, so a knob that sits elsewhere never makes the sound jump.
// The map is saved with the project (not in flips), and "save as default" makes it what a new flipper starts with
// (per computer, 레네 F8). The audio thread reads a Table, swapped in without locks (TripleBuffer).
// The record (0.5.0 step 6): play, stop, its start and stop times, the fader and its curve are controls like the
// others; the platter and the platter's hold are the record's own (Where::record), and each takes up to four sources
// at once, each with its sensitivity:
//   platter  an endless knob (relative CC): turns it, the hand on it while it turns; a touch strip, slider, mod wheel
//            or knob (absolute CC, or a 14-bit pair of CCs): the hand's place (a touch grabs, no jump); the pitch
//            wheel: pushes it faster (up) or pulls it slower and on to backwards (down), the centre plays as it is;
//            a note or pad: the hand on it while held
//   hold     a note, pad or button: the hand on the record while held
// The fader also takes the finer sources (a 14-bit pair, the pitch wheel), for the sharp curve's short travel.
#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <functional>

namespace flipperplug::midi
{
enum class Target : uint8_t
{
    none,
    // the sound's parameters: applied on the audio thread at the message's sample
    volume, loop, mode, key, speed, drums, sync, playAs, voices, padPlays,
    // the effect rack (0.5.0), parameters too: the big knobs ("filter" kept its id from the 8 knobs in a row), the
    // lamps and fx on, then each slot's row
    filter, fxPunch, fxDistort, fxCrush, fxTape, fxChorus, fxNoise, fxEcho, fxSpace, fxAll,
    fxFilterOn, fxPunchOn, fxDistortOn, fxCrushOn, fxTapeOn, fxChorusOn, fxNoiseOn, fxEchoOn, fxSpaceOn, fxOn,
    fxFilterType, fxFilterSlope, fxFilterReso, fxFilterCircuit, fxFilterPlace,
    fxPunchMode, fxPunchSnap, fxPunchMix,
    fxDistortType, fxDistortTone, fxDistortFocus, fxDistortMix, fxDistortFlux,
    fxCrushRate, fxCrushSmooth, fxCrushBits, fxCrushMix, fxCrushFlux,
    fxTapeFlux,
    fxChorusSpeed, fxChorusRange, fxChorusMix,
    fxNoiseType, fxNoiseTone, fxNoiseFlux,
    fxEchoMode, fxEchoTime, fxEchoRepeats, fxEchoTone, fxEchoGrainPitch, fxEchoGrainRev, fxEchoSync, fxEchoMs,  // (0.6.3: sync | ms)
    fxEchoPingPong,  // (0.6.4)
    fxSpaceModel, fxSpaceDecay, fxSpacePredelay, fxSpaceStereo, fxSpaceFlux,
    fxAllInput, fxAllWidth, fxAllTone, fxAllOutput,
    // the record (0.5.0 step 6), parameters too: its start and stop times, the fader, its curve, play (a note flips it)
    recStart, recStop, recFader, recCurve, recPlay,
    // scratch patterns (0.5.0 step 7), parameters too: the record row's pattern and its length, and scratch mode (play
    // as's third item: playAs moves it and keys together; on its own it has no control on the screen)
    recPattern, recLength, scratchMode,
    // cue mode (0.5.1): the record locked to the song while the DAW plays, its spin-down when it stops, and the
    // platter's speed push (a parameter the host can automate, as the pitch wheel)
    recCue, recSpin, recSpinUp, recPush,  // (recSpinUp: 레네, after 0.7.2, the DAW starting: up to speed slowly)
    // the hold (0.6.1, "판 잡기": held, the record and the pads slow to a stop; a note holds it while held, a CC from 64
    // up) and the screen (sampler | fx), parameters too
    recHold, view,
    // (0.6.3) the touch strips, parameters too: the repeat strip held, its step and its triplets; the filter strip held
    // and its place (a note holds either while held; a CC on the filter's place holds it away from the centre)
    stripRepeat, stripRepeatRate, stripRepeatTriplet, stripFilter, stripFilterPos,
    // (0.7.1) the sample's gain and engine, parameters (in the run: the audio thread moves them at the message's sample)
    sampleGain, engine,
    // Dedicated Studio XY FX Pad host parameters (automation & MIDI learn) + separate Chip Echo bool + Space Reverb tone
    xyActive, xyProgram, xyX, xyY, fxEchoChip, fxSpaceTone, fxTapeWow, fxTapeFlutter, fxCrushMode, fxCrushOutput,
    grainPosition, grainSize, grainDensity, grainRate, grainDepth,
    envOn, envAttack, envDecay, envSustain, envRelease, limiter,
    // the record's own: stop (a key), the platter and the hand on it (several sources each, Where::record); the cue's
    // keys (0.6.1)
    recStopKey, platter, platterHold, cueSetKey, cueBackKey,
    // this slice (the drawer): applied on the audio thread at the message's sample, written back into the chop
    sliceStart, sliceEnd, slicePitch, sliceVolume, fadeIn, fadeOut, reverse,
    // the screen's own actions: on the message thread
    skip, applyTo, chopBy, slices, division, reChop, lazy, magnet, pages, undo, redo, help, panic,
    // the dice chop (0.5.0, message thread): the die rolls; chaos sets how wild the next roll is
    dice, chaos,
    // (0.7.1, 레네: every performable control learnable) the whole sample's keys (the scissors, normalize: once at a
    // press; preview: while held), the sample's gain and engine (parameters), the channels heard and the stereo view;
    // the 16 fx pads (fx pad 1 is the fader's cut), while held, at the message's sample
    truncate, normalize, preview, channels, stereoView,
    fxPad1, fxPad2, fxPad3, fxPad4, fxPad5, fxPad6, fxPad7, fxPad8, fxPad9, fxPad10, fxPad11, fxPad12, fxPad13, fxPad14, fxPad15, fxPad16,
    // (0.7.1 learn sweep) the drum screen's panel: the picked cells (all of them, as the panel's own controls do)
    cellVolume, cellPan, cellPitch, cellAttack, cellRelease, cellEngine, cellFilter, cellPunch, cellDistort, cellCrush, cellTape,
    cellEcho, cellSpace, cellPreview, cellNormalize, cellTruncate,
    // (레네, after 0.7.2) the scratch pattern heard while held (the slice on the platter, at the audio's sample), the
    // scratch zone on or off (the keyboard's C-1 .. D#0)
    scratchHear, scratchZone,
    sliceFilter, glide, samplePrevious, sampleNext, cellPrevious, cellNext, cellReverse, cellChoke,
    count
};
constexpr int numTargets = (int) Target::count;
constexpr Target firstParam = Target::volume, lastParam = Target::limiter;  // the parameters, in one run
constexpr Target firstFx = Target::filter, lastFx = Target::fxAllOutput;      // the rack's
inline bool isFx (Target t) { return (t >= firstFx && t <= lastFx) || t == Target::fxEchoChip || t == Target::fxSpaceTone
                                  || t == Target::fxTapeWow || t == Target::fxTapeFlutter
                                  || t == Target::fxCrushMode || t == Target::fxCrushOutput; }
// a slot's big knob and its lamp (slot 0..9; the all slot's lamp is fx on)
inline Target fxBig (int slot) { return (Target) ((int) Target::filter + slot); }
inline Target fxLamp (int slot) { return (Target) ((int) Target::fxFilterOn + slot); }

// the record's controls that take several sources, each with a sensitivity
inline bool isRecordInput (Target t) { return t == Target::platter || t == Target::platterHold; }
// (0.7.1) an fx pad's target, and its pad (0 .. 15)
inline Target fxPadTarget (int pad) { return (Target) ((int) Target::fxPad1 + pad); }
inline int fxPadOf (Target t) { return t >= Target::fxPad1 && t <= Target::fxPad16 ? (int) t - (int) Target::fxPad1 : -1; }
// (0.7.1) the controls that act while held (a note-on or a CC from 64 up presses, a note-off or a CC under 64 lets
// go); "toggle" turns each press into on, then off (a button that sends 127 only)
inline bool isHeld (Target t)
{
    return t == Target::platterHold || t == Target::recHold || t == Target::stripRepeat || t == Target::stripFilter || t == Target::preview
           || t == Target::cellPreview || t == Target::scratchHear || fxPadOf (t) >= 0;
}
// (0.7.1) a drum cell's control: its parameter's name ("volume" for cell3_volume), none for the keys
inline const char* cellParamOf (Target t)
{
    switch (t)
    {
        case Target::cellVolume: return "volume";
        case Target::cellPan: return "pan";
        case Target::cellPitch: return "pitch";
        case Target::cellAttack: return "attack";
        case Target::cellRelease: return "release";
        case Target::cellEngine: return "engine";
        case Target::cellChoke: return "choke";
        case Target::cellFilter: return "fx_filter";
        case Target::cellPunch: return "fx_punch";
        case Target::cellDistort: return "fx_distort";
        case Target::cellCrush: return "fx_crush";
        case Target::cellTape: return "fx_tape";
        case Target::cellEcho: return "send_echo";
        case Target::cellSpace: return "send_space";
        default: return nullptr;
    }
}
constexpr int maxRecordSources = 4;
// the controls a finer source (a 14-bit pair of CCs, the pitch wheel) can move: the knobs, the platter
enum class Kind : uint8_t { knob, toggle, seg, key };
enum class Where : uint8_t { param, slice, message, soon, record, pad };  // (pad, 0.7.1: an fx pad, while held)

struct TargetInfo
{
    const char* id;     // in the saved map (never renamed)
    const char* name;   // English, as on the screen (the editor translates it)
    Kind kind;
    Where where;
    const char* param;  // Where::param: the parameter's id
    int items;          // a seg's items (else 0)
};
const TargetInfo& info (Target);
Target fromId (const juce::String&);  // none = unknown (a newer flipper's control)

// cc14: a pair of CCs read as one 14-bit value (number = the coarse one, 0..31; its fine one is number + 32); bend:
// the pitch wheel (number 0)
enum class Source : uint8_t { cc, note, bend, cc14 };
inline bool isFine (Source s) { return s == Source::bend || s == Source::cc14; }
// how a knob's CC counts: absolute 0..127, or relative steps: two's complement (1 = +1, 127 = -1), binary offset
// (65 = +1, 63 = -1) or sign-magnitude (1 = +1, 65 = -1)
enum class Encoding : uint8_t { absolute, twos, offset, signMag };
enum class Pickup : uint8_t { setting, jump, catchUp };  // per binding: the settings' pick, or its own

struct Binding
{
    Target target = Target::none;
    Source source = Source::cc;
    uint8_t channel = 0;  // 0..15
    uint8_t number = 0;   // the CC or the note, 0..127
    Encoding encoding = Encoding::absolute;
    bool encodingByHand = false;  // picked in the list (else detected when learned)
    Pickup pickup = Pickup::setting;
    float sensitivity = 1.0f;  // the platter's: how far a move turns it (0.25 .. 4)
    bool latch = false;        // (0.7.1) a held control's: toggle (each press on, then off) instead of while held
    // the same messages: a 14-bit pair shares its coarse CC with a plain CC binding of that number
    bool sameSource (const Binding& o) const
    {
        const auto plain = [] (Source s) { return s == Source::cc14 ? Source::cc : s; };
        if (plain (source) == plain (o.source) && channel == o.channel && number == o.number)
            return true;
        // (0.7.0 sweep) and its fine CC (number + 32) with a plain CC binding of that number
        const auto fineOf = [] (const Binding& pair, const Binding& plainCc) {
            return pair.source == Source::cc14 && plainCc.source == Source::cc && pair.channel == plainCc.channel && (int) pair.number + 32 == (int) plainCc.number;
        };
        return fineOf (*this, o) || fineOf (o, *this);
    }
    bool operator== (const Binding&) const = default;
};
constexpr std::array<float, 5> sensitivities { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f };

struct Map
{
    std::vector<Binding> binds;  // in the order learned
    const Binding* find (Target) const;
    int count (Target) const;    // the platter and its hold can have several
    // replaces this control's binding (the platter and its hold: adds one, up to maxRecordSources, the oldest going),
    // and any other control on the same source
    void bind (Binding);
    void forget (Target);
    void forget (const Binding&);  // that one alone
    // "flipper-midi 1" then one line per binding: target, cc|note|bend|cc14, channel (1..16), number, encoding (abs,
    // rel2, rel64, relsm; "!" = picked by hand), pickup (set, jump, catch), then "sens=x" when not 1 (0.5.0 step 6).
    // Unknown lines, sources and targets are skipped (an older flipper skips the record's).
    juce::String toString() const;
    static Map fromString (const juce::String&);
    bool operator== (const Map&) const = default;
};

// what the audio thread reads: the bindings and, per channel, which one each CC and note moves (-1 = none)
// (a 14-bit pair: both its CCs point at it; the pitch wheel: one per channel)
struct Table
{
    static constexpr int maxBinds = numTargets + 2 * (maxRecordSources - 1);
    int count = 0;
    std::array<Binding, maxBinds> binds {};
    std::array<std::array<int16_t, 128>, 16> cc {}, note {};  // (0.7.1: 16 bits, more targets than 127)
    std::array<int16_t, 16> bend {};
};
static_assert (Table::maxBinds < 32767);
void makeTable (const Map&, Table&);

// the knobs that are not parameters (the drawer's, the chop bar's slices): their ranges, the same for the knob and
// for MIDI. start and end are ms from where the chop put them, finest near 0 (2000 ms at either end)
juce::NormalisableRange<float> knobRange (Target);
float knobDefault (Target);

int relativeSteps (Encoding, int value);         // a relative knob's message as steps (+ = clockwise)
Encoding detect (const int* values, int count);  // a learned CC's first values: absolute or the relative kind
// "CC 21", "C1", "CC 1+33" (a 14-bit pair), "PB" (the pitch wheel; the screen names it in words)
juce::String sourceText (const Binding&, const std::function<juce::String (int note)>& noteName);
// what the platter does with this binding (the source and how it counts say it)
enum class PlatterRole : uint8_t { jog, touch, wheel, hold };
PlatterRole platterRole (const Binding&);

// 8 knobs in a row: the default order, and as saved (per computer)
using Row = std::array<Target, 8>;
Row defaultRow();
Row presetRow (int index);
int rowPreset (const Row&);
juce::String rowToString (const Row&);
Row rowFromString (const juce::String&);  // a damaged or partial one: the default

// One value from one writer thread to one reader thread, wait-free on both sides (three buffers: the reader's, the
// writer's, and the newest finished one between them). The writer fills back() completely, then publish().
template <typename T>
class TripleBuffer
{
public:
    T& back() { return buffers[(size_t) writing]; }
    void publish() { writing = middle.exchange (writing | fresh, std::memory_order_acq_rel) & 3; }
    const T& read()  // the newest published (the same one until the next publish)
    {
        if ((middle.load (std::memory_order_acquire) & fresh) != 0)
            reading = middle.exchange (reading, std::memory_order_acq_rel) & 3;
        return buffers[(size_t) reading];
    }

private:
    static constexpr int fresh = 4;
    std::array<T, 3> buffers {};
    int reading = 0, writing = 1;
    std::atomic<int> middle { 2 };
};
} // namespace flipperplug::midi
