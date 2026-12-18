// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "PluginProcessor.h"
#include "FlipperFolder.h"
#include "FileCommit.h"
#include "WavExport.h"
#include <bit>
#include "SessionWatch.h"
#include "KitImport.h"
#include "Unicode.h"
#include <set>
#include "PluginEditor.h"
#include "UserSettings.h"
#include <flipper/Dice.h>

namespace
{
// String (v, 0) would print the full float ("1.49012e-06"); round explicitly
juce::String number (float v, int decimals)
{
    return decimals <= 0 ? juce::String (juce::roundToInt (v)) : juce::String (v, decimals);
}

float typed (const juce::String& t) { return t.retainCharacters ("0123456789.-+").getFloatValue(); }

juce::AudioParameterFloatAttributes fmt (const char* unit, int decimals)
{
    return juce::AudioParameterFloatAttributes()
        .withLabel (unit)
        .withStringFromValueFunction ([decimals] (float v, int) { return number (v, decimals); })
        .withValueFromStringFunction ([] (const juce::String& t) { return typed (t); });
}

juce::AudioParameterFloatAttributes fmtDb()
{
    return fmt ("dB", 1).withStringFromValueFunction ([] (float v, int) {
        return v <= -59.95f ? juce::String ("-inf") : (v > 0.05f ? "+" : "") + number (v, 1);
    });
}

juce::NormalisableRange<float> skewed (float lo, float hi, float centre, float step = 0.0f)
{
    juce::NormalisableRange<float> r (lo, hi, step);
    r.setSkewForCentre (centre);
    return r;
}

// dB knobs sit on a 0.1 dB grid; rounding to it keeps 0 dB exactly 0 (JUCE's snap can be fused into an FMA on
// arm64 and give 0.0000019 dB, a gain of 1.0000002)
float dbToGain (float db)
{
    db = std::round (db * 10.0f) / 10.0f;
    return db <= -59.95f ? 0.0f : juce::Decibels::decibelsToGain (db);
}

// the state's properties that belong to this plugin on this track, not to a flip: a flip leaves them as they are
// (the MIDI map is the controller's on this track: a flip opened keeps the one in use; the fx pads' notes, channel,
// rows, latch and when they kick in are how this track's controller plays them, 0.5.0; so is the screen it shows)
const char* const instanceProps[] = { "lang", "night", "uiScale", "multiOut", "hqStretch", "padColours", "animation", "drawer", "snap", "standaloneBpm",
                                      "keysRoot", "baseNote", "preset", "presetUser", "flipFile", "flipChanged", "midiMap",
                                      "fxNote", "fxChannel", "fxKeyboard", "fxRows", "fxLatch", "fxKicksIn", "fxView", "fxSlot",
                                      "zoneFx", "zoneScratch", "zoneKeyswitch",
                                      // the keyswitches' first note (0.5.1): how this track's part switches play mode
                                      "keyswitch",
                                      // the record's (0.5.0 step 6): this track's turntable, as the MIDI map
                                      "recNeedle", "recCue", "recWithDaw", "recCutIn", "recReverse",
                                      // (0.6.1) the cue's beat; the MIDI zones' switches
                                      "recCueBeat", "recCueWaits", "scratchZone", "melodyZones", "padWhiteKeys",
                                      // (0.6.2) where the tonearm sits
                                      "needleMode" };
// a flip's sections this version reads (FlipFile.h); "FX  " (0.5.0): the effect rack's parameters
const juce::StringArray flipSections { "INFO", "STAT", "SMPL", "FX  ", "KIT " };  // (drum: the kit's samples)
const juce::String fxSection ("FX  ");
bool isFxParam (const juce::String& id) { return id.startsWith ("fx_"); }

// Validate structure before touching a live sound. Older versions have fewer parameters,
// and the existing range/default handling still applies to their numeric values.
bool hasParameterData (const juce::XmlElement& xml, const juce::String& prefix)
{
    bool found = false;
    for (const auto* param : xml.getChildWithTagNameIterator ("PARAM"))
    {
        const auto id = param->getStringAttribute ("id");
        if (id.isEmpty() || ! id.startsWith (prefix) || param->getStringAttribute ("value").trim().isEmpty())
            return false;
        found = true;
    }
    return found;
}

// the record's parameters (0.5.0 step 6): this track's, never in a flip (a flip opened keeps them, as the bypass); so
// is the screen shown (0.6.1)
bool isRecordParam (const juce::String& id)
{
    return id.startsWith ("rec_") || id.startsWith ("strip_") || id == "view" || id == "drum_view" || id == "limit_mode";  // (and the limiter's mode; 0.6.3 the strips; drum: its screen)
}

// the processor's state blob: "FLPR", version, XML (parameters + settings), FLAC (the sample)
constexpr char stateMagic[4] = { 'F', 'L', 'P', 'R' };
constexpr int stateVersion = 1;
// --- the effect rack's parameters (0.5.0): in MidiMap.h's order, ids fx_*, version 7 ---------------------------------

juce::AudioParameterFloatAttributes percent (float scale = 100.0f)
{
    return juce::AudioParameterFloatAttributes()
        .withLabel ("%")
        .withStringFromValueFunction ([scale] (float v, int) { return number (v * scale, 0); })
        .withValueFromStringFunction ([scale] (const juce::String& t) { return typed (t) / scale; });
}

// tone: -1 (dark) .. 1 (bright), shown -10 .. +10
juce::AudioParameterFloatAttributes toneText (float scale = 10.0f)
{
    return juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction ([scale] (float v, int) {
            const int n = juce::roundToInt (v * scale);
            return (n > 0 ? "+" : "") + juce::String (n);
        })
        .withValueFromStringFunction ([scale] (const juce::String& t) { return typed (t) / scale; });
}

juce::String hzText (double hz) { return hz >= 1000.0 ? juce::String (hz / 1000.0, hz >= 10000.0 ? 0 : 1) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz"; }

void addRackParameters (juce::AudioProcessorValueTreeState::ParameterLayout& l)
{
    using namespace juce;
    constexpr int v = 7;
    auto unit = [&] (const char* id, const char* name, float def, AudioParameterFloatAttributes a = percent()) {
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, v }, name, NormalisableRange<float> (0.0f, 1.0f, 0.001f), def, a));
    };
    auto choice = [&] (const char* id, const char* name, StringArray items, int def) {
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, v }, name, items, def));
    };
    auto tone = [&] (const char* id, const char* name, float scale = 10.0f) {
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, v }, name, NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f, toneText (scale)));
    };
    // the big knobs (0 = the slot is off: nothing computed), all scales the others
    for (auto [id, name] : { std::pair { "fx_filter", "fx filter" }, { "fx_punch", "fx punch" }, { "fx_distort", "fx distort" },
                             { "fx_crush", "fx crush" }, { "fx_tape", "fx tape" }, { "fx_chorus", "fx chorus" }, { "fx_noise", "fx texture" },
                             { "fx_echo", "fx echo" }, { "fx_space", "fx space" } })
        unit (id, name, 0.0f);
    unit ("fx_all", "fx master", 1.0f);
    // the lamps, and fx on (the all slot's lamp: every slot, not the fx pads)
    for (auto [id, name] : { std::pair { "fx_filter_on", "fx filter on" }, { "fx_punch_on", "fx punch on" }, { "fx_distort_on", "fx distort on" },
                             { "fx_crush_on", "fx crush on" }, { "fx_tape_on", "fx tape on" }, { "fx_chorus_on", "fx chorus on" },
                             { "fx_noise_on", "fx texture on" }, { "fx_echo_on", "fx echo on" }, { "fx_space_on", "fx space on" }, { "fx_on", "fx master on" } })
        // (0.5.1: every slot's lamp off by default, 레네: a new rack starts with nothing in it; turning a big knob up
        // lights its lamp. fx on, the master's lamp, stays on: the rack's one on and off)
        l.add (std::make_unique<AudioParameterBool> (ParameterID { id, v }, name, juce::String (id) == "fx_on"));
    // filter
    choice ("fx_filter_type", "fx filter type", { "LP", "BP", "HP" }, 0);
    choice ("fx_filter_slope", "fx filter slope", { "12 dB", "24 dB" }, 0);
    unit ("fx_filter_reso", "fx filter resonance", 0.2f);
    choice ("fx_filter_circuit", "fx filter circuit", { "clean", "warm" }, 0);
    choice ("fx_filter_place", "fx filter place", { "rack order", "after FX" }, 0);
    // punch
    choice ("fx_punch_mode", "fx punch mode", { "classic", "feedback" }, 1);
    unit ("fx_punch_snap", "fx punch snap", 0.4f);
    unit ("fx_punch_mix", "fx punch mix", 1.0f);
    // distort
    choice ("fx_distort_type", "fx distort type", { "soft", "tube", "fuzz", "clip", "fold" }, 0);
    tone ("fx_distort_tone", "fx distort tone");
    unit ("fx_distort_focus", "fx distort focus", 0.0f,
          AudioParameterFloatAttributes().withStringFromValueFunction ([] (float f, int) {
              return f < 0.0005f ? String ("off") : hzText (80.0 * std::pow (100.0, (double) f));
          }));
    unit ("fx_distort_mix", "fx distort mix", 1.0f);
    unit ("fx_distort_flux", "fx distort flux", 0.0f);
    // crush
    unit ("fx_crush_rate", "fx crush rate", 0.5f);
    choice ("fx_crush_smooth", "fx crush steps or smooth", { "steps", "smooth" }, 0);
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "fx_crush_bits", v }, "fx crush bits", 1, 16, 8, AudioParameterIntAttributes().withLabel ("bits")));
    unit ("fx_crush_mix", "fx crush mix", 1.0f);
    unit ("fx_crush_flux", "fx crush flux", 0.0f);
    // tape
    unit ("fx_tape_flux", "fx tape flux", 0.0f);
    // chorus
    unit ("fx_chorus_speed", "fx chorus speed", 0.5f);
    unit ("fx_chorus_range", "fx chorus range", 0.5f);
    unit ("fx_chorus_mix", "fx chorus mix", 0.8f);
    // noise
    choice ("fx_noise_type", "fx texture type", { "wear", "cassette", "vinyl" }, 0);
    tone ("fx_noise_tone", "fx texture tone");
    unit ("fx_noise_flux", "fx texture flux", 0.0f);
    // echo: the time on the DAW's beat (exact 3-choice v0.6.4 layout; chip echo lives on separate fx_echo_chip)
    choice ("fx_echo_mode", "fx echo mode", { "tape", "digital", "grain" }, 0);
    {
        StringArray times;
        for (int i = 0; i < flipper::fx::numEchoTimes; ++i)
            times.add (flipper::fx::echoTimeName (i));
        choice ("fx_echo_time", "fx echo time", times, 5);
    }
    unit ("fx_echo_repeats", "fx echo repeats", 0.4f);
    tone ("fx_echo_tone", "fx echo tone", 100.0f);
    // the grain echo's grains (0.6.0, version 11): their pitch, and forward or backwards
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "fx_echo_grain_pitch", 11 }, "fx echo grain pitch", -24, 24, 0,
                                                AudioParameterIntAttributes().withLabel ("st").withStringFromValueFunction ([] (int x, int) {
                                                    return (x > 0 ? "+" : "") + String (x);
                                                })));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "fx_echo_grain_rev", 11 }, "fx echo grain direction",
                                                   StringArray { "forward", "reverse" }, 0));
    // (0.6.3, version 13) the echo's time on the DAW's beat or in ms (1 .. 2000)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "fx_echo_sync", 13 }, "fx echo sync", StringArray { "sync", "ms" }, 0));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fx_echo_ms", 13 }, "fx echo ms",
                                                  skewed (flipper::fx::echoMsMin, flipper::fx::echoMsMax, 250.0f, 1.0f), 375.0f, fmt ("ms", 0)));
    // (0.6.4, version 14) the digital echo's ping-pong: off in a new flipper; a project or flip from before has it on
    // (restoreState), as it always played
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "fx_echo_pingpong", 14 }, "fx echo ping-pong", false));
    // space
    choice ("fx_space_model", "fx space model", { "room", "hall", "galaxy", "light", "tiny" }, 0);
    unit ("fx_space_decay", "fx space decay", 0.5f);
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fx_space_predelay", v }, "fx space pre-delay", NormalisableRange<float> (0.0f, 250.0f, 1.0f),
                                                  0.0f, fmt ("ms", 0)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fx_space_stereo", v }, "fx space stereo", NormalisableRange<float> (0.0f, 2.0f, 0.01f),
                                                  1.0f, percent()));
    unit ("fx_space_flux", "fx space flux", 0.0f);
    // all: input into the clipper (0..18 dB), width, tone, output
    unit ("fx_all_input", "fx master input", 0.0f,
          AudioParameterFloatAttributes()
              .withLabel ("dB")
              .withStringFromValueFunction ([] (float x, int) { return "+" + number (x * 18.0f, 1); })
              .withValueFromStringFunction ([] (const String& t) { return typed (t) / 18.0f; }));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fx_all_width", v }, "fx master width", NormalisableRange<float> (0.0f, 2.0f, 0.01f),
                                                  1.0f, percent()));
    tone ("fx_all_tone", "fx master tone");
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fx_all_output", v }, "fx master output", NormalisableRange<float> (-24.0f, 12.0f, 0.1f),
                                                  0.0f, fmt ("dB", 1).withStringFromValueFunction ([] (float x, int) {
                                                      return (x > 0.05f ? "+" : "") + number (x, 1);
                                                  })));
}
} // namespace

// --- the record's parameters (0.5.0 step 6): ids rec_*, version 8 --------------------------------------------------------

namespace
{
constexpr std::array<double, FlipperProcessor::recStarts> startBeats { 0.0, 0.0625, 0.125, 0.25, 0.5, 1.0 };
constexpr std::array<double, FlipperProcessor::recStops> stopBeats { 0.0, 0.0625, 0.125, 0.25, 0.5, 1.0, 2.0, 4.0 };

juce::StringArray beatNames (const double* beats, int count)
{
    juce::StringArray names;
    for (int i = 0; i < count; ++i)
    {
        const double b = beats[i];
        names.add (b <= 0.0 ? juce::String ("at once")
                   : b < 1.0 ? "1/" + juce::String (juce::roundToInt (1.0 / b)) + " beat"
                             : juce::String (juce::roundToInt (b)) + (b > 1.0 ? " beats" : " beat"));
    }
    return names;
}

void addRecordParameters (juce::AudioProcessorValueTreeState::ParameterLayout& l)
{
    using namespace juce;
    constexpr int v = 8;
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "rec_play", v }, "record play", false));
    // the motor: how long it takes to reach full speed (at once keeps a record started with the DAW on its grid) and
    // to stop like a tape
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "rec_start", v }, "record start time",
                                                   beatNames (startBeats.data(), (int) startBeats.size()), 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "rec_stop", v }, "record stop time",
                                                   beatNames (stopBeats.data(), (int) stopBeats.size()), 5));
    // the hand on the record and where it is (relative: only its moves count; a turn = 1.8 s of groove)
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "rec_grab", v }, "record hand on", false));
    l.add (std::make_unique<AudioParameterFloat> (
        ParameterID { "rec_hand", v }, "record hand", NormalisableRange<float> (0.0f, 1.0f), 0.5f,
        AudioParameterFloatAttributes()
            .withLabel ("turns")
            .withStringFromValueFunction ([] (float x, int) {
                const double t = ((double) x - 0.5) * FlipperProcessor::handTurns;
                return (t > 0.0005 ? "+" : "") + String (t, 3);
            })
            .withValueFromStringFunction ([] (const String& t) { return (float) (0.5 + (double) typed (t) / FlipperProcessor::handTurns); })));
    // the fader: 0 closed (the left end) .. 1 open; its curve: 0 smooth (mixing) .. 1 sharp (scratching)
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rec_fader", v }, "record fader", NormalisableRange<float> (0.0f, 1.0f), 1.0f,
                                                  percent()));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rec_curve", v }, "fader curve", NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f,
                                                  AudioParameterFloatAttributes().withStringFromValueFunction ([] (float x, int) {
                                                      return x <= 0.0005f ? String ("smooth") : x >= 0.9995f ? String ("sharp") : number (x * 100.0f, 0) + " %";
                                                  })));
    // scratch patterns (0.5.0 step 7, version 9): the pattern a pad plays in scratch mode (unless it has its own) and
    // how long one goes (push and pull) at the DAW's tempo. The record row's, so a project's alone (not in flips)
    StringArray shapes;
    for (int i = 0; i < flipper::scratch::numShapes; ++i)
        shapes.add (flipper::scratch::name ((flipper::scratch::Shape) i));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "rec_pattern", 9 }, "record pattern", shapes, (int) flipper::scratch::defaultShape));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "rec_length", 9 }, "record pattern length",
                                                   StringArray { "1/2 beat", "1 beat", "2 beats", "1 bar" }, flipper::scratch::defaultLength));
    // cue mode (0.5.1, version 10): in scratch mode, while the DAW plays, the record is locked to the song from the
    // cue; spin-down: it slows to a stop when the DAW stops (off: it stops at once); the speed push (-1 .. 1, as the
    // pitch wheel: up to 2x, down to backwards), for the host's automation
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "rec_cue", 10 }, "record cue mode", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "rec_spin", 10 }, "record spin-down", true));
    // (레네, after 0.7.2: "부드럽게 다시 재생하는 옵션은 없음") its mirror, the DAW starting: up to speed over spinUpSeconds
    // (off: at once on the grid, as before; a project from before opens with it off)
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "rec_spinup", 16 }, "record spin-up", false));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rec_push", 10 }, "platter speed", NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f,
                                                  AudioParameterFloatAttributes().withStringFromValueFunction ([] (float x, int) {
                                                      const double sp = x >= 0.0f ? 1.0 + (double) x : 1.0 + 2.0 * (double) x;
                                                      return String::fromUTF8 ("\xc3\x97") + String (sp, 2);  // (0.7.2, #52: ×1.00, as the screen)
                                                  })));
    // the hold (0.6.1, "판 잡기", version 12): held, the record and the pads slow to a stop over the stop time like a
    // record a hand holds; let go, they spin back up over the start time, back on the song. A press, not an undo step
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "rec_hold", 12 }, "record hold", false));
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout FlipperProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "volume", 1 }, "volume", NormalisableRange<float> (-60.0f, 12.0f, 0.1f),
                                                  0.0f, fmtDb()));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "bypass", false));
    l.add (std::make_unique<AudioParameterFloat> (
        ParameterID { "sample_bpm", 1 }, "sample tempo", NormalisableRange<float> (0.0f, 300.0f, 0.01f), 0.0f,
        fmt ("BPM", 2).withStringFromValueFunction ([] (float v, int) { return v < 1.0f ? juce::String ("-") : number (v, 2); })));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "sample_loop", 1 }, "sample is a loop", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "sample_drums", 1 }, "crisp", false));
    // how every slice plays the sample
    auto signedInt = [] (const char* unit) {
        return AudioParameterIntAttributes().withLabel (unit).withStringFromValueFunction ([] (int v, int) {
            return (v > 0 ? "+" : "") + String (v);
        });
    };
    // repitch (classic) by default since 0.2.3 (레네: chopping starts from the sample as it is); saved projects keep theirs
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "sample_mode", 2 }, "mode", StringArray { "keep tempo", "repitch", "grain" }, 1));
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "sample_key", 2 }, "tune", -24, 24, 0, signedInt ("st")));
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "sample_cents", 2 }, "cents", -50, 50, 0, signedInt ("ct")));
    l.add (std::make_unique<AudioParameterFloat> (
        ParameterID { "sample_speed", 2 }, "speed", skewed (0.25f, 4.0f, 1.0f, 0.001f), 1.0f,
        fmt ("x", 3).withStringFromValueFunction ([] (float v, int) { return number (v, 3); })));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "sample_sync", 2 }, "sync", true));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "sample_voices", 3 }, "voices", StringArray { "mono", "poly" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "sample_play", 3 }, "play", StringArray { "hold", "trigger" }, 0));
    // the machine the sound plays through (0.3.0: black; then grey and purple), black's filter, the drive into it (세기)
    // and purple's clarity. One for the whole sample, in either mode (레네 2026-10-15: the filter is the engine's, not
    // each slice's)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "sample_engine", 4 }, "engine", StringArray { "clean", "grey", "black", "purple" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "black_filter", 4 }, "black filter", StringArray { "none", "bright", "dark", "moving" }, 0));
    // (0.7.0, 레네) bright and dark's second step, a click on the picked one: bright out 6 / out 5, dark out 3 / out 4 (its own
    // parameter: the filter's four choices stay, so automation from before keeps its meaning; 1 = the sound from before)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "black_filter_step", 15 }, "black filter step", StringArray { "1", "2" }, 0));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "engine_drive", 4 }, "drive", NormalisableRange<float> (-24.0f, 24.0f, 0.5f),
                                                  0.0f, fmt ("dB", 1).withStringFromValueFunction ([] (float v, int) {
                                                      return (v > 0.0f ? "+" : "") + number (v, 1);  // the knob adds the unit
                                                  })));
    // the rate the console keeps the sample at: 32, 16 or 8 kHz (a project from before it plays normal)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "purple_clarity", 5 }, "purple clarity", StringArray { "clear", "normal", "muffled" }, 1));
    // the record speed (담는 속도, 0.5.0): grey, black and purple sample it as a 33 rpm record played at 45 or 78 and
    // pitch it back down (a project or flip from before plays normal)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "record_speed", 6 }, "record speed", StringArray { "normal", "45", "78" }, 0));
    // black's melody pitch (멜로디 음정, 0.5.0): melody notes exact (default), on the machine's grid, or on it only where
    // its tune knob reached (-8 .. +7); pads mode always plays the grid (a project or flip from before plays exact)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "black_melody", 9 }, "black melody pitch",
                                                   StringArray { "exact", "like black", "black's range" }, 0));
    // keys mode
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "keys", 2 }, "keys mode", false));
    // scratch mode (0.5.0 step 7): play as pads · melody · scratch; on, a pad scratches its slice with a pattern (over
    // keys mode: the switch's third item). A project or flip from before plays as it did
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "scratch", 9 }, "scratch mode", false));
    // play mode (0.5.1): play as in one parameter, the one a host automates and the keyswitches move: pads, melody,
    // scratch, fx keys (the notes from pad 1's up play the 16 fx pads). The keys and scratch switches above stay for
    // projects and automation from before: a move of either sets it (scratch over keys)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "play_mode", 10 }, "play mode",
                                                   StringArray { "pads", "melody", "scratch", "fx keys" }, 0));
    l.add (std::make_unique<AudioParameterInt> (ParameterID { "keys_pad", 3 }, "keys slice", 1, maxSlices, 1));
    StringArray scales;
    for (int i = 0; i < flipper::keys::numScales; ++i)
        scales.add (flipper::keys::scale ((flipper::keys::Scale) i).name);
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "keys_scale", 2 }, "keys scale", scales, 0));
    // (0.7.1, 레네: on a pad controller white keys only is awkward) a new flipper plays every key; the values stay
    // (0 white keys, 1 every key), and a state from before this parameter keeps white keys (setStateInformation)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "keys_layout", 2 }, "keys layout", StringArray { "white keys", "every key" }, 1));
    addRackParameters (l);
    addRecordParameters (l);
    // the screen (0.6.1, version 12): the header's sampler | fx, a parameter a host automates. Only what is shown: the
    // notes mean the same on both (MIDI's zones)
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "view", 12 }, "screen", StringArray { "sampler", "fx" }, 0));
    // the sample's gain (0.6.1, version 12): the sample itself louder or softer (every pad and the record), before the
    // effects; normalize sets it so the range's loudest sample reaches 0 dBFS. The flip's (it is the sample's)
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "sample_gain", 12 }, "whole sample gain", NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                  AudioParameterFloatAttributes().withStringFromValueFunction ([] (float x, int) {  // (0.6.4: the unit once, in the text)
                                                      return (x > 0.05f ? "+" : "") + String (x, 1) + " dB";
                                                  })));
    // the safety limiter at the very end (0.6.1, version 12): protect (transparent, only catches what would pass
    // -0.3 dBFS), machine (a characterful squash), off (0.6.0's sound). A project from before gets protect
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "limit_mode", 12 }, "limiter", StringArray { "safe", "vintage", "off" }, 0));
    // the fx screen's touch strips (0.6.3, version 13): the repeat strip held, its step (1 bar … 1/64) and its triplets;
    // the filter strip held and its place (-1 low-pass closed .. 0 open .. 1 high-pass closed). This track's (never in
    // a flip), not undo steps: a performance a host records
    {
        StringArray steps;
        for (int i = 0; i < flipper::fx::numRepeatSteps; ++i)
            steps.add (flipper::fx::repeatStepName (i, false));
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "strip_repeat", 13 }, "repeat strip", false));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "strip_repeat_rate", 13 }, "repeat step", steps, 3));
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "strip_repeat_triplet", 13 }, "repeat triplets", false));
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "strip_filter", 13 }, "filter strip", false));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "strip_filter_pos", 13 }, "filter strip place", NormalisableRange<float> (-1.0f, 1.0f, 0.001f),
                                                      0.0f, AudioParameterFloatAttributes().withStringFromValueFunction ([] (float x, int) {
                                                          const int pc = juce::roundToInt (std::abs (x) * 100.0f);
                                                          return pc == 0 ? String ("open") : (x < 0.0f ? "LP " : "HP ") + String (pc) + " %";
                                                      })));
    }
    // the drum kit (the drum branch, version 14): its screen, and each cell's volume, pan, pitch, engine, attack and
    // release (a host automates them); its choke group and output are settings (not automated)
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "drum_view", 14 }, "drum screen", false));
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        const auto n = String (c + 1);
        auto id = [&] (const char* what) { return ParameterID { cellParamId (c, what), 14 }; };
        l.add (std::make_unique<AudioParameterFloat> (id ("volume"), "cell " + n + " volume", NormalisableRange<float> (-60.0f, 12.0f, 0.1f), 0.0f, fmtDb()));
        l.add (std::make_unique<AudioParameterFloat> (id ("pan"), "cell " + n + " pan", NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f,
                                                      AudioParameterFloatAttributes().withStringFromValueFunction ([] (float x, int) {
                                                          const int pc = juce::roundToInt (std::abs (x) * 100.0f);
                                                          return pc == 0 ? String ("C") : String (pc) + (x < 0.0f ? " L" : " R");
                                                      })));
        l.add (std::make_unique<AudioParameterInt> (id ("pitch"), "cell " + n + " pitch", -24, 24, 0, AudioParameterIntAttributes().withLabel ("st")));
        l.add (std::make_unique<AudioParameterChoice> (id ("engine"), "cell " + n + " engine", StringArray { "clean", "grey", "black", "purple" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (id ("attack"), "cell " + n + " attack", skewed (0.0f, 2000.0f, 100.0f, 0.1f), 0.0f, fmt ("ms", 1)));
        l.add (std::make_unique<AudioParameterFloat> (id ("release"), "cell " + n + " release", skewed (0.0f, 5000.0f, 200.0f, 0.1f), 0.0f, fmt ("ms", 1)));
        l.add (std::make_unique<AudioParameterChoice> (id ("choke"), "cell " + n + " choke group", StringArray { "none", "1", "2", "3", "4" }, 0,
                                                       AudioParameterChoiceAttributes().withAutomatable (false)));
        StringArray outs;
        for (int o = 1; o <= flipperplug::DrumKit::numOutputs; ++o)
            outs.add (String (o));
        l.add (std::make_unique<AudioParameterChoice> (id ("output"), "cell " + n + " output", outs, 0,
                                                       AudioParameterChoiceAttributes().withAutomatable (false)));
        // (0.6.4) its inserts' big knobs and its sends to the kit's echo and space (0 .. 100 %, off at 0)
        const auto percent = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float x, int) { return String (juce::roundToInt (x * 100.0f)) + " %"; });
        for (auto [what, name] : std::initializer_list<std::pair<const char*, const char*>> { { "fx_filter", "filter" }, { "fx_punch", "punch" }, { "fx_distort", "distort" },
                                                                                              { "fx_crush", "crush" }, { "fx_tape", "tape" },
                                                                                              { "send_echo", "echo send" }, { "send_space", "space send" } })
            l.add (std::make_unique<AudioParameterFloat> (id (what), "cell " + n + " " + name, NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.0f, percent));
    }
    // Dedicated Studio XY FX Pad host parameters (4 clean automation lanes; off by default so existing projects stay bit-exact)
    const auto xyPct = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float x, int) { return String (juce::roundToInt (x * 100.0f)) + " %"; });
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "xy_active", 15 }, "xy fx active", false));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "xy_program", 15 }, "XY FX program select",
                                                   StringArray { "dub throw", "stutter", "lo-fi", "shimmer", "acid", "chip dub" }, 0));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "xy_x", 15 }, "xy fx x", NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f, xyPct));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "xy_y", 15 }, "xy fx y", NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f, xyPct));
    // Separate boolean for 16-bit Chip Echo so v0.6.4 fx_echo_mode keeps exact 3-step (tape|digital|grain) host automation
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "fx_echo_chip", 16 }, "fx echo chip", false));
    // Space reverb tone (-1 dark high-cut .. 0 flat .. +1 bright low-cut air; appended at end to preserve all v0.6.4 host IDs & bit-exact defaults)
    const auto signedPctAttr = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float x, int) {
        const int p = juce::roundToInt (x * 100.0f);
        return (p > 0 ? "+" : "") + String (p);
    });
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "fx_space_tone", 17 }, "fx space tone",
                                                  NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f, signedPctAttr));
    // v0.8.0: e16 (ES5505/ES5506 OTIS/OTTO 16-bit engine) appended cleanly at end so all 108 v0.6.4 host IDs & sample_engine 4-step compat stay intact
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "engine_e16", 18 }, "e16+ engine", false));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "e16_rate", 18 }, "e16+ sample rate",
                                                   StringArray { "44.6 kHz", "29.8 kHz", "22.3 kHz", "11.2 kHz" }, 1));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "e16_filter", 18 }, "e16+ filter",
                                                   StringArray { "open", "warm", "punch", "dark" }, 0));
    constexpr int envVersion = 19;
    l.add (std::make_unique<AudioParameterBool> (ParameterID { melodyEnvelopeEnabledId, envVersion }, "melody envelope", false));
    const char* const envNames[] { "melody attack", "melody decay", "melody sustain", "melody release" };
    for (size_t i = 0; i < melodyEnvelopeIds.size(); ++i)
    {
        const bool level = i == 2;
        NormalisableRange<float> range (0.0f, level ? 100.0f : (i == 0 ? 2000.0f : 5000.0f), 1.0f, level ? 1.0f : 0.4f);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { melodyEnvelopeIds[i], envVersion }, envNames[i], range,
                                                      level ? 100.0f : 0.0f, fmt (level ? "%" : "ms", 0)));
    }
    // Append for host index stability. Older states restore with no pitch modulation.
    for (auto [id, name] : { std::pair { "fx_tape_wow", "fx tape wow" }, { "fx_tape_flutter", "fx tape flutter" } })
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 20 }, name,
                                                      NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f, percent()));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "fx_crush_mode", 21 }, "fx crush mode", StringArray { "bit", "lossy", "bit + lossy" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "fx_crush_output", 21 }, "fx crush output", StringArray { "normal", "delta" }, 0));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grain_position", 22 }, "grain position",
                                                  NormalisableRange<float> (0, 1, 0.001f), 0.35f, percent()));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grain_size", 22 }, "grain size",
                                                  skewed (12.0f, 320.0f, 90.0f, 1.0f), 96.0f, fmt ("ms", 0)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grain_density", 22 }, "grain density",
                                                  NormalisableRange<float> (0, 1, 0.001f), 0.5f, percent()));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grain_rate", 23 }, "grain LFO rate",
                                                  skewed (0.01f, 10.0f, 0.4f, 0.01f), 0.15f, fmt ("Hz", 2)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "grain_depth", 23 }, "grain LFO depth",
                                                  NormalisableRange<float> (0, 1, 0.001f), 0.0f, percent()));
    return l;
}

double FlipperProcessor::recordStartBeats (int i) { return startBeats[(size_t) juce::jlimit (0, recStarts - 1, i)]; }
int FlipperProcessor::recordPattern() const
{
    return juce::jlimit (0, flipper::scratch::numShapes - 1, (int) std::lround (apvts.getRawParameterValue ("rec_pattern")->load()));
}
int FlipperProcessor::recordPatternLength() const
{
    return juce::jlimit (0, flipper::scratch::numLengths - 1, (int) std::lround (apvts.getRawParameterValue ("rec_length")->load()));
}
void FlipperProcessor::setPadPattern (int slice, int shape)
{
    shape = shape >= 0 && shape < flipper::scratch::numShapes ? shape : -1;
    if (slice < 0 || slice >= sliceCount() || sliceSettings (slice).scratch == shape)
        return;
    setSliceSettings ({ slice }, [shape] (flipperplug::SliceSettings& s) { s.scratch = shape; });
}
double FlipperProcessor::recordStopBeats (int i) { return stopBeats[(size_t) juce::jlimit (0, recStops - 1, i)]; }

// (0.7.1, the bug report) the flippers open in this process
static std::atomic<int>& openFlippers()
{
    static std::atomic<int> n { 0 };
    return n;
}

FlipperProcessor::FlipperProcessor()
    : AudioProcessor (outputBuses()),
      apvts (*this, nullptr, "flipper", createLayout())
{
    eventLog.add (flipperplug::EventLog::Kind::started, (double) ++openFlippers());  // (0.7.1, the bug report)
    apvts.state.setProperty ("lang", "en", nullptr);  // English first; 한국어 in the settings
    apvts.state.setProperty ("multiOut", false, nullptr);  // (0.7.1) an AU starts as a stereo insert
    apvts.state.setProperty ("channels", 0, nullptr);  // (0.7.1) the sampler's channels heard: stereo
    apvts.state.setProperty ("echoTone071", true, nullptr);  // (0.7.1) a new flipper's echo tone: from the first repeat
    apvts.state.setProperty ("cellReverse", 0, nullptr);     // (Flipper 2.0) per-cell reverse bitmask (kept in state for undo + save/load parity)
    apvts.state.setProperty ("cellE16", 0, nullptr);         // (0.8.0) per-cell e16 bitmask (preserves 4-step v0.7.2 cell*_engine compat)
    bypassParam = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter ("bypass"));
    auto r = [this] (const juce::String& id) {
        auto* v = apvts.getRawParameterValue (id);
        jassert (v != nullptr);
        return v;
    };
    rawVolume = r ("volume");
    rawBpm = r ("sample_bpm");
    rawLoop = r ("sample_loop");
    rawDrums = r ("sample_drums");
    rawMode = r ("sample_mode");
    rawGrainPos = r ("grain_position");
    rawGrainSize = r ("grain_size");
    rawGrainDensity = r ("grain_density");
    rawGrainRate = r ("grain_rate");
    rawGrainDepth = r ("grain_depth");
    rawKey = r ("sample_key");
    rawCents = r ("sample_cents");
    rawSpeed = r ("sample_speed");
    rawSync = r ("sample_sync");
    rawVoices = r ("sample_voices");
    rawPlay = r ("sample_play");
    rawEngine = r ("sample_engine");
    rawEngineE16 = r ("engine_e16");
    rawE16Rate = r ("e16_rate");
    rawE16Filter = r ("e16_filter");
    rawFilter = r ("black_filter");
    rawFilterStep = r ("black_filter_step");
    rawDrive = r ("engine_drive");
    rawClarity = r ("purple_clarity");
    rawRecordSpeed = r ("record_speed");
    rawMelody = r ("black_melody");
    rawKeys = r ("keys");
    rawMelodyEnvOn = r (melodyEnvelopeEnabledId);
    for (size_t i = 0; i < rawMelodyEnv.size(); ++i)
        rawMelodyEnv[i] = r (melodyEnvelopeIds[i]);
    rawScratch = r ("scratch");
    rawPlayMode = r ("play_mode");
    rawView = r ("view");
    rawSampleGain = r ("sample_gain");
    rawKeysPad = r ("keys_pad");
    rawScale = r ("keys_scale");
    rawLayout = r ("keys_layout");
    rawRecGrab = r ("rec_grab");
    rawRecHand = r ("rec_hand");
    rawLimitMode = r ("limit_mode");
    rawDrumView = r ("drum_view");
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        resetTrim (c);  // (0.6.4) every cell whole (an end of -1), as a kit restored sets them
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        int k = 0;
        for (auto* what : { "volume", "pan", "pitch", "engine", "attack", "release", "choke", "output", "fx_filter", "fx_punch", "fx_distort",
                            "fx_crush", "fx_tape", "send_echo", "send_space" })
            rawCell[(size_t) c][(size_t) k++] = r (cellParamId (c, what));
    }
    // the chop joins the undo history
    // (0.6.1) and the sample it chops when a truncate changed it: "sample <id>" on the first line, then the chop
    history.captureExtra = [this] {
        const auto s = originalSample();  // (0.7.1: the stored one's id)
        // (drum, 0.6.4) the kit's cells first: their samples (a truncate), start, end, norm and reverse
        return kitExtra() + "\nmeta " + metaExtra() + "\nsample " + juce::String ((juce::int64) (s != nullptr ? s->id : 0)) + "\n" + chopModel.toString();
    };
    history.restoreExtra = [this] (const juce::String& extra) {
        if (extra.startsWith ("kit "))
        {
            restoreKitExtra (extra.upToFirstOccurrenceOf ("\n", false, false));
            const auto rest = extra.fromFirstOccurrenceOf ("\n", false, false);
            if (history.captureExtra && history.restoreExtra && rest != history.captureExtra().fromFirstOccurrenceOf ("\n", false, false))
                history.restoreExtra (rest);
            return;
        }
        if (extra.startsWith ("meta "))
        {
            restoreMetaExtra (extra.upToFirstOccurrenceOf ("\n", false, false).fromFirstOccurrenceOf ("meta ", false, false));
            const auto rest = extra.fromFirstOccurrenceOf ("\n", false, false);
            const auto curAfterKit = history.captureExtra ? history.captureExtra().fromFirstOccurrenceOf ("\n", false, false) : juce::String();
            const auto curAfterMeta = curAfterKit.startsWith ("meta ") ? curAfterKit.fromFirstOccurrenceOf ("\n", false, false) : curAfterKit;
            if (history.restoreExtra && rest != curAfterMeta)
                history.restoreExtra (rest);
            return;
        }
        if (extra == "redo new flip")
        {
            // (0.7.1) a new flip undone and redone: the step the redo just set aside for undo is the state before the
            // flip, which the new flip keeps itself (it would be a second, empty undo)
            auto stacks = history.swapStacks ({});
            if (! stacks.undo.empty())
                stacks.undo.pop_back();
            history.swapStacks (std::move (stacks));
            newFlip();
            return;
        }
        if (extra.startsWith ("new flip "))
        {
            undoNewFlip (extra.fromFirstOccurrenceOf ("new flip ", false, false).getIntValue());
            return;
        }
        const auto t = extra.fromFirstOccurrenceOf ("\n", false, false);
        const auto id = (uint64_t) extra.upToFirstOccurrenceOf ("\n", false, false).fromFirstOccurrenceOf ("sample ", false, false).getLargeIntValue();
        if (const auto s = originalSample(); s != nullptr && id != 0 && id != s->id)
            if (const auto kept = keptSamples.find (id); kept != keptSamples.end())
            {
                // a truncate undone or redone: that sample back (its chop below)
                install (kept->second, engineRate > 0.0 ? flipperplug::makeSource (*kept->second, engineRate) : nullptr, false);
                askKey (true);
            }
        // undoing a skip or a keep leaves every marker where it was: the selection follows its parts back, as it
        // did when the step was made (other steps move markers, so their indices say nothing)
        std::vector<int64_t> where;
        for (auto& m : chopModel.markers)
            where.push_back (m.pos);
        const auto marks = selectedMarkers();
        restoreChop (t);
        bool same = where.size() == chopModel.markers.size();
        for (size_t i = 0; same && i < where.size(); ++i)
            same = where[i] == chopModel.markers[i].pos;
        if (same)
            selectMarkers (marks);
        sendChangeMessage();
    };
    selectedSet.set (0);
    setFxOrder ({ 0, 1, 2, 3, 4, 5, 6, 7, 8 });  // (0.6.0: in every state from the start, so a state saved, opened and saved is the same)
    lazyMode = flipperplug::UserSettings::getInt ("lazyMode", flipperplug::UserSettings::getInt ("lazyLitPad", 0)) == 1
                   ? LazyMode::classic : LazyMode::oneKey;
    // MIDI: the audio thread's room, the parameters it moves, this computer's settings and default map
    rt = std::make_unique<Rt>();
    for (int i = 0; i < numParamTargets; ++i)
    {
        const auto* id = flipperplug::midi::info ((MidiTarget) ((int) MidiTarget::volume + i)).param;
        paramObj[(size_t) i] = apvts.getParameter (id);
        paramRaw[(size_t) i] = r (id);
    }
    endLinked = flipperplug::UserSettings::getInt ("endLinked", 0) == 1;
    pickupCatch = flipperplug::UserSettings::getInt ("midiPickup", 1) == 1;
    snapOn = getSnap();
    setMidiMap (flipperplug::midi::Map::fromString (flipperplug::UserSettings::getString ("midiMapDefault", {})));
    publishChop();
    loader = std::thread ([this] { loaderThread(); });
    midiTimer.startTimerHz (30);
    flipperplug::session::opened (*this);  // (0.7.1) the process's marker and events (a crash asked about next time)
}

FlipperProcessor::~FlipperProcessor()
{
    alive->store (false);  // (0.7.0) a cell load's answers find nothing to fill
    midiTimer.stopTimer();
    stopTimer();
    {
        std::lock_guard lk (loaderMutex);
        quitting = true;
        ++generation;
    }
    loaderCv.notify_all();
    cancelPendingUpdate();
    cellPool.removeAllJobs (true, 120000);
    if (wavKitPool != nullptr)
        wavKitPool->removeAllJobs (true, 120000);
    reportPool.removeAllJobs (true, 15000);  // (0.7.1) a report being sent (10 s at most)
    flipperplug::session::closed (*this);     // (0.7.1) the last one: a clean end, nothing to ask about next time
    --openFlippers();
    if (rec.state() == flipperplug::Recorder::State::finished)
        finishRecording();  // (0.7.0 outside review: a take that ended unseen goes to its file, not with the plugin)
    loader.join();
}

// --- settings ----------------------------------------------------------------------------------------------

// The language and night belong to the person at this computer (0.2.5): the last choice made in any flipper is
// what every flipper opens with, old projects too. The plugin state keeps its own copy, used until a first choice.
juce::String FlipperProcessor::getLanguage() const
{
    const int korean = flipperplug::UserSettings::getInt ("korean", -1);
    return korean >= 0 ? juce::String (korean == 1 ? "ko" : "en") : apvts.state.getProperty ("lang", "en").toString();
}

void FlipperProcessor::setLanguage (const juce::String& lang)
{
    apvts.state.setProperty ("lang", lang, nullptr);
    flipperplug::UserSettings::setInt ("korean", lang == "ko" ? 1 : 0);
}

bool FlipperProcessor::getNight() const
{
    const int night = flipperplug::UserSettings::getInt ("night", -1);
    return night >= 0 ? night == 1 : (bool) apvts.state.getProperty ("night", true);
}

void FlipperProcessor::setNight (bool night)
{
    apvts.state.setProperty ("night", night, nullptr);
    flipperplug::UserSettings::setInt ("night", night ? 1 : 0);
}
float FlipperProcessor::getUiScale() const { return juce::jlimit (0.75f, 1.5f, (float) apvts.state.getProperty ("uiScale", 1.0f)); }
void FlipperProcessor::setUiScale (float s) { apvts.state.setProperty ("uiScale", s, nullptr); }
flipper::VelocityCurve FlipperProcessor::getVelocityCurve() const
{
    const auto& s = apvts.state;
    const int fromOld = (bool) s.getProperty ("velocity", true) ? (int) flipper::VelocityCurve::linear : (int) flipper::VelocityCurve::full;
    return (flipper::VelocityCurve) juce::jlimit (0, 3, (int) s.getProperty ("velocityCurve", fromOld));
}

void FlipperProcessor::setVelocityCurve (flipper::VelocityCurve c)
{
    apvts.state.setProperty ("velocityCurve", (int) c, nullptr);
    apvts.state.setProperty ("velocity", c != flipper::VelocityCurve::full, nullptr);  // for 0.2.5 and before
    engine.setVelocityCurve (c);
    velocityNow.store ((int) c);
}

double FlipperProcessor::getStandaloneBpm() const { return standaloneBpm.load(); }

void FlipperProcessor::setStandaloneBpm (double bpm)
{
    bpm = juce::jlimit (20.0, 300.0, bpm);
    standaloneBpm = bpm;
    apvts.state.setProperty ("standaloneBpm", bpm, nullptr);
}

void FlipperProcessor::setBaseNote (int)
{
    // (0.6.1) an old caller's slice 1 changes nothing (drum: the sampler's first key is setZoneStart's, a setting)
}

// melody mode's root (0.2.6, 레네: people care where it sits): the key that plays the slice as it is
void FlipperProcessor::setKeysRoot (int note)
{
    note = juce::jlimit (0, 127, note);
    keysRoot = note;
    apvts.state.setProperty ("keysRoot", note, nullptr);
}

int FlipperProcessor::getPadsPerPage() const { return (int) apvts.state.getProperty ("padsPerPage", 16) == 32 ? 32 : 16; }  // (0.6.1: 16 by default)
void FlipperProcessor::setPadsPerPage (int n) { apvts.state.setProperty ("padsPerPage", n == 16 ? 16 : 32, nullptr); }
bool FlipperProcessor::getSnap() const { return (bool) apvts.state.getProperty ("snap", true); }
void FlipperProcessor::setSnap (bool on)
{
    apvts.state.setProperty ("snap", on, nullptr);
    snapOn = on;
}
bool FlipperProcessor::getDrawerOpen() const { return (bool) apvts.state.getProperty ("drawer", false); }
void FlipperProcessor::setDrawerOpen (bool open) { apvts.state.setProperty ("drawer", open, nullptr); }
int FlipperProcessor::getPadColours() const { return (int) apvts.state.getProperty ("padColours", 0) == 1 ? 1 : 0; }
void FlipperProcessor::setPadColours (int mode) { apvts.state.setProperty ("padColours", mode == 1 ? 1 : 0, nullptr); }
bool FlipperProcessor::getAnimation() const { return (bool) apvts.state.getProperty ("animation", true); }
void FlipperProcessor::setAnimation (bool on) { apvts.state.setProperty ("animation", on, nullptr); }

void FlipperProcessor::setSelectedSlice (int slice, bool addToSelection)
{
    slice = juce::jlimit (0, maxSlices - 1, slice);
    if (! addToSelection)
        selectedSet.reset();
    else if (selectedSet[(size_t) slice] && slice != selected)
    {
        selectedSet.reset ((size_t) slice);  // shift-click on a selected slice takes it out
        publishSelection();
        return;
    }
    selectedSet.set ((size_t) slice);
    selected = anchor = slice;
    publishSelection();
}

void FlipperProcessor::selectRange (int slice)
{
    const int last = std::max (1, sliceCount()) - 1;
    slice = juce::jlimit (0, last, slice);
    const int from = anchor >= 0 && anchor <= last ? anchor : juce::jlimit (0, last, selected);
    selectedSet.reset();
    for (int k = std::min (from, slice); k <= std::max (from, slice); ++k)
        selectedSet.set ((size_t) k);
    anchor = from;
    selected = slice;  // the panel shows the slice clicked last
    publishSelection();
}

void FlipperProcessor::selectAll()
{
    for (int k = 0; k < std::max (1, sliceCount()); ++k)
        selectedSet.set ((size_t) k);
    publishSelection();
}

std::vector<int> FlipperProcessor::selection() const
{
    std::vector<int> out;
    for (int k = 0; k < maxSlices; ++k)
        if (selectedSet[(size_t) k] || k == selected)
            out.push_back (k);
    return out;
}

uint32_t FlipperProcessor::lastPlayed (int& slice) const
{
    const uint32_t count = playedCount.load (std::memory_order_acquire);
    slice = playedSlice.load (std::memory_order_relaxed);
    return count;
}

float FlipperProcessor::sliceVelocity (int slice) const
{
    return slice >= 0 && slice < maxSlices ? juce::jlimit (0.0f, 1.0f, hitVelocities[(size_t) slice].load (std::memory_order_relaxed)) : 0.0f;
}

uint32_t FlipperProcessor::sliceHits (int slice) const
{
    return slice >= 0 && slice < maxSlices ? hitCounts[(size_t) slice].load (std::memory_order_acquire) : 0;
}

// --- audio -------------------------------------------------------------------------------------------------

bool FlipperProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // (drum) the main output stereo; outputs 2 - 16 each off or stereo; (0.6.4) the side-chain off, mono or stereo
    const auto in = layouts.getMainInputChannelSet();
    if (! (in.isDisabled() || in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono())
        || layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    for (int b = 1; b < layouts.outputBuses.size(); ++b)
        if (const auto& set = layouts.outputBuses.getReference (b); ! set.isDisabled() && set != juce::AudioChannelSet::stereo())
            return false;
    return true;
}

// (drum) the outputs: the main stereo one (the sampler, the rack, cells on output 1) and 15 more for the kit's cells,
// off until the host turns them on (Logic's multi-output instrument)
juce::AudioProcessor::BusesProperties FlipperProcessor::outputBuses()
{
    // (0.6.4) a stereo side-chain input for recording, off until the DAW turns it on (a project from before opens as it was)
    auto b = BusesProperties().withInput ("Sidechain", juce::AudioChannelSet::stereo(), false).withOutput ("Output", juce::AudioChannelSet::stereo(), true);
    for (int o = 2; o <= flipperplug::DrumKit::numOutputs; ++o)
        b = b.withOutput ("Out " + juce::String (o), juce::AudioChannelSet::stereo(), false);
    return b;
}

juce::String FlipperProcessor::cellParamId (int cell, const char* what) { return "cell" + juce::String (cell + 1) + "_" + what; }

void FlipperProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    eventLog.add (flipperplug::EventLog::Kind::prepared, sampleRate, samplesPerBlock);  // (0.7.1, the bug report)
    volume.reset (sampleRate, 0.02);
    volume.setCurrentAndTargetValue (dbToGain (rawVolume->load()));
    sampleGain.reset (sampleRate, 0.02);
    sampleGain.setCurrentAndTargetValue (dbToGain (rawSampleGain->load()));
    previewSampleGain.reset (sampleRate, 0.02);
    previewSampleGain.setCurrentAndTargetValue (dbToGain (rawSampleGain->load()));
    bypassMix = bypassParam->get() ? 1.0f : 0.0f;
    displayPos = 0;
    displayWriting = false;
    const bool restarting = streamReleased.exchange (false) || (engineRate > 0 && sampleRate != engineRate);
    if (restarting)
    {
        engine.clearPlayback();
        resetPending = true;
        for (auto& channel : fxKeysHeld)
            channel.fill (0);
    }
    if (sampleRate != engineRate)
    {
        // (0.7.0 outside review) a take records at one rate: it ends here (the next feed closes it before any frame
        // at the new rate; a 48 kHz take had 96 kHz frames after it, played at 48)
        rec.stop();
        // a new rate: the voices and bakes start over, the sample is resampled once (here, so a bounce that
        // starts right away already has it)
        engine.prepare (sampleRate, samplesPerBlock);
        engineRate = sampleRate;
        loaderRate = sampleRate;
        auto s = sample();
        auto src = s != nullptr ? flipperplug::makeSource (*s, sampleRate) : nullptr;
        engine.setSource (src);
        sourceFrames = src != nullptr ? src->audio.frames() : 0;
    }
    engine.setVelocityCurve ((flipper::VelocityCurve) velocityNow.load());  // (0.7.1: not the state, which the message thread may be replacing)
    kit.prepare (sampleRate, samplesPerBlock, restarting);  // (drum: each cell's engine; a new rate resamples its sample once)
    kit.setNonRealtime (isNonRealtime());
    for (auto& h : heldBindingOn)
        h.reset();  // (round 2) a held binding does not outlive a prepare
    gainWaitsFor.store (nullptr);  // (round 4: the source is made anew here; nothing sounds: the gain as it is)
    // Fixed per-segment scratch even when the host bounces larger buffers.
    kitMainL.assign (kitCapacity, 0.0f);
    kitMainR.assign (kitCapacity, 0.0f);
    auxGain.assign (kitCapacity, 1.0f);
    auxVolume.assign (kitCapacity, 1.0f);
    // the effect rack (0.5.0): every model built afresh at this rate, the fx pads let go, its own beat from 0
    rack.prepare (sampleRate, samplesPerBlock);
    rack.set (rackSettings());
    limiter.prepare (sampleRate);  // (0.6.1) afresh: a bounce starts with it at rest
    for (auto& l : auxLimiters)
    {
        l.prepare (sampleRate);
        l.setMode (flipper::fx::LimitMode::protect);
    }
    freeBeat = 0.0;
}

// --- the safety limiter and the output meter (0.6.1) ------------------------------------------------------------------

flipper::fx::LimitMode FlipperProcessor::limitMode() const
{
    return (flipper::fx::LimitMode) juce::jlimit (0, flipper::fx::numLimitModes - 1, (int) std::lround (rawLimitMode->load (std::memory_order_relaxed)));
}

FlipperProcessor::OutputMeter FlipperProcessor::takeOutputMeter()
{
    return { meterLeft.exchange (0.0f), meterRight.exchange (0.0f), meterGain.exchange (1.0f) };
}

void FlipperProcessor::reset() { resetPending = true; }

void FlipperProcessor::setNonRealtime (bool isNonRealtime) noexcept
{
    AudioProcessor::setNonRealtime (isNonRealtime);
    engine.setNonRealtime (isNonRealtime);  // an offline render waits for the bakes: the bounce is what was heard
    kit.setNonRealtime (isNonRealtime);
}

// The UI sees the host parameters. During rendering a CC may have changed
// one of them before the host mirror catches up. Decode both paths once.
template <bool live>
flipper::SampleInfo FlipperProcessor::readSampleInfo() const
{
    const auto value = [&] (MidiTarget target, const std::atomic<float>* raw) {
        if constexpr (live)
            return paramNow ((int) target - (int) MidiTarget::volume);
        else
            return raw->load();
    };
    flipper::SampleInfo s;
    s.bpm = std::round ((double) rawBpm->load() * 100.0) / 100.0;  // the knob's 0.01 grid, exactly
    if (s.bpm < 1.0)
        s.bpm = 0.0;
    s.loop = value (MidiTarget::loop, rawLoop) >= 0.5f;
    s.drums = value (MidiTarget::drums, rawDrums) >= 0.5f;
    s.mode = (flipper::Mode) juce::jlimit (0, 2, juce::roundToInt (value (MidiTarget::mode, rawMode)));
    s.grain = { value (MidiTarget::grainPosition, rawGrainPos), value (MidiTarget::grainSize, rawGrainSize),
                value (MidiTarget::grainDensity, rawGrainDensity), value (MidiTarget::grainRate, rawGrainRate),
                value (MidiTarget::grainDepth, rawGrainDepth) };
    s.key = (double) std::round (value (MidiTarget::key, rawKey));
    s.cents = (double) std::round (rawCents->load());
    s.speed = std::round ((double) value (MidiTarget::speed, rawSpeed) * 1000.0) / 1000.0;  // the knob's 0.001 grid, exactly (1.0, not 0.99999994)
    s.sync = value (MidiTarget::sync, rawSync) >= 0.5f;
    s.poly = value (MidiTarget::voices, rawVoices) >= 0.5f;
    const bool e16On = rawEngineE16 != nullptr && rawEngineE16->load() >= 0.5f;
    s.machine.kind = e16On ? flipper::machine::Kind::cyan
                           : (flipper::machine::Kind) juce::jlimit (0, 3, (int) std::lround (rawEngine->load()));
    s.machine.filter = (flipper::machine::Filter) juce::jlimit (0, 3, (int) std::lround (rawFilter->load()));
    // (0.7.0, 레네) bright's and dark's second step: the machine's outputs 5 and 4
    if (rawFilterStep->load() >= 0.5f)
    {
        if (s.machine.filter == flipper::machine::Filter::bright)
            s.machine.filter = flipper::machine::Filter::lessBright;
        else if (s.machine.filter == flipper::machine::Filter::dark)
            s.machine.filter = flipper::machine::Filter::lessDark;
    }
    s.machine.drive = std::round ((double) rawDrive->load() * 2.0) / 2.0;  // the knob's 0.5 dB grid
    s.machine.clarity = e16On ? (flipper::machine::Clarity) juce::jlimit (0, 3, (int) std::lround (rawE16Rate->load()))
                              : (flipper::machine::Clarity) juce::jlimit (0, 2, (int) std::lround (rawClarity->load()));
    s.machine.cyanFilter = rawE16Filter != nullptr ? (flipper::machine::CyanFilter) juce::jlimit (0, 3, (int) std::lround (rawE16Filter->load()))
                                                   : flipper::machine::CyanFilter::open;
    s.machine.speed = (flipper::machine::RecordSpeed) juce::jlimit (0, 2, (int) std::lround (rawRecordSpeed->load()));
    s.machine.melody = (flipper::machine::Melody) juce::jlimit (0, 2, (int) std::lround (rawMelody->load()));
    return s;
}

flipper::SampleInfo FlipperProcessor::sampleInfo() const { return readSampleInfo<false>(); }
flipper::SampleInfo FlipperProcessor::sampleInfoNow() const { return readSampleInfo<true>(); }

bool FlipperProcessor::mapNote (int note, int& slice, double& transpose) const { return mapNoteWith (note, isKeysMode(), slice, transpose); }

bool FlipperProcessor::mapNoteWith (int note, bool keysMode, int& slice, double& transpose) const
{
    if (keysMode)
    {
        if (note < 0 || note > 127)
            return false;
        int step = 0;
        if (! flipper::keys::stepFor (note, keysRoot.load (std::memory_order_relaxed), keysScale(), keysLayout(), step))
            return false;
        const int semis = flipper::keys::semitonesFor (keysScale(), step);
        if (std::abs (semis) > flipper::keys::maxTranspose)
            return false;
        slice = keysSlice();
        transpose = (double) semis;
        return true;
    }
    slice = padOfNote (note);  // (0.6.1: every key from C3, or the white keys only)
    transpose = 0.0;
    return slice >= 0 && slice < sliceCapacity();
}

int FlipperProcessor::keysNoteForStep (int step) const
{
    return flipper::keys::noteForStep (step, keysRoot.load (std::memory_order_relaxed), keysScale(), keysLayout());
}

void FlipperProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    // (0.7.1, the bug report) this block's time over its length, the busiest lately kept (no allocation, no lock)
    struct Busy
    {
        FlipperProcessor& p;
        int frames;
        const int64_t t0 = juce::Time::getHighResolutionTicks();
        ~Busy()
        {
            const double rate = p.engineRate.load (std::memory_order_relaxed);
            if (rate <= 0.0 || frames <= 0)
                return;
            const double took = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
            const float load = (float) (took * rate / frames);
            if (load > p.cpuNow.load (std::memory_order_relaxed))
                p.cpuNow.store (load, std::memory_order_relaxed);
            if ((p.cpuFrames += frames) > (int64_t) (5.0 * rate))
            {
                p.cpuBefore.store (p.cpuNow.load (std::memory_order_relaxed), std::memory_order_relaxed);
                p.cpuNow.store (0.0f, std::memory_order_relaxed);
                p.cpuFrames = 0;
            }
        }
    } busy { *this, n };
    if (buffer.getNumChannels() < 2 || n <= 0 || engineRate <= 0.0)
    {
        buffer.clear();
        return;
    }
    for (int c = 2; c < buffer.getNumChannels(); ++c)
        buffer.clear (c, 0, n);  // (drum) outputs 2 - 16: the kit adds into them

    double bpm = 0.0;
    bool hostPlaying = false;
    if (isStandalone())
        bpm = standaloneBpm.load();
    else if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm())
                bpm = *b;
            hostPlaying = pos->getIsPlaying();
        }
    if (! std::isfinite (bpm) || bpm < 0.0)
        bpm = 0.0;
    lastHostBpm.store (bpm, std::memory_order_relaxed);
    lastHostPlaying.store (hostPlaying, std::memory_order_relaxed);
    // the rack's beat (0.5.0): the host's while it plays, else its own, going on from where the host stopped
    blockBeatsPerFrame = (bpm > 0.0 ? bpm : 120.0) / 60.0 / engineRate;
    blockBeat = freeBeat;
    if (hostPlaying && ! isStandalone())
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto ppq = pos->getPpqPosition(); ppq && std::isfinite (*ppq))
                    blockBeat = *ppq;

    // (0.6.4) recording: the side-chain's frames now, before the block is written over (input and output share it)
    flipperplug::Recorder::Transport recTransport { hostPlaying && ! isStandalone(), blockBeat, bpm, 4.0 };
    if (const auto st = rec.state(); (st == flipperplug::Recorder::State::armed || st == flipperplug::Recorder::State::recording) && ! isNonRealtime())
    {
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto ts = pos->getTimeSignature(); ts && ts->numerator > 0 && ts->denominator > 0)
                    recTransport.barBeats = 4.0 * ts->numerator / ts->denominator;
        if (getBusCount (true) > 0 && getBus (true, 0) != nullptr && getBus (true, 0)->isEnabled())
        {
            const auto in = getBusBuffer (buffer, true, 0);
            if (in.getNumChannels() > 0)
                rec.feed (flipperplug::Recorder::Source::input, in.getReadPointer (0), in.getReadPointer (std::min (1, in.getNumChannels() - 1)), n, recTransport);
        }
    }

    // MIDI learn's map (wait-free), the slice table with the MIDI moves not written back yet, the selection
    auto& r = *rt;
    const auto& map = midiTables.read();
    if (&map != heldMap)
    {
        // (0.7.1) a new map: a slot whose binding is another one now (or the same control unlearned or no longer a
        // toggle) lets go of what it held; the others keep going
        for (size_t i = 0; i < heldLatched.size(); ++i)
        {
            const auto& now = map.binds[i];
            const auto& was = heldLatchedBind[i];
            if ((heldLatched[i] || heldDown[i]) && ! (now.target == was.target && now.sameSource (was) && now.latch == was.latch))
            {
                if (heldLatched[i] || ! was.latch)
                    releaseHeld (was, (int) i, false, 0);
                heldDown[i] = heldLatched[i] = false;
            }
        }
        heldMap = &map;
    }
    holdSample();
    syncWork();
    const auto& selection = selectionSnapshots.read();
    if (selection.revision != r.selSeq)
    {
        r.selSeq = selection.revision;
        r.selSlice = selection.slice;
        r.selMask = selection.mask;
    }
    const auto& t = r.work;
    numEvents = 0;
    // the pond: a note-on that starts a voice on a slice that exists
    auto started = [&] (int slice, float velocity) {
        if (slice >= 0 && slice < t.count)
        {
            hitVelocities[(size_t) slice].store (velocity, std::memory_order_relaxed);
            hitCounts[(size_t) slice].fetch_add (1, std::memory_order_release);
        }
    };
    const bool drumMode = getDrumView();
    const bool changedInstrument = drumMode != rtDrumMode;
    rtDrumMode = drumMode;
    if (resetPending.exchange (false) || changedInstrument)
    {
        pushEvent ({ 0, flipper::Event::Type::allOff, 0, 0.0f });
        rack.reset();  // the fx pads let go (the slots' tails ring on)
        kit.allOff();
        kitKeysHeld.fill (0);
        if (changedInstrument)
        {
            limiter.reset();
            for (auto& l : auxLimiters)
                l.reset();
            for (auto& held : fxKeysHeld)
                held.fill (0);
        }
        stripNoteRepeat.store (-1, std::memory_order_relaxed);  // (0.6.3: and the strips' notes)
        stripNoteFilter.store (0, std::memory_order_relaxed);
        scratchPadsLit.store (0, std::memory_order_relaxed);  // (the allOff above let go of their gestures)
        melodyKeyCh.fill (0);  // (0.6.4) and the pedal's notes
        sustainedCh.fill (0);
        pedalDown.fill (false);
        sustainedCount = 0;
    }
    if (panicFlushPending.exchange (false, std::memory_order_acq_rel))
    {
        rack.silenceTails();
        kit.silenceReturns();
        rebuildWanted.store (true, std::memory_order_release);  // guarantee message thread clears awTailSilenced even if prior rebuild ran first
    }
    if (fxResetPending.exchange (false, std::memory_order_acq_rel))
    {
        rack.releasePads();
        stripNoteRepeat.store (-1, std::memory_order_relaxed);
        stripNoteFilter.store (0, std::memory_order_relaxed);
        const uint32_t lit = scratchPadsLit.exchange (0, std::memory_order_relaxed);
        for (int i = 0; i < fxslots::count; ++i)
            if (fxslots::isScratch (i) && (lit & (1u << i)) != 0)
                pushEvent ({ 0, flipper::Event::Type::noteOff, 0, 0.0f, 2100 + i });
    }
    const auto paramOf = [] (MidiTarget target) { return (int) target - (int) MidiTarget::volume; };
    // the record (0.5.0 step 6): the DAW's start and stop. (0.6.1) Following the song ("follow the song" on), the DAW
    // starts and stops the record (play on and off: the start at once, the needle to where the song has it from the cue;
    // the stop as the spin-down says); off, the DAW leaves it alone and ▶ ■ alone play and stop it
    blockHostPlaying = hostPlaying;
    if (! isStandalone() && hostPlaying != recHostWas)
    {
        recHostWas = hostPlaying;
        const bool follow = paramNow (paramOf (MidiTarget::recCue)) >= 0.5f;
        // (always: a scratch pattern stops with the DAW, 0.5.1; source 2: the record itself does not follow it)
        pushEvent (flipper::Event::recordInput (0, flipper::record::Input::transport, hostPlaying ? 1.0 : 0.0, follow ? 0 : 2));
        if (follow)
        {
            recPlayByDaw = true;
            moveParam (paramOf (MidiTarget::recPlay), hostPlaying ? 1.0f : 0.0f, 0);
            recPlayByDaw = false;
        }
    }
    if (recRelease.exchange (false))
        pushEvent (flipper::Event::recordInput (0, flipper::record::Input::release, 0.0));
    // the screen's fx pills: at the top of the block
    {
        const auto scope = fxFifo.read (fxFifo.getNumReady());
        auto take = [this] (int v) {
            if (std::abs (v) == hearCode)
                hearPatternAt (v > 0, 0);
            else if (v != 0)
                fxSlot (std::abs (v) - 1, v > 0, 0);  // (0.6.2: the pad's place)
        };
        for (int i = 0; i < scope.blockSize1; ++i)
            take (fxQueue[(size_t) (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i)
            take (fxQueue[(size_t) (scope.startIndex2 + i)]);
    }

    // a note: note-on mapped to a slice (and a transpose in keys mode); note-off releases whatever the note
    // started. While lazy chopping, a note-on is a tap. Play as (at the block's start; a MIDI move of it lands with the
    // block's later notes): melody is keys on, scratch is scratch on (over keys)
    const bool tapping = ! drumMode && lazyActive.load (std::memory_order_relaxed);
    // play mode (0.5.1): its parameter, as MIDI and the keyswitches move it; the old keys and scratch switches set it
    // when they move (a host's automation or a project from before)
    const int modeParam = paramOf (MidiTarget::playAs);
    auto modeNow = [&] { return juce::jlimit (0, numPlayModes - 1, (int) std::lround (paramNow (modeParam))); };
    auto setModeAt = [&] (int mode, int offset) { moveParam (modeParam, paramObj[(size_t) modeParam]->convertTo0to1 ((float) mode), offset); };
    if (const int legacy = legacyBits(); legacy != legacySeen.load (std::memory_order_relaxed))
    {
        legacySeen.store (legacy, std::memory_order_relaxed);
        if (! legacyFits (legacy, modeNow()))
            setModeAt ((legacy & 2) != 0 ? scratchPlayMode : ((legacy & 1) != 0 ? melodyMode : padsMode), 0);
    }
    // (0.6.1) play mode is pads or melody: the old scratch and fx keys play as pads (the screen shows fx); a note
    // scratches only in the scratch zone
    auto keysNow = [&] { return modeNow() == melodyMode; };
    auto pushNote = [&] (int offset, int note, bool on, float velocity, bool scratch = false) {
        if (! on)
        {
            pushEvent ({ offset, flipper::Event::Type::noteOff, 0, 0.0f, note });
            return;
        }
        const bool keys = keysNow();
        if (tapping)
        {
            const int pad = lazyPadOfNote (note);
            if (pad >= 0 && pad < maxSlices)
                pushEvent ({ offset, flipper::Event::Type::scanKey, pad });
            return;
        }
        int slice = 0;
        double transpose = 0.0;
        if (scratch)
            slice = note - scratchNote.load (std::memory_order_relaxed);  // (the scratch zone: its slice, as it is)
        else if (! mapNoteWith (note, keys, slice, transpose))
            return;
        flipper::Event e { offset, flipper::Event::Type::noteOn, slice, velocity, note, scratch ? 0.0 : transpose, keys && ! scratch };
        e.scratch = scratch;  // the scratch zone: the record scratches the slice with the pattern (0.5.0 step 7)
        if (scratch)
            platterSlice.store (slice, std::memory_order_relaxed);  // (its label)
        if (pushEvent (e))
            started (slice, velocity);
        if (! hostPlaying && ! keys)
        {
            playedSlice.store (slice, std::memory_order_relaxed);
            playedCount.fetch_add (1, std::memory_order_release);
            if (slice < t.count)
            {
                // "this slice" for MIDI knobs: the one just played (the screen follows it the same way)
                r.selSlice = slice;
                r.selMask.reset();
                r.selMask.set ((size_t) slice);
            }
        }
    };

    // (drum) the kit: the screen's cells at the top of the block, the notes from C3 in Drum mode (a learned
    // note stays its binding's); each cell's settings; then every cell renders the block (output 1 straight into the main pair
    // before the rack in renderTo, outputs 2 - 16 into their buses)
    kitOn = hasAuxOutput = false;
    auxL.fill (nullptr);
    auxR.fill (nullptr);
    if (! drumMode)
    {
        const auto discarded = kitFifo.read (kitFifo.getNumReady());
        kit.discardEvents();
    }
    else
    {
        // Choke groups are consulted by noteOn itself, including the first
        // MIDI event in a block after automation or a restored kit.
        bool any = false;
        for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        {
            kit.setCell (c, cellSettings (c));
            any = any || kit.loaded (c);
        }
        const auto scope = kitFifo.read (kitFifo.getNumReady());
        auto take = [this] (int v) {
            if (v > 0)
                kit.noteOn (v - 1, 0, 1.0f);
            else if (v < 0)
                kit.noteOff (-v - 1, 0);
        };
        for (int i = 0; i < scope.blockSize1; ++i)
            take (kitQueue[(size_t) (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i)
            take (kitQueue[(size_t) (scope.startIndex2 + i)]);
        for (const auto meta : midi)
        {
            if (meta.numBytes < 3)
                continue;
            const auto* d = meta.data;
            const int status = d[0] & 0xf0, channel = d[0] & 15, note = d[1] & 127;
            const int offset = juce::jlimit (0, n - 1, meta.samplePosition);
            if (status == 0xb0 && (d[1] == 120 || d[1] == 123))
            {
                kit.allOff (offset);  // (0.7.0 sweep) all sound off, all notes off: the cells too
                kitKeysHeld.fill (0);
                continue;
            }
            if (status != 0x90 && status != 0x80)
                continue;
            const bool on = status == 0x90 && d[2] > 0;
            // (0.7.0 sweep) learning or listening: a note plays nothing, the cells' neither
            if (on && (learnArmed.load (std::memory_order_relaxed) || listenArmed.load (std::memory_order_relaxed)
                       || fxListenArmed.load (std::memory_order_relaxed) || ksListenArmed.load (std::memory_order_relaxed)))
                continue;
            // the cell a note-off lets go: the one its note-on hit, on the same channel
            if (! on && kitKeysHeld[(size_t) note] != 0 && kitKeysChannel[(size_t) note] == channel)
            {
                kit.noteOff (kitKeysHeld[(size_t) note] - 1, offset);
                kitKeysHeld[(size_t) note] = 0;
                continue;
            }
            if (! on || map.note[(size_t) channel][(size_t) note] >= 0)
                continue;
            const int cell = kitCellOf (note);
            if (cell < 0)
                continue;
            kitKeysHeld[(size_t) note] = (uint8_t) (cell + 1);
            kitKeysChannel[(size_t) note] = (uint8_t) channel;
            kit.noteOn (cell, offset, (float) d[2] / 127.0f);
        }
        std::array<float*, flipperplug::DrumKit::numOutputs - 1> outL {}, outR {};
        // (0.7.1) an AU not inserted as multi-output: every cell on output 1
        for (int b = 1; b < getBusCount (false) && b < flipperplug::DrumKit::numOutputs && (! outputsUnknown() || getMultiOut()); ++b)
            if (auto bus = getBusBuffer (buffer, false, b); bus.getNumChannels() >= 2)
            {
                hasAuxOutput = true;
                outL[(size_t) (b - 1)] = bus.getWritePointer (0);
                outR[(size_t) (b - 1)] = bus.getWritePointer (1);
            }
        auxL = outL;
        auxR = outR;
        // The main pair already belongs to the kit in Drum mode. The sampler still
        // advances in bounded scratch so it never overwrites these frames.
        auto* mainL = buffer.getWritePointer (0);
        auto* mainR = buffer.getWritePointer (1);
        juce::FloatVectorOperations::clear (mainL, n);
        juce::FloatVectorOperations::clear (mainR, n);
        if (any || kit.sounding())
        {
            kit.render (n, mainL, mainR, outL.data(), outR.data(), bpm);
            kitOn = true;
        }
        else
            kit.discardEvents();  // (0.7.0 sweep) never kept for a later block
    }

    // pads and keys hit on the screen: at the top of the block
    {
        const auto scope = uiFifo.read (uiFifo.getNumReady());
        auto take = [&] (flipper::Event e) {
            if (drumMode)
                return;
            e.scratch = false;  // (0.6.1: a pad on the screen plays its slice on either screen)
            if (e.pad < 0)
                pushNote (0, e.note, e.type == flipper::Event::Type::noteOn, e.velocity);
            else if (pushEvent (e) && e.type == flipper::Event::Type::noteOn)
                started (e.pad, e.velocity);
        };
        for (int i = 0; i < scope.blockSize1; ++i)
            take (uiQueue[(size_t) (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i)
            take (uiQueue[(size_t) (scope.startIndex2 + i)]);
    }

    // the block renders in parts: a MIDI move splits it where it lands (renderTo), so a bounce is what was played at
    // any block size. Each slice plays from its marker to its end (the next marker, trimmed or extended), in both
    // modes (hold stops there too, 레네 2026-10-14); hold and trigger differ only in the note-off
    blockLeft = buffer.getWritePointer (0);
    blockRight = buffer.getWritePointer (1);
    blockBpm = bpm;
    segStart = segFirst = 0;
    configureEngine();

    // (0.6.4) the sustain pedal's held notes let go (the pedal up, all notes off, or pads mode now): at this sample
    auto letGoSustained = [&] (int offset, int channel) {
        if (sustainedCount <= 0)
            return;
        for (int k = 0; k < 128; ++k)
            if (sustainedCh[(size_t) k] != 0 && (channel < 0 || sustainedCh[(size_t) k] == channel + 1))
            {
                sustainedCh[(size_t) k] = 0;
                --sustainedCount;
                pushEvent ({ offset, flipper::Event::Type::noteOff, 0, 0.0f, k });
            }
    };
    if (! keysNow())
        letGoSustained (0, -1);  // the play mode moved to pads (a host's automation): the pedal holds nothing

    // MIDI, read from the raw bytes (a MidiMessage copy of a long SysEx would allocate)
    const bool learningNow = learnArmed.load (std::memory_order_relaxed);
    auto toLearn = [this] (const juce::uint8* d) {
        const auto scope = learnFifo.write (1);
        if (scope.blockSize1 > 0)
            learnQueue[(size_t) scope.startIndex1] = { d[0], d[1], d[2] };
    };
    // (0.7.0 sweep) a pedal held down when CC 64 got a binding or learning began: its "up" goes elsewhere, so it is up now
    for (int ch = 0; ch < 16; ++ch)
        if (pedalDown[(size_t) ch] && (learningNow || map.cc[(size_t) ch][64] >= 0))
        {
            pedalDown[(size_t) ch] = false;
            letGoSustained (0, ch);
        }
    for (auto it = midi.begin(); it != midi.end(); ++it)
    {
        const auto meta = *it;
        if (meta.numBytes < 3)
            continue;
        const auto* d = meta.data;
        const int status = d[0] & 0xf0, channel = d[0] & 15, offset = juce::jlimit (0, n - 1, meta.samplePosition);
        if (status == 0x90 || status == 0x80)
        {
            const bool on = status == 0x90 && d[2] > 0;
            if (on && listenArmed.load (std::memory_order_relaxed))
            {
                listenedNote.store ((int) d[1]);  // pad 1's note (settings, "listen"): plays nothing
                listenArmed.store (false);
                continue;
            }
            if (on && fxListenArmed.load (std::memory_order_relaxed))
            {
                fxListenedNote.store ((int) d[1]);  // the fx pads' first note (settings, the drawer: "listen")
                fxListenArmed.store (false);
                continue;
            }
            if (on && ksListenArmed.load (std::memory_order_relaxed))
            {
                ksListenedNote.store ((int) d[1]);  // the keyswitches' first note (settings: "listen", 0.5.2)
                ksListenArmed.store (false);
                continue;
            }
            if (on && learningNow)
            {
                toLearn (d);
                continue;
            }
            // (0.7.0 sweep) a note-off goes where its note-on went: to the binding it had then, or else past the
            // bindings (the map may have changed while the note was held)
            if (const int key = (int) d[1]; ! on && heldBindingOn[(size_t) channel].test ((size_t) key))
            {
                heldBindingOn[(size_t) channel].reset ((size_t) key);
                const auto& bind = heldBinding[(size_t) channel][(size_t) key];
                if (flipperplug::midi::isHeld (bind.target))
                    applyHeld (bind, heldBindingSlot[(size_t) channel][(size_t) key], false, offset);
                else if (flipperplug::midi::isRecordInput (bind.target))
                    applyRecord (bind, heldBindingSlot[(size_t) channel][(size_t) key], true, false, 0, 0.0, offset);
                continue;
            }
            if (on && tapping)
                if (const int pad = lazyPadOfNote ((int) d[1]); pad >= 0 && pad < sliceCapacity())
                {
                    pushEvent ({ offset, flipper::Event::Type::scanKey, pad });
                    continue;
                }
            if (const int b = map.note[(size_t) channel][(size_t) (d[1] & 127)]; b >= 0 && on && (! getExtendedChop() || drumMode))
            {
                const auto& bind = map.binds[(size_t) b];
                heldBinding[(size_t) channel][(size_t) (d[1] & 127)] = bind;
                heldBindingOn[(size_t) channel].set ((size_t) (d[1] & 127));
                heldBindingSlot[(size_t) channel][(size_t) (d[1] & 127)] = b;
                if (flipperplug::midi::isHeld (bind.target))
                    applyHeld (bind, b, true, offset);  // (0.7.1) the hold, the strips, the fx pads, preview: while held (or a toggle)
                else if (flipperplug::midi::isRecordInput (bind.target))
                    applyRecord (bind, b, true, on, 0, 0.0, offset);  // the hand on the record while it is held
                else
                    applyBinding (bind, true, (int) d[2], offset);
                continue;  // a bound note plays no pad
            }
            // Drum owns note playback while its instrument is active.
            if (drumMode)
                continue;
            // a note-off lets go of what its note-on did (0.6.0: the play mode may have changed in between, so the
            // note's branch is not asked again): the fx pad it holds, else whatever its note started
            if (const int key = (int) d[1]; ! on)
            {
                if (const int held = (int) fxKeysHeld[(size_t) channel][(size_t) key]; held > 0)
                {
                    fxKeysHeld[(size_t) channel][(size_t) key] = 0;
                    bool stillHeld = false;
                    for (int ch = 0; ch < 16 && ! stillHeld; ++ch)
                        for (int k = 0; k < 128; ++k)
                            if (fxKeysHeld[(size_t) ch][(size_t) k] == (uint8_t) held)
                            {
                                stillHeld = true;
                                break;
                            }
                    if (! stillHeld)
                    {
                        renderTo (offset);
                        fxSlot (held - 1, false, offset);
                    }
                }
                else if (melodyKeyCh[(size_t) key] == (uint8_t) (channel + 1))
                {
                    // (0.6.4) a melody note: the pedal down on its channel keeps it sounding until the pedal comes up
                    const int ch = channel;
                    melodyKeyCh[(size_t) key] = 0;
                    if (pedalDown[(size_t) ch] && keysNow())
                    {
                        if (sustainedCh[(size_t) key] == 0)
                            ++sustainedCount;
                        sustainedCh[(size_t) key] = (uint8_t) (ch + 1);
                    }
                    else
                        pushNote (offset, key, false, 0.0f);
                }
                else if (melodyKeyCh[(size_t) key] == 0)
                    pushNote (offset, key, false, 0.0f);
                continue;
            }
            // a keyswitch (0.5.1): sets play mode from this sample on and plays nothing (0.7.0 sweep: after the
            // note-offs, so a note held while the keyswitches came on still lets go)
            if (const int ks = keyswitchOf ((int) d[1]); ks >= 0)
            {
                setModeAt (ks, offset);
                if (! keysNow())
                    letGoSustained (offset, -1);  // (0.6.4) to pads: the pedal's notes let go
                continue;
            }
            // (0.6.1) MIDI's zones, the same on either screen: C1 .. D#2 the fx pads, C-1 .. D#0 the scratch zone, C3 and up
            // the pads (melody mode: every other note; given the zones, every note, the fx pads on channel 16 alone).
            // The Lazy keys in the sampler zone were already handled above.
            const bool yields = keysNow() && melodyYields.load (std::memory_order_relaxed);
            if (const int fx = fxPadOfNote ((int) d[1]); fx >= 0 && ! tapping)
            {
                const int ch = fxKeyboardChannel (keysNow());
                const bool mine = ch == 0 || channel == ch - 1;
                if (mine)
                {
                    renderTo (offset);  // the pad acts from this sample on
                    fxSlot (fx, true, offset);
                    fxKeysHeld[(size_t) channel][(size_t) d[1]] = (uint8_t) (fx + 1);
                    continue;
                }
                // A channel not routed to FX still plays melody. Note-off uses fxKeysHeld
                // above even when the routing changed while a pad was down.
            }
            if (const int slice = scratchSliceOf ((int) d[1]); slice >= 0 && ! tapping && ! yields)
            {
                if (slice < t.count)
                    pushNote (offset, (int) d[1], true, (float) d[2] / 127.0f, true);
                continue;
            }
            if (keysNow() && ! tapping)
            {
                // (0.6.4) a melody note: struck again while the pedal holds it, it starts afresh
                const int key = (int) d[1];
                if (sustainedCh[(size_t) key] != 0)
                {
                    sustainedCh[(size_t) key] = 0;
                    --sustainedCount;
                    pushEvent ({ offset, flipper::Event::Type::noteOff, 0, 0.0f, key });
                }
                melodyKeyCh[(size_t) key] = (uint8_t) (channel + 1);
            }
            pushNote (offset, (int) d[1], true, (float) d[2] / 127.0f);
        }
        else if (status == 0xb0)
        {
            if (d[1] == 64 && ! learningNow && map.cc[(size_t) channel][64] < 0)
            {
                // (0.6.4) the sustain pedal (a CC 64 the MIDI map does not use): melody mode only; pads ignore it
                const bool down = (d[2] & 127) >= 64;
                pedalDown[(size_t) channel] = down;
                if (! down)
                    letGoSustained (offset, channel);
                continue;
            }
            if (d[1] == 120 || d[1] == 123)  // all sound off, all notes off
            {
                letGoSustained (offset, -1);  // (0.6.4: the pedal's notes too; the pedal stays as it is)
                melodyKeyCh.fill (0);
                pushEvent ({ offset, flipper::Event::Type::allOff, 0, 0.0f });
                // (round 2) the held bindings let go (the hold, the strips, the hand), and forgotten
                for (int ch = 0; ch < 16; ++ch)
                    for (int key = 0; key < 128; ++key)
                        if (heldBindingOn[(size_t) ch].test ((size_t) key))
                        {
                            heldBindingOn[(size_t) ch].reset ((size_t) key);
                            const auto& bind = heldBinding[(size_t) ch][(size_t) key];
                            if (flipperplug::midi::isHeld (bind.target))
                            {
                                if (! bind.latch)
                                    releaseHeld (bind, heldBindingSlot[(size_t) ch][(size_t) key], false, offset);
                            }
                            else if (flipperplug::midi::isRecordInput (bind.target))
                                applyRecord (bind, heldBindingSlot[(size_t) ch][(size_t) key], true, false, 0, 0.0, offset);
                        }
                // (0.7.1) and what a toggle binding turned on (a note's or a button's)
                letGoLatched (offset);  // (0.7.1) and what a toggle binding turned on (a note's or a button's)
                // (0.7.0 sweep) and the fx pads MIDI holds (DESIGN: "stop everything")
                for (int ch = 0; ch < 16; ++ch)
                    for (int k = 0; k < 128; ++k)
                        if (const int held = (int) fxKeysHeld[(size_t) ch][(size_t) k]; held > 0)
                        {
                            fxKeysHeld[(size_t) ch][(size_t) k] = 0;
                            renderTo (offset);
                            fxSlot (held - 1, false, offset);
                        }
                // Force-clear latched rack pads, strips and scratch pad LEDs so panic never leaves stale latch bits
                renderTo (offset);
                rack.releasePads();
                stripNoteRepeat.store (-1, std::memory_order_relaxed);
                stripNoteFilter.store (0, std::memory_order_relaxed);
                scratchPadsLit.store (0, std::memory_order_relaxed);
            }
            else if (d[1] < 120)
            {
                if (learningNow)
                    toLearn (d);
                else if (const int b = map.cc[(size_t) channel][(size_t) d[1]]; b >= 0)
                {
                    const auto& bind = map.binds[(size_t) b];
                    const int value = d[2] & 127;
                    if (bind.source == flipperplug::midi::Source::cc14)
                    {
                        // a 14-bit pair: the coarse CC, then its fine one (number + 32); a coarse one with no fine one
                        // right after it counts alone (fine 0)
                        if ((int) d[1] == (int) bind.number)
                        {
                            cc14Coarse[(size_t) b] = (uint8_t) value;
                            auto next = it;
                            ++next;
                            const bool fineNext = next != midi.end() && (*next).numBytes >= 3 && (*next).data[0] == d[0]
                                                  && (int) (*next).data[1] == (int) bind.number + 32;
                            if (! fineNext)
                                applyFine (bind, b, value << 7, offset);
                        }
                        else
                            applyFine (bind, b, ((int) cc14Coarse[(size_t) b] << 7) | value, offset);
                    }
                    else if (flipperplug::midi::isHeld (bind.target))
                        applyHeld (bind, b, value >= 64, offset);  // (0.7.1) a button: from 64 up pressed
                    else if (flipperplug::midi::isRecordInput (bind.target))
                        applyRecord (bind, b, false, true, value, 0.0, offset);
                    else
                        applyBinding (bind, false, value, offset);
                }
            }
        }
        else if (status == 0xe0)
        {
            // the pitch wheel (0.5.0 step 6): the platter's push and pull, or a finer source for a knob
            const int value = (d[1] & 127) | ((d[2] & 127) << 7);
            if (learningNow)
                toLearn (d);
            else if (const int b = map.bend[(size_t) channel]; b >= 0)
                applyFine (map.binds[(size_t) b], b, value, offset);
        }
    }
    renderTo (n);
    // (0.7.0 safety net) a NaN or an infinity anywhere in this block's outputs: every output silent for the block,
    // every voice and cell let go, the rack and the inserts rebuilt on the message thread. Never in normal sound
    if (nonFinite)
    {
        nonFinite = false;
        buffer.clear();
        resetPending = true;
        rebuildWanted = true;
        const auto trips = safetyTrips.fetch_add (1, std::memory_order_relaxed) + 1;
        eventLog.add (flipperplug::EventLog::Kind::safetyNet, (double) trips);
    }
    // (0.6.4) recording flipper's own output (a resample: what output 1 sends out)
    if (! isNonRealtime())
        rec.feed (flipperplug::Recorder::Source::output, buffer.getReadPointer (0), buffer.getReadPointer (1), n, recTransport);
    renderPreview (buffer, n);  // (0.7.1: after the take's feed: a preview is never recorded)
    // Only collect the requested main-output window. After editor close, finish at most one window.
    if (! isNonRealtime() && n > 0 && (displayWriting || displayRequest.load (std::memory_order_acquire)))
    {
        if (! displayWriting)
        {
            displayRequest.exchange (false, std::memory_order_acq_rel);
            displayWriting = true;
        }
        auto& frame = displayBuffers.back();
        const int count = std::min (n, DisplayFrame::size - displayPos);
        std::copy_n (buffer.getReadPointer (0), count, frame.left.data() + displayPos);
        std::copy_n (buffer.getReadPointer (1), count, frame.right.data() + displayPos);
        displayPos += count;
        if (displayPos == DisplayFrame::size)
        {
            frame.rate = engineRate;
            frame.serial = ++displaySerial;
            displayBuffers.publish();
            displayPos = 0;
            displayWriting = false;
        }
    }
    freeBeat = blockBeat + (double) n * blockBeatsPerFrame;

    // the moves made here, for the message thread to write into the chop
    if (r.edited)
    {
        auto& snap = workSnaps.back();
        snap.work = r.work;
        snap.editSeq = r.editSeq;
        snap.base = r.workRevision;
        workSnaps.publish();
        r.edited = false;
    }
    r.clock += n;
    r.sample = nullptr;
    rtHeld.store (nullptr);
}

// --- playing from the UI -----------------------------------------------------------------------------------

void FlipperProcessor::pushUi (const flipper::Event& e)
{
    const auto scope = uiFifo.write (1);
    if (scope.blockSize1 > 0)
        uiQueue[(size_t) scope.startIndex1] = e;
}

// a screen pad is not a MIDI note: its own ids (128 + slice) keep it apart from notes played at the same time
void FlipperProcessor::padDown (int slice, float velocity)
{
    if (slice < 0 || slice >= maxSlices)
        return;
    if (lazyActive.load())
        pushUi ({ 0, flipper::Event::Type::scanKey, slice });
    else
        pushUi ({ 0, flipper::Event::Type::noteOn, slice, juce::jlimit (0.0f, 1.0f, velocity), 128 + slice });
}

void FlipperProcessor::padUp (int slice)
{
    if (slice >= 0 && slice < maxSlices)
        pushUi ({ 0, flipper::Event::Type::noteOff, slice, 0.0f, 128 + slice });
}

void FlipperProcessor::noteDown (int note, float velocity)
{
    if (note >= 0 && note <= 127)
        pushUi ({ 0, flipper::Event::Type::noteOn, -1, juce::jlimit (0.0f, 1.0f, velocity), note });
}

void FlipperProcessor::noteUp (int note)
{
    if (note >= 0 && note <= 127)
        pushUi ({ 0, flipper::Event::Type::noteOff, -1, 0.0f, note });
}

void FlipperProcessor::panic()
{
    resetPending = true;
    panicFlushPending.store (true, std::memory_order_release);
    rebuildWanted.store (true, std::memory_order_release);  // message thread rebuilds Airwindows echo/space delay buffers cleanly
    stopPreview();
    // (0.6.3) the strips & XY FX let go too (latched ones)
    setParam ("strip_repeat", 0.0f);
    setParam ("strip_filter", 0.0f);
    setParam ("xy_active", 0.0f);
    // the header's stop all: the record stops too (like a tape), every hand off it
    setParam ("rec_play", 0.0f);
    recRelease = true;
}

// --- the fx pads (0.5.0) -------------------------------------------------------------------------------------

void FlipperProcessor::fxPadDown (int pad)
{
    if (pad < 0 || pad >= fxPads)
        return;
    const auto scope = fxFifo.write (1);
    if (scope.blockSize1 > 0)
        fxQueue[(size_t) scope.startIndex1] = (int8_t) (pad + 1);
}

void FlipperProcessor::hearPattern (bool down)
{
    const auto scope = fxFifo.write (1);
    if (scope.blockSize1 > 0)
        fxQueue[(size_t) scope.startIndex1] = (int8_t) (down ? hearCode : -hearCode);
}

void FlipperProcessor::fxPadUp (int pad)
{
    if (pad < 0 || pad >= fxPads)
        return;
    const auto scope = fxFifo.write (1);
    if (scope.blockSize1 > 0)
        fxQueue[(size_t) scope.startIndex1] = (int8_t) -(pad + 1);
}

// (0.6.2) the pad in a place: the rack's pad it holds, or a scratch gesture (audio thread; the block has rendered up to
// offset)
void FlipperProcessor::fxSlot (int slot, bool down, int offset)
{
    if (slot < 0 || slot >= fxslots::count)
        return;
    const auto& def = fxslots::at (slot);
    if (def.strip != fxslots::Strip::none)
    {
        stripNote (slot, down);
        return;
    }
    if (def.rackPad < 0)
        scratchPad (slot, down, offset);
    else if (down)
        rack.padDown ((flipper::fx::Pad) def.rackPad);
    else
        rack.padUp ((flipper::fx::Pad) def.rackPad);
}

// (0.6.3) a stutter or filter note drives its strip: the repeat strip to the note's step (1/2 … 1/32), the filter strip
// to the low-pass or high-pass side, half way; held while the note is (latch: from one press to the next). The last note
// pressed wins; its note-off lets go of the strip (the strip's own parameters come back). The block has rendered up to
// here: the rack takes the new settings from this sample on
void FlipperProcessor::stripNote (int slot, bool down)
{
    const auto& def = fxslots::at (slot);
    const bool latch = fxLatch.load (std::memory_order_relaxed);
    if (latch && ! down)
        return;
    if (def.strip == fxslots::Strip::repeat)
    {
        const int now = stripNoteRepeat.load (std::memory_order_relaxed);
        if (down)
            stripNoteRepeat.store (latch && now == def.step && stripNoteSlot == slot ? -1 : def.step, std::memory_order_relaxed);
        else if (stripNoteSlot == slot)
            stripNoteRepeat.store (-1, std::memory_order_relaxed);
        if (down)
            stripNoteSlot = slot;
    }
    else
    {
        const int side = def.strip == fxslots::Strip::lowpass ? -1 : 1;
        const int now = stripNoteFilter.load (std::memory_order_relaxed);
        if (down)
            stripNoteFilter.store (latch && now == side ? 0 : side, std::memory_order_relaxed);
        else if (now == side)
            stripNoteFilter.store (0, std::memory_order_relaxed);
    }
    rack.set (rackSettingsNow());
}

// the hear key (or its MIDI, while held): the slice on the platter scratched with the record row's pattern, as a scratch-
// zone note does (the same engine: its 16th, one record, a new hit takes over), at a medium velocity; let go, it stops
void FlipperProcessor::hearPatternAt (bool down, int offset)
{
    if (down == hearing.load (std::memory_order_relaxed))
        return;
    hearing.store (down, std::memory_order_relaxed);
    if (! down)
    {
        pushEvent ({ offset, flipper::Event::Type::noteOff, 0, 0.0f, hearId });
        return;
    }
    const int slice = juce::jlimit (0, flipper::Engine::numPads - 1, platterSlice.load (std::memory_order_relaxed));
    flipper::Event e { offset, flipper::Event::Type::noteOn, slice, hearVelocity, hearId };
    e.scratch = true;
    e.shape = -1;  // follow rec_pattern live at each cycle boundary (matches rec_length)
    pushEvent (e);
}

// chirp and baby: while held (latch: from one press to the next), the record scratches the slice on the platter with
// that gesture, as a scratch-zone note does with the record row's (the same engine: it waits for its 16th, one record,
// a new hit takes over; the hold stops it). Uses a dedicated negative voice ID so it never collides with MIDI notes.
void FlipperProcessor::scratchPad (int slot, bool down, int offset)
{
    const uint32_t bit = 1u << slot;
    const uint32_t lit = scratchPadsLit.load (std::memory_order_relaxed);
    const bool latch = fxLatch.load (std::memory_order_relaxed);
    const bool on = latch ? (down ? (lit & bit) == 0 : (lit & bit) != 0) : down;
    if (latch && ! down)
        return;  // (latched: the press decides)
    const int voiceId = 2100 + slot;  // dedicated positive non-MIDI voice ID (Engine maps negative note -> 1000+pad!)
    if (! on)
    {
        scratchPadsLit.store (lit & ~bit, std::memory_order_relaxed);
        pushEvent ({ offset, flipper::Event::Type::noteOff, 0, 0.0f, voiceId });
        return;
    }
    // one scratch at a time: the other scratch pad lets go first
    uint32_t scratchBits = 0;
    for (int i = 0; i < fxslots::count; ++i)
        if (fxslots::isScratch (i))
        {
            scratchBits |= 1u << i;
            if (i != slot && (lit & (1u << i)) != 0)
                pushEvent ({ offset, flipper::Event::Type::noteOff, 0, 0.0f, 2100 + i });
        }
    const int slice = juce::jlimit (0, flipper::Engine::numPads - 1, platterSlice.load (std::memory_order_relaxed));
    flipper::Event e { offset, flipper::Event::Type::noteOn, slice, 1.0f, voiceId };
    e.scratch = true;
    e.shape = (int8_t) fxslots::at (slot).shape;
    scratchPadsLit.store ((lit & ~scratchBits) | bit, std::memory_order_relaxed);
    pushEvent (e);
}

// --- play mode and the keyswitches (0.5.1) ---------------------------------------------------------------------------

int FlipperProcessor::legacyBits() const { return (rawKeys->load() >= 0.5f ? 1 : 0) | (rawScratch->load() >= 0.5f ? 2 : 0); }

// the old switches agree with a play mode: scratch on = scratch, keys alone = melody, both off = pads or fx keys
bool FlipperProcessor::legacyFits (int legacy, int mode)
{
    if ((legacy & 2) != 0)
        return mode == scratchPlayMode;
    return (legacy & 1) != 0 ? mode == melodyMode : (mode == padsMode || mode == fxKeysMode);
}

int FlipperProcessor::playMode() const
{
    int mode = juce::jlimit (0, numPlayModes - 1, (int) std::lround (rawPlayMode->load()));
    // a move the audio thread made (MIDI, a keyswitch, an old switch) that the MIDI tick has not handed to the host yet
    if (const int pi = (int) MidiTarget::playAs - (int) flipperplug::midi::firstParam; pi >= 0 && paramOutStamp[(size_t) pi].load (std::memory_order_acquire) > paramAckSent[(size_t) pi])
        mode = juce::jlimit (0, numPlayModes - 1,
                             (int) std::lround (paramObj[(size_t) pi]->convertFrom0to1 (paramOut[(size_t) pi].load (std::memory_order_relaxed))));
    // a move of the old switches the audio thread has not seen yet (a host, a test, a project): they say
    const int legacy = legacyBits();
    if (legacy != legacySeen.load (std::memory_order_relaxed) && ! legacyFits (legacy, mode))
        return (legacy & 2) != 0 ? scratchPlayMode : ((legacy & 1) != 0 ? melodyMode : padsMode);
    return mode;
}

void FlipperProcessor::setPlayMode (int mode)
{
    mode = juce::jlimit (0, numPlayModes - 1, mode);
    if (const int was = playMode(); was <= melodyMode)
        lastSamplerMode = was;
    if (mode <= melodyMode)
        lastSamplerMode = mode;
    const int legacy = legacyBits();
    // the old switches as play mode says (scratch keeps the keys switch: melody under it, as before)
    const int want = legacyFits (legacy, mode) ? legacy : (mode == melodyMode ? 1 : (mode == scratchPlayMode ? (2 | (legacy & 1)) : 0));
    legacySeen = want;
    playModeMirrored = mode;
    tripper::History::Scope scope (history);  // one undo step
    auto set = [this] (const char* id, float value) {
        if (auto* p = apvts.getParameter (id))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (value));
            p->endChangeGesture();
        }
    };
    set ("play_mode", (float) mode);
    set ("keys", (want & 1) != 0 ? 1.0f : 0.0f);
    set ("scratch", (want & 2) != 0 ? 1.0f : 0.0f);
}

void FlipperProcessor::mirrorPlayMode()
{
    int mode = juce::jlimit (0, numPlayModes - 1, (int) std::lround (rawPlayMode->load()));
    bool converted = false;
    if (mode >= scratchPlayMode)
    {
        // (0.6.1) scratch or fx keys from before: the fx screen, and play as the sampler screen was (pads or melody)
        if (auto* v = apvts.getParameter ("view"); v != nullptr && v->getValue() < 0.5f)
            v->setValueNotifyingHost (1.0f);
        if (auto* p = apvts.getParameter ("play_mode"))
            p->setValueNotifyingHost (p->convertTo0to1 ((float) lastSamplerMode));
        mode = lastSamplerMode;
        converted = true;
    }
    if (mode == playModeMirrored && ! converted)
        return;
    playModeMirrored = mode;
    if (mode <= melodyMode)
        lastSamplerMode = mode;  // (0.6.0) a keyswitch or the host chose it: the sampler screen comes back to it
    const int legacy = legacyBits();
    if (legacyFits (legacy, mode))
        return;
    const int want = mode == melodyMode ? 1 : (mode == scratchPlayMode ? (2 | (legacy & 1)) : 0);
    legacySeen = want;  // (first: the audio thread must not take the switches' move for a new play mode)
    for (auto [id, bit] : { std::pair { "keys", 1 }, { "scratch", 2 } })
        if (auto* p = apvts.getParameter (id); p != nullptr && (p->getValue() >= 0.5f) != ((want & bit) != 0))
            p->setValueNotifyingHost ((want & bit) != 0 ? 1.0f : 0.0f);
}

int FlipperProcessor::keyswitchOf (int note) const
{
    if (getExtendedChop() || getDrumView())
        return -1;
    const int first = keyswitchNote.load (std::memory_order_relaxed);
    return first >= 0 && note >= first && note < first + numKeyswitches ? note - first : -1;
}

void FlipperProcessor::setKeyswitchNote (int note)
{
    // (0.6.1) on (always C-2 and C#-2) or off
    note = note >= 0 ? defaultKeyswitch : -1;
    keyswitchNote = note;
    apvts.state.setProperty ("keyswitch", note, nullptr);
}

int FlipperProcessor::padOfNote (int note) const
{
    return flipper::chopmidi::padOfKey (getBaseNote(), getPadWhiteKeys(), -1, -1, note);
}

int FlipperProcessor::noteOfPad (int pad) const
{
    return flipper::chopmidi::keyOfPad (getBaseNote(), getPadWhiteKeys(), -1, -1, pad);
}

void FlipperProcessor::setExtendedChop (bool on)
{
    if (on == getExtendedChop())
        return;
    stopLazyChop();
    extendedChop = on;
    apvts.state.setProperty ("extendedChop", on, nullptr);
    publishChop();
    resetPending = true;
    sendChangeMessage();
}

void FlipperProcessor::setPadWhiteKeys (bool on)
{
    padWhiteKeys = on;
    apvts.state.setProperty ("padWhiteKeys", on, nullptr);
}

void FlipperProcessor::setScratchZone (bool on)
{
    scratchZone = on;
    apvts.state.setProperty ("scratchZone", on, nullptr);
}

void FlipperProcessor::setMelodyYields (bool on)
{
    melodyYields = on;
    apvts.state.setProperty ("melodyZones", on ? 1 : 0, nullptr);
}

int FlipperProcessor::scratchSliceOf (int note) const
{
    if (getExtendedChop() || getDrumView())
        return -1;
    const int k = note - scratchNote.load (std::memory_order_relaxed);
    return scratchZone.load (std::memory_order_relaxed) && k >= 0 && k < zoneNotes ? k : -1;
}

int FlipperProcessor::fxPadOfNote (int note) const
{
    if (getExtendedChop() || getDrumView() || getFxKeys() == keysOff)
        return -1;
    const int step = note - fxNote.load (std::memory_order_relaxed);
    return step >= 0 && step < fxPads ? fxslots::slotOfNote (step) : -1;  // (after 0.7.3: the keys in order, FxSlots.h)
}

bool FlipperProcessor::fxNotesCollide() const { return false; }  // (0.6.1: the zones never overlap)

void FlipperProcessor::setFxNote (int)
{
    // (0.6.1) MIDI's zones are fixed: the fx pads stay on C1 .. D#2
    fxNote = defaultFxNote;
    apvts.state.setProperty ("fxNote", defaultFxNote, nullptr);
}

void FlipperProcessor::setFxKeys (int mode)
{
    fxKeyboard = juce::jlimit (0, 2, mode);
    apvts.state.setProperty ("fxKeyboard", fxKeyboard.load(), nullptr);
}

void FlipperProcessor::setFxChannel (int ch)
{
    ch = juce::jlimit (0, 16, ch);
    fxChannel = ch;
    apvts.state.setProperty ("fxChannel", ch, nullptr);
}

bool FlipperProcessor::getFxTwoRows() const { return (int) apvts.state.getProperty ("fxRows", 1) == 2; }
void FlipperProcessor::setFxTwoRows (bool two) { apvts.state.setProperty ("fxRows", two ? 2 : 1, nullptr); }

void FlipperProcessor::setFxLatch (bool on)
{
    fxLatch = on;
    apvts.state.setProperty ("fxLatch", on, nullptr);
}

void FlipperProcessor::setFxKicksIn (int k)
{
    k = juce::jlimit (0, 2, k);
    fxKicksIn = k;
    apvts.state.setProperty ("fxKicksIn", k, nullptr);
}

void FlipperProcessor::listenFxNote (bool on)
{
    if (on)
        listenArmed = false;  // one listen at a time
    fxListenArmed = on;
}

// (0.6.1) the screen is its own parameter (view), the header's switch: what is shown, never what a note means. Play
// mode's old items scratch and fx keys (a project, automation or MIDI map from 0.6.0 or before) show the fx screen and
// play as pads (mirrorPlayMode puts the parameters in step)
bool FlipperProcessor::getFxView() const { return rawView->load() >= 0.5f || playMode() >= scratchPlayMode; }
void FlipperProcessor::setFxView (bool on)
{
    if (playMode() >= scratchPlayMode)
        setPlayMode (lastSamplerMode);
    if (on == (rawView->load() >= 0.5f))
        return;
    if (auto* p = apvts.getParameter ("view"))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (on ? 1.0f : 0.0f);
        p->endChangeGesture();
    }
}
std::array<int, flipper::fx::numSlots - 1> FlipperProcessor::getFxOrder() const
{
    std::array<int, flipper::fx::numSlots - 1> o {};
    for (size_t k = 0; k < o.size(); ++k)
        o[k] = fxOrder[k].load();
    return o;
}

void FlipperProcessor::setFxOrder (const std::array<int, flipper::fx::numSlots - 1>& o)
{
    // every slot once, or the default
    uint32_t seen = 0;
    for (int k : o)
        if (k >= 0 && k < flipper::fx::numSlots - 1)
            seen |= 1u << k;
    const bool whole = seen == (1u << (flipper::fx::numSlots - 1)) - 1u;
    std::array<uint8_t, flipper::fx::numSlots - 1> next {};
    bool changed = false;
    for (size_t k = 0; k < o.size(); ++k)
    {
        next[k] = (uint8_t) (whole ? o[k] : (int) k);
        if (fxOrder[k].load() != next[k])
            changed = true;
    }
    std::optional<tripper::History::Scope> one;
    if (changed && apvts.state.hasProperty ("fxOrder"))
        one.emplace (history);
    juce::StringArray text;
    for (size_t k = 0; k < o.size(); ++k)
    {
        fxOrder[k] = next[k];
        text.add (juce::String ((int) next[k]));
    }
    apvts.state.setProperty ("fxOrder", text.joinIntoString (" "), nullptr);
    if (changed)
        sendChangeMessage();
}

int FlipperProcessor::getFxSlot() const { return juce::jlimit (0, flipper::fx::numSlots - 1, (int) apvts.state.getProperty ("fxSlot", 0)); }
void FlipperProcessor::setFxSlot (int slot) { apvts.state.setProperty ("fxSlot", juce::jlimit (0, flipper::fx::numSlots - 1, slot), nullptr); }

void FlipperProcessor::restoreFxPads()
{
    {
        // the rack's order (0.6.0; a state from before: the default)
        const auto t = juce::StringArray::fromTokens (apvts.state.getProperty ("fxOrder", "").toString(), " ", "");
        std::array<int, flipper::fx::numSlots - 1> o {};
        for (size_t k = 0; k < o.size(); ++k)
            o[k] = (int) k < t.size() ? t[(int) k].getIntValue() : -1;
        setFxOrder (o);
    }
    // The three configurable Chop shortcuts.
    keyswitchNote = (int) apvts.state.getProperty ("keyswitch", defaultKeyswitch) >= 0
                        ? juce::jlimit (0, 126, (int) apvts.state.getProperty ("zoneKeyswitch", defaultKeyswitch)) : -1;
    fxNote = juce::jlimit (0, 112, (int) apvts.state.getProperty ("zoneFx", defaultFxNote));
    scratchNote = juce::jlimit (0, 112, (int) apvts.state.getProperty ("zoneScratch", scratchZoneNote));
    scratchZone = (bool) apvts.state.getProperty ("scratchZone", true);
    padWhiteKeys = (bool) apvts.state.getProperty ("padWhiteKeys", false);
    melodyYields = (int) apvts.state.getProperty ("melodyZones", 1) == 1;
    melodyGlideMs = juce::jlimit (0.0f, flipper::Engine::maxMelodyGlideMs, (float) apvts.state.getProperty ("melodyGlideMs", 0.0));
    engine.setMelodyGlideMs (melodyGlideMs.load());
    cellReverseBits = (uint16_t) juce::jlimit (0, 65535, (int) apvts.state.getProperty ("cellReverse", 0));
    cellE16Bits = (uint16_t) juce::jlimit (0, 65535, (int) apvts.state.getProperty ("cellE16", 0));
    fxKeyboard = juce::jlimit (0, 2, (int) apvts.state.getProperty ("fxKeyboard", getMelodyYields() ? (int) autoKeys : (int) keysOn));
    fxChannel = juce::jlimit (0, 16, (int) apvts.state.getProperty ("fxChannel", 0));
    fxLatch = (bool) apvts.state.getProperty ("fxLatch", false);
    fxKicksIn = juce::jlimit (0, 2, (int) apvts.state.getProperty ("fxKicksIn", 0));
}

// --- the record (0.5.0 step 6) ------------------------------------------------------------------------------------

double FlipperProcessor::needleFrame() const
{
    const auto s = sample();
    const auto frames = (double) sourceFrames.load();
    return s != nullptr && frames > 0.0 ? engine.recordStatus().needle * (double) s->audio.frames() / frames : 0.0;
}

double FlipperProcessor::framesPerTurn() const
{
    const auto s = sample();
    const auto frames = (double) sourceFrames.load();
    const double perTurn = engine.recordStatus().framesPerTurn;
    return s != nullptr && frames > 0.0 && perTurn > 0.0 ? perTurn * (double) s->audio.frames() / frames : 0.0;
}

double FlipperProcessor::cueFrame() const
{
    const auto s = sample();
    const auto frames = (double) sourceFrames.load();
    return s != nullptr && frames > 0.0 ? engine.recordStatus().cue * (double) s->audio.frames() / frames : 0.0;
}

bool FlipperProcessor::isRecordPlaying() const { return apvts.getRawParameterValue ("rec_play")->load() >= 0.5f; }

void FlipperProcessor::setRecordPlay (bool on) { setParam ("rec_play", on ? 1.0f : 0.0f); }

void FlipperProcessor::setRecordHold (bool on)
{
    // a press: the gesture lasts while it is held (a host writing automation records the press as it was)
    auto* p = apvts.getParameter ("rec_hold");
    if (p == nullptr || on == holdGesture)
        return;
    holdGesture = on;
    if (on)
        p->beginChangeGesture();
    p->setValueNotifyingHost (on ? 1.0f : 0.0f);
    if (! on)
        p->endChangeGesture();
}

// (0.6.1) normalize: the gain that brings the work range's loudest sample to 0 dBFS (one undo step); false: nothing to
// measure (no sample, a silent range)
bool FlipperProcessor::normalizeGain()
{
    const auto s = sample();
    if (s == nullptr || s->audio.frames() <= 0)
        return false;
    const auto& c = chopModel;
    const int64_t from = juce::jlimit<int64_t> (0, s->audio.frames(), c.rangeStart), to = juce::jlimit<int64_t> (from, s->audio.frames(), c.rangeEnd);
    float peak = 0.0f;
    for (auto& ch : s->audio.data)
        for (int64_t i = from; i < to && i < (int64_t) ch.size(); ++i)
            if (std::isfinite (ch[(size_t) i]))
                peak = std::max (peak, std::abs (ch[(size_t) i]));
    if (peak < 1.0e-6f)
        return false;
    const float db = juce::jlimit (-24.0f, 24.0f, std::floor (-juce::Decibels::gainToDecibels (peak) * 10.0f) / 10.0f);
    setParam ("sample_gain", db);
    return true;
}

// (0.6.1, 레네) truncate: the sample becomes the range S..E alone (a destructive edit: the project and a flip save only that
// part), the markers moved with it; one undo step (the whole sample is kept in memory while a step needs it)
bool FlipperProcessor::truncateToRange()
{
    const auto s = originalSample();  // (0.7.1: the stored sample, both its channels; heard again as picked)
    if (s == nullptr || lazy.has_value())
        return false;
    const int64_t frames = s->audio.frames();
    const int64_t a = juce::jlimit<int64_t> (0, frames, chopModel.rangeStart), b = juce::jlimit<int64_t> (a, frames, chopModel.rangeEnd);
    if (b - a < flipperplug::Chop::minGap || (a == 0 && b == frames))
        return false;
    flipper::Audio cut (s->audio.channels(), b - a, s->audio.sampleRate);
    for (int c = 0; c < s->audio.channels(); ++c)
        std::copy (s->audio.data[(size_t) c].begin() + a, s->audio.data[(size_t) c].begin() + b, cut.data[(size_t) c].begin());
    auto r = flipperplug::loadAudio (std::move (cut), s->name, s->path);
    if (r.sample == nullptr)
        return false;
    // the chop, moved to the new start (markers outside the range go: the range was all that played)
    auto moved = chopModel;
    moved.markers.clear();
    for (auto m : chopModel.markers)
        if (m.pos >= a && m.pos < b)
        {
            m.pos -= a;
            m.origin = juce::jlimit<int64_t> (0, b - a, m.origin - a);
            moved.markers.push_back (m);
        }
    moved.frames = b - a;
    moved.rangeStart = 0;
    moved.rangeEnd = b - a;
    keptSamples[s->id] = s;
    keptSamples[r.sample->id] = r.sample;
    const auto selectedNow = selected;
    tripper::History::Scope scope (history);  // one undo step: the sample and its chop
    install (r.sample, engineRate > 0.0 ? flipperplug::makeSource (*r.sample, engineRate) : nullptr, false);
    chopModel = moved;
    publishChop();
    setSelectedSlice (juce::jlimit (0, std::max (0, chopModel.sliceCount() - 1), selectedNow));
    askKey (true);
    sendChangeMessage();
    return true;
}

bool FlipperProcessor::isRecordHeld() const { return apvts.getRawParameterValue ("rec_hold")->load() >= 0.5f; }

void FlipperProcessor::handGrab()
{
    if (handGesture)
        return;
    auto* grab = apvts.getParameter ("rec_grab");
    auto* hand = apvts.getParameter ("rec_hand");
    handGesture = true;
    handNorm = 0.5;  // the hand's place starts afresh in the middle (only its moves count): room both ways
    hand->beginChangeGesture();
    hand->setValueNotifyingHost (0.5f);
    grab->beginChangeGesture();
    grab->setValueNotifyingHost (1.0f);
}

void FlipperProcessor::handMove (double turns)
{
    if (! handGesture || ! std::isfinite (turns))
        return;
    const double next = juce::jlimit (0.0, 1.0, handNorm + turns / handTurns);
    if (std::abs (next - handNorm) < 1.0e-6)
        return;
    handNorm = next;
    auto* p = apvts.getParameter ("rec_hand");
    if (p != nullptr && std::abs (p->getValue() - (float) handNorm) > 1.0e-6f)
        p->setValueNotifyingHost ((float) handNorm);
}

void FlipperProcessor::handLetGo()
{
    if (! handGesture)
        return;
    auto* grab = apvts.getParameter ("rec_grab");
    auto* hand = apvts.getParameter ("rec_hand");
    grab->setValueNotifyingHost (0.0f);
    grab->endChangeGesture();
    hand->endChangeGesture();
    handGesture = false;
}

bool FlipperProcessor::isHandOn() const { return rawRecGrab->load() >= 0.5f; }

void FlipperProcessor::dropNeedle (int64_t sampleFrame)
{
    const auto s = sample();
    const auto frames = (double) sourceFrames.load();
    if (s == nullptr || frames <= 0.0 || s->audio.frames() <= 0)
        return;
    const double at = (double) juce::jlimit<int64_t> (0, s->audio.frames() - 1, sampleFrame) * frames / (double) s->audio.frames();
    pushUi (flipper::Event::recordInput (0, flipper::record::Input::drop, at));
}

void FlipperProcessor::cueHere() { pushUi (flipper::Event::recordInput (0, flipper::record::Input::cueHere, 0.0)); }

void FlipperProcessor::backToCue() { pushUi (flipper::Event::recordInput (0, flipper::record::Input::toCue, 0.0)); }

void FlipperProcessor::putSliceOnRecord (int slice)
{
    if (slice < 0 || slice >= chopModel.sliceCount())
        return;
    dropNeedle (chopModel.sliceStart (slice));
    cueHere();
    platterSlice = slice;
}

float FlipperProcessor::getFader() const { return apvts.getRawParameterValue ("rec_fader")->load(); }

void FlipperProcessor::setFader (float position) { setParam ("rec_fader", juce::jlimit (0.0f, 1.0f, position)); }

void FlipperProcessor::setRecordWithDaw (bool on)
{
    recWithDaw = on;
    apvts.state.setProperty ("recWithDaw", on, nullptr);
}

void FlipperProcessor::setFaderCutIn (float f)
{
    const float v = std::isfinite (f) ? juce::jlimit (0.0f, 0.5f, f) : (float) flipper::record::defaultCutIn;
    recCutIn = v;
    apvts.state.setProperty ("recCutIn", v, nullptr);
}

void FlipperProcessor::setFaderReverse (bool on)
{
    recReverse = on;
    apvts.state.setProperty ("recReverse", on, nullptr);
}

void FlipperProcessor::restoreRecord (const juce::ValueTree& tree, bool fromFlip)
{
    // the settings (a project from before 0.5.0 step 6: with DAW, 2 %, not reversed)
    recWithDaw = (bool) apvts.state.getProperty ("recWithDaw", true);
    const float cut = (float) apvts.state.getProperty ("recCutIn", flipper::record::defaultCutIn);
    recCutIn = std::isfinite (cut) ? juce::jlimit (0.0f, 0.5f, cut) : (float) flipper::record::defaultCutIn;
    recReverse = (bool) apvts.state.getProperty ("recReverse", false);
    recPlaySync = true;  // play as it is in the state: not a press (no preview)
    // the needle and its cue as the project left them (a flip: the new sample's start)
    // (0.6.1) and the cue's beat while following the song (a project from before: the song's start)
    if (! fromFlip && tree.hasProperty ("recNeedle"))
    {
        const double needle = (double) tree.getProperty ("recNeedle");
        const double cueBeat = (bool) tree.getProperty ("recCueWaits", false) ? std::numeric_limits<double>::quiet_NaN()
                                                                             : (double) tree.getProperty ("recCueBeat", 0.0);
        engine.setNeedle (needle, (double) tree.getProperty ("recCue", needle), cueBeat);
    }
    for (auto id : { "recNeedle", "recCue", "recCueBeat", "recCueWaits" })
        apvts.state.removeProperty (id, nullptr);
}

void FlipperProcessor::setBindingSensitivity (const flipperplug::midi::Binding& b, float sens)
{
    auto m = midiModel;
    for (auto& x : m.binds)
        if (x == b)
            x.sensitivity = juce::jlimit (flipperplug::midi::sensitivities.front(), flipperplug::midi::sensitivities.back(), sens);
    setMidiMap (m);
}

void FlipperProcessor::forgetBinding (const flipperplug::midi::Binding& b)
{
    auto m = midiModel;
    m.forget (b);
    setMidiMap (m);
}

void FlipperProcessor::setBindingEncoding (const flipperplug::midi::Binding& b, flipperplug::midi::Encoding e)
{
    auto m = midiModel;
    for (auto& x : m.binds)
        if (x == b && x.source == flipperplug::midi::Source::cc)
        {
            x.encoding = e;
            x.encodingByHand = true;
        }
    setMidiMap (m);
}

// --- the sample --------------------------------------------------------------------------------------------

std::shared_ptr<const flipperplug::SampleData> FlipperProcessor::sample() const
{
    std::lock_guard lk (sampleMutex);
    return heard != nullptr ? heard : current;
}

std::shared_ptr<const flipperplug::SampleData> FlipperProcessor::originalSample() const
{
    std::lock_guard lk (sampleMutex);
    return current;
}

bool FlipperProcessor::canPickChannels() const
{
    const auto s = originalSample();
    return s != nullptr && s->audio.channels() >= 2;
}

bool FlipperProcessor::setChannels (flipperplug::Channels mode)
{
    const auto s = originalSample();
    if (s == nullptr || s->audio.channels() < 2)
        return false;
    if (mode == channelsNow)
        return true;
    channelsNow = mode;
    apvts.state.setProperty ("channels", (int) mode, nullptr);
    // the heard copy and the engine's source made from it (the markers stay; the pads bake again from it, a sound
    // playing fades to it as for a new sample)
    const auto h = flipperplug::heardAs (*s, mode);
    const auto& from = h != nullptr ? *h : *s;
    const auto src = engineRate > 0.0 ? flipperplug::makeSource (from, engineRate) : nullptr;
    {
        std::lock_guard lk (sampleMutex);
        if (heard != nullptr)
            retired.push_back (heard);  // (the audio thread may hold it: the magnet's hits)
        heard = h;
    }
    rtSample.store (h != nullptr ? h.get() : s.get());
    retireSamples();
    engine.setSource (src);
    sourceFrames = src != nullptr ? src->audio.frames() : 0;
    askKey (true);  // the key of what is heard
    eventLog.add (flipperplug::EventLog::Kind::note, 0, 0, "channels picked");
    sendChangeMessage();
    return true;
}

void FlipperProcessor::loadFile (const juce::File& file)
{
    {
        std::lock_guard lk (loaderMutex);
        printRequest.reset();
        loadRequest = file;
        loadPending = true;
        ++generation;
    }
    loading = true;
    error = {};
    loaderCv.notify_all();
    sendChangeMessage();
}

// (0.7.0 sweep) the sample at the engine's rate; too big for this computer's memory there: no sample and an error, never
// a crash (off the audio thread: the loader, opening a project or a flip)
static std::shared_ptr<const flipper::Source> sourceOrTooLarge (flipperplug::LoadResult& r, double rate)
{
    try
    {
        return flipperplug::makeSource (*r.sample, rate);
    }
    catch (const std::bad_alloc&)
    {
        r.sample = nullptr;
        r.error = "the file is too large for memory";
        return nullptr;
    }
}

bool FlipperProcessor::printSample (flipper::Texture kind, int depth)
{
    const auto input = originalSample();
    if (! input || isLoading() || isLazyChopping() || getDrumView() || depth < 0 || depth > 2)
        return false;
    {
        std::lock_guard lk (loaderMutex);
        printRequest = PrintRequest { input, kind, depth };
        loadPending = true;
        ++generation;
    }
    loading = true;
    error = {};
    loaderCv.notify_all();
    sendChangeMessage();
    return true;
}

void FlipperProcessor::loaderThread()
{
    std::unique_lock lk (loaderMutex);
    for (;;)
    {
        loaderCv.wait (lk, [this] { return quitting || loadPending; });
        if (quitting)
            return;
        const auto file = loadRequest;
        const auto print = std::exchange (printRequest, std::nullopt);
        const auto gen = generation.load();
        loadPending = false;
        lk.unlock();
        const auto cancelled = [this, gen] { return generation.load() != gen; };
        flipperplug::LoadResult result;
        if (! print)
            result = flipperplug::loadFile (file, cancelled);
        else
        {
            try
            {
                auto audio = print->input->audio;
                if (flipper::printTexture (audio, print->kind, print->depth, cancelled) && ! cancelled())
                    result = flipperplug::loadAudio (std::move (audio), print->input->name, print->input->path, cancelled);
            }
            catch (const std::bad_alloc&)
            {
                result.error = "the file is too large for memory";
            }
        }
        const double rate = loaderRate.load();
        std::shared_ptr<const flipper::Source> src;
        if (result.sample != nullptr && rate > 0.0 && ! cancelled())
            src = sourceOrTooLarge (result, rate);
        lk.lock();
        if (gen == generation && ! loadPending && ! quitting)
        {
            loaded = Loaded { std::move (result), std::move (src), rate, gen, print };
            triggerAsyncUpdate();
        }
    }
}

void FlipperProcessor::handleAsyncUpdate()
{
    std::optional<Loaded> l;
    uint64_t gen = 0;
    {
        std::lock_guard lk (loaderMutex);
        l.swap (loaded);
        gen = generation;
    }
    if (! l.has_value() || l->generation != gen)
        return;
    loading = false;
    if (l->print && (l->print->input != originalSample() || isLazyChopping() || getDrumView()))
    {
        sendChangeMessage();
        return;
    }
    auto src = l->source;
    if (l->result.sample != nullptr && (src == nullptr || l->rate != engineRate))
        src = engineRate > 0.0 ? sourceOrTooLarge (l->result, engineRate) : nullptr;
    if (l->result.sample == nullptr)
    {
        error = l->result.error.isEmpty() ? juce::String ("this file type can't be read") : l->result.error;
        eventLog.add (flipperplug::EventLog::Kind::loadFailed, 0.0, 0.0, error.toRawUTF8());
        sendChangeMessage();
        return;
    }
    if (l->print)
    {
        // Keep the current markers, edits and selection even if they changed while the worker ran.
        const auto& edited = l->result.sample;
        const auto& before = l->print->input;
        if (edited->audio.frames() != before->audio.frames() || edited->audio.sampleRate != before->audio.sampleRate)
        {
            error = "sample length changed";
            sendChangeMessage();
            return;
        }
        keptSamples[before->id] = before;
        keptSamples[edited->id] = edited;
        tripper::History::Scope scope (history);
        install (edited, src, false, true);
        if (edited->carriedDb > 0)
            setParam ("sample_gain", apvts.getRawParameterValue ("sample_gain")->load() + edited->carriedDb);
        // The live record would add a second, unrelated set of pops on top of the print.
        const float medium = apvts.getRawParameterValue ("fx_noise_type")->load();
        if ((l->print->kind == flipper::Texture::vinyl && medium == 2.0f)
            || (l->print->kind == flipper::Texture::cassette && medium == 1.0f))
            setParam ("fx_noise_on", 0.0f);
        askKey (true);
        sendChangeMessage();
        return;
    }
    install (l->result.sample, src, true);
}

void FlipperProcessor::loadAudio (flipper::Audio audio, const juce::String& name)
{
    {
        std::lock_guard lk (loaderMutex);
        loadPending = false;
        printRequest.reset();
        ++generation;
    }
    loading = false;
    auto r = flipperplug::loadAudio (std::move (audio), name, {});
    error = r.error;
    if (r.sample == nullptr)
    {
        eventLog.add (flipperplug::EventLog::Kind::loadFailed, 0.0, 0.0, error.toRawUTF8());
        sendChangeMessage();
        return;
    }
    install (r.sample, engineRate > 0.0 ? flipperplug::makeSource (*r.sample, engineRate) : nullptr, true);
}

void FlipperProcessor::clearSample()
{
    {
        std::lock_guard lk (loaderMutex);
        loadPending = false;
        printRequest.reset();
        ++generation;
    }
    loading = false;
    error = {};
    install (nullptr, nullptr, true);
}

void FlipperProcessor::install (std::shared_ptr<const flipperplug::SampleData> s, std::shared_ptr<const flipper::Source> src, bool fresh, bool retainChop,
                                std::shared_ptr<const flipperplug::SampleData> preparedChannels)
{
    stopLazyChop();
    // (0.7.1) a new sample is heard in stereo; a project's or a flip's in the channels it was saved with
    if (fresh || s == nullptr || s->audio.channels() < 2)
        channelsNow = flipperplug::Channels::stereo;
    apvts.state.setProperty ("channels", (int) channelsNow, nullptr);
    const auto h = preparedChannels != nullptr ? preparedChannels : (s != nullptr ? flipperplug::heardAs (*s, channelsNow) : nullptr);
    if (h != nullptr && preparedChannels == nullptr)
        src = engineRate > 0.0 ? flipperplug::makeSource (*h, engineRate) : nullptr;
    {
        std::lock_guard lk (sampleMutex);
        if (current != nullptr)
            retired.push_back (current);  // the audio thread may still hold it (the magnet): let go in retireSamples
        if (heard != nullptr)
            retired.push_back (heard);
        current = s;
        heard = h;
    }
    rtSample.store (h != nullptr ? h.get() : s.get());
    retireSamples();
    // (0.7.0 round 4) the old sample fades out at the gain it played at; the new sample's gain (a project's, a flip's,
    // a fresh load's) waits until the engine plays the new one
    gainHeldDb.store (gainPlayedDb.load (std::memory_order_relaxed));
    gainWaitFrames = 0;
    gainWaitsFor.store (src.get(), std::memory_order_release);
    engine.setSource (src);
    sourceFrames = src != nullptr ? src->audio.frames() : 0;
    if (! retainChop)
    {
        chopModel.reset (s != nullptr ? s->audio.frames() : 0, s != nullptr ? s->audio.sampleRate : 0.0);
        chopTabShown = -1;
    }
    publishChop();
    if (fresh)
    {
        // first guesses (all can be changed), then the default chop; a new sample starts a new undo history
        if (s != nullptr)
        {
            // (0.7.0 loudness) the sample's gain is the new sample's (the old one's stayed: a quiet sample normalized
            // +24 dB, then a loud one, played it 24 dB up); a float file over 0 dBFS gives its level back here
            setParam ("sample_gain", s->carriedDb);
            setParam ("sample_bpm", (float) s->firstBpmGuess());
            setParam ("sample_loop", s->loopGuess ? 1.0f : 0.0f);
            setParam ("sample_drums", s->drumsGuess ? 1.0f : 0.0f);
            chopAtHits (0.5);
        }
        setKeyPick (-1);  // a key set by hand was the old sample's
        history.clear();
        keptSamples.clear();  // (0.6.1: a truncate's samples belonged to the old history)
        ab.reset();  // the other slot's chop and tempo belong to the old sample
        setSelectedSlice (0);
    }
    sendChangeMessage();
}

void FlipperProcessor::setParam (const juce::String& id, float realValue)
{
    if (auto* p = apvts.getParameter (id))
    {
        const float v = p->convertTo0to1 (realValue);
        if (std::abs (p->getValue() - v) < 1e-9f)
            return;
        p->beginChangeGesture();
        p->setValueNotifyingHost (v);
        p->endChangeGesture();
    }
}

// --- the chop ----------------------------------------------------------------------------------------------

void FlipperProcessor::publishChop (bool midiWriteBack)
{
    chopModel.sliceLimit = sliceCapacity();
    ++revision;
    if (! midiWriteBack)
        foreignRevision = revision;  // MIDI moves still waiting on the audio thread were made on another table
    auto t = flipperplug::makeTable (chopModel);
    t.revision = revision;
    t.foreign = foreignRevision;
    t.midiAck = midiAckSent;
    {
        std::lock_guard lk (tableWriteMutex);
        table.back() = t;
        table.publish();
    }
    {
        std::lock_guard lk (chopTextMutex);
        chopText = chopModel.toString();
    }
    // the selection stays on slices that exist
    const int count = std::max (1, chopModel.sliceCount());
    for (int k = count; k < maxSlices; ++k)
        selectedSet.reset ((size_t) k);
    if (selected >= count)
        selected = count - 1;
    selectedSet.set ((size_t) selected);
    if (anchor >= count)
        anchor = selected;
    publishSelection();
    askKey (false);
}

// --- key detection -----------------------------------------------------------------------------------------

void FlipperProcessor::askKey (bool now)
{
    const auto s = sample();
    const int64_t start = s != nullptr ? chopModel.rangeStart : 0, end = s != nullptr ? chopModel.rangeEnd : 0;
    if (! now && s == keyAsked.sample && start == keyAsked.start && end == keyAsked.end)
        return;  // a chop edit that leaves the sample and the range as they were
    keyAsked = { s, start, end };
    // a sample with no answer yet (just loaded or opened): at once; a range being moved: once it has rested a while
    // (the state keeps the sample of the last answer while a newer one waits or runs)
    const bool answered = s != nullptr && keyAnalyser.state().sample.lock() == s;
    keyAnalyser.request (s, start, end, now || ! answered ? 0 : keyDebounceMs);
}

FlipperProcessor::KeyInfo FlipperProcessor::keyInfo() const
{
    KeyInfo k;
    if (sample() == nullptr)
        return k;
    const auto st = keyAnalyser.state();
    k.pick = getKeyPick();
    if (st.status == flipperplug::KeyAnalyser::Status::done)
    {
        k.result = st.result;
        k.status = st.result.known ? KeyInfo::Status::known : KeyInfo::Status::unknown;
    }
    else
        k.status = KeyInfo::Status::analysing;
    return k;
}

uint32_t FlipperProcessor::keySerial() const { return keyAnalyser.serial() + keyPickSerial.load(); }

int FlipperProcessor::getKeyPick() const
{
    // a number, or (a project read back) its text; anything else (damaged, from elsewhere): none
    const auto v = apvts.state.getProperty ("keyPick");
    int key = -1;
    if (v.isInt() || v.isInt64())
        key = (int) v;
    else if (v.isString())
        if (const auto t = v.toString().trim(); t.isNotEmpty() && t.length() <= 2 && t.containsOnly ("0123456789"))
            key = t.getIntValue();
    return key >= 0 && key < 24 ? key : -1;
}

void FlipperProcessor::setKeyPick (int key)
{
    if (key < 0 || key >= 24)
        key = -1;
    if (key == getKeyPick() && (key >= 0) == apvts.state.hasProperty ("keyPick"))
        return;
    if (key < 0)
        apvts.state.removeProperty ("keyPick", nullptr);
    else
        apvts.state.setProperty ("keyPick", key, nullptr);
    ++keyPickSerial;
}

void FlipperProcessor::askKeyForTests (int delayMs) { keyAnalyser.request (keyAsked.sample, keyAsked.start, keyAsked.end, delayMs); }

void FlipperProcessor::detectKeyAgain()
{
    setKeyPick (-1);
    askKey (true);
}

void FlipperProcessor::restoreChop (const juce::String& text)
{
    const auto s = sample();
    chopModel = flipperplug::Chop::fromString (text, s != nullptr ? s->audio.frames() : 0, s != nullptr ? s->audio.sampleRate : 0.0);
    publishChop();
}

void FlipperProcessor::editChop (const std::function<void (flipperplug::Chop&)>& f)
{
    tripper::History::Scope scope (history);  // one undo step (inside a gesture: part of it)
    f (chopModel);
    publishChop();
}

void FlipperProcessor::beginChopGesture()
{
    if (chopGestureDepth++ == 0)
        chopGesture.emplace (history);
}

void FlipperProcessor::endChopGesture()
{
    if (chopGestureDepth > 0 && --chopGestureDepth == 0)
        chopGesture.reset();
}

std::vector<flipper::slicer::Hit> FlipperProcessor::hitsNow() const
{
    const auto s = sample();
    return s != nullptr ? flipper::slicer::atSensitivity (s->hits, chopModel.sensitivity) : std::vector<flipper::slicer::Hit> {};
}

void FlipperProcessor::chopAtHits (double sensitivity)
{
    const auto s = sample();
    if (s == nullptr || isLazyChopping())
        return;
    editChop ([&] (flipperplug::Chop& c) {
        c.method = flipperplug::ChopMethod::hits;
        c.sensitivity = juce::jlimit (0.0, 1.0, sensitivity);
        // the range's start, then the hits after it (a hit in its first 10 ms is the start itself), the strongest
        // first: replaceUnlocked drops hits beyond the slice limit, after the hits inside skipped parts are gone
        const auto near = (int64_t) (0.01 * s->audio.sampleRate);
        std::vector<flipper::slicer::Hit> in;
        for (auto& h : flipper::slicer::atSensitivity (s->hits, c.sensitivity))
            if (h.start >= c.rangeStart + near && h.start < c.rangeEnd)
                in.push_back (h);
        std::stable_sort (in.begin(), in.end(), [] (auto& a, auto& b) { return a.margin > b.margin; });
        std::vector<int64_t> pos { c.rangeStart };
        for (auto& h : in)
            pos.push_back (h.start);
        c.replaceUnlocked (pos);
    });
}

void FlipperProcessor::chopEqualParts (int count)
{
    if (sample() == nullptr || isLazyChopping())
        return;
    editChop ([count] (flipperplug::Chop& c) {
        c.method = flipperplug::ChopMethod::beats;
        c.splitGrid = true;
        c.splitCount = juce::jlimit (1, c.sliceLimit, count);
        const auto length = c.rangeEnd - c.rangeStart;
        std::vector<int64_t> positions;
        for (int i = 0; i < c.splitCount; ++i)
        {
            const auto pos = c.rangeStart + std::llround ((double) length * i / c.splitCount);
            if (pos < c.rangeEnd)
                positions.push_back (pos);
        }
        c.replaceUnlocked (std::move (positions));
    });
}

void FlipperProcessor::reChopGrid()
{
    if (chopModel.splitGrid)
        chopEqualParts (std::min (chopModel.splitCount, sliceCapacity()));
    else
        chopAtBeats (chopModel.beats);  // Same interval as the selector, even after Auto or Dice.
}

void FlipperProcessor::chopAtBeats (double beats)
{
    const auto s = sample();
    if (s == nullptr || isLazyChopping())
        return;
    const auto info = sampleInfo();
    editChop ([&] (flipperplug::Chop& c) {
        c.method = flipperplug::ChopMethod::beats;
        c.splitGrid = false;
        c.beats = juce::jlimit (0.25, 4.0, beats);
        const double len = (double) (c.rangeEnd - c.rangeStart);
        // with a tempo: a marker every `beats` beats; without one, equal slices (1 beat = 16 of them)
        const double step = info.loop && info.bpm > 0.0 ? c.beats * 60.0 / info.bpm * s->audio.sampleRate
                                                        : len / c.gridPartsWithoutTempo (c.beats);
        // every step in the range: the ones inside a skipped part are dropped, and replaceUnlocked stops at the slice limit
        // (in time order), so a skipped part leaves its steps to the rest
        std::vector<int64_t> pos;
        for (int k = 0; (double) k * step < len - 1.0; ++k)
            pos.push_back (c.rangeStart + (int64_t) std::llround ((double) k * step));
        c.replaceUnlocked (pos);
    });
}

bool FlipperProcessor::canRollDice() const
{
    return sample() != nullptr && ! isLazyChopping() && chopModel.sliceCount() > 0;
}

bool FlipperProcessor::rollDice (std::optional<uint32_t> seed)
{
    const auto s = sample();
    if (s == nullptr || ! canRollDice())
        return false;
    uint32_t sd = seed.value_or (0);
    while (sd == 0)
        sd = (uint32_t) diceRandom.nextInt();
    const double chaos = getChaos();
    editChop ([&] (flipperplug::Chop& c) {
        flipper::dice::Request r;
        r.rangeStart = c.rangeStart;
        r.rangeEnd = c.rangeEnd;
        r.slices = c.sliceCount();
        r.staying = c.staying();
        for (auto& part : c.parts())
            if (part.skip)
                r.skipped.emplace_back (part.start, part.end);
        r.hits = s->hits;  // every hit (found at sensitivity 1): chaos decides how deep it goes, not the slices knob
        r.chaos = chaos;
        r.seed = sd;
        r.sampleRate = s->audio.sampleRate;
        r.minGap = flipperplug::Chop::minGap;
        r.audio = &s->audio;
        c.replaceUnlocked (flipper::dice::choose (r));
        c.method = flipperplug::ChopMethod::dice;
        c.seed = sd;
        c.chaos = chaos;
    });
    return true;
}

// --- chop to MIDI (0.5.0) ---------------------------------------------------------------------------------------

bool FlipperProcessor::canChopToMidi() const
{
    return sample() != nullptr && ! isLazyChopping() && chopModel.sliceCount() > 0;
}

double FlipperProcessor::tempoNow() const
{
    const double bpm = isStandalone() ? getStandaloneBpm() : hostBpm();
    return std::isfinite (bpm) && bpm > 0.0 ? bpm : 0.0;
}

juce::String FlipperProcessor::chopMidiName() const
{
    const auto s = sample();
    auto base = s != nullptr ? s->name.trim() : juce::String();
    if (base.containsChar ('.'))
        base = base.upToLastOccurrenceOf (".", false, false);
    base = flipName (base).substring (0, 90).trim();  // safe for a file, " chop" kept on a long name
    return (base.isNotEmpty() ? base : juce::String ("flipper")) + " chop";
}

flipper::chopmidi::Clip FlipperProcessor::chopClip() const
{
    flipper::chopmidi::Clip clip;
    const auto s = sample();
    if (s == nullptr)
        return clip;
    const auto& c = chopModel;
    clip.rangeStart = c.rangeStart;
    clip.rangeEnd = c.rangeEnd;
    clip.sampleRate = s->audio.sampleRate;
    clip.firstNote = getBaseNote();
    clip.whiteKeys = getPadWhiteKeys();
    // as the loop plays now: the whole sample's mode, speed (or the DAW's tempo) or key, counted at the host's tempo
    clip.timing = flipper::chopmidi::timing (sampleInfo(), tempoNow());
    clip.name = chopMidiName().toStdString();
    // the slices in order, each from its start to where it stops (the end knob's trim or extension); a skipped part is
    // no slice, so its stretch of the clip stays empty
    for (int k = 0; k < c.sliceCount(); ++k)
        clip.slices.push_back ({ c.sliceStart (k), c.sliceStop (k) });
    return clip;
}

juce::MemoryBlock FlipperProcessor::chopMidi() const
{
    if (! canChopToMidi())
        return {};
    const auto bytes = flipper::chopmidi::write (chopClip());
    return { bytes.data(), bytes.size() };
}

juce::File FlipperProcessor::writeChopMidi (const juce::File& folder) const
{
    const auto bytes = chopMidi();
    if (bytes.isEmpty() || ! folder.createDirectory())
        return {};
    const auto file = folder.getChildFile (chopMidiName() + ".mid");
    return flipperplug::files::replace (file, bytes.getData(), bytes.getSize()) ? file : juce::File();
}

double FlipperProcessor::getChaos() const
{
    const double v = (double) apvts.state.getProperty ("chaos", 0.0);
    return std::isfinite (v) ? juce::jlimit (0.0, 1.0, std::round (v * 100.0) / 100.0) : 0.0;
}

void FlipperProcessor::setChaos (double v, bool undoable)
{
    v = std::isfinite (v) ? juce::jlimit (0.0, 1.0, std::round (v * 100.0) / 100.0) : 0.0;
    const bool had = apvts.state.hasProperty ("chaos");
    const bool diff = std::abs (v - getChaos()) > 1.0e-9;
    if (diff || ! had)
    {
        std::optional<tripper::History::Scope> one;
        if (undoable && diff && had)
            one.emplace (history);
        apvts.state.setProperty ("chaos", v, nullptr);
    }
}

int64_t FlipperProcessor::snapToHit (int64_t pos, int64_t before, int64_t after) const
{
    int64_t best = pos, bestDist = std::numeric_limits<int64_t>::max();
    for (auto& h : hitsNow())
        if (h.start >= pos - before && h.start <= pos + after && std::abs (h.start - pos) < bestDist)
        {
            bestDist = std::abs (h.start - pos);
            best = h.start;
        }
    return best;
}

// Players often tap a little ahead of the beat. 0.2.0 took the nearest hit from 80 ms back to only 30 ms ahead,
// so an early tap stayed early or went to the hit before (taps 15-30 ms ahead on real drum loops: 13-39 % of the
// markers early, by up to 150 ms; the slice then starts before its hit). Now every hit from 80 ms back to 60 ms
// ahead counts, weighted by how clear it is and how close it is to where taps tend to land (8 ms before the hit,
// spread 30 ms): the same taps land on their hit 90-100 % of the time.
int64_t FlipperProcessor::tapToHit (int64_t pos) const
{
    const auto s = sample();
    if (s == nullptr)
        return pos;
    const double sr = s->audio.sampleRate;
    int64_t best = pos;
    double bestScore = 0.0;
    for (auto& h : hitsNow())
    {
        const double d = (double) (h.start - pos) / sr;
        if (d < -0.08 || d > 0.06)
            continue;
        const double z = (d - 0.008) / 0.03;
        const double score = (0.15 + std::min (1.0, h.margin)) * std::exp (-0.5 * z * z);
        if (score > bestScore)
        {
            bestScore = score;
            best = h.start;
        }
    }
    return best;
}

int FlipperProcessor::addMarker (int64_t pos, bool snap)
{
    const auto s = sample();
    if (s == nullptr)
        return -1;
    if (snap)
    {
        const auto w = (int64_t) (0.02 * s->audio.sampleRate);
        pos = snapToHit (pos, w, w);
    }
    int index = -1;
    editChop ([&] (flipperplug::Chop& c) {
        index = c.add (pos);
        if (index >= 0 && c.method != flipperplug::ChopMethod::tap)
            c.method = flipperplug::ChopMethod::manual;
    });
    return index;
}

void FlipperProcessor::setSliceSettings (const std::vector<int>& slices, const std::function<void (flipperplug::SliceSettings&)>& f)
{
    setSliceSettings (slices, [&f] (int, flipperplug::SliceSettings& s) { f (s); });
}

void FlipperProcessor::setSliceSettings (const std::vector<int>& slices, const std::function<void (int, flipperplug::SliceSettings&)>& f)
{
    editChop ([&] (flipperplug::Chop& c) {
        for (int k : slices)
            if (const int m = c.markerOfSlice (k); m >= 0)
                f (k, c.markers[(size_t) m].s);
    });
}

flipperplug::SliceSettings FlipperProcessor::sliceSettings (int slice) const
{
    const int m = chopModel.markerOfSlice (slice);
    return m >= 0 ? chopModel.markers[(size_t) m].s : flipperplug::SliceSettings {};
}

std::vector<int> FlipperProcessor::selectedMarkers() const
{
    std::vector<int> marks { chopModel.markerOfSlice (selected) };
    for (int k : selection())
        marks.push_back (chopModel.markerOfSlice (k));
    return marks;
}

void FlipperProcessor::selectMarkers (const std::vector<int>& marks, int show)
{
    selectedSet.reset();
    for (size_t i = 1; i < marks.size(); ++i)
        if (const int k = chopModel.sliceOfMarker (marks[i]); k >= 0)
            selectedSet.set ((size_t) k);
    const int shown = marks.empty() ? -1 : chopModel.sliceOfMarker (marks.front());
    selected = shown >= 0 ? shown : juce::jlimit (0, std::max (1, sliceCount()) - 1, show >= 0 ? show : selected);
    selectedSet.set ((size_t) selected);
    anchor = selected;
    publishSelection();
}

// Skipping or keeping only flips a marker's flag (marker indices stay), so the selection can follow its parts: the
// selected slices that are still slices stay selected (at their new numbers), and the shown slice stays on its part.
// A shown slice that was skipped hands its index to the part that moved up into it (clamped to the slice count);
// with no slice shown before, a part that comes back is shown. In melody mode the keys slice (a parameter: a slice
// number) follows the same way, or the melody would move to another part, or past the last slice. In pads mode it
// stays: the chop is not part of a preset, so a skip must not mark the preset changed or send the host a gesture on
// a knob nobody touched (switching to melody on the screen picks the shown slice anyway).
void FlipperProcessor::setSkip (const std::vector<int>& marks, bool skip)
{
    tripper::History::Scope scope (history);  // the chop and the keys slice: one undo step
    const auto selectedBefore = selectedMarkers();
    const int keysBefore = keysSlice(), keysMarker = chopModel.markerOfSlice (keysBefore);
    editChop ([&] (flipperplug::Chop& c) {
        for (int m : marks)
            c.markers[(size_t) m].skip = skip;
    });
    const int back = skip || marks.empty() ? -1 : chopModel.sliceOfMarker (marks.front());
    selectMarkers (selectedBefore, back);
    const int keys = chopModel.sliceOfMarker (keysMarker);
    if (isKeysMode())
        setParam ("keys_pad", (float) (keys >= 0 ? keys : juce::jlimit (0, std::max (1, sliceCount()) - 1, keysBefore)) + 1.0f);
}

void FlipperProcessor::skipSlices (const std::vector<int>& slices)
{
    // by marker: skipping one slice renumbers the ones after it
    std::vector<int> marks;
    for (int k : slices)
        if (const int m = chopModel.markerOfSlice (k); m >= 0)
            marks.push_back (m);
    if (! marks.empty())
        setSkip (marks, true);
}

int FlipperProcessor::keepPart (int marker)
{
    // the whole part: markers added inside it while it was skipped become slice boundaries
    const auto run = chopModel.skippedRun (marker);
    if (run.empty())
        return -1;
    setSkip (run, false);
    return chopModel.sliceOfMarker (run.front());
}

const std::vector<float>& FlipperProcessor::brightness() const
{
    if (revision == brightnessRevision && ! brightnessKey.empty())
        return brightnessCache;
    brightnessRevision = revision;
    // a new tune or level leaves the frames alone: no need to listen again
    const auto s = sample();
    std::vector<int64_t> key { s != nullptr ? (int64_t) s->id : 0 };
    for (int k = 0, n = sliceCount(); k < n; ++k)
    {
        key.push_back (chopModel.sliceStart (k));
        key.push_back (chopModel.sliceEnd (k));
    }
    if (key != brightnessKey)
    {
        brightnessKey = std::move (key);
        brightnessCache = s != nullptr ? flipperplug::sliceBrightness (*s, chopModel) : std::vector<float>();
    }
    return brightnessCache;
}

float FlipperProcessor::sliceBrightness (int slice) const
{
    const auto& b = brightness();
    return slice >= 0 && slice < (int) b.size() ? b[(size_t) slice] : 0.5f;
}

float FlipperProcessor::slicePlace (int slice) const
{
    const auto& c = chopModel;
    if (slice < 0 || slice >= c.sliceCount() || c.rangeEnd <= c.rangeStart)
        return 0.5f;
    const double middle = 0.5 * (double) (c.sliceStart (slice) + c.sliceEnd (slice));
    return (float) juce::jlimit (0.0, 1.0, (middle - (double) c.rangeStart) / (double) (c.rangeEnd - c.rangeStart));
}

// --- lazy chop ---------------------------------------------------------------------------------------------

void FlipperProcessor::startLazyChop()
{
    if (sample() == nullptr || lazy.has_value())
        return;
    lazy.emplace (history);
    lazy->cuts.reserve (maxSlices);
    if (++lazySession == 0)
        ++lazySession;
    lazyActive = true;
    flipper::Event arm { 0, flipper::Event::Type::scanArm };
    arm.scanToken = lazySession;
    pushUi (arm);
    startTimerHz (120);  // cuts are stamped in the engine; only the edit and audition dispatch wait here
    sendChangeMessage();
}

void FlipperProcessor::stopLazyChop()
{
    if (! lazy.has_value())
        return;
    lazyActive = false;
    pushUi ({ 0, flipper::Event::Type::scanStop });
    finishLazyChop();
}

double FlipperProcessor::lazyPosition() const
{
    const auto s = sample();
    const auto src = sourceFrames.load();
    if (! lazy || ! lazy->started || s == nullptr || src <= 0)
        return (double) chopModel.rangeStart;
    return juce::jlimit ((double) chopModel.rangeStart, (double) chopModel.rangeEnd,
                         engine.scanPosition() * (double) s->audio.frames() / (double) src);
}

void FlipperProcessor::timerCallback()
{
    if (lazy)
        drainLazyKeys();
    else
        stopTimer();
}

void FlipperProcessor::seekLazy (int64_t from, int64_t until)
{
    const auto frames = chopModel.frames;
    const auto src = sourceFrames.load();
    if (frames <= 0 || src <= 0)
        return;
    const auto at = [frames, src] (int64_t frame) { return std::llround ((double) frame * (double) src / (double) frames); };
    flipper::Event event { 0, flipper::Event::Type::scanSeek };
    event.scanFrom = at (from);
    event.scanUntil = until < 0 ? -1 : at (until);
    event.scanToken = ++lazy->pass;
    pushUi (event);
}

void FlipperProcessor::drainLazyKeys (bool stopping)
{
    const auto src = sourceFrames.load();
    const auto toSample = [this, src] (int64_t frame) {
        return src > 0 && frame >= 0 ? std::llround ((double) frame * (double) chopModel.frames / (double) src) : -1LL;
    };
    bool changed = false;
    flipper::Engine::ScanKey key;
    while (engine.readScanKey (key))
    {
        auto& c = chopModel;
        if (key.session != lazySession)
            continue;
        if (! lazy->started)
        {
            if (key.pad != 0)
                continue;
            lazy->started = true;
            c.method = flipperplug::ChopMethod::tap;
            c.replaceUnlocked ({ c.rangeStart });
            lazy->classicAssigned = c.slicesThrough (c.rangeStart);
            changed = true;
            continue;
        }
        const bool classic = lazyMode == LazyMode::classic;
        const int next = std::min (lazy->classicAssigned, c.sliceCount());
        const auto latest = classic ? (next > 0 ? c.sliceStart (next - 1) : c.rangeStart)
                                    : (lazy->cuts.empty() ? c.rangeStart : lazy->cuts.back());
        auto pos = key.pass == lazy->pass ? toSample (key.frame) : -1;
        if (! classic)
        {
            if (key.pad == 2 && ! lazy->cuts.empty())
            {
                const int marker = c.markerNear (latest, 0);
                if (marker >= 0 && ! c.markers[(size_t) marker].locked)
                {
                    c.remove (marker);
                    lazy->cuts.pop_back();
                    changed = true;
                    if (! stopping)
                        seekLazy (lazy->cuts.empty() ? c.rangeStart : lazy->cuts.back());
                }
            }
            if (key.pad == 1 && ! stopping)
                seekLazy (latest);
            if (key.pad != 0)
                continue;
        }
        else
        {
            if (key.pad < next)
            {
                // A finished slice is an audition. Only the open tail can take a new cut.
                if (! stopping)
                    seekLazy (c.sliceStart (key.pad), key.pad + 1 < next ? c.sliceEnd (key.pad) : -1);
                continue;
            }
            if (key.pad != next)
                continue;
        }
        if (pos < 0 || (classic && pos <= latest))
            continue;
        if (getSnap())
            pos = tapToHit (pos);
        if (classic && next < c.sliceCount() && pos >= c.sliceStart (next))
        {
            // An existing protected boundary takes its chronological pad. Advancing it still takes a deliberate key press.
            lazy->classicAssigned = next + 1;
            changed = true;
            continue;
        }
        if (c.sliceCount() >= c.sliceLimit)
            continue;
        if (pos <= latest || pos >= c.rangeEnd || c.skippedAt (pos)
            || c.markerNear (pos, (int64_t) (0.01 * c.sampleRate)) >= 0)
            continue;
        if (c.add (pos) >= 0)
        {
            if (classic)
                lazy->classicAssigned = next + 1;
            else
                lazy->cuts.push_back (pos);
            changed = true;
        }
    }
    if (changed)
    {
        publishChop();
        sendChangeMessage();
    }
}

int FlipperProcessor::lazyNextSlice() const
{
    if (! lazy || ! lazy->started || lazyMode == LazyMode::oneKey)
        return 0;
    const int next = std::min (lazy->classicAssigned, chopModel.sliceCount());
    return next >= sliceCapacity() ? -1 : next;
}

bool FlipperProcessor::lazyPadEnabled (int pad) const
{
    if (! lazy || pad < 0 || pad >= maxSlices)
        return false;
    if (! lazy->started)
        return pad == 0;
    if (lazyMode == LazyMode::oneKey)
        return pad <= 2;
    return pad < std::min (lazy->classicAssigned, chopModel.sliceCount()) || pad == lazyNextSlice();
}

int FlipperProcessor::lazyPadOfNote (int note) const
{
    return note - getBaseNote();
}

int FlipperProcessor::lazyNoteOfPad (int pad) const
{
    return getBaseNote() + pad;
}

void FlipperProcessor::setLazyMode (LazyMode mode)
{
    if (lazy || lazyMode == mode)
        return;
    lazyMode = mode;
    flipperplug::UserSettings::setInt ("lazyMode", (int) mode);
    sendChangeMessage();
}

void FlipperProcessor::finishLazyChop()
{
    drainLazyKeys (true);
    const bool started = lazy->started;
    stopTimer();
    lazy.reset();  // the undo step closes
    if (started)
    {
        selectedSet.reset();
        selected = anchor = 0;
        publishChop();
    }
    sendChangeMessage();
}

// --- state -------------------------------------------------------------------------------------------------

juce::ValueTree FlipperProcessor::stateTree() const
{
    auto state = const_cast<juce::AudioProcessorValueTreeState&> (apvts).copyState();
    const auto s = sample();
    {
        std::lock_guard lk (chopTextMutex);
        state.setProperty ("chop", chopText, nullptr);
    }
    state.setProperty ("sampleName", s != nullptr ? s->name : juce::String(), nullptr);
    state.setProperty ("samplePath", s != nullptr ? s->path : juce::String(), nullptr);
    state.setProperty ("version", FLIPPER_VERSION, nullptr);
    // Persist Drum Mute/Solo masks per project (defaults to 0 on older projects; kit presets still open unmuted)
    uint16_t muteMask = 0, soloMask = 0;
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        if (kit.isMuted (c))
            muteMask |= (uint16_t) (1u << c);
        if (kit.isSolo (c))
            soloMask |= (uint16_t) (1u << c);
    }
    state.setProperty ("cellMute", (int) muteMask, nullptr);
    state.setProperty ("cellSolo", (int) soloMask, nullptr);
    // the record's needle and cue, as fractions of the sample (the engine's rate may differ when it opens)
    if (const auto frames = (double) sourceFrames.load(); frames > 0.0)
    {
        const auto st = engine.recordStatus();
        state.setProperty ("recNeedle", juce::jlimit (0.0, 1.0, st.needle / frames), nullptr);
        state.setProperty ("recCue", juce::jlimit (0.0, 1.0, st.cue / frames), nullptr);
        state.setProperty ("recCueWaits", ! std::isfinite (st.cueBeat), nullptr);
        state.setProperty ("recCueBeat", std::isfinite (st.cueBeat) ? st.cueBeat : 0.0, nullptr);
    }
    return state;
}

void FlipperProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = stateTree();
    // the flip this is (its name on screen and whether it was changed since it was saved)
    state.setProperty ("flipFile", flipFile.getFullPathName(), nullptr);
    state.setProperty ("flipChanged", flipFile != juce::File() && isFlipChanged(), nullptr);
    const auto k = kitBlock();
    // Older states can legitimately omit the entire kit. A current populated one cannot.
    if (kitHasSample())
        state.setProperty ("kitBytes", (juce::int64) k.getSize(), nullptr);
    const auto xml = state.createXml();
    const auto text = xml != nullptr ? xml->toString() : juce::String();
    const auto s = originalSample();  // (0.7.1: the stored sample; its channels picked are the state's "channels")

    juce::MemoryOutputStream out (destData, false);
    out.write (stateMagic, 4);
    out.writeInt (stateVersion);
    const auto utf8 = text.toUTF8();
    const auto bytes = (int) utf8.sizeInBytes() - 1;
    out.writeInt (bytes);
    out.write (utf8.getAddress(), (size_t) bytes);
    out.writeInt64 (s != nullptr ? (juce::int64) s->flac.getSize() : 0);
    if (s != nullptr)
        out.write (s->flac.getData(), s->flac.getSize());
    // (drum) the kit's samples after it (an older flipper stops reading at the sample)
    out.write (k.getData(), k.getSize());
}

// (drum) the kit's samples: "KIT1", the cells, then for each its name and its FLAC (0 bytes: empty)
juce::MemoryBlock FlipperProcessor::kitBlock() const
{
    juce::MemoryBlock block;
    juce::MemoryOutputStream out (block, false);
    out.write ("KIT1", 4);
    out.writeInt (flipperplug::DrumKit::numCells);
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        const auto s = kit.sample (c);
        const auto name = s != nullptr ? s->name.toUTF8() : juce::String().toUTF8();
        const int bytes = (int) name.sizeInBytes() - 1;
        out.writeInt (bytes);
        out.write (name.getAddress(), (size_t) bytes);
        out.writeInt64 (s != nullptr ? (juce::int64) s->flac.getSize() : 0);
        if (s != nullptr)
            out.write (s->flac.getData(), s->flac.getSize());
    }
    // (0.6.4) each cell's start and end
    out.write ("TRIM", 4);
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        out.writeInt64 (trimStart[(size_t) c].load());
        out.writeInt64 (trimEnd[(size_t) c].load());
    }
    out.write ("NORM", 4);  // (0.6.4) normalize's gain per cell
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        out.writeFloat (cellNorm[(size_t) c].load());
    out.write ("CFX1", 4);  // (0.6.4) the inserts' and the returns' own settings, as text
    for (int c = 0; c <= flipperplug::DrumKit::numCells; ++c)
        out.writeString (fxText (c < flipperplug::DrumKit::numCells ? cellFxDetail[(size_t) c] : kitReturnDetail));
    out.write ("REV1", 4);  // (Flipper 2.0) per-cell reverse bitmask
    out.writeShort ((short) cellReverseBits.load (std::memory_order_relaxed));
    out.write ("E161", 4);  // (0.8.0) per-cell e16 engine bitmask
    out.writeShort ((short) cellE16Bits.load (std::memory_order_relaxed));
    out.flush();
    return block;
}

juce::File FlipperProcessor::kitFolder() const { return flipFolder().getParentDirectory().getChildFile ("kits"); }

juce::String FlipperProcessor::saveKit (const juce::File& file) const
{
    if (! kitHasSample())
        return "the kit is empty";
    flipperplug::FlipFile f;
    juce::XmlElement info ("FKIT");
    info.setAttribute ("name", flipperplug::unicode::nfc (file.getFileNameWithoutExtension()));
    info.setAttribute ("madeBy", juce::String ("flipper ") + FLIPPER_VERSION);
    info.setAttribute ("hasCells", true);
    f.setText ("INFO", info.toString());
    f.set ("KIT ", kitBlock(), flipperplug::FlipFile::needed);
    juce::XmlElement cells ("CELLS");  // every cell's settings (volume, pan, pitch, engine, fades, choke, output)
    for (auto* q : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (q); r != nullptr && r->getParameterID().startsWith ("cell"))
        {
            auto* e = cells.createNewChildElement ("PARAM");
            e->setAttribute ("id", r->getParameterID());
            e->setAttribute ("value", (double) r->convertFrom0to1 (r->getValue()));
        }
    f.setText ("CELS", cells.toString());
    if (! file.getParentDirectory().createDirectory() || ! f.write (file))
        return "the kit could not be saved";
    return {};
}

juce::String FlipperProcessor::openKit (const juce::File& file)
{
    juce::String err;
    const auto f = flipperplug::FlipFile::read (file, { "INFO", "KIT ", "CELS" }, err);
    if (! f)
        return err.isNotEmpty() ? err : juce::String ("the kit could not be opened");
    const auto* k = f->find ("KIT ");
    if (k == nullptr)
        return "the kit could not be opened";
    const auto cells = juce::parseXML (f->text ("CELS"));
    const auto info = juce::parseXML (f->text ("INFO"));
    if ((f->find ("CELS") != nullptr || (info && info->getBoolAttribute ("hasCells")))
        && (cells == nullptr || ! cells->hasTagName ("CELLS") || ! hasParameterData (*cells, "cell")))
        return "the kit could not be opened";
    const auto read = readKit (k->data.getData(), k->data.getSize());
    if (read.damaged || std::none_of (read.samples.begin(), read.samples.end(), [] (const auto& s) { return s != nullptr; }))
        return "the kit could not be opened";  // (0.7.0 outside review: damaged, the kit on the screen as it was)
    tripper::History::Scope one (history);  // one undo step (0.7.0 sweep: the samples too, kept for it)
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        keepCellSample (c);
    installKit (read);
    if (sample() == nullptr && kitHasSample())
        setDrumView (true);
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        if (const auto now = kit.sample (c))
            keptSamples[now->id] = now;
    // (0.7.0 sweep) the cells' settings at their defaults first: a kit from before the inserts and sends lists none
    for (auto* q : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (q); r != nullptr && r->getParameterID().startsWith ("cell"))
        {
            r->beginChangeGesture();
            r->setValueNotifyingHost (r->getDefaultValue());
            r->endChangeGesture();
        }
    if (cells != nullptr)
        for (auto* e : cells->getChildWithTagNameIterator ("PARAM"))
            if (const auto id = e->getStringAttribute ("id"); id.startsWith ("cell"))
                if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (id)))
                {
                    r->beginChangeGesture();
                    // (0.7.0 outside review) a value that is not a number: the default (a NaN stayed in the knob
                    // and the host); out of range: the range's end
                    const double v = e->getDoubleAttribute ("value");
                    const auto& range = r->getNormalisableRange();
                    r->setValueNotifyingHost (std::isfinite (v) ? r->convertTo0to1 ((float) juce::jlimit ((double) range.start, (double) range.end, v))
                                                                : r->getDefaultValue());
                    r->endChangeGesture();
                }
    pruneKept();
    sendChangeMessage();
    return kitHasSample() ? juce::String() : juce::String ("the kit could not be opened");
}

void FlipperProcessor::newKit()
{
    // (0.7.0 outside review) an undo step as any other (the cells' samples kept for it): the hand-made step with a
    // serial took its kit away once undone (undo, redo, undo: the kit gone) and an empty kit made one more
    tripper::History::Scope one (history);
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        keepCellSample (c);
    restoreKit (nullptr, 0);  // every cell empty
    for (auto* q : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (q); r != nullptr && r->getParameterID().startsWith ("cell"))
        {
            const float def = r->getDefaultValue();
            if (std::abs (r->getValue() - def) > 1.0e-6f)
            {
                r->beginChangeGesture();
                r->setValueNotifyingHost (def);
                r->endChangeGesture();
            }
        }
    pruneKept();
    sendChangeMessage();
}

// a kit block read (none: every cell empty). Damaged: what could be read is kept (a project opens with the cells before
// the damage); broken: its layout lost, nothing after that point read (0.7.0 outside review: read whole before any
// cell changes, so a .flipkit or a .flip whose kit is damaged leaves the kit on the screen as it was)
FlipperProcessor::KitRead FlipperProcessor::readKit (const void* data, size_t size)
{
    KitRead k;
    juce::MemoryInputStream in (data, size, false);
    char magic[4] {};
    const bool ok = size >= 8 && in.read (magic, 4) == 4 && std::memcmp (magic, "KIT1", 4) == 0;
    const int count = ok ? in.readInt() : 0;
    k.damaged = k.broken = (size > 0 && ! ok) || count < 0 || count > flipperplug::DrumKit::numCells;
    for (int c = 0; c < count && c < flipperplug::DrumKit::numCells && ! k.broken; ++c)
    {
        const int bytes = in.getNumBytesRemaining() >= 4 ? in.readInt() : -1;
        if (bytes < 0 || bytes > in.getNumBytesRemaining())
        {
            k.damaged = k.broken = true;
            break;
        }
        juce::MemoryBlock name;
        if (bytes < 4096)
            in.readIntoMemoryBlock (name, bytes);
        else
            in.skipNextBytes (bytes);  // (0.7.0 sweep) a name that long is left out, the cell's sample still read
        const auto flacBytes = in.getNumBytesRemaining() >= 8 ? in.readInt64() : (juce::int64) -1;
        if (flacBytes < 0 || flacBytes > in.getNumBytesRemaining())
        {
            k.damaged = k.broken = true;
            break;
        }
        if (flacBytes > 0)
        {
            juce::MemoryBlock flac;
            in.readIntoMemoryBlock (flac, (juce::pointer_sized_int) flacBytes);
            k.samples[(size_t) c] = flipperplug::loadFlac (flac, juce::String::fromUTF8 ((const char*) name.getData(), (int) name.getSize()), {}).sample;
            k.damaged = k.damaged || k.samples[(size_t) c] == nullptr;  // (that cell alone empty)
        }
    }
    if (k.broken)
        return k;
    // An older block can end between fields. A partial field or a repeated/out-of-order
    // tag is damage; reading it as a new default would silently erase pad settings.
    const auto tag = [&] (const char* id, int bytes) {
        if (in.getNumBytesRemaining() < 4
            || std::memcmp ((const char*) data + (size_t) in.getPosition(), id, 4) != 0)
            return false;
        if (in.getNumBytesRemaining() < 4 + bytes)
        {
            k.damaged = k.broken = true;
            return false;
        }
        in.skipNextBytes (4);
        return true;
    };
    if (tag ("TRIM", 16 * flipperplug::DrumKit::numCells))
    {
        k.trims = true;
        for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        {
            const auto a = in.readInt64(), b = in.readInt64();
            const int64_t n = k.samples[(size_t) c] != nullptr ? k.samples[(size_t) c]->audio.frames() : 0;
            k.starts[(size_t) c] = juce::jlimit<int64_t> (0, n, a);
            k.ends[(size_t) c] = b < 0 || b > n ? -1 : b;
        }
    }
    if (tag ("NORM", 4 * flipperplug::DrumKit::numCells))
        for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        {
            const float v = in.readFloat();
            k.norms[(size_t) c] = std::isfinite (v) ? juce::jlimit (-24.0f, 24.0f, v) : 0.0f;
        }
    if (tag ("CFX1", flipperplug::DrumKit::numCells + 1))
        for (int c = 0; c <= flipperplug::DrumKit::numCells; ++c)
        {
            const auto* first = (const char*) data + (size_t) in.getPosition();
            const auto* last = (const char*) std::memchr (first, 0, std::min<size_t> ((size_t) in.getNumBytesRemaining(), 65536));
            if (last == nullptr || ! juce::CharPointer_UTF8::isValidString (first, (int) (last - first)))
            {
                k.damaged = k.broken = true;
                return k;
            }
            fxFromText (c < flipperplug::DrumKit::numCells ? k.fx[(size_t) c] : k.returns, in.readString());
        }
    if (tag ("REV1", 2))
        k.reverseBits = (uint16_t) in.readShort();
    if (tag ("E161", 2))
        k.e16Bits = (uint16_t) in.readShort();
    if (! in.isExhausted())
        k.damaged = k.broken = true;
    return k;
}

// a kit read put in (message thread)
void FlipperProcessor::installKit (const KitRead& k)
{
    for (auto& e : cellEdits)
        ++e;  // (a file still loading for a cell: the kit put in wins)
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        kit.load (c, k.samples[(size_t) c]);
        kit.setMuted (c, false);
        kit.setSolo (c, false);
        resetTrim (c);
        if (k.trims)
        {
            trimStart[(size_t) c] = k.starts[(size_t) c];
            trimEnd[(size_t) c] = k.ends[(size_t) c];
        }
        cellNorm[(size_t) c] = k.norms[(size_t) c];
    }
    cellReverseBits.store (k.reverseBits, std::memory_order_relaxed);
    apvts.state.setProperty ("cellReverse", (int) k.reverseBits, nullptr);
    cellE16Bits.store (k.e16Bits, std::memory_order_relaxed);
    apvts.state.setProperty ("cellE16", (int) k.e16Bits, nullptr);
    cellFxDetail = k.fx;
    kitReturnDetail = k.returns;
    publishKitFx();
}

// the kit from such a block, as far as it reads (none, a damaged one: those cells empty); message thread
void FlipperProcessor::restoreKit (const void* data, size_t size) { installKit (readKit (data, size)); }

// (0.7.0 sweep) a path as the Mac's listings give it (composed): a Finder drop or the open panel give the name as
// stored (often decomposed). APFS sees one file either way; NTFS does not, so Windows keeps the path as it came
static juce::File composedFile (const juce::String& path)
{
   #if JUCE_MAC
    return juce::File (flipperplug::unicode::nfc (path));
   #else
    return juce::File (path);
   #endif
}

void FlipperProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;
    juce::MemoryInputStream in (data, (size_t) sizeInBytes, false);
    std::unique_ptr<juce::XmlElement> xml;
    juce::MemoryBlock flac;
    const void* kitData = nullptr;
    size_t kitSize = 0;
    const auto fail = [this] (const juce::String& why = "the flip is damaged") {
        error = why;
        sendChangeMessage();
    };
    if (sizeInBytes >= 4 && std::memcmp (data, stateMagic, 4) == 0)
    {
        if (sizeInBytes < 20)
            return fail();
        in.skipNextBytes (4);
        const int version = in.readInt();
        const int xmlBytes = in.readInt();
        if (version != stateVersion || xmlBytes <= 0 || xmlBytes > in.getNumBytesRemaining() - 8 || xmlBytes > 16 * 1024 * 1024)
            return fail();
        const auto* text = (const char*) data + in.getPosition();
        if (std::memchr (text, 0, (size_t) xmlBytes) != nullptr || ! juce::CharPointer_UTF8::isValidString (text, xmlBytes))
            return fail();
        xml = juce::parseXML (juce::String::fromUTF8 (text, xmlBytes));
        // A partial parameter tree must not replace a live instrument, even if the audio is intact.
        if (! xml || ! xml->hasTagName (apvts.state.getType()) || ! hasParameterData (*xml, {}))
            return fail();
        in.skipNextBytes (xmlBytes);
        const auto flacBytes = in.readInt64();
        if (flacBytes < 0 || flacBytes > in.getNumBytesRemaining())
            return fail();
        if (flacBytes > 0)
            in.readIntoMemoryBlock (flac, (juce::pointer_sized_int) flacBytes);
        kitSize = (size_t) in.getNumBytesRemaining();
        if (kitSize > 0)
            kitData = (const char*) data + in.getPosition();
    }
    else
    {
        xml = getXmlFromBinary (data, sizeInBytes);  // a plain parameter state (no sample)
        if (! xml || ! xml->hasTagName (apvts.state.getType()))
            return;
    }
    const uint16_t muteMask = (uint16_t) juce::jlimit (0, 65535, xml->getIntAttribute ("cellMute", 0));
    const uint16_t soloMask = (uint16_t) juce::jlimit (0, 65535, xml->getIntAttribute ("cellSolo", 0));
    flipperplug::LoadResult decoded;
    if (! flac.isEmpty())
    {
        decoded = flipperplug::loadFlac (flac, xml->getStringAttribute ("sampleName"), xml->getStringAttribute ("samplePath"));
        if (decoded.sample == nullptr)
            return fail (decoded.error.isEmpty() ? juce::String ("the stored sample is damaged") : decoded.error);
    }
    else if (xml->getStringAttribute ("sampleName").isNotEmpty())
        return fail ("the stored sample is damaged");
    auto loadedKit = readKit (kitData, kitSize);
    if (xml->hasAttribute ("kitBytes") && xml->getStringAttribute ("kitBytes").getLargeIntValue() != (juce::int64) kitSize)
        loadedKit.damaged = true;
    // Keep the historic rescue of the sampler and any readable cells in a fresh instance.
    // Never replace an existing session with a partial reconstruction.
    if (loadedKit.damaged && (sample() != nullptr || kitHasSample()))
        return fail ("the kit could not be opened");
    if (! restoreState (juce::ValueTree::fromXml (*xml), decoded, false))
        return fail ("the file is too large for memory");
    installKit (loadedKit);
    if (loadedKit.damaged)
        fail ("the kit could not be opened");
    // Restore project-level Drum Mute/Solo AFTER installKit() (which resets fresh kit presets to unmuted/unsoloed)
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        kit.setMuted (c, (muteMask & (1u << c)) != 0);
        kit.setSolo (c, (soloMask & (1u << c)) != 0);
    }
    pruneKept();  // (round 2: the history starts afresh)
    // (0.7.0 sweep) the flip's mark with this kit in it (restoreState took it with the cells as they were before)
    const bool changed = flipMark.changed;
    flipMark = markNow();
    flipMark.changed = changed;
}

bool FlipperProcessor::restoreState (juce::ValueTree tree, const flipperplug::LoadResult& decoded, bool fromFlip)
{
    // Decode, project channels and resample before ending a gesture or replacing any state.
    const auto s = decoded.sample;
    const auto mode = (flipperplug::Channels) juce::jlimit (0, flipperplug::numChannelModes - 1, (int) tree.getProperty ("channels", 0));
    std::shared_ptr<const flipperplug::SampleData> projected;
    std::shared_ptr<const flipper::Source> src;
    try
    {
        const auto rate = engineRate.load();
        if (s != nullptr)
        {
            projected = flipperplug::heardAs (*s, mode);
            if (rate > 0.0)
                src = flipperplug::makeSource (projected != nullptr ? *projected : *s, rate);
        }
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    closeMidiGestures();
    const auto chopState = tree.getProperty ("chop").toString();
    const auto flipPath = tree.getProperty ("flipFile").toString();
    const bool flipChanged = (bool) tree.getProperty ("flipChanged", false);
    // a project from before MIDI learn (or a flip) keeps the map in use: a new flipper's is the default map
    const auto midiText = fromFlip || ! tree.hasProperty ("midiMap") ? midiModel.toString() : tree.getProperty ("midiMap").toString();
    for (auto id : { "sampleName", "samplePath", "version", "legacyKitRoute", "chop", "selectedPad", "flipFile", "flipChanged", "cellMute", "cellSolo", "kitBytes" })
        tree.removeProperty (id, nullptr);
    if (fromFlip)
    {
        // this plugin's own settings and its bypass stay as they are (copyState: the parameters' latest values)
        const auto now = apvts.copyState();
        for (auto id : instanceProps)
        {
            if (now.hasProperty (id))
                tree.setProperty (id, now.getProperty (id), nullptr);
            else
                tree.removeProperty (id, nullptr);
        }
        const auto bypass = now.getChildWithProperty ("id", "bypass");
        if (auto old = tree.getChildWithProperty ("id", "bypass"); old.isValid())
            tree.removeChild (old, nullptr);
        if (bypass.isValid())
            tree.appendChild (bypass.createCopy(), nullptr);
        // the record's parameters are this track's too (0.5.0 step 6): as they are now
        for (int i = tree.getNumChildren(); --i >= 0;)
            if (isRecordParam (tree.getChild (i).getProperty ("id").toString()))
                tree.removeChild (i, nullptr);
        for (int i = 0; i < now.getNumChildren(); ++i)
            if (const auto c = now.getChild (i); c.hasType ("PARAM") && isRecordParam (c.getProperty ("id").toString()))
                tree.appendChild (c.createCopy(), nullptr);
    }
    // Migrate any dev-build state where fx_echo_mode was saved as 3 (chip) -> fx_echo_mode=0 + fx_echo_chip=1
    if (auto em = tree.getChildWithProperty ("id", "fx_echo_mode"); em.isValid() && (double) em.getProperty ("value", 0.0) >= 2.5)
    {
        em.setProperty ("value", 0.0f, nullptr);
        if (auto ec = tree.getChildWithProperty ("id", "fx_echo_chip"); ec.isValid())
            ec.setProperty ("value", 1.0f, nullptr);
        else
        {
            juce::ValueTree param ("PARAM");
            param.setProperty ("id", "fx_echo_chip", nullptr);
            param.setProperty ("value", 1.0f, nullptr);
            tree.appendChild (param, nullptr);
        }
    }
    // (0.6.4) a project or flip from before the digital echo's switch: ping-pong, as it always played (a new flip has
    // the switch in its tree: off)
    if (! tree.getChildWithProperty ("id", "fx_echo_pingpong").isValid())
    {
        juce::ValueTree param ("PARAM");
        param.setProperty ("id", "fx_echo_pingpong", nullptr);
        param.setProperty ("value", 1.0f, nullptr);
        tree.appendChild (param, nullptr);
    }
    // (0.6.1) a project from before the limiter: its master output level (no longer on the tile) goes into the volume
    const bool beforeLimiter = ! fromFlip && ! tree.getChildWithProperty ("id", "limit_mode").isValid();
    // (0.7.1) a state from before the keys' layout played white keys: kept (the default is every key now)
    if (! tree.getChildWithProperty ("id", "keys_layout").isValid())
    {
        juce::ValueTree param ("PARAM");
        param.setProperty ("id", "keys_layout", nullptr);
        param.setProperty ("value", 0.0f, nullptr);
        tree.appendChild (param, nullptr);
    }
    // a parameter the state does not have (a project or flip from before it, as the effect rack's before 0.5.0) is
    // set to its default: replaceState alone would leave it as it is now
    for (auto* p : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && ! tree.getChildWithProperty ("id", r->getParameterID()).isValid())
        {
            juce::ValueTree param ("PARAM");
            param.setProperty ("id", r->getParameterID(), nullptr);
            param.setProperty ("value", r->convertFrom0to1 (r->getDefaultValue()), nullptr);
            tree.appendChild (param, nullptr);
        }
    {
        std::lock_guard lk (loaderMutex);
        loadPending = false;
        printRequest.reset();
        ++generation;  // a load still running belongs to the old state
    }
    loading = false;
    apvts.replaceState (tree);
    extendedChop = (bool) apvts.state.getProperty ("extendedChop", false);
    // (0.7.1) a project or flip from before: its digital and grain echoes as it played them (the tone on the feedback)
    echoToneNew = (bool) apvts.state.getProperty ("echoTone071", false);
    apvts.state.setProperty ("echoTone071", echoToneNew.load(), nullptr);
    kit.setEchoToneFirst (echoToneNew.load());
    // (0.7.1) a project from before "inserted as multi-output": on when a cell plays on outputs 2 - 16 (it sounded
    // that way), else off
    if (! apvts.state.hasProperty ("multiOut"))
    {
        bool any = false;
        for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
            if (const auto* v = apvts.getRawParameterValue (cellParamId (c, "output")); v != nullptr && v->load() > 0.5f)
                any = true;
        apvts.state.setProperty ("multiOut", any, nullptr);
    }
    multiOutNow.store ((bool) apvts.state.getProperty ("multiOut", false), std::memory_order_relaxed);
    // (0.7.1) high-quality time stretch: on unless the project says off (a project from before it: on)
    hqStretchNow.store ((bool) apvts.state.getProperty ("hqStretch", true), std::memory_order_relaxed);
    engine.setUseRubberBand (hqStretchNow.load());
    // (0.7.0 sweep) a switch the host left between steps (0.365: off) keeps that value through replaceState, which sees
    // "off" already: snapped to exactly 0 or 1, so the host reads back what the state holds
    for (auto* p : getParameters())
        if (auto* b = dynamic_cast<juce::AudioParameterBool*> (p); b != nullptr && p->getValue() != (b->get() ? 1.0f : 0.0f))
            b->setValueNotifyingHost (b->get() ? 1.0f : 0.0f);
    // (0.7.0 round 3) a value that is not a number ("nan" in a project's text) takes the parameter's default (it stayed
    // NaN: the volume muted output 1 for good, and the host read NaN back)
    for (auto* p : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && ! std::isfinite (r->getValue()))
            r->setValueNotifyingHost (r->getDefaultValue());
    for (auto* p : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (const auto* raw = apvts.getRawParameterValue (r->getParameterID()); raw != nullptr && ! std::isfinite (raw->load()))
                r->setValueNotifyingHost (r->getDefaultValue());
    // (the old switches count as moved, as in a new plugin given these values: a state from before 0.5.1 has scratch or
    // keys alone and they set play mode; one saved since agrees with it and nothing moves)
    legacySeen = 0;
    playModeMirrored = juce::jlimit (0, numPlayModes - 1, (int) std::lround (rawPlayMode->load()));
    // (0.6.1) the master's output level left its tile: a level a project from before set goes into the volume, so nothing
    // sounds louder than the screen says
    if (auto* out = apvts.getParameter ("fx_all_output"), * vol = apvts.getParameter ("volume"); beforeLimiter && out != nullptr && vol != nullptr)
        if (const float db = out->convertFrom0to1 (out->getValue()); std::abs (db) > 0.05f)
        {
            const float v = vol->convertFrom0to1 (vol->getValue());
            vol->setValueNotifyingHost (vol->convertTo0to1 (juce::jlimit (-60.0f, 12.0f, v <= -59.95f ? v : v + db)));
            out->setValueNotifyingHost (out->convertTo0to1 (0.0f));
        }
    // (0.6.1) the record as a project opens: ▶ turns it at once now, so
    //  - a project from before 0.6.1 with "with DAW" on (the default then) and ▶ on, which turned only while the DAW
    //    played: it follows the song (the DAW's start presses ▶), ▶ off until then
    //  - following the song, ▶ is the DAW's to press: off until the DAW starts (a project saved while it played)
    //  - the hold is a press: never held as a project opens
    if (! fromFlip)
    {
        auto set = [this] (const char* id, float v) {
            if (auto* q = apvts.getParameter (id))
                q->setValueNotifyingHost (q->convertTo0to1 (v));
        };
        auto on = [this] (const char* id) { return apvts.getRawParameterValue (id)->load() >= 0.5f; };
        if (beforeLimiter && (bool) apvts.state.getProperty ("recWithDaw", true) && on ("rec_play") && ! on ("rec_cue") && ! isStandalone())
            set ("rec_cue", 1.0f);
        if (on ("rec_cue") && ! isStandalone())
            set ("rec_play", 0.0f);
        set ("rec_hold", 0.0f);
        set ("strip_repeat", 0.0f);  // (0.6.3: the strips are presses too; their steps and places stay)
        set ("strip_filter", 0.0f);
    }
    restoreFxPads();
    listenFxNote (false);
    ++keyPickSerial;  // the key set by hand is the state's (a project or flip from before 0.5.0: none)
    standaloneBpm = juce::jlimit (20.0, 300.0, (double) apvts.state.getProperty ("standaloneBpm", 120.0));
    // before 0.2.6 the base note was melody mode's root too; (0.6.1) slice 1 is always C3 now (MIDI's zones)
    keysRoot = juce::jlimit (0, 127, (int) apvts.state.getProperty ("keysRoot", (int) apvts.state.getProperty ("baseNote", defaultBaseNote)));
    apvts.state.removeProperty ("keysOctave", nullptr);  // the screen keys' octave (0.2.5); the keyboard scrolls now
    velocityNow.store ((int) getVelocityCurve());
    engine.setVelocityCurve ((flipper::VelocityCurve) velocityNow.load());
    snapOn = getSnap();
    learn (MidiTarget::none);
    setMidiMap (flipperplug::midi::Map::fromString (midiText));

    error = decoded.error;
    channelsNow = mode;
    install (s, src, false, false, projected);
    restoreChop (chopState);
    if (s != nullptr && chopModel.markers.empty() && chopState.isEmpty())
        chopAtHits (0.5);  // a project from before markers (0.1): the sample comes back, chopped afresh
    selectedSet.reset();
    selected = anchor = 0;
    publishChop();
    restoreRecord (tree, fromFlip);  // (after the sample: the needle is the new sample's)
    history.clear();
    ab.reset();
    invalidateXyFxHold();
    fxPresetName = {};
    fxPresetHash = 0;
    if (! fromFlip)
    {
        // a project: the flip it was, changed or not as it was then
        flipFile = flipPath.isNotEmpty() && juce::File::isAbsolutePath (flipPath) ? composedFile (flipPath) : juce::File();
        flipMark = markNow();
        flipMark.changed = flipFile != juce::File() && flipChanged;
    }
    sendChangeMessage();
    return true;
}

// --- flips -------------------------------------------------------------------------------------------------

juce::File FlipperProcessor::flipFolder() const
{
    if (flipFolderOverride != juce::File())
        return flipFolderOverride;
    return flipperplug::folder::sub ("flips");  // (after 0.7.3, 레네: the flipper folder, settings → files)
}

std::vector<juce::File> FlipperProcessor::flips() const
{
    auto found = flipFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + flipperplug::FlipFile::extension);
    std::vector<juce::File> list (found.begin(), found.end());
    std::sort (list.begin(), list.end(), [] (const juce::File& a, const juce::File& b) {
        return flipperplug::unicode::nfc (a.getFileNameWithoutExtension()).compareNatural (flipperplug::unicode::nfc (b.getFileNameWithoutExtension())) < 0;
    });
    return list;
}

juce::File FlipperProcessor::otherFlipNamed (const juce::String& name, const juce::File& except) const
{
    for (auto& f : flips())
        if (flipperplug::unicode::sameName (f.getFileNameWithoutExtension(), name) && ! flipperplug::unicode::sameName (f.getFullPathName(), except.getFullPathName()))
            return f;
    return {};
}

juce::String FlipperProcessor::flipName (const juce::String& typed)
{
    return flipperplug::unicode::cutAt (flipperplug::unicode::legalFileName (typed), 100).trim();  // (0.6.4) any language; Windows' rules too; (0.7.0 sweep) never inside an emoji or a flag
}

FlipperProcessor::FlipMark FlipperProcessor::markNow() const
{
    FlipMark m;
    for (auto* p : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p);
            r != nullptr && r->getParameterID() != "bypass" && ! isRecordParam (r->getParameterID()))
            m.params[r->getParameterID()] = r->getValue();
    {
        std::lock_guard lk (chopTextMutex);
        m.chop = chopText;
    }
    const auto s = originalSample();  // (0.7.1: the stored one; the channels heard on their own)
    m.sample = s;
    m.channels = (int) channelsNow;
    m.hadSample = s != nullptr;
    m.padsPerPage = getPadsPerPage();
    m.velocity = (int) getVelocityCurve();
    m.chaos = getChaos();
    m.keyPick = getKeyPick();
    m.cellReverse = cellReverseBits.load (std::memory_order_relaxed);
    m.cellE16 = cellE16Bits.load (std::memory_order_relaxed);
    m.fx = fxText (kitReturnDetail);
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        const auto cs = kit.sample (c);
        m.cells[(size_t) c] = cs;
        m.hadCell[(size_t) c] = cs != nullptr;
        m.trims[(size_t) c] = { trimStart[(size_t) c].load(), trimEnd[(size_t) c].load() };
        m.norms[(size_t) c] = cellNorm[(size_t) c].load();
        m.fx << fxText (cellFxDetail[(size_t) c]) << "/";
    }
    return m;
}

bool FlipperProcessor::isFlipChanged() const
{
    if (flipMark.changed)
        return true;
    const auto now = markNow();
    if (now.chop != flipMark.chop || now.padsPerPage != flipMark.padsPerPage || now.velocity != flipMark.velocity
        || std::abs (now.chaos - flipMark.chaos) > 1.0e-9 || now.keyPick != flipMark.keyPick || now.channels != flipMark.channels || now.hadSample != flipMark.hadSample || (now.hadSample && now.sample.lock() != flipMark.sample.lock()))
        return true;
    if (now.fx != flipMark.fx || now.cellReverse != flipMark.cellReverse || now.cellE16 != flipMark.cellE16)
        return true;
    for (auto& [id, v] : now.params)
        if (auto it = flipMark.params.find (id); it == flipMark.params.end() || std::abs (it->second - v) > 1.0e-6f)
            return true;
    for (size_t c = 0; c < now.cells.size(); ++c)  // (drum) a cell's sample loaded, swapped or cleared
        if (now.hadCell[c] != flipMark.hadCell[c] || (now.hadCell[c] && now.cells[c].lock() != flipMark.cells[c].lock()) || now.trims[c] != flipMark.trims[c] || now.norms[c] != flipMark.norms[c])
            return true;
    return false;
}

juce::String FlipperProcessor::saveFlip (const juce::File& file)
{
    const auto s = originalSample();
    if (s == nullptr && ! kitHasSample())  // (drum, 0.6.91) a kit alone is a flip too
        return "load a sample first";
    auto state = stateTree();
    for (auto id : instanceProps)
        state.removeProperty (id, nullptr);
    if (auto bypass = state.getChildWithProperty ("id", "bypass"); bypass.isValid())
        state.removeChild (bypass, nullptr);
    for (int i = state.getNumChildren(); --i >= 0;)
        if (isRecordParam (state.getChild (i).getProperty ("id").toString()))
            state.removeChild (i, nullptr);  // the record is this track's (0.5.0 step 6)
    // the effect rack (0.5.0) goes in a section of its own, only when it is set away from its defaults: needed when
    // it changes the sound (an older flipper would play the flip without it), else copy (it sounds the same there,
    // and the section stays when that flipper saves the flip again). STAT never has it, so an older reader never
    // sees parameters it does not know
    juce::XmlElement fx ("FX");
    fx.setAttribute ("version", 1);
    bool fxSet = false;
    for (int i = state.getNumChildren(); --i >= 0;)
        if (auto c = state.getChild (i); c.hasType ("PARAM") && isFxParam (c.getProperty ("id").toString()))
        {
            if (auto* r = apvts.getParameter (c.getProperty ("id").toString()); r != nullptr && std::abs (r->getValue() - r->getDefaultValue()) > 1.0e-6f)
                fxSet = true;
            fx.prependChildElement (c.createXml().release());
            state.removeChild (i, nullptr);
        }
    const auto xml = state.createXml();
    if (xml == nullptr)
        return "the flip could not be saved";

    flipperplug::FlipFile flip;
    // a flip opened from a newer flipper keeps the sections this version does not know, where they allow it
    if (flipFile.existsAsFile())
    {
        juce::String ignored;
        if (auto old = flipperplug::FlipFile::read (flipFile, flipSections, ignored))
            for (auto& section : old->sections)
                if (! flipSections.contains (section.id) && (section.flags & flipperplug::FlipFile::copy) != 0)
                    flip.sections.push_back (section);
    }
    juce::XmlElement info ("FLIP");
    info.setAttribute ("name", flipperplug::unicode::nfc (file.getFileNameWithoutExtension()));
    info.setAttribute ("madeBy", juce::String ("flipper ") + FLIPPER_VERSION);
    info.setAttribute ("sample", s != nullptr ? s->name : juce::String());
    info.setAttribute ("saved", juce::Time::getCurrentTime().toISO8601 (true));
    // A transfer can stop exactly at a section boundary. Keep old files without these hints readable.
    const bool hasKit = kitHasSample();
    if (hasKit) info.setAttribute ("hasKit", true);
    if (fxSet) info.setAttribute ("hasFx", true);
    flip.setText ("INFO", info.toString());
    flip.setText ("STAT", xml->toString(), flipperplug::FlipFile::needed);
    flip.set ("SMPL", s != nullptr ? s->flac : juce::MemoryBlock(), flipperplug::FlipFile::needed);  // (a kit alone: empty)
    // (drum) the kit's samples: only the cells holding one; an older flipper keeps the section and plays the sampler
    if (hasKit)
        flip.set ("KIT ", kitBlock(), flipperplug::FlipFile::copy);
    if (fxSet)
    {
        const auto fxNow = rackSettings();
        bool sounds = fxNow.on;
        if (sounds)
        {
            sounds = false;
            for (int k = 0; k < flipper::fx::numSlots - 1; ++k)
                sounds = sounds || (fxNow.lamp[(size_t) k] && fxNow.amount[(size_t) k] > 0.0f);
            // the all slot's own controls change the sound by themselves
            sounds = sounds || fxNow.allInput > 0.0f || std::abs (fxNow.allWidth - 1.0f) > 1.0e-6f || std::abs (fxNow.allTone) > 1.0e-6f
                     || std::abs (fxNow.allOutput) > 1.0e-6f;
        }
        flip.setText (fxSection, fx.toString(), sounds ? flipperplug::FlipFile::needed : flipperplug::FlipFile::copy);
    }
    if (! file.getParentDirectory().createDirectory() || ! flip.write (file))
        return "the flip could not be saved";
    flipFile = composedFile (file.getFullPathName());  // (0.7.0: composed, as listings give it)
    flipMark = markNow();
    sendChangeMessage();
    return {};
}

juce::String FlipperProcessor::openFlip (const juce::File& file)
{
    juce::String err;
    const auto flip = flipperplug::FlipFile::read (file, flipSections, err);
    if (! flip)
        return err;
    const auto xml = juce::parseXML (flip->text ("STAT"));
    const auto* smpl = flip->find ("SMPL");
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()) || ! hasParameterData (*xml, {}) || smpl == nullptr
        || (smpl->data.isEmpty() && xml->getStringAttribute ("sampleName").isNotEmpty()))
        return "the flip is damaged";
    const auto info = juce::parseXML (flip->text ("INFO"));
    if (info && ((info->getBoolAttribute ("hasKit") && flip->find ("KIT ") == nullptr)
             || (info->getBoolAttribute ("hasFx") && flip->find (fxSection) == nullptr)))
        return "the flip is damaged";
    auto tree = juce::ValueTree::fromXml (*xml);
    // the effect rack (0.5.0): its own section; a flip without one opens with the rack at its defaults (off)
    for (int i = tree.getNumChildren(); --i >= 0;)
        if (isFxParam (tree.getChild (i).getProperty ("id").toString()))
            tree.removeChild (i, nullptr);
    const auto fx = juce::parseXML (flip->text (fxSection));
    const bool hasFx = fx != nullptr && fx->hasTagName ("FX");
    if (flip->find (fxSection) != nullptr && (! hasFx || fx->getIntAttribute ("version", 1) != 1
        || ! hasParameterData (*fx, "fx_")))
        return "the flip is damaged";
    if (hasFx)
        for (auto* c : fx->getChildWithTagNameIterator ("PARAM"))
            if (isFxParam (c->getStringAttribute ("id")))
                tree.appendChild (juce::ValueTree::fromXml (*c), nullptr);
    // (0.7.0 sweep) a flip from 0.6.4 on with the rack at its defaults has no FX section, so no echo switch: off, as
    // it was saved. Only a flip from before the switch plays ping-pong (restoreState); (0.7.0 compat) so does one whose
    // FX section has no switch: a 0.6.4 / 0.6.91 build from before it (the drum test's first .flipkit, 7998813) saved
    // every rack parameter it had there, and its digital echo played ping-pong
    if (! hasFx && ! tree.getChildWithProperty ("id", "fx_echo_pingpong").isValid())
        if (info != nullptr)
        {
            const auto v = juce::StringArray::fromTokens (info->getStringAttribute ("madeBy").fromFirstOccurrenceOf ("flipper ", false, false), ".", {});
            if (v.size() >= 3 && (juce::int64) v[0].getIntValue() * 1000000 + (juce::int64) v[1].getIntValue() * 1000 + v[2].getIntValue() >= 6004)
            {
                juce::ValueTree param ("PARAM");
                param.setProperty ("id", "fx_echo_pingpong", nullptr);
                param.setProperty ("value", 0.0f, nullptr);
                tree.appendChild (param, nullptr);
            }
        }
    // (0.7.0 sweep) the sample decoded and checked before anything changes: a damaged one leaves the session (the
    // sample, the kit, the history) as it was
    flipperplug::LoadResult decoded;
    if (smpl->data.getSize() > 0)
    {
        decoded = flipperplug::loadFlac (smpl->data, tree.getProperty ("sampleName").toString(), tree.getProperty ("samplePath").toString());
        if (decoded.sample == nullptr)
            return decoded.error.isNotEmpty() ? decoded.error : juce::String ("the flip is damaged");
    }
    else if (flip->find ("KIT ") == nullptr)
        return "the flip is damaged";
    // (0.7.0 outside review) its kit too, read before anything changes: a damaged one leaves the session as it was
    const auto* kitSection = flip->find ("KIT ");
    const auto read = kitSection != nullptr ? readKit (kitSection->data.getData(), kitSection->data.getSize()) : KitRead {};
    if (read.damaged || (kitSection != nullptr && kitSection->data.isEmpty())
        || (decoded.sample == nullptr && std::none_of (read.samples.begin(), read.samples.end(), [] (const auto& cell) { return cell != nullptr; })))
        return "the flip is damaged";
    if (! restoreState (tree, decoded, true))
        return "the file is too large for memory";
    installKit (read);
    // A flip has no drum_view of its own. If only one instrument exists, make it playable.
    if (sample() == nullptr || ! kitHasSample())
        setDrumView (sample() == nullptr);
    flipFile = composedFile (file.getFullPathName());  // (0.7.0: a Finder drop gives NFD paths)
    flipMark = markNow();
    sendChangeMessage();
    return {};
}

void FlipperProcessor::newFlip()
{
    BeforeNew b;
    getStateInformation (b.state);  // the sample, the flip it was and whether it was changed
    b.serial = ++newFlipSerial;
    auto step = history.snapshot();
    step.extra = "new flip " + juce::String (b.serial);
    b.stacks = history.swapStacks ({});
    b.kept = keptSamples;
    if (const auto s = originalSample())
        b.kept[s->id] = s;
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        if (const auto s = kit.sample (c))
            b.kept[s->id] = s;
    // a state with nothing in it: every parameter its default, no sample, no chop; as a flip opens (fromFlip), this
    // plugin's own settings, its bypass, the record and the MIDI map stay
    juce::ValueTree fresh (apvts.state.getType());
    fresh.setProperty ("echoTone071", true, nullptr);  // (0.7.1: a new flip is new: the echo tone from the first repeat)
    {
        juce::ValueTree param ("PARAM");  // (as a new flipper: the digital echo's ping-pong off)
        param.setProperty ("id", "fx_echo_pingpong", nullptr);
        param.setProperty ("value", 0.0f, nullptr);
        fresh.appendChild (param, nullptr);
    }
    restoreState (fresh, {}, true);
    restoreKit (nullptr, 0);  // (0.7.0 sweep) the kit too, as a flip opens (its samples stayed, their settings gone)
    flipFile = juce::File();
    flipMark = markNow();
    const int serial = b.serial;
    beforeNew[serial] = std::move (b);
    while (beforeNew.size() > 4)
        beforeNew.erase (beforeNew.begin());
    history.swapStacks ({ { std::move (step) }, {} });
    sendChangeMessage();
}

void FlipperProcessor::undoNewFlip (int serial)
{
    const auto it = beforeNew.find (serial);
    if (it == beforeNew.end())
        return;
    auto b = std::move (it->second);
    beforeNew.erase (it, beforeNew.end());  // this one and any made after it
    setStateInformation (b.state.getData(), (int) b.state.getSize());  // as the project held it (the history cleared)
    history.swapStacks (std::move (b.stacks));
    // (0.7.1) and a redo of it: the new flip again (its undo had none)
    {
        auto again = history.snapshot();
        again.extra = "redo new flip";
        auto stacks = history.swapStacks ({});
        stacks.redo.push_back (std::move (again));
        history.swapStacks (std::move (stacks));
    }
    keptSamples.insert (b.kept.begin(), b.kept.end());  // (what the steps before it name: an undo past it finds them)
    pruneKept();
    sendChangeMessage();
}

juce::String FlipperProcessor::renameFlip (const juce::String& newName)
{
    const auto name = flipName (newName);
    if (! flipFile.existsAsFile())
        return "the flip could not be renamed";
    if (name.isEmpty())
        return "type a name";
    const auto to = flipFile.getSiblingFile (name + flipperplug::FlipFile::extension);
    if (to.getFullPathName() == flipFile.getFullPathName())
        return {};
    // another flip with this name, ignoring case (macOS and Windows disks see one file there): an error, unless it
    // is this flip's own file under another case
    if (otherFlipNamed (name, flipFile) != juce::File())
        return "a flip with this name already exists";
    // (0.7.0) a name the disk already holds: JUCE's moveFileTo deletes the target first. When it is this flip under
    // another spelling (NFD vs NFC, or case, also of letters like É that our name test does not fold) that would delete
    // the flip itself, so the move goes through a free temporary name; any other file there is never touched
    if (to.exists())
    {
        if (to.getFileIdentifier() != flipFile.getFileIdentifier() || to.getFileIdentifier() == 0)
            return "a flip with this name already exists";
        const auto step = flipFile.getSiblingFile (".rename-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()) + ".tmp");
        if (step.exists() || ! flipFile.moveFileTo (step))
            return "the flip could not be renamed";
        if (! step.moveFileTo (to))
        {
            step.moveFileTo (flipFile);
            return "the flip could not be renamed";
        }
    }
    else if (! flipFile.moveFileTo (to))
        return "the flip could not be renamed";
    flipFile = to;
    sendChangeMessage();
    return {};
}

bool FlipperProcessor::deleteFlip()
{
    if (! flipFile.existsAsFile() || ! flipFile.moveToTrash())
        return false;
    flipFile = juce::File();
    flipMark = markNow();
    sendChangeMessage();
    return true;
}

// --- recording (0.6.4) -----------------------------------------------------------------------------------------

juce::File FlipperProcessor::recordFolder()
{
    return flipperplug::folder::sub ("recorded");  // (after 0.7.3: the flipper folder)
}

bool FlipperProcessor::hasSidechain() const
{
    auto* b = getBusCount (true) > 0 ? getBus (true, 0) : nullptr;
    return b != nullptr && b->isEnabled() && b->getNumberOfChannels() > 0;
}

bool FlipperProcessor::armRecording (const flipperplug::Recorder::Setup& s, int where)
{
    if (isNonRealtime() || engineRate <= 0.0 || (s.source == flipperplug::Recorder::Source::input && ! hasSidechain()))
        return false;
    if (! rec.arm (s, engineRate))
        return false;
    takeWhere = where >= 0 && where < flipperplug::DrumKit::numCells ? where : -1;
    takeFolder = recordFolderOverride != juce::File() ? recordFolderOverride : recordFolder();  // (after 0.7.3: where it goes, at its start)
    return true;
}

double FlipperProcessor::tailFromSettings() const
{
    constexpr double cap = 30.0;
    const double now = engineRate.load(), rate = now > 0.0 ? now : 48000.0;
    const double bpm = tempoNow() > 0.0 ? tempoNow() : 120.0;
    double tail = 0.0;
    // the voices' release (a slice's, a cell's)
    for (int k = 0; k < sliceCount(); ++k)
        tail = std::max (tail, (double) sliceSettings (k).release / 1000.0);
    // the rack (output 1)
    tail = std::max (tail, flipper::fx::tailSeconds (rackSettings(), bpm, rate, cap));
    // the kit: a loaded cell's release and inserts; the returns when it sends to them (they also rest 6.1 s)
    bool sends = false;
    static_assert (flipperplug::DrumKit::numCells == std::tuple_size_v<decltype (cellTailParams)>);
    if (! cellTailParamsFound)
    {
        for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        {
            auto& q = cellTailParams[(size_t) c];
            q.release = apvts.getRawParameterValue (cellParamId (c, "release"));
            q.send[0] = apvts.getRawParameterValue (cellParamId (c, "send_echo"));
            q.send[1] = apvts.getRawParameterValue (cellParamId (c, "send_space"));
        }
        cellTailParamsFound = true;
    }
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        if (kit.sample (c) == nullptr)
            continue;
        const auto& q = cellTailParams[(size_t) c];
        if (q.release != nullptr)
            tail = std::max (tail, (double) q.release->load() / 1000.0);
        tail = std::max (tail, flipper::fx::tailSeconds (cellFxDetail[(size_t) c], bpm, rate, cap));
        for (auto* p : q.send)
            if (p != nullptr && p->load() > 0.0f)
                sends = true;
    }
    if (sends)
    {
        // the returns run whatever their lamps and knobs show: their echo and space as if on
        auto r = kitReturnDetail;
        r.on = true;
        for (auto k : { flipper::fx::Slot::echo, flipper::fx::Slot::space, flipper::fx::Slot::all })
        {
            r.lamp[(size_t) k] = true;
            r.amount[(size_t) k] = 1.0f;
        }
        tail = std::max ({ tail, flipper::fx::tailSeconds (r, bpm, rate, cap), 6.1 });
    }
    return std::min (cap, tail);
}

void FlipperProcessor::setHighQualityStretch (bool on)
{
    apvts.state.setProperty ("hqStretch", on, nullptr);
    hqStretchNow.store (on, std::memory_order_relaxed);
    engine.setUseRubberBand (on);  // (the pads' bakes asked for anew from the next block: the one playing until then)
    sendChangeMessage();
}

void FlipperProcessor::retirePreviews()
{
    const auto* held = previewHeldRt.load (std::memory_order_seq_cst);
    const auto* now = previewNow.load (std::memory_order_acquire);
    std::lock_guard lk (sampleMutex);
    previewRetired.erase (std::remove_if (previewRetired.begin(), previewRetired.end(), [&] (const auto& r) { return r.get() != held && r.get() != now; }),
                          previewRetired.end());
}

void FlipperProcessor::startPreview (std::shared_ptr<const flipperplug::SampleData> s)
{
    {
        std::lock_guard lk (sampleMutex);
        if (previewHeld != nullptr && previewHeld != s)
            previewRetired.push_back (previewHeld);
        previewHeld = std::move (s);
    }
    const auto* ptr = previewHeld.get();
    previewIsSampler.store (previewHeld != nullptr && previewHeld == sample(), std::memory_order_relaxed);
    previewNow.store (ptr, std::memory_order_seq_cst);
    previewOn.store (ptr != nullptr);
    retirePreviews();
}

void FlipperProcessor::stopPreview() { previewOn.store (false); }

void FlipperProcessor::renderPreview (juce::AudioBuffer<float>& buffer, int n)
{
    // Hazard pointer protocol (matching holdSample): publish before dereferencing so startPreview never frees in-flight sample
    const flipperplug::SampleData* s = nullptr;
    do
    {
        s = previewNow.load (std::memory_order_acquire);
        previewHeldRt.store (s, std::memory_order_seq_cst);
    } while (s != previewNow.load (std::memory_order_seq_cst));
    struct ReleasePreview
    {
        std::atomic<const flipperplug::SampleData*>& held;
        ~ReleasePreview() { held.store (nullptr, std::memory_order_release); }
    } releasePreview { previewHeldRt };
    // the sampler's: its gain (smoothed; a new sample's at once, from its first frame); a cell's: as it is
    const float gdb = rawSampleGain->load (std::memory_order_relaxed);
    const float wantGain = previewIsSampler.load (std::memory_order_relaxed) ? dbToGain (std::isfinite (gdb) ? juce::jlimit (-24.0f, 24.0f, gdb) : 0.0f) : 1.0f;
    if (s != previewPlaying)
    {
        previewPlaying = s;
        previewPos = 0.0;
        previewGain = 0.0f;
        previewSampleGain.setCurrentAndTargetValue (wantGain);
    }
    else
        previewSampleGain.setTargetValue (wantGain);
    const bool want = previewOn.load();
    // (0.7.1) pressed again after it stopped (let go and faded out, or at the file's end): from the top again
    if (want && ! previewWanted && previewGain <= 0.0f)
        previewPos = 0.0;
    previewWanted = want;
    const double sr = getSampleRate();
    if (previewPlaying == nullptr || isNonRealtime() || sr <= 0.0 || buffer.getNumChannels() < 1 || (! want && previewGain <= 0.0f))
    {
        previewAudible.store (false, std::memory_order_relaxed);
        previewFrameOut.store (-1.0, std::memory_order_relaxed);
        previewPlayed.store (previewPlaying, std::memory_order_release);
        return;
    }
    const auto& a = previewPlaying->audio;
    const int64_t frames = a.frames();
    const double step = a.sampleRate > 0.0 ? a.sampleRate / sr : 1.0;  // (its own speed at the host's rate)
    const float in = 1.0f / (float) (0.003 * sr), out = 1.0f / (float) (0.010 * sr);  // (3 ms in, 10 ms out: no click)
    const float master = volume.getCurrentValue();
    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    const auto& L = a.data[0];
    const auto& R = a.data[(size_t) std::min (1, a.channels() - 1)];
    for (int i = 0; i < n; ++i)
    {
        const auto at = (int64_t) previewPos;
        if (at + 1 >= frames)
        {
            previewGain = 0.0f;  // (the file's end: done)
            break;
        }
        previewGain = want ? std::min (1.0f, previewGain + in) : std::max (0.0f, previewGain - out);
        if (previewGain <= 0.0f && ! want)
            break;
        const float t = (float) (previewPos - (double) at);
        const float vl = L[(size_t) at] + (L[(size_t) at + 1] - L[(size_t) at]) * t;
        const float vr = R[(size_t) at] + (R[(size_t) at + 1] - R[(size_t) at]) * t;
        const float g = previewGain * master * previewSampleGain.getNextValue();
        l[i] += vl * g;
        if (r != nullptr)
            r[i] += vr * g;
        previewPos += step;
    }
    previewAudible.store (previewGain > 0.0f, std::memory_order_relaxed);
    // (0.7.1) the playhead: the next frame it plays (the screen draws it there)
    previewFrameOut.store (previewGain > 0.0f ? previewPos : -1.0, std::memory_order_relaxed);
    previewOutOf.store (previewPlaying, std::memory_order_release);
    previewPlayed.store (previewPlaying, std::memory_order_release);
}

void FlipperProcessor::setMultiOut (bool on)
{
    apvts.state.setProperty ("multiOut", on, nullptr);
    multiOutNow.store (on, std::memory_order_relaxed);
    sendChangeMessage();
}

bool FlipperProcessor::outputOn (int output) const
{
    if (output <= 0)
        return true;
    if (outputsUnknown() && ! getMultiOut())
        return false;  // (an AU not inserted as multi-output: on output 1)
    const auto* bus = getBus (false, output);
    return bus != nullptr && bus->isEnabled() && bus->getNumberOfChannels() >= 2;
}

bool FlipperProcessor::collectTake (juce::File& file, juce::String& error, flipper::Audio& unsaved)
{
    if (takeWaiting.has_value())
    {
        file = takeWaiting->file;
        error = takeWaiting->error;
        unsaved = std::move (takeWaiting->unsaved);
        takeWaiting.reset();
        return true;
    }
    if (rec.state() != flipperplug::Recorder::State::finished)
        return false;
    file = finishRecording (&error, &unsaved);
    return true;
}

juce::File FlipperProcessor::finishRecording (juce::String* error, flipper::Audio* unsaved)
{
    juce::AudioBuffer<float> take;
    double rate = 0.0;
    if (! rec.take (take, rate) || take.getNumSamples() <= 0)
        return {};
    const auto folder = takeFolder != juce::File() ? takeFolder : (recordFolderOverride != juce::File() ? recordFolderOverride : recordFolder());
    const auto file = flipperplug::files::saveTake (folder, "rec " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S"), take, rate);
    if (file == juce::File())
    {
        if (error != nullptr)
            *error = "the take could not be saved";
        eventLog.add (flipperplug::EventLog::Kind::takeFailed, 0.0, 0.0, "the take could not be saved");
        if (unsaved != nullptr)
        {
            *unsaved = flipper::Audio (take.getNumChannels(), take.getNumSamples(), rate);
            for (int c = 0; c < take.getNumChannels(); ++c)
                std::copy (take.getReadPointer (c), take.getReadPointer (c) + take.getNumSamples(), unsaved->data[(size_t) c].begin());
        }
    }
    return file;
}

juce::AudioProcessorEditor* FlipperProcessor::createEditor() { return new FlipperEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new FlipperProcessor(); }

// --- the drum kit (the drum branch) -------------------------------------------------------------------------------

bool FlipperProcessor::getDrumView() const { return rawDrumView->load() >= 0.5f; }

void FlipperProcessor::setDrumView (bool on)
{
    if (on == getDrumView())
        return;
    stopLazyChop();
    stopPreview();
    if (auto* p = apvts.getParameter ("drum_view"))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (on ? 1.0f : 0.0f);
        p->endChangeGesture();
    }
}

flipperplug::DrumKit::Cell FlipperProcessor::cellSettings (int cell) const
{
    flipperplug::DrumKit::Cell c;
    if (cell < 0 || cell >= flipperplug::DrumKit::numCells)
        return c;
    const auto& r = rawCell[(size_t) cell];
    auto v = [&r] (int k) {
        const float x = r[(size_t) k]->load (std::memory_order_relaxed);
        return std::isfinite (x) ? x : 0.0f;
    };
    c.volumeDb = v (0);
    c.pan = v (1);
    c.pitch = std::round (v (2));
    c.engine = isCellE16 (cell) ? 4 : juce::jlimit (0, 3, (int) std::lround (v (3)));
    c.attackMs = v (4);
    c.releaseMs = v (5);
    c.choke = juce::jlimit (0, flipperplug::DrumKit::numChokes, (int) std::lround (v (6)));
    c.output = juce::jlimit (0, flipperplug::DrumKit::numOutputs - 1, (int) std::lround (v (7)));
    c.reverse = (cellReverseBits.load (std::memory_order_relaxed) & (1u << cell)) != 0;
    c.start = trimStart[(size_t) cell].load (std::memory_order_relaxed);
    c.end = trimEnd[(size_t) cell].load (std::memory_order_relaxed);
    c.normDb = cellNorm[(size_t) cell].load (std::memory_order_relaxed);
    for (int k = 0; k < flipperplug::DrumKit::numInserts; ++k)
        c.fx[(size_t) k] = juce::jlimit (0.0f, 1.0f, v (8 + k));
    c.sendEcho = juce::jlimit (0.0f, 1.0f, v (13));
    c.sendSpace = juce::jlimit (0.0f, 1.0f, v (14));
    return c;
}

std::pair<int64_t, int64_t> FlipperProcessor::cellTrim (int cell) const
{
    if (cell < 0 || cell >= flipperplug::DrumKit::numCells)
        return { 0, 0 };
    const auto s = kit.sample (cell);
    const int64_t n = s != nullptr ? s->audio.frames() : 0;
    const int64_t e = trimEnd[(size_t) cell].load();
    const int64_t b = e < 0 ? n : juce::jlimit<int64_t> (0, n, e);
    return { juce::jlimit<int64_t> (0, b, trimStart[(size_t) cell].load()), b };
}

void FlipperProcessor::setCellTrim (int cell, int64_t start, int64_t end)
{
    const auto s = cell >= 0 && cell < flipperplug::DrumKit::numCells ? kit.sample (cell) : nullptr;
    if (s == nullptr)
        return;
    const int64_t n = s->audio.frames();
    const int64_t gap = std::min<int64_t> (minCellFrames, n);
    end = juce::jlimit<int64_t> (gap, n, end);
    start = juce::jlimit<int64_t> (0, end - gap, start);
    std::optional<tripper::History::Scope> one;
    if (! trimGesture)
        one.emplace (history);
    // (0.7.0 loudness) a normalized cell whose trim grows over something louder: its gain comes down so that peaks at
    // 0 dBFS too (normalize on a quiet tail, then the start dragged back over the hit, played the hit 24 dB up)
    if (const float norm = cellNorm[(size_t) cell].load(); norm > 0.0f)
    {
        const auto [oldA, oldB] = cellTrim (cell);
        float peak = 0.0f;
        auto scan = [&] (int64_t a, int64_t b) {
            for (auto& ch : s->audio.data)
                for (int64_t i = std::max<int64_t> (0, a); i < b && i < (int64_t) ch.size(); ++i)
                    if (std::isfinite (ch[(size_t) i]))
                        peak = std::max (peak, std::abs (ch[(size_t) i]));
        };
        scan (start, std::min (oldA, end));
        scan (std::max (oldB, start), end);
        if (peak * juce::Decibels::decibelsToGain (norm) > 1.0f)
            cellNorm[(size_t) cell] = juce::jlimit (-24.0f, norm, std::floor (-juce::Decibels::gainToDecibels (peak) * 10.0f) / 10.0f);
    }
    trimStart[(size_t) cell] = start;
    trimEnd[(size_t) cell] = end >= n ? -1 : end;
    sendChangeMessage();
}

void FlipperProcessor::beginCellTrimGesture()
{
    if (trimGestureDepth++ == 0)
        trimGesture.emplace (history);
}

void FlipperProcessor::endCellTrimGesture()
{
    if (trimGestureDepth > 0 && --trimGestureDepth == 0)
        trimGesture.reset();
}

bool FlipperProcessor::truncateCell (int cell)
{
    const auto s = cell >= 0 && cell < flipperplug::DrumKit::numCells ? kit.sample (cell) : nullptr;
    if (s == nullptr)
        return false;
    const auto [a, b] = cellTrim (cell);
    if (b - a < minCellFrames || (a == 0 && b == s->audio.frames()))
        return false;
    flipper::Audio cut (s->audio.channels(), b - a, s->audio.sampleRate);
    for (int c = 0; c < s->audio.channels(); ++c)
        std::copy (s->audio.data[(size_t) c].begin() + a, s->audio.data[(size_t) c].begin() + b, cut.data[(size_t) c].begin());
    auto r = flipperplug::loadAudio (std::move (cut), s->name, s->path);
    if (r.sample == nullptr)
        return false;
    ++cellEdits[(size_t) cell];
    keptSamples[s->id] = s;  // (undo brings it back)
    keptSamples[r.sample->id] = r.sample;
    tripper::History::Scope scope (history);
    const float norm = cellNorm[(size_t) cell].load();
    kit.load (cell, r.sample);
    resetTrim (cell);
    cellNorm[(size_t) cell] = norm;  // (normalize's gain stays with the part kept)
    sendChangeMessage();
    return true;
}

bool FlipperProcessor::normalizeCell (int cell)
{
    const auto s = cell >= 0 && cell < flipperplug::DrumKit::numCells ? kit.sample (cell) : nullptr;
    if (s == nullptr)
        return false;
    const auto [a, b] = cellTrim (cell);
    float peak = 0.0f;
    for (auto& ch : s->audio.data)
        for (int64_t i = a; i < b && i < (int64_t) ch.size(); ++i)
            if (std::isfinite (ch[(size_t) i]))
                peak = std::max (peak, std::abs (ch[(size_t) i]));
    if (peak < 1.0e-6f)
        return false;
    // the sampler's rule (its gain: -24 .. +24 dB, to a tenth below), in a gain of the cell's own: the volume stays free
    const float db = juce::jlimit (-24.0f, 24.0f, std::floor (-juce::Decibels::gainToDecibels (peak) * 10.0f) / 10.0f);
    tripper::History::Scope scope (history);
    cellNorm[(size_t) cell] = db;
    sendChangeMessage();
    return true;
}

juce::String FlipperProcessor::fxText (const flipper::fx::Settings& s)
{
    juce::String t;
    auto add = [&t] (const char* k, double v) { t << k << "=" << juce::String (v, 4).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") << ";"; };
    add ("ft", (int) s.filterType);
    add ("f24", s.filter24 ? 1 : 0);
    add ("fc", (int) s.filterCircuit);
    add ("fr", s.filterReso);
    add ("pm", (int) s.punchMode);
    add ("ps", s.punchSnap);
    add ("pmx", s.punchMix);
    add ("dt", (int) s.distortType);
    add ("dto", s.distortTone);
    add ("dfo", s.distortFocus);
    add ("dmx", s.distortMix);
    add ("dfl", s.distortFlux);
    add ("cr", s.crushRate);
    add ("cs", s.crushSmooth ? 1 : 0);
    add ("cb", s.crushBits);
    add ("cmx", s.crushMix);
    add ("cfl", s.crushFlux);
    add ("tfl", s.tapeFlux);
    if (s.tapeWow > 0) add ("twow", s.tapeWow);
    if (s.tapeFlutter > 0) add ("tflt", s.tapeFlutter);
    add ("em", (int) s.echoMode);
    add ("et", s.echoTime);
    add ("es", s.echoSync ? 1 : 0);
    add ("ems", s.echoMs);
    add ("er", s.echoRepeats);
    add ("epp", s.echoPingPong ? 1 : 0);
    add ("eto", s.echoTone);
    add ("egp", s.echoGrainPitch);
    add ("egr", s.echoGrainReverse ? 1 : 0);
    add ("sm", (int) s.spaceModel);
    add ("sd", s.spaceDecay);
    add ("sp", s.spacePredelay);
    add ("sto", s.spaceTone);
    add ("sst", s.spaceStereo);
    add ("sfl", s.spaceFlux);
    return t;
}

void FlipperProcessor::fxFromText (flipper::fx::Settings& s, const juce::String& text)
{
    s = {};
    for (auto& kv : juce::StringArray::fromTokens (text, ";", {}))
    {
        const auto k = kv.upToFirstOccurrenceOf ("=", false, false);
        const auto v = kv.fromFirstOccurrenceOf ("=", false, false).getDoubleValue();
        const auto f = std::isfinite (v) ? (float) juce::jlimit (-1.0e6, 1.0e6, v) : 0.0f;  // (a huge one: no int overflow)
        const int i = juce::roundToInt (f);
        if (k == "ft") s.filterType = (flipper::fx::FilterType) juce::jlimit (0, 2, i);
        else if (k == "f24") s.filter24 = i != 0;
        else if (k == "fc") s.filterCircuit = (flipper::fx::Circuit) juce::jlimit (0, 1, i);
        else if (k == "fr") s.filterReso = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "pm") s.punchMode = (flipper::fx::PunchMode) juce::jlimit (0, 1, i);
        else if (k == "ps") s.punchSnap = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "pmx") s.punchMix = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "dt") s.distortType = (flipper::fx::DistortType) juce::jlimit (0, flipper::fx::numDistortTypes - 1, i);
        else if (k == "dto") s.distortTone = juce::jlimit (-1.0f, 1.0f, f);
        else if (k == "dfo") s.distortFocus = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "dmx") s.distortMix = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "dfl") s.distortFlux = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "cr") s.crushRate = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "cs") s.crushSmooth = i != 0;
        else if (k == "cb") s.crushBits = juce::jlimit (1.0f, 16.0f, f);
        else if (k == "cmx") s.crushMix = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "cfl") s.crushFlux = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "twow") s.tapeWow = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "tflt") s.tapeFlutter = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "tfl") s.tapeFlux = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "em") s.echoMode = (flipper::fx::EchoMode) juce::jlimit (0, flipper::fx::numEchoModes - 1, i);
        else if (k == "et") s.echoTime = juce::jlimit (0, flipper::fx::numEchoTimes - 1, i);
        else if (k == "es") s.echoSync = i != 0;
        else if (k == "ems") s.echoMs = juce::jlimit (flipper::fx::echoMsMin, flipper::fx::echoMsMax, f);
        else if (k == "er") s.echoRepeats = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "epp") s.echoPingPong = i != 0;
        else if (k == "eto") s.echoTone = juce::jlimit (-1.0f, 1.0f, f);
        else if (k == "egp") s.echoGrainPitch = juce::jlimit (-24.0f, 24.0f, f);
        else if (k == "egr") s.echoGrainReverse = i != 0;
        else if (k == "sm") s.spaceModel = (flipper::fx::SpaceModel) juce::jlimit (0, flipper::fx::numSpaceModels - 1, i);
        else if (k == "sd") s.spaceDecay = juce::jlimit (0.0f, 1.0f, f);
        else if (k == "sp") s.spacePredelay = juce::jlimit (0.0f, 250.0f, f);
        else if (k == "sto") s.spaceTone = juce::jlimit (-1.0f, 1.0f, f);
        else if (k == "sst") s.spaceStereo = juce::jlimit (0.0f, 2.0f, f);
        else if (k == "sfl") s.spaceFlux = juce::jlimit (0.0f, 1.0f, f);
    }
}

void FlipperProcessor::publishKitFx()
{
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        kit.setCellFx (c, cellFxDetail[(size_t) c]);
    kit.setReturns (kitReturnDetail);
}

void FlipperProcessor::setCellFx (const std::vector<int>& cells, const std::function<void (flipper::fx::Settings&)>& f)
{
    std::optional<tripper::History::Scope> one;
    if (! trimGesture)
        one.emplace (history);
    for (int c : cells)
        if (c >= 0 && c < flipperplug::DrumKit::numCells)
        {
            f (cellFxDetail[(size_t) c]);
            kit.setCellFx (c, cellFxDetail[(size_t) c]);
        }
    sendChangeMessage();
}

void FlipperProcessor::setKitReturns (const std::function<void (flipper::fx::Settings&)>& f)
{
    std::optional<tripper::History::Scope> one;
    if (! trimGesture)
        one.emplace (history);
    f (kitReturnDetail);
    kit.setReturns (kitReturnDetail);
    sendChangeMessage();
}

juce::String FlipperProcessor::kitExtra() const
{
    const uint16_t revMask = cellReverseBits.load (std::memory_order_relaxed);
    const uint16_t e16Mask = cellE16Bits.load (std::memory_order_relaxed);
    juce::String out ("kit ");
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        const auto s = kit.sample (c);
        out << (c > 0 ? "," : "") << (juce::int64) (s != nullptr ? s->id : 0) << ":" << (juce::int64) trimStart[(size_t) c].load() << ":"
            << (juce::int64) trimEnd[(size_t) c].load() << ":" << juce::String (cellNorm[(size_t) c].load(), 2) << ":"
            << (((revMask & (1u << c)) != 0) ? 1 : 0) << ":" << (((e16Mask & (1u << c)) != 0) ? 1 : 0);
    }
    // (0.6.4) the inserts' and the returns' own settings
    out << "\t";
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        out << fxText (cellFxDetail[(size_t) c]) << "/";
    out << fxText (kitReturnDetail);
    return out;
}

juce::String FlipperProcessor::metaExtra() const
{
    juce::String out;
    out << juce::String (melodyGlideMs.load (std::memory_order_relaxed), 2) << ";" << juce::String (getChaos(), 2) << ";";
    for (size_t k = 0; k < flipper::fx::numSlots - 1; ++k)
        out << (k > 0 ? "," : "") << (int) fxOrder[k].load();
    return out;
}

void FlipperProcessor::restoreMetaExtra (const juce::String& text)
{
    const auto parts = juce::StringArray::fromTokens (text, ";", {});
    if (parts.size() >= 1)
    {
        const float g = juce::jlimit (0.0f, flipper::Engine::maxMelodyGlideMs, parts[0].getFloatValue());
        melodyGlideMs.store (g, std::memory_order_relaxed);
        engine.setMelodyGlideMs (g);
        apvts.state.setProperty ("melodyGlideMs", (double) g, nullptr);
    }
    if (parts.size() >= 2)
    {
        const double ch = juce::jlimit (0.0, 1.0, std::round (parts[1].getDoubleValue() * 100.0) / 100.0);
        apvts.state.setProperty ("chaos", ch, nullptr);
    }
    if (parts.size() >= 3)
    {
        const auto ord = juce::StringArray::fromTokens (parts[2], ",", {});
        if (ord.size() == flipper::fx::numSlots - 1)
        {
            juce::StringArray joined;
            for (int k = 0; k < flipper::fx::numSlots - 1; ++k)
            {
                const int v = juce::jlimit (0, flipper::fx::numSlots - 2, ord[k].getIntValue());
                fxOrder[(size_t) k] = (uint8_t) v;
                joined.add (juce::String (v));
            }
            apvts.state.setProperty ("fxOrder", joined.joinIntoString (" "), nullptr);
        }
    }
}

void FlipperProcessor::restoreKitExtra (const juce::String& whole)
{
    const auto line = whole.upToFirstOccurrenceOf ("\t", false, false);
    if (whole.containsChar ('\t'))
    {
        const auto parts = juce::StringArray::fromTokens (whole.fromFirstOccurrenceOf ("\t", false, false), "/", {});
        for (int c = 0; c < flipperplug::DrumKit::numCells && c < parts.size(); ++c)
            fxFromText (cellFxDetail[(size_t) c], parts[c]);
        if (parts.size() > flipperplug::DrumKit::numCells)
            fxFromText (kitReturnDetail, parts[flipperplug::DrumKit::numCells]);
        publishKitFx();
    }
    uint16_t revMask = cellReverseBits.load (std::memory_order_relaxed);
    uint16_t e16Mask = cellE16Bits.load (std::memory_order_relaxed);
    const auto cells = juce::StringArray::fromTokens (line.fromFirstOccurrenceOf ("kit ", false, false), ",", {});
    for (int c = 0; c < flipperplug::DrumKit::numCells && c < cells.size(); ++c)
    {
        const auto f = juce::StringArray::fromTokens (cells[c], ":", {});
        if (f.size() < 3)
            continue;
        // a truncate, a load or a clear undone or redone: that sample (or none) back in the cell
        const auto id = (uint64_t) f[0].getLargeIntValue();
        if (const auto now = kit.sample (c); id != (now != nullptr ? now->id : 0))
            ++cellEdits[(size_t) c];  // (this cell's sample changes: a file still loading for it is late)
        if (const auto now = kit.sample (c); id == 0 && now != nullptr)
        {
            kit.load (c, nullptr);
            kit.setMuted (c, false);
            kit.setSolo (c, false);
        }
        else if (id != 0 && (now == nullptr || now->id != id))
        {
            if (const auto kept = keptSamples.find (id); kept != keptSamples.end())
            {
                const auto src = keptSources.find (id);
                kit.load (c, kept->second, src != keptSources.end() ? src->second : nullptr);
            }
            else
                continue;  // (0.7.0 sweep) not kept: the cell's own sample keeps its own trim and gain
        }
        trimStart[(size_t) c] = f[1].getLargeIntValue();
        trimEnd[(size_t) c] = f[2].getLargeIntValue();
        cellNorm[(size_t) c] = f.size() > 3 ? f[3].getFloatValue() : 0.0f;
        if (f.size() > 4)
        {
            const uint16_t bit = (uint16_t) (1u << c);
            revMask = f[4].getIntValue() != 0 ? (uint16_t) (revMask | bit) : (uint16_t) (revMask & ~bit);
        }
        if (f.size() > 5)
        {
            const uint16_t bit = (uint16_t) (1u << c);
            e16Mask = f[5].getIntValue() != 0 ? (uint16_t) (e16Mask | bit) : (uint16_t) (e16Mask & ~bit);
        }
    }
    cellReverseBits.store (revMask, std::memory_order_relaxed);
    apvts.state.setProperty ("cellReverse", (int) revMask, nullptr);
    cellE16Bits.store (e16Mask, std::memory_order_relaxed);
    apvts.state.setProperty ("cellE16", (int) e16Mask, nullptr);
    sendChangeMessage();
}

void FlipperProcessor::kitPadDown (int cell)
{
    if (cell < 0 || cell >= flipperplug::DrumKit::numCells)
        return;
    const auto scope = kitFifo.write (1);
    if (scope.blockSize1 > 0)
        kitQueue[(size_t) scope.startIndex1] = (int8_t) (cell + 1);
}

void FlipperProcessor::kitPadUp (int cell)
{
    if (cell < 0 || cell >= flipperplug::DrumKit::numCells)
        return;
    const auto scope = kitFifo.write (1);
    if (scope.blockSize1 > 0)
        kitQueue[(size_t) scope.startIndex1] = (int8_t) -(cell + 1);
}

juce::String FlipperProcessor::loadCell (int cell, const juce::File& file)
{
    if (cell < 0 || cell >= flipperplug::DrumKit::numCells)
        return "no such cell";
    auto r = flipperplug::loadFile (file);
    if (r.sample == nullptr)
        return r.error.isNotEmpty() ? r.error : juce::String ("the file could not be read");
    putInCell (cell, r.sample);
    return {};
}

void FlipperProcessor::loadCellsAsync (const juce::StringArray& files, int firstCell, std::function<void (const juce::String&)> onError,
                                       std::function<void()> onDone)
{
    ++cellJobs;
    auto token = alive;
    // (0.7.0) one drop is one undo step: each file lands as soon as it is read, the ones after the first join its step
    // (while nothing else was done between)
    auto group = std::make_shared<std::optional<tripper::History::Mark>>();
    // the cells it is headed for say "loading" until their file lands, fails, or the drop is done
    auto waiting = std::make_shared<std::vector<int>>();
    for (int c = juce::jmax (0, firstCell); c < flipperplug::DrumKit::numCells && c - juce::jmax (0, firstCell) < files.size(); ++c)
    {
        ++cellLoads[(size_t) c];
        ++cellEdits[(size_t) c];  // a newer drop owns this pad even before either decode has finished
        waiting->push_back (c);
    }
    const auto edits = cellEdits;
    auto landed = [this, waiting] (int c) {
        if (const auto it = std::find (waiting->begin(), waiting->end(), c); it != waiting->end())
        {
            --cellLoads[(size_t) c];
            waiting->erase (it);
        }
    };
    cellPool.addJob ([this, token, files, firstCell, edits, group, waiting, landed, onError = std::move (onError), onDone = std::move (onDone)] {
        int cell = juce::jmax (0, firstCell);
        for (const auto& f : files)
        {
            if (cell >= flipperplug::DrumKit::numCells || ! token->load())
                break;
            auto r = flipperplug::loadFile (juce::File (f), [&] { return ! token->load(); });
            // (0.7.0) the file's name, a tab, its reason (the window puts it in its words: a drop of several says
            // which one)
            const auto error = r.sample == nullptr ? juce::File (f).getFileName() + "\t" + (r.error.isNotEmpty() ? r.error : juce::String ("the file could not be read"))
                                                   : juce::String();
            // (0.7.0 outside review) its source at the host's rate made here too, not on the message thread (a long
            // file froze the window for seconds)
            const double rate = loaderRate.load();
            auto made = r.sample != nullptr && rate > 0.0 ? flipperplug::makeSource (*r.sample, rate) : nullptr;
            juce::MessageManager::callAsync ([this, token, cell, edits, group, made, landed, sample = r.sample, error, onError] {
                if (! token->load())
                    return;
                if (sample != nullptr)
                {
                    landed (cell);
                    if (cellEdits[(size_t) cell] == edits[(size_t) cell])  // (a new kit, a clear, another load since: theirs)
                    {
                        const auto before = history.mark();
                        putInCell (cell, sample, made);
                        const bool joined = group->has_value() && history.joinNewest (**group);
                        const auto now = history.mark();
                        if (! joined && (now.steps != before.steps || ! (now.newest == before.newest)))
                            *group = now;  // (this file's step: the next ones join it)
                    }
                }
                else if (onError && cellEdits[(size_t) cell] == edits[(size_t) cell])
                    onError (error);
            });
            if (r.sample != nullptr)
                ++cell;
        }
        juce::MessageManager::callAsync ([this, token, waiting, onDone] {
            if (! token->load())
                return;
            for (const int c : *waiting)
                --cellLoads[(size_t) c];  // (the cells no file reached)
            waiting->clear();
            --cellJobs;
            if (onDone)
                onDone();
        });
    });
}

void FlipperProcessor::importKitAsync (const juce::File& file, std::function<void (const juce::String&, const juce::StringArray&)> onDone,
                                       const juce::String& entry)
{
    ++cellJobs;
    auto token = alive;
    const auto cache = kitFolder().getChildFile ("from expansions");
    // A whole kit is one operation. A later drop, edit, restore, or kit request supersedes it.
    for (auto& e : cellEdits)
        ++e;
    const auto edits = cellEdits;
    cellPool.addJob ([this, token, file, entry, cache, edits, onDone = std::move (onDone)] {
        auto read = entry.isEmpty() ? flipperplug::kitimport::read (file) : flipperplug::kitimport::readExpansionProgram (file, entry, cache);
        struct Got
        {
            std::shared_ptr<const flipperplug::SampleData> sample;
            std::shared_ptr<const flipper::Source> made;
        };
        std::vector<Got> got (read.pads.size());
        std::map<juce::String, Got> byPath;  // (16 slices of one file: decoded once)
        const double rate = loaderRate.load();
        for (size_t i = 0; i < read.pads.size() && token->load(); ++i)
        {
            const auto path = read.pads[i].file.getFullPathName() + (read.pads[i].reversed ? "\nreversed" : "");
            if (auto it = byPath.find (path); it != byPath.end())
            {
                got[i] = it->second;
                continue;
            }
            auto r = flipperplug::loadFile (read.pads[i].file, [&] { return ! token->load(); });
            if (r.sample != nullptr && read.pads[i].reversed)
            {
                // (0.7.1) the kit plays it backwards: a reversed copy (the same frames, back to front)
                auto audio = r.sample->audio;
                for (auto& ch : audio.data)
                    std::reverse (ch.begin(), ch.end());
                r = flipperplug::loadAudio (std::move (audio), r.sample->name, r.sample->path);
            }
            Got g;
            if (r.sample != nullptr)
            {
                g.sample = r.sample;
                g.made = rate > 0.0 ? flipperplug::makeSource (*r.sample, rate) : nullptr;
            }
            else
                read.notes.add (read.pads[i].file.getFileName() + "\t" + (r.error.isNotEmpty() ? r.error : juce::String ("the file could not be read")));
            byPath[path] = g;
            got[i] = g;
        }
        juce::MessageManager::callAsync ([this, token, edits, read = std::move (read), got = std::move (got), onDone] {
            if (! token->load())
                return;
            --cellJobs;
            if (cellEdits != edits)
            {
                if (onDone)
                    onDone ("the pads changed while the kit was loading", {});
                return;
            }
            const bool any = std::any_of (got.begin(), got.end(), [] (const Got& g) { return g.sample != nullptr; });
            if (! any)
            {
                if (onDone)
                {
                    const auto why = read.error.isNotEmpty() ? read.error : juce::String ("the kit could not be opened");
                    eventLog.add (flipperplug::EventLog::Kind::kitFailed, 0.0, 0.0, why.toRawUTF8());
                    onDone (why, read.notes);
                }
                return;
            }
            auto notes = read.notes;
            tripper::History::Scope one (history);
            for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
                keepCellSample (c);
            // External kits have no flipper pad overrides. A leftover solo on an empty slot would silence all pads.
            cellReverseBits.store (0, std::memory_order_relaxed);
            cellE16Bits.store (0, std::memory_order_relaxed);
            apvts.state.setProperty ("cellReverse", 0, nullptr);
            apvts.state.setProperty ("cellE16", 0, nullptr);
            // the cells' settings at their defaults, then what the kit says (in the cells' ranges: the parameters clamp)
            for (auto* q : getParameters())
                if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (q); r != nullptr && r->getParameterID().startsWith ("cell"))
                {
                    r->beginChangeGesture();
                    r->setValueNotifyingHost (r->getDefaultValue());
                    r->endChangeGesture();
                }
            auto set = [this] (int cell, const char* what, float v) {
                if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (cellParamId (cell, what))); r != nullptr && std::isfinite (v))
                {
                    r->beginChangeGesture();
                    r->setValueNotifyingHost (r->convertTo0to1 (r->getNormalisableRange().snapToLegalValue (v)));
                    r->endChangeGesture();
                }
            };
            // each pad's cell: its own when the kit says, else the next one
            std::array<int, flipperplug::DrumKit::numCells> padOf;
            padOf.fill (-1);
            for (size_t i = 0, next = 0; i < read.pads.size(); ++i)
            {
                const int want = read.pads[i].cell;
                const int c = want >= 0 && want < flipperplug::DrumKit::numCells ? want : (int) next;
                if (c < flipperplug::DrumKit::numCells && padOf[(size_t) c] < 0)
                    padOf[(size_t) c] = (int) i;
                next = (size_t) std::max<int> ((int) next, c + 1);
            }
            for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
            {
                const int i = padOf[(size_t) c];
                const bool has = i >= 0 && got[(size_t) i].sample != nullptr;
                const auto& s = has ? got[(size_t) i].sample : nullptr;
                kit.load (c, s, has ? got[(size_t) i].made : nullptr);
                kit.setMuted (c, false);
                kit.setSolo (c, false);
                resetTrim (c);
                cellNorm[(size_t) c] = s != nullptr && s->carriedDb > 0.0f ? s->carriedDb : 0.0f;
                cellFxDetail[(size_t) c] = {};
                if (s == nullptr)
                    continue;
                keptSamples[s->id] = s;
                const auto& pad = read.pads[(size_t) i];
                const int64_t frames = s->audio.frames();
                // (a reversed copy: the kit's part of the file, [start, end), is [frames - end, frames - start) of it)
                const int64_t padStart = pad.reversed ? frames - (pad.end > 0 && pad.end < frames ? pad.end : frames) : pad.start;
                const int64_t padEnd = pad.reversed ? (pad.start > 0 ? frames - pad.start : -1) : pad.end;
                const int64_t start = juce::jlimit<int64_t> (0, std::max<int64_t> (0, frames - 1), padStart);
                const int64_t end = padEnd > start && padEnd < frames ? padEnd : -1;
                trimStart[(size_t) c] = start;
                trimEnd[(size_t) c] = end;
                set (c, "volume", pad.volumeDb);
                set (c, "pan", pad.pan);
                set (c, "pitch", pad.pitch);
                if (std::isfinite (pad.pitch) && std::abs (pad.pitch - std::round (pad.pitch)) > 0.01f && std::abs (pad.pitch) < 24.0f)
                    notes.add (s->name + "\t" + "its tune rounded to whole semitones");  // (a cell's pitch is in semitones)
                set (c, "choke", (float) juce::jlimit (0, flipperplug::DrumKit::numChokes, pad.choke));
            }
            publishKitFx();
            pruneKept();
            sendChangeMessage();
            if (onDone)
                onDone ({}, notes);
        });
    });
}

void FlipperProcessor::exportKitAsync (const juce::File& into, const juce::String& name, bool asHeard, bool withSends,
                                       std::function<void (const juce::String&, const juce::File&)> onDone)
{
    if (into == juce::File())
    {
        if (onDone)
            onDone ("the kit could not be saved", {});
        return;
    }
    // what the kit is now, read here (message thread); the worker renders from this copy only
    struct Cell
    {
        std::shared_ptr<const flipperplug::SampleData> sample;
        std::shared_ptr<const flipper::Source> source;
        flipperplug::DrumKit::Cell settings;
        flipper::fx::Settings fx;
    };
    auto cells = std::make_shared<std::array<Cell, flipperplug::DrumKit::numCells>>();
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        (*cells)[(size_t) c] = { kit.sample (c), kit.source (c), cellSettings (c), cellFxDetail[(size_t) c] };
    const auto returns = kitReturnDetail;
    const bool toneFirst = echoToneNew.load();
    const double sr = engineRate.load(), tempo = tempoNow();
    const double rate = sr > 0.0 && std::isfinite (sr) ? sr : 48000.0;
    const double bpm = tempo > 0.0 && std::isfinite (tempo) ? tempo : 120.0;
    // A long bounce must not hold up the next dropped pad. Only export jobs
    // share this low-priority queue. No extra thread for idle instances.
    if (wavKitPool == nullptr)
        wavKitPool = std::make_unique<juce::ThreadPool> (juce::ThreadPool::Options()
            .withNumberOfThreads (1).withThreadName ("flipper WAV").withDesiredThreadPriority (juce::Thread::Priority::low));
    ++cellJobs;
    ++wavKitJobs;
    auto token = alive;
    wavKitPool->addJob ([this, token, cells, returns, toneFirst, rate, bpm, into, name, asHeard, withSends, onDone] {
        juce::File folder;
        juce::String error;
        try
        {
            flipperplug::files::KitWavExport output (into, name, rate);
            for (int c = 0; c < flipperplug::DrumKit::numCells && token->load(); ++c)
            {
                const auto& cell = (*cells)[(size_t) c];
                if (cell.sample == nullptr)
                    continue;
                // Keep the source at the session rate alive for this job. The user may already be playing another kit.
                auto src = cell.source;
                if (src == nullptr || ! juce::exactlyEqual (src->audio.sampleRate, rate))
                    src = flipperplug::makeSource (*cell.sample, rate);
                if (src == nullptr || src->audio.empty())
                {
                    error = "the kit could not be saved";
                    break;
                }
                const auto& audio = src->audio;
                const float* left = audio.channel (0);
                const float* right = audio.channel (1);
                int64_t length = audio.frames();
                std::vector<float> l, r;
                if (asHeard)
                {
                    // the cell alone in a kit of its own, as the plugin plays it (a bounce: it waits for its copy)
                    flipperplug::DrumKit k;
                    k.prepare (rate, 512);
                    k.setNonRealtime (true);
                    k.setReturns (returns);
                    k.setEchoToneFirst (toneFirst);
                    k.load (c, cell.sample, src);
                    k.setCellFx (c, cell.fx);
                    if (! k.waitUntilReady (30.0))
                    {
                        error = "the kit could not be saved";
                        break;
                    }
                    auto s = cell.settings;
                    s.output = 0;
                    s.choke = 0;
                    if (! withSends)
                        s.sendEcho = s.sendSpace = 0.0f;
                    // A slow or long sample can still be playing after a minute. Bound the tail, not the hit.
                    int64_t cap = (int64_t) (60.0 * rate);
                    std::array<float, 512> bl {}, br {};
                    int64_t quietFor = 0;
                    const int64_t settle = (int64_t) (0.25 * rate);
                    k.setCell (c, s);
                    k.noteOn (c, 0, 1.0f);
                    for (int64_t done = 0; done < cap && token->load(); done += 512)
                    {
                        bl.fill (0.0f);
                        br.fill (0.0f);
                        k.render (512, bl.data(), br.data(), nullptr, nullptr, bpm);
                        float peak = 0.0f;
                        for (int i = 0; i < 512; ++i)
                            peak = std::max ({ peak, std::abs (bl[(size_t) i]), std::abs (br[(size_t) i]) });
                        l.insert (l.end(), bl.begin(), bl.end());
                        r.insert (r.end(), br.begin(), br.end());
                        quietFor = peak < 1.0e-5f ? quietFor + 512 : 0;  // (-100 dBFS)
                        if (k.cellsSounding())
                            cap = done + (int64_t) (60.0 * rate);
                        else if (s.sendEcho > 0.0f || s.sendSpace > 0.0f)
                        {
                            // A loaded send keeps returns running forever in realtime. Stop feeding it and let
                            // the rack itself decide when the last repeat has passed, even across long gaps.
                            s.sendEcho = s.sendSpace = 0.0f;
                            k.setCell (c, s);
                        }
                        if (quietFor >= settle && ! k.sounding() && done > settle)
                            break;
                        if (done + 512 >= std::numeric_limits<int>::max() / (2 * flipperplug::DrumKit::numCells))
                        {
                            error = "the kit is too long for one file of 16 slices";
                            break;
                        }
                    }
                    if (! token->load())
                        return;
                    if (error.isNotEmpty())
                        break;
                    length = (int64_t) l.size();
                    while (length > 0 && std::abs (l[(size_t) length - 1]) < 1.0e-5f && std::abs (r[(size_t) length - 1]) < 1.0e-5f)
                        --length;
                    if (length == 0)
                    {
                        length = 1;
                        l.front() = r.front() = 0.0f;
                    }
                    left = l.data();
                    right = r.data();
                }
                else
                {
                    // Read the trimmed sample directly, using the same frame mapping as the drum voice.
                    const double scale = (double) audio.frames() / (double) cell.sample->audio.frames();
                    const auto a = juce::jlimit<int64_t> (0, length - 1, std::llround ((double) cell.settings.start * scale));
                    const auto b = cell.settings.end > 0 ? juce::jlimit<int64_t> (a + 1, length, std::llround ((double) cell.settings.end * scale)) : length;
                    left += a;
                    right += a;
                    length = b - a;
                }
                if (! token->load())
                    return;
                if (! output.add (c, cell.sample->name, left, right, length, *token))
                {
                    error = "the kit could not be saved";
                    break;
                }
            }
            if (error.isEmpty())
                folder = output.finish (*token, error);
        }
        catch (const std::bad_alloc&)
        {
            error = "the file is too large for memory";
        }
        juce::MessageManager::callAsync ([this, token, error, folder, onDone] {
            if (! token->load())
                return;
            --cellJobs;
            if (--wavKitJobs == 0)
                wavKitPool.reset();
            if (onDone)
                onDone (error, folder);
        });
    });
}

void FlipperProcessor::loadCellAudio (int cell, flipper::Audio audio, const juce::String& name)
{
    auto r = flipperplug::loadAudio (std::move (audio), name, {});
    if (r.sample == nullptr)
    {
        error = r.error.isNotEmpty() ? r.error : juce::String ("the file could not be read");
        sendChangeMessage();
        return;
    }
    putInCell (cell, r.sample);
}

bool FlipperProcessor::moveCell (int from, int to, bool copy)
{
    constexpr int n = flipperplug::DrumKit::numCells;
    if (from < 0 || from >= n || to < 0 || to >= n || from == to || kit.sample (from) == nullptr)
        return false;
    tripper::History::Scope one (history);
    keepCellSample (from);
    keepCellSample (to);
    // the kit's own state as the undo history keeps it ("kit id:start:end:norm,...<tab>fx/fx/.../returns"), the two
    // cells' parts swapped (or the one copied), put back the way an undo puts it
    const auto whole = kitExtra();
    auto cells = juce::StringArray::fromTokens (whole.upToFirstOccurrenceOf ("\t", false, false).fromFirstOccurrenceOf ("kit ", false, false), ",", {});
    auto fx = juce::StringArray::fromTokens (whole.fromFirstOccurrenceOf ("\t", false, false), "/", {});
    if (cells.size() < n || fx.size() < n)
        return false;
    if (copy)
    {
        cells.set (to, cells[from]);
        fx.set (to, fx[from]);
    }
    else
    {
        const auto c = cells[to], f = fx[to];
        cells.set (to, cells[from]);
        cells.set (from, c);
        fx.set (to, fx[from]);
        fx.set (from, f);
    }
    const bool fromMuted = kit.isMuted (from), fromSolo = kit.isSolo (from);
    const bool toMuted = kit.isMuted (to), toSolo = kit.isSolo (to);
    restoreKitExtra ("kit " + cells.joinIntoString (",") + "\t" + fx.joinIntoString ("/"));
    if (copy)
    {
        kit.setMuted (to, fromMuted);
        kit.setSolo (to, fromSolo);
    }
    else
    {
        kit.setMuted (to, fromMuted);
        kit.setSolo (to, fromSolo);
        kit.setMuted (from, kit.sample (from) != nullptr && toMuted);
        kit.setSolo (from, kit.sample (from) != nullptr && toSolo);
    }
    // the cell's parameters with it
    for (auto* what : cellParamNames)
    {
        auto* a = apvts.getParameter (cellParamId (from, what));
        auto* b = apvts.getParameter (cellParamId (to, what));
        if (a == nullptr || b == nullptr)
            continue;
        const float va = a->getValue(), vb = b->getValue();
        for (auto [q, v] : { std::pair { b, va }, std::pair { a, copy ? va : vb } })
            if (q->getValue() != v)
            {
                q->beginChangeGesture();
                q->setValueNotifyingHost (v);
                q->endChangeGesture();
            }
    }
    publishKitFx();
    sendChangeMessage();
    return true;
}

void FlipperProcessor::clearCell (int cell)
{
    if (cell >= 0 && cell < flipperplug::DrumKit::numCells)
        putInCell (cell, nullptr);
}

int FlipperProcessor::copySamplerChopsToKit()
{
    const auto s = sample();
    const int total = sliceCount();
    if (s == nullptr || total <= 0)
        return 0;
    const int count = std::min (flipperplug::DrumKit::numCells, total);
    const int eng = (rawEngineE16 != nullptr && rawEngineE16->load() >= 0.5f)
                        ? 4
                        : (rawEngine != nullptr ? juce::jlimit (0, 3, juce::roundToInt (rawEngine->load())) : 0);
    tripper::History::Scope one (history);
    auto setParam = [this] (int cell, const char* what, float realVal) {
        if (auto* q = apvts.getParameter (cellParamId (cell, what)))
        {
            const float n = juce::jlimit (0.0f, 1.0f, q->convertTo0to1 (realVal));
            if (q->getValue() != n)
            {
                q->beginChangeGesture();
                q->setValueNotifyingHost (n);
                q->endChangeGesture();
            }
        }
    };
    for (int c = 0; c < count; ++c)
    {
        const int64_t a = std::max<int64_t> (0, sliceStartFrame (c));
        const int64_t b = std::min<int64_t> (s->audio.frames(), std::max (a + 1, sliceStopFrame (c)));
        const auto sl = sliceSettings (c);
        putInCell (c, s);
        setCellTrim (c, a, b);
        setParam (c, "volume", juce::jlimit (-60.0f, 12.0f, sl.level));
        setParam (c, "pan", 0.0f);
        setParam (c, "pitch", juce::jlimit (-24.0f, 24.0f, (float) sl.tune / 100.0f));
        if (eng == 4)
            setCellE16 (c, true);
        else
        {
            setCellE16 (c, false);
            setParam (c, "engine", (float) eng);
        }
        setParam (c, "attack", juce::jlimit (0.0f, 2000.0f, sl.attack));
        setParam (c, "release", juce::jlimit (0.0f, 5000.0f, sl.release));
        setParam (c, "choke", 1.0f);  // default group 1 so chops choke each other like MPC pads
        setCellReverse (c, sl.reverse);
        kit.setMuted (c, false);
        kit.setSolo (c, false);
    }
    sendChangeMessage();
    return count;
}

// (0.7.0 sweep) a cell's new sample (or none) as one undo step: both samples kept, so undo and redo bring the right
// one back with its own trim and normalize (an undo used to put the old sample's trim and gain on the new one, and a
// clear or a load could not be undone)
void FlipperProcessor::putInCell (int cell, std::shared_ptr<const flipperplug::SampleData> s, std::shared_ptr<const flipper::Source> made)
{
    if (cell < 0 || cell >= flipperplug::DrumKit::numCells)
        return;
    ++cellEdits[(size_t) cell];
    tripper::History::Scope one (history);
    keepCellSample (cell);
    if (s != nullptr)
        keptSamples[s->id] = s;
    resetTrim (cell);
    // Clear stale reverse bit when loading a new sample or clearing a cell
    {
        const uint16_t mask = (uint16_t) (cellReverseBits.load (std::memory_order_relaxed) & ~(1u << cell));
        cellReverseBits.store (mask, std::memory_order_relaxed);
        apvts.state.setProperty ("cellReverse", (int) mask, nullptr);
    }
    if (s == nullptr)
    {
        // Prevent an invisible soloed/muted empty pad from permanently silencing the kit
        kit.setMuted (cell, false);
        kit.setSolo (cell, false);
    }
    if (s != nullptr && s->carriedDb > 0.0f)
        cellNorm[(size_t) cell] = s->carriedDb;  // (0.7.0 loudness: a float file over 0 dBFS, its level back)
    kit.load (cell, std::move (s), std::move (made));
    pruneKept();
    sendChangeMessage();
}

void FlipperProcessor::keepCellSample (int cell)
{
    if (const auto now = kit.sample (cell))
    {
        keptSamples[now->id] = now;
        if (auto src = kit.source (cell))
            keptSources[now->id] = std::move (src);
    }
}

// (0.7.0 round 2) the kept samples that no undo or redo step names any more go (300 cell loads kept 300 samples)
void FlipperProcessor::pruneKept()
{
    std::set<uint64_t> used;
    auto scan = [&used] (const juce::String& extra) {
        if (extra.startsWith ("kit "))
            for (auto& cell : juce::StringArray::fromTokens (extra.upToFirstOccurrenceOf ("\t", false, false).upToFirstOccurrenceOf ("\n", false, false)
                                                                 .fromFirstOccurrenceOf ("kit ", false, false), ",", {}))
                used.insert ((uint64_t) cell.upToFirstOccurrenceOf (":", false, false).getLargeIntValue());
        if (extra.contains ("\nsample "))
            used.insert ((uint64_t) extra.fromFirstOccurrenceOf ("\nsample ", false, false).getLargeIntValue());
    };
    // (0.7.0 outside review) read in place: swapping the stacks out and back dropped what the last push set aside (an
    // edit that changed nothing then lost the redo), and the other A/B slot's samples were not seen (gone when it came
    // back)
    const auto visit = [&scan] (const tripper::History::Values& v) { scan (v.extra); };
    history.forEachState (visit);
    ab.forEachOtherState (visit);
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        if (const auto now = kit.sample (c))
            used.insert (now->id);
    if (const auto s = originalSample())
        used.insert (s->id);
    for (auto it = keptSamples.begin(); it != keptSamples.end();)
        it = used.count (it->first) > 0 ? std::next (it) : keptSamples.erase (it);
    for (auto it = keptSources.begin(); it != keptSources.end();)
        it = keptSamples.count (it->first) > 0 ? std::next (it) : keptSources.erase (it);
    // (0.7.0 outside review) the samples kept only for undo (not the sample nor a cell's now), at most keptCapBytes:
    // past it the oldest undo steps are forgotten until they fit (long files swapped again and again held them all)
    if (keptUndoBytes() > keptCapBytes && history.dropOldest())
        pruneKept();  // (again, without that step)
}

size_t FlipperProcessor::keptUndoBytes() const
{
    std::set<uint64_t> now;
    if (const auto s = originalSample())
        now.insert (s->id);
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        if (const auto s = kit.sample (c))
            now.insert (s->id);
    size_t bytes = 0;
    for (const auto& [id, s] : keptSamples)
        if (now.count (id) == 0)
        {
            bytes += (size_t) s->audio.frames() * (size_t) s->audio.channels() * sizeof (float) + s->flac.getSize();
            if (const auto src = keptSources.find (id); src != keptSources.end() && src->second != nullptr)
                bytes += (size_t) src->second->audio.frames() * (size_t) src->second->audio.channels() * sizeof (float);
        }
    return bytes;
}

std::shared_ptr<const flipperplug::SampleData> FlipperProcessor::cellSample (int cell) const { return kit.sample (cell); }
uint32_t FlipperProcessor::cellHits (int cell) const { return kit.hits (cell); }

int FlipperProcessor::kitCellOf (int note) const
{
    const int cell = note - defaultDrumNote;
    return getDrumView() && cell >= 0 && cell < flipperplug::DrumKit::numCells ? cell : -1;
}

bool FlipperProcessor::kitHasSample() const
{
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        if (kit.loaded (c))
            return true;
    return false;
}

int FlipperProcessor::getZoneStart (Zone z) const
{
    switch (z)
    {
        case Zone::keyswitch: return keyswitchNote.load();
        case Zone::scratch: return scratchNote.load();
        case Zone::fx: return fxNote.load();
        case Zone::drum: return defaultDrumNote;
        case Zone::sampler: break;
    }
    return getBaseNote();
}

void FlipperProcessor::setZoneStart (Zone z, int note)
{
    switch (z)
    {
        case Zone::keyswitch:
            note = juce::jlimit (0, 126, note);
            if (keyswitchNote.load() >= 0)
                keyswitchNote = note;
            apvts.state.setProperty ("zoneKeyswitch", note, nullptr);
            break;
        case Zone::scratch:
            scratchNote = note = juce::jlimit (0, 112, note);
            apvts.state.setProperty ("zoneScratch", note, nullptr);
            break;
        case Zone::fx:
            fxNote = note = juce::jlimit (0, 112, note);
            apvts.state.setProperty ("zoneFx", note, nullptr);
            break;
        case Zone::drum:
        case Zone::sampler: break;
    }
}

// the notes a zone takes (first, past the last); an off zone none
std::pair<int, int> FlipperProcessor::zoneSpan (Zone z) const
{
    if (getDrumView())
        return z == Zone::drum ? std::pair { defaultDrumNote, defaultDrumNote + flipperplug::DrumKit::numCells } : std::pair { 0, 0 };
    if (getExtendedChop() && z != Zone::sampler)
        return { 0, 0 };
    switch (z)
    {
        case Zone::keyswitch: { const int k = keyswitchNote.load(); return k >= 0 ? std::pair { k, k + numKeyswitches } : std::pair { 0, 0 }; }
        case Zone::scratch: { const int s = scratchNote.load(); return scratchZone.load() ? std::pair { s, s + zoneNotes } : std::pair { 0, 0 }; }
        case Zone::fx: { const int f = fxNote.load(); return getFxKeys() == keysOff ? std::pair { 0, 0 } : std::pair { f, f + fxPads }; }
        case Zone::drum: return { 0, 0 };
        case Zone::sampler: break;
    }
    return { getBaseNote(), std::min (128, noteOfPad (sliceCapacity() - 1) + 1) };
}

// whether a zone shares notes with another (the settings mark both)
bool FlipperProcessor::zoneOverlaps (Zone z) const
{
    const auto a = zoneSpan (z);
    if (a.second <= a.first)
        return false;
    for (auto o : { Zone::keyswitch, Zone::scratch, Zone::fx, Zone::drum, Zone::sampler })
        if (o != z)
            if (const auto b = zoneSpan (o); b.second > b.first && a.first < b.second && b.first < a.second)
                return true;
    return false;
}

int FlipperProcessor::scratchZoneBlocker (int start) const
{
    for (auto o : { Zone::keyswitch, Zone::fx, Zone::drum, Zone::sampler })
        if (const auto b = zoneSpan (o); b.second > b.first && start < b.second && b.first < start + zoneNotes)
            return (int) o;
    return -1;
}

int FlipperProcessor::scratchZoneStep (int from, int dir) const
{
    if (dir == 0)
        return from;
    for (int s = from + dir; s >= 0 && s <= 112; s += dir > 0 ? 1 : -1)
        if (scratchZoneBlocker (s) < 0 && (std::abs (dir) == 1 || std::abs (s - from) >= std::abs (dir)))
            return s;
    return from;
}

void FlipperProcessor::setMelodyGlideMs (float ms)
{
    const float clamped = std::isfinite (ms) ? juce::jlimit (0.0f, flipper::Engine::maxMelodyGlideMs, ms) : 0.0f;
    if (std::abs (clamped - melodyGlideMs.load (std::memory_order_relaxed)) < 1.0e-4f)
        return;
    std::optional<tripper::History::Scope> one;
    if (! trimGesture)
        one.emplace (history);
    melodyGlideMs.store (clamped, std::memory_order_relaxed);
    engine.setMelodyGlideMs (clamped);
    apvts.state.setProperty ("melodyGlideMs", (double) clamped, nullptr);
    sendChangeMessage();
}

void FlipperProcessor::setCellReverse (int cell, bool on)
{
    if (cell < 0 || cell >= flipperplug::DrumKit::numCells)
        return;
    const uint16_t bit = (uint16_t) (1u << cell);
    const uint16_t cur = cellReverseBits.load (std::memory_order_relaxed);
    const uint16_t mask = on ? (uint16_t) (cur | bit) : (uint16_t) (cur & ~bit);
    if (mask == cur)
        return;
    std::optional<tripper::History::Scope> one;
    if (! trimGesture)
        one.emplace (history);
    cellReverseBits.store (mask, std::memory_order_relaxed);
    apvts.state.setProperty ("cellReverse", (int) mask, nullptr);
    sendChangeMessage();
}

void FlipperProcessor::setCellE16 (int cell, bool on)
{
    if (cell < 0 || cell >= flipperplug::DrumKit::numCells)
        return;
    const uint16_t bit = (uint16_t) (1u << cell);
    const uint16_t cur = cellE16Bits.load (std::memory_order_relaxed);
    const uint16_t mask = on ? (uint16_t) (cur | bit) : (uint16_t) (cur & ~bit);
    if (mask == cur)
        return;
    std::optional<tripper::History::Scope> one;
    if (! trimGesture)
        one.emplace (history);
    cellE16Bits.store (mask, std::memory_order_relaxed);
    apvts.state.setProperty ("cellE16", (int) mask, nullptr);
    sendChangeMessage();
}

namespace
{
struct FolderSiblingCache
{
    juce::String dirKey;
    juce::uint32 checkedMs = 0;
    juce::Array<juce::File> files;
};

const juce::Array<juce::File>& siblingAudioFilesCached (const juce::String& path, bool forceRefresh)
{
    static const juce::Array<juce::File> empty;
    if (path.isEmpty())
        return empty;
    const juce::File f (path);
    const auto dir = f.getParentDirectory();
    const juce::String dirKey = flipperplug::unicode::nfc (dir.getFullPathName());
    if (dirKey.isEmpty())
        return empty;

    static std::vector<FolderSiblingCache> cache;
    const juce::uint32 now = juce::Time::getMillisecondCounter();
    for (auto& e : cache)
        if (e.dirKey == dirKey)
        {
            if (! forceRefresh && (now - e.checkedMs) < 2500u)
                return e.files;
            e.files.clearQuick();
            if (dir.isDirectory())
            {
                for (const auto& entry : dir.findChildFiles (juce::File::findFiles, false,
                                                             "*.wav;*.wave;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a;*.caf;*.opus"))
                    if (! entry.isHidden())
                        e.files.add (entry);
                e.files.sort();
            }
            e.checkedMs = now;
            return e.files;
        }

    FolderSiblingCache fresh;
    fresh.dirKey = dirKey;
    fresh.checkedMs = now;
    if (dir.isDirectory())
    {
        for (const auto& entry : dir.findChildFiles (juce::File::findFiles, false,
                                                     "*.wav;*.wave;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a;*.caf;*.opus"))
            if (! entry.isHidden())
                fresh.files.add (entry);
        fresh.files.sort();
    }
    if (cache.size() >= 12)
        cache.erase (cache.begin());
    cache.push_back (std::move (fresh));
    return cache.back().files;
}

int indexOfSiblingFile (const juce::Array<juce::File>& files, const juce::String& path)
{
    const auto target = flipperplug::unicode::nfc (juce::File (path).getFullPathName());
    for (int i = 0; i < files.size(); ++i)
        if (flipperplug::unicode::nfc (files[i].getFullPathName()) == target)
            return i;
    return 0;
}
} // namespace

bool FlipperProcessor::canStepSampleInFolder() const
{
    const auto s = sample();
    return s != nullptr && s->path.isNotEmpty() && siblingAudioFilesCached (s->path, false).size() > 1;
}

bool FlipperProcessor::stepSampleInFolder (int dir)
{
    const auto s = sample();
    if (s == nullptr || s->path.isEmpty() || dir == 0)
        return false;
    const auto& files = siblingAudioFilesCached (s->path, true);
    if (files.size() <= 1)
        return false;
    const int idx = indexOfSiblingFile (files, s->path);
    const int next = (idx + (dir > 0 ? 1 : -1) + files.size()) % files.size();
    loadFile (files[next]);
    return true;
}

bool FlipperProcessor::canStepCellInFolder (int cell) const
{
    const auto s = cellSample (cell);
    return s != nullptr && s->path.isNotEmpty() && siblingAudioFilesCached (s->path, false).size() > 1;
}

bool FlipperProcessor::stepCellInFolder (int cell, int dir, std::function<void (const juce::String&)> onError, std::function<void()> onDone)
{
    const auto s = cellSample (cell);
    if (s == nullptr || s->path.isEmpty() || dir == 0)
        return false;
    const auto& files = siblingAudioFilesCached (s->path, true);
    if (files.size() <= 1)
        return false;
    const int idx = indexOfSiblingFile (files, s->path);
    const int next = (idx + (dir > 0 ? 1 : -1) + files.size()) % files.size();
    if (onError || onDone)
    {
        loadCellsAsync ({ files[next].getFullPathName() }, cell, std::move (onError), std::move (onDone));
        return true;
    }
    return loadCell (cell, files[next]).isEmpty();
}

juce::File FlipperProcessor::fxPresetsFolder()
{
    const auto f = flipperplug::folder::sub ("fx");
    f.createDirectory();
    return f;
}

juce::Array<juce::File> FlipperProcessor::listFxPresets()
{
    auto files = fxPresetsFolder().findChildFiles (juce::File::findFiles, false, "*.flipfx");
    files.sort();
    return files;
}

const char* FlipperProcessor::factoryFxPresetName (int index)
{
    static constexpr const char* names[numFactoryFxPresets] {
        "warm 1200", "lo-fi cassette", "sfc 16-bit chip", "dub echo room", "dreamy tripper", "punchy boom-bap"
    };
    return index >= 0 && index < numFactoryFxPresets ? names[index] : "";
}

uint64_t FlipperProcessor::fxParamsHash() const
{
    uint64_t h = 14695981039346656037ull;
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->paramID.startsWith ("fx_"))
            {
                const int q = juce::roundToInt (rp->getValue() * 10000.0f);
                h ^= (uint64_t) (uint32_t) q;
                h *= 1099511628211ull;
            }
    return h;
}

juce::String FlipperProcessor::getFxPresetName() const
{
    if (fxPresetName.isEmpty())
        return {};
    bool allDefault = true;
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->paramID.startsWith ("fx_") && std::abs (rp->getValue() - rp->getDefaultValue()) > 1.0e-4f)
            {
                allDefault = false;
                break;
            }
    if (allDefault)
        return {};
    return fxParamsHash() == fxPresetHash ? fxPresetName : (fxPresetName + " *");
}

bool FlipperProcessor::saveFxPreset (const juce::String& rawName)
{
    if (rawName.trim().isEmpty())
        return false;
    const auto clean = flipperplug::unicode::legalFileName (rawName.trim());
    juce::String lines;
    lines << "# flipper fx preset\n";
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->paramID.startsWith ("fx_"))
                lines << rp->paramID << "=" << juce::String (rp->convertFrom0to1 (rp->getValue()), 6) << "\n";
    const auto file = fxPresetsFolder().getChildFile (clean + ".flipfx");
    if (! flipperplug::files::replaceText (file, lines))
        return false;
    fxPresetName = clean;
    fxPresetHash = fxParamsHash();
    sendChangeMessage();
    return true;
}

bool FlipperProcessor::loadFxPreset (const juce::File& file)
{
    // Validate the entire file before touching a gesture, a held pad or the undo stack.
    // Older presets may omit later controls. Future fx_* keys are safe to skip.
    const auto size = file.getSize();
    juce::MemoryBlock raw;
    if (size <= 0 || size > 256 * 1024 || ! file.loadFileAsData (raw) || raw.getSize() != (size_t) size
        || std::memchr (raw.getData(), 0, raw.getSize()) != nullptr
        || ! juce::CharPointer_UTF8::isValidString ((const char*) raw.getData(), (int) size))
        return false;
    auto lines = juce::StringArray::fromLines (raw.toString());
    if (lines.size() > 2048)
        return false;
    std::set<juce::String> seen;
    std::vector<std::pair<juce::String, float>> values;
    for (auto line : lines)
    {
        line = line.trim();
        if (line.isEmpty() || line.startsWithChar ('#'))
            continue;
        const auto id = line.upToFirstOccurrenceOf ("=", false, false).trim();
        const auto text = line.fromFirstOccurrenceOf ("=", false, false).trim();
        if (! id.startsWith ("fx_") || id.length() > 100 || ! seen.insert (id).second
            || text.isEmpty() || text.length() > 48)
            return false;
        const char* c = text.toRawUTF8();
        const auto digits = [&c] {
            const auto first = c;
            while (*c >= '0' && *c <= '9') ++c;
            return c - first;
        };
        if (*c == '+' || *c == '-') ++c;
        auto count = digits();
        if (*c == '.') { ++c; count += digits(); }
        if (count == 0)
            return false;
        if (*c == 'e' || *c == 'E')
        {
            ++c;
            if (*c == '+' || *c == '-') ++c;
            const auto exponent = digits();
            if (exponent < 1 || exponent > 3)
                return false;
        }
        const float v = text.getFloatValue();
        if (*c != 0 || ! std::isfinite (v))
            return false;
        if (auto* rp = apvts.getParameter (id))
        {
            const auto& range = rp->getNormalisableRange();
            if ((v < range.start - 1.0e-5f || v > range.end + 1.0e-5f) && ! (id == "fx_echo_mode" && v == 3.0f))
                return false;
            values.emplace_back (id, v);
        }
    }
    if (values.empty())
        return false;
    invalidateXyFxHold();
    tripper::History::Scope one (history);
    auto setOne = [this] (const char* pid, float realVal) {
        if (auto* rp = apvts.getParameter (pid))
        {
            const float norm = rp->convertTo0to1 (realVal);
            if (std::abs (rp->getValue() - norm) > 1.0e-5f)
            {
                rp->beginChangeGesture();
                rp->setValueNotifyingHost (norm);
                rp->endChangeGesture();
            }
        }
    };
    setOne ("xy_active", 0.0f);
    setOne ("fx_tape_wow", 0.0f);
    setOne ("fx_tape_flutter", 0.0f);
    setOne ("fx_crush_mode", 0.0f);
    setOne ("fx_crush_output", 0.0f);
    bool hasEchoChip = false;
    bool migrateChip = false;
    for (const auto& [id, v] : values)
    {
        if (id == "fx_echo_chip")
            hasEchoChip = true;
        if (id == "fx_echo_mode" && v >= 2.5f)
        {
            migrateChip = true;
            setOne ("fx_echo_mode", 0.0f);
            setOne ("fx_echo_chip", 1.0f);
            continue;
        }
        if (id.startsWith ("fx_"))
            setOne (id.toRawUTF8(), v);
    }
    if (! hasEchoChip && ! migrateChip)
        setOne ("fx_echo_chip", 0.0f);
    fxPresetName = flipperplug::unicode::nfc (file.getFileNameWithoutExtension());
    fxPresetHash = fxParamsHash();
    sendChangeMessage();
    return true;
}

void FlipperProcessor::applyFactoryFxPreset (int index)
{
    if (index < 0 || index >= numFactoryFxPresets)
        return;
    invalidateXyFxHold();
    tripper::History::Scope one (history);
    auto set = [this] (const char* id, float realVal) {
        if (auto* rp = apvts.getParameter (id))
        {
            const float norm = rp->convertTo0to1 (realVal);
            if (std::abs (rp->getValue() - norm) > 1.0e-5f)
            {
                rp->beginChangeGesture();
                rp->setValueNotifyingHost (norm);
                rp->endChangeGesture();
            }
        }
    };
    // Reset ALL fx_* parameters (big knobs, lamps, and detail parameters) cleanly to defaults first
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->paramID.startsWith ("fx_"))
            {
                const float def = rp->getDefaultValue();
                if (std::abs (rp->getValue() - def) > 1.0e-5f)
                {
                    rp->beginChangeGesture();
                    rp->setValueNotifyingHost (def);
                    rp->endChangeGesture();
                }
            }
    set ("xy_active", 0.0f);
    set ("fx_on", 1.0f);
    set ("fx_all", 1.0f);
    switch (index)
    {
        case 0:  // warm 1200
            set ("fx_punch_on", 1.0f); set ("fx_punch", 0.35f); set ("fx_punch_mode", 1.0f); set ("fx_punch_snap", 0.45f);
            set ("fx_crush_on", 1.0f); set ("fx_crush", 0.22f); set ("fx_crush_bits", 12.0f); set ("fx_crush_rate", 0.28f);
            set ("fx_tape_on", 1.0f);  set ("fx_tape", 0.30f);
            set ("fx_space_on", 1.0f); set ("fx_space", 0.14f); set ("fx_space_model", 0.0f); set ("fx_space_decay", 0.35f);
            break;
        case 1:  // lo-fi cassette
            set ("fx_filter_on", 1.0f); set ("fx_filter", 0.28f); set ("fx_filter_type", 0.0f); set ("fx_filter_reso", 0.18f);
            set ("fx_tape_on", 1.0f);   set ("fx_tape", 0.62f); set ("fx_tape_flux", 0.45f);
            set ("fx_noise_on", 1.0f);  set ("fx_noise", 0.25f); set ("fx_noise_type", 0.0f);
            set ("fx_echo_on", 1.0f);   set ("fx_echo", 0.26f); set ("fx_echo_mode", 0.0f); set ("fx_echo_chip", 0.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 5.0f); set ("fx_echo_repeats", 0.38f);
            break;
        case 2:  // sfc 16-bit chip
            set ("fx_crush_on", 1.0f); set ("fx_crush", 0.18f); set ("fx_crush_bits", 11.0f); set ("fx_crush_rate", 0.22f);
            set ("fx_echo_on", 1.0f);  set ("fx_echo", 0.44f); set ("fx_echo_mode", 0.0f); set ("fx_echo_chip", 1.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 3.0f); set ("fx_echo_repeats", 0.56f); set ("fx_echo_tone", -0.20f);
            set ("fx_space_on", 1.0f); set ("fx_space", 0.22f); set ("fx_space_model", 3.0f); set ("fx_space_decay", 0.45f);
            break;
        case 3:  // dub echo room
            set ("fx_distort_on", 1.0f); set ("fx_distort", 0.24f); set ("fx_distort_type", 0.0f); set ("fx_distort_tone", -0.15f);
            set ("fx_echo_on", 1.0f);    set ("fx_echo", 0.48f); set ("fx_echo_mode", 1.0f); set ("fx_echo_chip", 0.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 5.0f); set ("fx_echo_repeats", 0.62f); set ("fx_echo_pingpong", 1.0f); set ("fx_echo_tone", -0.35f);
            set ("fx_space_on", 1.0f);   set ("fx_space", 0.28f); set ("fx_space_model", 0.0f); set ("fx_space_decay", 0.55f);
            break;
        case 4:  // dreamy tripper
            set ("fx_chorus_on", 1.0f); set ("fx_chorus", 0.42f); set ("fx_chorus_speed", 0.35f); set ("fx_chorus_range", 0.60f);
            set ("fx_echo_on", 1.0f);   set ("fx_echo", 0.36f); set ("fx_echo_mode", 2.0f); set ("fx_echo_chip", 0.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 6.0f); set ("fx_echo_repeats", 0.52f); set ("fx_echo_grain_pitch", 12.0f);
            set ("fx_space_on", 1.0f);  set ("fx_space", 0.48f); set ("fx_space_model", 2.0f); set ("fx_space_decay", 0.72f); set ("fx_space_stereo", 1.45f);
            break;
        case 5:  // punchy boom-bap
            set ("fx_punch_on", 1.0f);   set ("fx_punch", 0.58f); set ("fx_punch_mode", 1.0f); set ("fx_punch_snap", 0.65f); set ("fx_punch_mix", 0.85f);
            set ("fx_distort_on", 1.0f); set ("fx_distort", 0.32f); set ("fx_distort_type", 1.0f); set ("fx_distort_tone", 0.15f);
            set ("fx_tape_on", 1.0f);    set ("fx_tape", 0.25f);
            set ("fx_all_input", 0.22f);
            break;
    }
    fxPresetName = factoryFxPresetName (index);
    fxPresetHash = fxParamsHash();
    sendChangeMessage();
}

const std::vector<FlipperProcessor::FxCategoryPreset>& FlipperProcessor::fxCategoryPresets()
{
    static const std::vector<FxCategoryPreset> list {
        // distortion
        { 301, "distortion",     "warm tube drive" },
        { 302, "distortion",     "vinyl soft sat" },
        { 303, "distortion",     "gritty fuzz" },
        { 304, "distortion",     "hard clip punch" },
        { 305, "distortion",     "wavefold synth" },
        // delay / echo
        { 311, "delay / echo",   "1/4 tape delay" },
        { 312, "delay / echo",   "1/8d ping-pong" },
        { 313, "delay / echo",   "1/8 dub throw" },
        { 314, "delay / echo",   "1/16 slapback" },
        { 315, "delay / echo",   "spc chip echo" },
        { 316, "delay / echo",   "shimmer grain +12 st" },
        // reverb / space
        { 321, "reverb / space", "tight drum room" },
        { 322, "reverb / space", "warm studio hall" },
        { 323, "reverb / space", "infinite galaxy" },
        { 324, "reverb / space", "airy light verb" },
        { 325, "reverb / space", "lo-fi tiny box" },
        // filter & punch
        { 331, "filter & punch", "24 dB ladder warm LP" },
        { 332, "filter & punch", "DJ telephone BP" },
        { 333, "filter & punch", "crisp boom-bap punch" },
        { 334, "filter & punch", "heavy feedback slam" },
        // lo-fi & color
        { 341, "lo-fi & color",  "12-bit gritty crush" },
        { 342, "lo-fi & color",  "worn tape wobble" },
        { 343, "lo-fi & color",  "wide stereo chorus" },
        { 344, "lo-fi & color",  "vinyl dust & warmth" },
    };
    return list;
}

void FlipperProcessor::applyFxCategoryPreset (int id)
{
    invalidateXyFxHold();
    tripper::History::Scope one (history);
    auto set = [this] (const char* pid, float realVal) {
        if (auto* rp = apvts.getParameter (pid))
        {
            const float norm = rp->convertTo0to1 (realVal);
            if (std::abs (rp->getValue() - norm) > 1.0e-5f)
            {
                rp->beginChangeGesture();
                rp->setValueNotifyingHost (norm);
                rp->endChangeGesture();
            }
        }
    };
    // Modular layering: only updates & lights the target FX slot(s) without erasing other active effects!
    set ("xy_active", 0.0f);
    set ("fx_on", 1.0f);
    if (auto* master = apvts.getParameter ("fx_all"); master != nullptr && master->getValue() <= 0.001f)
        set ("fx_all", 1.0f);
    switch (id)
    {
        // distortion
        case 301: set ("fx_distort_on", 1.0f); set ("fx_distort_type", 1.0f); set ("fx_distort", 0.36f); set ("fx_distort_tone", -0.10f); set ("fx_distort_mix", 0.85f); break;
        case 302: set ("fx_distort_on", 1.0f); set ("fx_distort_type", 0.0f); set ("fx_distort", 0.28f); set ("fx_distort_tone", -0.20f); set ("fx_distort_mix", 1.0f); break;
        case 303: set ("fx_distort_on", 1.0f); set ("fx_distort_type", 2.0f); set ("fx_distort", 0.55f); set ("fx_distort_tone", 0.10f);  set ("fx_distort_mix", 0.72f); break;
        case 304: set ("fx_distort_on", 1.0f); set ("fx_distort_type", 3.0f); set ("fx_distort", 0.42f); set ("fx_distort_tone", 0.15f);  set ("fx_distort_mix", 0.80f); break;
        case 305: set ("fx_distort_on", 1.0f); set ("fx_distort_type", 4.0f); set ("fx_distort", 0.48f); set ("fx_distort_tone", 0.05f);  set ("fx_distort_mix", 0.65f); break;
        // delay / echo (Rack.cpp echoTime indices: 0=1/16, 1=1/8t, 2=1/16., 3=1/8, 4=1/4t, 5=1/8., 6=1/4, 7=1/4., 8=1/2, 9=1 bar; fx_echo_sync: 0=sync, 1=ms)
        case 311: set ("fx_echo_on", 1.0f); set ("fx_echo_mode", 0.0f); set ("fx_echo_chip", 0.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 6.0f); set ("fx_echo", 0.38f); set ("fx_echo_repeats", 0.46f); set ("fx_echo_tone", -0.25f); break;
        case 312: set ("fx_echo_on", 1.0f); set ("fx_echo_mode", 1.0f); set ("fx_echo_chip", 0.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 5.0f); set ("fx_echo", 0.42f); set ("fx_echo_repeats", 0.55f); set ("fx_echo_pingpong", 1.0f); set ("fx_echo_tone", -0.15f); break;
        case 313: set ("fx_echo_on", 1.0f); set ("fx_echo_mode", 0.0f); set ("fx_echo_chip", 0.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 3.0f); set ("fx_echo", 0.52f); set ("fx_echo_repeats", 0.66f); set ("fx_echo_tone", -0.40f); break;
        case 314: set ("fx_echo_on", 1.0f); set ("fx_echo_mode", 1.0f); set ("fx_echo_chip", 0.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 0.0f); set ("fx_echo", 0.32f); set ("fx_echo_repeats", 0.24f); set ("fx_echo_pingpong", 0.0f); set ("fx_echo_tone", 0.0f); break;
        case 315: set ("fx_echo_on", 1.0f); set ("fx_echo_mode", 0.0f); set ("fx_echo_chip", 1.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 3.0f); set ("fx_echo", 0.46f); set ("fx_echo_repeats", 0.58f); set ("fx_echo_tone", -0.22f); break;
        case 316: set ("fx_echo_on", 1.0f); set ("fx_echo_mode", 2.0f); set ("fx_echo_chip", 0.0f); set ("fx_echo_sync", 0.0f); set ("fx_echo_time", 6.0f); set ("fx_echo", 0.40f); set ("fx_echo_repeats", 0.54f); set ("fx_echo_grain_pitch", 12.0f); set ("fx_echo_grain_rev", 0.0f); break;
        // reverb / space
        case 321: set ("fx_space_on", 1.0f); set ("fx_space_model", 0.0f); set ("fx_space", 0.24f); set ("fx_space_decay", 0.32f); set ("fx_space_predelay", 8.0f);  set ("fx_space_stereo", 1.0f); break;
        case 322: set ("fx_space_on", 1.0f); set ("fx_space_model", 1.0f); set ("fx_space", 0.36f); set ("fx_space_decay", 0.58f); set ("fx_space_predelay", 18.0f); set ("fx_space_stereo", 1.25f); break;
        case 323: set ("fx_space_on", 1.0f); set ("fx_space_model", 2.0f); set ("fx_space", 0.52f); set ("fx_space_decay", 0.80f); set ("fx_space_predelay", 24.0f); set ("fx_space_stereo", 1.55f); break;
        case 324: set ("fx_space_on", 1.0f); set ("fx_space_model", 3.0f); set ("fx_space", 0.32f); set ("fx_space_decay", 0.48f); set ("fx_space_predelay", 12.0f); set ("fx_space_stereo", 1.20f); break;
        case 325: set ("fx_space_on", 1.0f); set ("fx_space_model", 4.0f); set ("fx_space", 0.34f); set ("fx_space_decay", 0.36f); set ("fx_space_predelay", 0.0f);  set ("fx_space_stereo", 0.85f); break;
        // filter & punch
        case 331: set ("fx_filter_on", 1.0f); set ("fx_filter_type", 0.0f); set ("fx_filter_slope", 1.0f); set ("fx_filter_circuit", 1.0f); set ("fx_filter", 0.36f); set ("fx_filter_reso", 0.28f); break;
        case 332: set ("fx_filter_on", 1.0f); set ("fx_filter_type", 1.0f); set ("fx_filter_slope", 0.0f); set ("fx_filter_circuit", 0.0f); set ("fx_filter", 0.52f); set ("fx_filter_reso", 0.38f); break;
        case 333: set ("fx_punch_on", 1.0f);  set ("fx_punch_mode", 0.0f); set ("fx_punch", 0.48f); set ("fx_punch_snap", 0.62f); set ("fx_punch_mix", 0.90f); break;
        case 334: set ("fx_punch_on", 1.0f);  set ("fx_punch_mode", 1.0f); set ("fx_punch", 0.66f); set ("fx_punch_snap", 0.72f); set ("fx_punch_mix", 0.85f); break;
        // lo-fi & color
        case 341: set ("fx_crush_on", 1.0f);  set ("fx_crush", 0.30f); set ("fx_crush_bits", 12.0f); set ("fx_crush_rate", 0.32f); set ("fx_crush_mix", 0.85f); break;
        case 342: set ("fx_tape_on", 1.0f);   set ("fx_tape", 0.58f);  set ("fx_tape_flux", 0.52f); break;
        case 343: set ("fx_chorus_on", 1.0f); set ("fx_chorus", 0.46f); set ("fx_chorus_speed", 0.32f); set ("fx_chorus_range", 0.64f); break;
        case 344: set ("fx_noise_on", 1.0f);  set ("fx_noise_type", 2.0f); set ("fx_noise", 0.55f); set ("fx_tape_on", 1.0f); set ("fx_tape", 0.32f); break;
        default: return;
    }
    for (const auto& p : fxCategoryPresets())
        if (p.id == id)
        {
            fxPresetName = p.name;
            break;
        }
    fxPresetHash = fxParamsHash();
    sendChangeMessage();
}

bool FlipperProcessor::stepFxPreset (int delta)
{
    if (delta == 0)
        return false;
    struct Entry { int kind; int idx; juce::String name; juce::File file; };  // kind: 0=factory full, 1=category, 2=user
    std::vector<Entry> all;
    for (int i = 0; i < numFactoryFxPresets; ++i)
        all.push_back ({ 0, i, juce::String (factoryFxPresetName (i)), {} });
    for (const auto& p : fxCategoryPresets())
        all.push_back ({ 1, p.id, juce::String (p.name), {} });
    const auto userFiles = listFxPresets();
    for (int i = 0; i < userFiles.size(); ++i)
        all.push_back ({ 2, i, flipperplug::unicode::nfc (userFiles[i].getFileNameWithoutExtension()), userFiles[i] });
    if (all.empty())
        return false;
    const auto cur = fxPresetName.trimCharactersAtEnd (" *");
    int at = -1;
    for (int i = 0; i < (int) all.size(); ++i)
        if (all[(size_t) i].name == cur)
        {
            at = i;
            break;
        }
    const int n = (int) all.size();
    const int next = at < 0 ? (delta > 0 ? 0 : n - 1) : (int) (((juce::int64) at + delta % n + n) % n);
    const auto& target = all[(size_t) next];
    if (target.kind == 0)
        applyFactoryFxPreset (target.idx);
    else if (target.kind == 1)
    {
        // Reset rack cleanly inside one Undo step so stepping through category presets never piles effects on top of each other
        tripper::History::Scope one (history);
        resetFxRackToDefault();
        applyFxCategoryPreset (target.idx);
    }
    else
        return loadFxPreset (target.file);
    return true;
}

void FlipperProcessor::resetFxRackToDefault()
{
    invalidateXyFxHold();
    // Delegate rack.releasePads() and scratchPadsLit cleanup safely to the audio thread (zero data race!)
    fxResetPending.store (true, std::memory_order_release);
    tripper::History::Scope one (history);
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (rp->paramID.startsWith ("fx_") || rp->paramID.startsWith ("xy_")
                || rp->paramID == "strip_repeat" || rp->paramID == "strip_filter" || rp->paramID == "strip_filter_pos")
            {
                const float def = rp->getDefaultValue();
                if (std::abs (rp->getValue() - def) > 1.0e-5f)
                {
                    rp->beginChangeGesture();
                    rp->setValueNotifyingHost (def);
                    rp->endChangeGesture();
                }
            }
    fxPresetName = {};
    fxPresetHash = 0;
    sendChangeMessage();
}
