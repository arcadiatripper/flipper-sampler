// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// compat_gen: makes the compatibility fixtures (tests/fixtures/compat/) from an OLD flipper's own processor.
// Not built by this version's CMake: it is compiled inside a worktree of the old version, so what it writes is what
// that version really saved and really played. One source for every version from 0.2.6 on (the API it uses is
// the same in all of them); a scene only sets the parameters that version has.
//
//   git worktree add --detach /private/tmp/.../v064 939fde2      (an old version; third_party/JUCE linked in)
//   cp tools/compat_gen.cpp /private/tmp/.../v064/tools/
//   echo 'flipper_tool(flipper_compatgen tools/compat_gen.cpp)' >> /private/tmp/.../v064/CMakeLists.txt
//   (the drum branch: also  target_compile_definitions(flipper_compatgen PRIVATE COMPAT_DRUM=1), and COMPAT_DRUM_EARLY=1
//   for 7998813, the first .flipkit)
//   cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build flipper_compatgen
//   build/flipper_compatgen_artefacts/Release/flipper_compatgen params > params.txt
//   build/flipper_compatgen_artefacts/Release/flipper_compatgen make <out folder> <engine> ["name:kind:id=value,...;..."]
//   (tools/compat_fixtures.sh: every version's line as the fixtures were made)
//
// "make" writes a fixture for each of: "project" (the plugin's state, as a host saves it), "flip" (saveFlip's file),
// (drum) "kit" (saveKit's .flipkit), and each extra named on the command line (a project or flip with settings
// changed: the decided changes, played on purpose):
//   <name>.state / .flip / .flipkit   what the old version saved (the sample inside it, FLAC)
//   render_<name>.flac        what a fresh processor of that version played after opening it (16-bit, scaled by
//                             info.txt's "<name>.scale" so the peak sits near full scale)
//   notes_<name>.txt          the MIDI it played: frame, note, velocity (0 = off), channel
//   params_<name>.txt         every parameter's value (normalised) in the old version after opening it
//   info.txt                  version, render length, block, rate, each fixture's kind, file and scale, and the old
//                             version's own checks (reopened against the processor that made it; two renders alike)

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../plugin/Source/PluginProcessor.h"
#include "../plugin/Source/UserSettings.h"

#include <cmath>
#include <cstdio>
#include <numbers>
#include <random>

namespace
{
constexpr double hostRate = 48000.0;
constexpr int block = 512;
constexpr double renderSeconds = 0.9;

using Out = std::vector<std::vector<float>>;

struct Ev
{
    int64_t frame;
    int note, velocity, channel;  // velocity 0: note off
};

struct Head final : public juce::AudioPlayHead
{
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm (100.0);
        info.setIsPlaying (false);
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
        return info;
    }
} head;

// on a 12-bit grid of the 24-bit FLAC a state or flip keeps (JUCE writes x * 0x7fffff, or 0x800000 under 0): its low bits all zero, so
// the file stays small
float grid (double x, double steps = 2048.0)
{
    const double q = std::round (juce::jlimit (-1.0, 1.0 - 1.0 / steps, x) * steps) * (8388608.0 / steps);
    return (float) (q / (q < 0.0 ? 8388608.0 : 8388607.0));  // (JUCE: negative values by 0x800000)
}

// 0.4 s at 32 kHz (the engine resamples it to the host's 48 kHz), stereo or mono: a kick, a snare, hats, a chord, a
// tone that glides (generated: no recorded audio)
flipper::Audio makeSample (unsigned seed, int channels)
{
    const double sr = 32000.0;
    const auto n = (int64_t) (0.4 * sr);
    flipper::Audio a (channels, n, sr);
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> noise (-1.0, 1.0);
    for (int64_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const double q = std::fmod (t, 0.1);  // a hit every 100 ms
        const int hit = (int) (t / 0.1);
        double x = 0.0;
        if (hit % 2 == 0)
            x += 0.7 * std::sin (2.0 * std::numbers::pi * (48.0 + 110.0 * std::exp (-q * 35.0)) * q) * std::exp (-q * 11.0);
        else
            x += 0.45 * noise (rng) * std::exp (-q * 25.0) + 0.2 * std::sin (2.0 * std::numbers::pi * 190.0 * q) * std::exp (-q * 20.0);
        x += 0.08 * noise (rng) * std::exp (-std::fmod (t, 0.05) * 120.0);
        for (double f : { 220.0, 277.18, 329.63 })
            x += 0.05 * std::sin (2.0 * std::numbers::pi * f * t);
        const double r = x * 0.85 + 0.06 * std::sin (2.0 * std::numbers::pi * (500.0 + 300.0 * t) * t);
        a.data[0][(size_t) i] = grid (x);
        if (channels > 1)
            a.data[1][(size_t) i] = grid (r);
    }
    return a;
}

// a drum hit (the kit's cells)
flipper::Audio makeHit (double hz, double seconds, double decay, double noiseAmount, unsigned seed)
{
    const double sr = 32000.0;
    flipper::Audio a (1, (int64_t) (seconds * sr), sr);
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> noise (-1.0, 1.0);
    for (int64_t i = 0; i < a.frames(); ++i)
    {
        const double t = (double) i / sr;
        const double env = std::exp (-t * decay);
        a.data[0][(size_t) i] = grid (0.8 * env * ((1.0 - noiseAmount) * std::sin (2.0 * std::numbers::pi * hz * (1.0 + 0.5 * std::exp (-t * 40.0)) * t)
                                                      + noiseAmount * noise (rng)), 256.0);  // (8 bits: a drum hit)
    }
    return a;
}

std::unique_ptr<FlipperProcessor> makeProcessor()
{
    auto p = std::make_unique<FlipperProcessor>();
    p->setPlayConfigDetails (0, 2, hostRate, block);
    p->setNonRealtime (true);
    p->setPlayHead (&head);
    p->prepareToPlay (hostRate, block);
    return p;
}

bool has (FlipperProcessor& p, const juce::String& id) { return p.apvts.getParameter (id) != nullptr; }

juce::StringArray setLog;
void set (FlipperProcessor& p, const juce::String& id, float realValue)
{
    if (auto* q = p.apvts.getParameter (id))
    {
        q->setValueNotifyingHost (q->convertTo0to1 (realValue));
        setLog.add (id + "=" + juce::String (realValue));
    }
}
void setIf (FlipperProcessor& p, const juce::String& id, float v) { if (has (p, id)) set (p, id, v); }

// a choice parameter by its label (as the version names it), else nothing
bool setChoice (FlipperProcessor& p, const juce::String& id, const juce::StringArray& labels)
{
    if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (id)))
        for (auto& l : labels)
            if (const int k = c->choices.indexOf (l, true); k >= 0)
            {
                c->setValueNotifyingHost (c->convertTo0to1 ((float) k));
                setLog.add (id + "=" + l);
                return true;
            }
    return false;
}

Out render (FlipperProcessor& p, const std::vector<Ev>& events, int64_t frames)
{
    Out out (2, std::vector<float> ((size_t) frames, 0.0f));
    std::vector<float> l (block), r (block);
    float* chans[2] = { l.data(), r.data() };
    juce::MidiBuffer midi;
    for (int64_t pos = 0; pos < frames; pos += block)
    {
        const int n = (int) std::min<int64_t> (block, frames - pos);
        midi.clear();
        for (auto& e : events)
            if (e.frame >= pos && e.frame < pos + n)
                midi.addEvent (e.velocity > 0 ? juce::MidiMessage::noteOn (e.channel, e.note, (juce::uint8) e.velocity)
                                              : juce::MidiMessage::noteOff (e.channel, e.note),
                               (int) (e.frame - pos));
        juce::AudioBuffer<float> buf (chans, 2, n);
        buf.clear();
        p.processBlock (buf, midi);
        for (int c = 0; c < 2; ++c)
            std::copy (chans[c], chans[c] + n, out[(size_t) c].begin() + pos);
    }
    return out;
}

double maxDiff (const Out& a, const Out& b)
{
    double d = 0.0;
    for (size_t c = 0; c < 2; ++c)
        for (size_t i = 0; i < a[c].size() && i < b[c].size(); ++i)
            d = std::max (d, (double) std::abs (a[c][i] - b[c][i]));
    return d;
}
double peakOf (const Out& a)
{
    double p = 0.0;
    for (auto& ch : a)
        for (float v : ch)
            p = std::max (p, (double) std::abs (v));
    return p;
}

// 16-bit FLAC, scaled so the peak sits at 0.9 (the scale goes in info.txt)
double writeRender (const juce::File& f, const Out& o)
{
    const double pk = peakOf (o);
    const double scale = pk > 1.0e-9 ? 0.9 / pk : 1.0;
    juce::AudioBuffer<float> buf (2, (int) o[0].size());
    for (int c = 0; c < 2; ++c)
        for (size_t i = 0; i < o[(size_t) c].size(); ++i)
            buf.setSample (c, (int) i, (float) (o[(size_t) c][i] * scale));
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream> (f);
    juce::FlacAudioFormat flac;
    auto w = flac.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (hostRate).withNumChannels (2).withBitsPerSample (16)
                                            .withQualityOptionIndex (5));
    if (w == nullptr || ! w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples()))
    {
        std::printf ("could not write %s\n", f.getFullPathName().toRawUTF8());
        std::exit (1);
    }
    return scale;
}

juce::String notesText (const std::vector<Ev>& ev)
{
    juce::String t;
    for (auto& e : ev)
        t << juce::String (e.frame) << " " << e.note << " " << e.velocity << " " << e.channel << "\n";
    return t;
}

void dumpParams()
{
    auto p = makeProcessor();
    int index = 0;
    std::printf ("# flipper %s parameters, in the processor's order (getParameters())\n", FLIPPER_VERSION);
    std::printf ("# index\tid\tversionHint\tname\tkind\tstart\tend\tinterval\tskew\tsteps\tdefault\tdefaultNormalised\tchoices\n");
    for (auto* q : p->getParameters())
    {
        auto* r = dynamic_cast<juce::RangedAudioParameter*> (q);
        if (r == nullptr)
            continue;
        const auto& range = r->getNormalisableRange();
        const char* kind = dynamic_cast<juce::AudioParameterBool*> (r) != nullptr ? "bool"
                           : dynamic_cast<juce::AudioParameterChoice*> (r) != nullptr ? "choice"
                           : dynamic_cast<juce::AudioParameterInt*> (r) != nullptr ? "int" : "float";
        const auto* ch = dynamic_cast<juce::AudioParameterChoice*> (r);
        const auto choices = ch != nullptr ? ch->choices.joinIntoString ("|") : juce::String ("-");
        std::printf ("%d\t%s\t%d\t%s\t%s\t%.9g\t%.9g\t%.9g\t%.9g\t%d\t%.9g\t%.9g\t%s\n", index++, r->getParameterID().toRawUTF8(), r->getVersionHint(),
                     r->getName (200).toRawUTF8(), kind, (double) range.start, (double) range.end, (double) range.interval, (double) range.skew,
                     r->getNumSteps(), (double) r->convertFrom0to1 (r->getDefaultValue()), (double) r->getDefaultValue(), choices.toRawUTF8());
    }
}

// --- the scenes -----------------------------------------------------------------------------------------------

void chopEqual (FlipperProcessor& p, int n)
{
    p.editChop ([n] (flipperplug::Chop& c) {
        c.setRange (0, c.frames);
        std::vector<int64_t> pos;
        for (int k = 0; k < n; ++k)
            pos.push_back (c.frames * k / n);
        c.replaceUnlocked (pos);
        c.method = flipperplug::ChopMethod::manual;
    });
}

juce::String projectEngine = "black";  // (make's engine: the project's; "clean": the flip's too)

// the project: 8 slices, tuned, reversed, quieter, faded; the version's stretch engine and (0.5.0 on) its rack
void projectScene (FlipperProcessor& p)
{
    p.loadAudio (makeSample (7, 2), "compat loop.wav");
    chopEqual (p, 8);
    p.setSliceSettings ({ 1 }, [] (flipperplug::SliceSettings& s) { s.tune = -500; });
    p.setSliceSettings ({ 2 }, [] (flipperplug::SliceSettings& s) { s.tune = 300; s.reverse = true; });
    p.setSliceSettings ({ 3 }, [] (flipperplug::SliceSettings& s) { s.level = -6.0f; s.attack = 15.0f; s.release = 120.0f; });
    p.setSliceSettings ({ 5 }, [] (flipperplug::SliceSettings& s) { s.tune = 700; s.release = 60.0f; });
    set (p, "volume", -3.0f);
    set (p, "sample_mode", 0.0f);  // keep tempo (stretch)
    set (p, "sample_sync", 0.0f);
    set (p, "sample_speed", 0.8f);
    set (p, "sample_key", -2.0f);
    set (p, "sample_cents", 25.0f);
#if ! COMPAT_DRUM
    setIf (p, "sample_gain", -2.0f);  // (the drum branch: an extra, kitgain: 0.7.0 leaves the kit out of it)
#endif
    // (0.3.0 on) black with its filter and drive, or grey (0.4.0 on)
    if (has (p, "sample_engine") && setChoice (p, "sample_engine", { projectEngine }))
    {
        setChoice (p, "black_filter", { "dark" });
        setIf (p, "engine_drive", 6.0f);
    }
    // (0.5.0 on) the rack: filter (resonance under 0.8), punch, tape, echo (digital), space, width
    if (has (p, "fx_filter_on"))
    {
        set (p, "fx_filter_on", 1.0f);
        set (p, "fx_filter", 0.6f);
        set (p, "fx_filter_reso", 0.5f);
        set (p, "fx_punch_on", 1.0f);
        set (p, "fx_punch", 0.5f);
        set (p, "fx_tape_on", 1.0f);
        set (p, "fx_tape", 0.3f);
        set (p, "fx_echo_on", 1.0f);
        set (p, "fx_echo", 0.35f);
        setChoice (p, "fx_echo_mode", { "digital" });
        set (p, "fx_echo_repeats", 0.45f);
        setChoice (p, "fx_echo_time", { "1/16" });
        set (p, "fx_space_on", 1.0f);
        set (p, "fx_space", 0.3f);
        set (p, "fx_all_width", 1.4f);
    }
}

// the flip: repitch (classic), poly, purple when there is, the rack's other models
void flipScene (FlipperProcessor& p, bool plain)
{
    p.loadAudio (makeSample (8, 1), "compat flip.wav");
    chopEqual (p, 6);
    p.setSliceSettings ({ 0 }, [] (flipperplug::SliceSettings& s) { s.tune = 200; });
    p.setSliceSettings ({ 2 }, [] (flipperplug::SliceSettings& s) { s.reverse = true; s.level = -3.0f; });
    p.setSliceSettings ({ 4 }, [] (flipperplug::SliceSettings& s) { s.attack = 5.0f; s.release = 300.0f; });
    set (p, "sample_mode", 1.0f);  // repitch
    set (p, "sample_key", 3.0f);
    setChoice (p, "sample_voices", { "poly" });
    // (0.3.0 lists grey and purple already, but plays them clean: they came in 0.4.0 with purple's clarity)
    if (projectEngine == "clean")
        setChoice (p, "sample_engine", { "clean" });
    else if (has (p, "sample_engine") && ((has (p, "purple_clarity") && setChoice (p, "sample_engine", { "purple" })) || setChoice (p, "sample_engine", { "black" })))
    {
        setChoice (p, "purple_clarity", { "muffled" });
        setChoice (p, "black_filter", { "bright" });
    }
    if (has (p, "fx_distort_on") && ! plain)
    {
        set (p, "fx_distort_on", 1.0f);
        set (p, "fx_distort", 0.5f);
        setChoice (p, "fx_distort_type", { "tube" });  // (not fold: 0.6.4's new fold is a decided change)
        set (p, "fx_crush_on", 1.0f);
        set (p, "fx_crush", 0.5f);
        set (p, "fx_crush_bits", 10.0f);
        set (p, "fx_chorus_on", 1.0f);
        set (p, "fx_chorus", 0.5f);
        set (p, "fx_chorus_range", 1.0f);  // (0.7.0 plays the chorus as before at range 1 and mix 1 only: an extra, chorus)
        set (p, "fx_chorus_mix", 1.0f);
        set (p, "fx_filter_on", 1.0f);
        set (p, "fx_filter", 0.3f);
        setChoice (p, "fx_filter_type", { "HP" });
        set (p, "fx_filter_reso", 0.3f);
    }
}

std::vector<Ev> projectNotes (FlipperProcessor& p)
{
    const int b = p.getBaseNote();
    auto s = [] (double sec) { return (int64_t) std::llround (0.7 * sec * hostRate); };  // (all in the first 0.75 s)
    return { { s (0.00), b + 0, 110, 1 }, { s (0.18), b + 0, 0, 1 },  { s (0.15), b + 1, 90, 1 },  { s (0.40), b + 1, 0, 1 },
             { s (0.35), b + 2, 127, 1 }, { s (0.70), b + 2, 0, 1 }, { s (0.55), b + 3, 80, 1 },  { s (0.75), b + 3, 0, 1 },
             { s (0.72), b + 5, 100, 1 }, { s (0.95), b + 5, 0, 1 }, { s (0.90), b + 7, 120, 1 }, { s (1.05), b + 7, 0, 1 } };
}
std::vector<Ev> flipNotes (FlipperProcessor& p)
{
    const int b = p.getBaseNote();
    auto s = [] (double sec) { return (int64_t) std::llround (0.7 * sec * hostRate); };  // (all in the first 0.75 s)
    return { { s (0.00), b + 0, 100, 1 }, { s (0.30), b + 0, 0, 1 }, { s (0.10), b + 2, 120, 1 }, { s (0.50), b + 2, 0, 1 },
             { s (0.12), b + 4, 70, 1 },  { s (0.80), b + 4, 0, 1 }, { s (0.60), b + 1, 127, 1 }, { s (0.90), b + 1, 0, 1 } };
}

#if COMPAT_DRUM
// the kit (the drum branch, 0.6.91): six cells with their volume, pan, pitch, engine, fades, choke, inserts and
// sends; a trimmed cell, a normalized one; all on output 1 (the render is the main output)
void kitScene (FlipperProcessor& p)
{
    p.loadCellAudio (0, makeHit (55.0, 0.25, 9.0, 0.05, 1), "kick.wav");
    p.loadCellAudio (1, makeHit (190.0, 0.18, 18.0, 0.7, 2), "snare.wav");
    p.loadCellAudio (2, makeHit (6000.0, 0.05, 60.0, 0.95, 3), "hat.wav");
    p.loadCellAudio (3, makeHit (6000.0, 0.15, 12.0, 0.95, 4), "open hat.wav");
    p.loadCellAudio (4, makeHit (330.0, 0.20, 10.0, 0.1, 5), "tom.wav");
    p.loadCellAudio (5, makeHit (440.0, 0.25, 6.0, 0.2, 6), "bell.wav");
    set (p, "cell1_volume", -2.0f);
    set (p, "cell1_fx_punch", 0.5f);
    set (p, "cell2_pan", -0.4f);
    set (p, "cell2_fx_distort", 0.4f);
    set (p, "cell2_send_space", 0.3f);
    set (p, "cell3_choke", 1.0f);  // the hats in choke group 1
    set (p, "cell4_choke", 1.0f);
    set (p, "cell4_release", 80.0f);
    set (p, "cell4_fx_filter", 0.5f);
    set (p, "cell5_pitch", -5.0f);
    set (p, "cell5_attack", 3.0f);
    set (p, "cell5_send_echo", 0.4f);
    set (p, "cell5_fx_crush", 0.3f);
    set (p, "cell6_pitch", 4.0f);
    set (p, "cell6_engine", 2.0f);  // black
    set (p, "cell6_fx_tape", 0.4f);
    set (p, "cell6_pan", 0.5f);
#if ! COMPAT_DRUM_EARLY  // (the first .flipkit, 7998813: no start / end or normalize per cell yet)
    p.setCellTrim (1, 400, 5000);  // the snare from 12.5 ms to 156 ms
    p.normalizeCell (4);
#endif
}

std::vector<Ev> drumNotes()
{
    auto s = [] (double sec) { return (int64_t) std::llround (0.7 * sec * hostRate); };  // (all in the first 0.75 s)
    std::vector<Ev> e;
    auto hit = [&] (double at, int cell, int vel, double len) {
        e.push_back ({ s (at), 36 + cell, vel, 10 });
        e.push_back ({ s (at + len), 36 + cell, 0, 10 });
    };
    hit (0.00, 0, 120, 0.1);
    hit (0.05, 2, 90, 0.05);
    hit (0.20, 1, 110, 0.1);
    hit (0.25, 3, 100, 0.3);
    hit (0.40, 2, 80, 0.05);  // chokes the open hat
    hit (0.50, 4, 100, 0.2);
    hit (0.62, 5, 127, 0.4);
    hit (0.80, 0, 70, 0.1);
    hit (0.90, 1, 127, 0.1);
    return e;
}
#endif

void writeInfo (const juce::File& dir, const juce::String& extra)
{
    juce::String t;
    t << "version " << FLIPPER_VERSION << "\nrate " << hostRate << "\nblock " << block << "\nseconds " << renderSeconds << "\n" << extra;
    dir.getChildFile ("info.txt").replaceWithText (t);
}

// settings given as text, "id=value,id=value" (real values), set last in a scene
void overrides (FlipperProcessor& p, const juce::String& spec)
{
    juce::StringArray items;
    items.addTokens (spec, ",", {});
    for (auto& it : items)
        if (it.containsChar ('='))
            setIf (p, it.upToFirstOccurrenceOf ("=", false, false).trim(), it.fromFirstOccurrenceOf ("=", false, false).getFloatValue());
}

// every parameter's value as the old version holds it after opening (normalised, 0..1)
juce::String paramValues (FlipperProcessor& p)
{
    juce::String t;
    for (auto* q : p.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (q))
            t << r->getParameterID() << " " << juce::String (r->getValue(), 7) << "\n";
    return t;
}

// one fixture: a fresh processor that opened it plays the notes (another one too: they must agree), against the
// processor that made it
void finish (const juce::File& dir, const juce::String& name, const juce::String& kind, const juce::String& file, juce::String& info,
             FlipperProcessor& made, FlipperProcessor& b, FlipperProcessor& c, const std::vector<Ev>& notes)
{
    const auto frames = (int64_t) std::llround (renderSeconds * hostRate);
    dir.getChildFile ("params_" + name + ".txt").replaceWithText (paramValues (b));
    const auto om = render (made, notes, frames);
    const auto ob = render (b, notes, frames), oc = render (c, notes, frames);
    info << name << ".kind " << kind << "\n" << name << ".file " << file << "\n";
    info << name << ".scale " << juce::String (writeRender (dir.getChildFile ("render_" + name + ".flac"), ob), 12) << "\n";
    info << name << ".peak " << peakOf (ob) << "\n" << name << ".selfReopen " << maxDiff (om, ob) << "\n" << name << ".selfRepeat "
         << maxDiff (ob, oc) << "\n";
    info << name << ".set " << setLog.joinIntoString (" ") << "\n";
    dir.getChildFile ("notes_" + name + ".txt").replaceWithText (notesText (notes));
}

// a project: the scene, saved as the host saves it (getStateInformation), opened by two fresh processors
bool makeProject (const juce::File& dir, const juce::String& name, const juce::String& spec, juce::String& info)
{
    setLog.clear();
    auto a = makeProcessor();
    projectScene (*a);
    auto notes = projectNotes (*a);
#if COMPAT_DRUM
    kitScene (*a);
    for (auto& e : drumNotes())
        notes.push_back (e);
#endif
    overrides (*a, spec);
    juce::MemoryBlock st;
    a->getStateInformation (st);
    const auto file = name + ".state";
    dir.getChildFile (file).replaceWithData (st.getData(), st.getSize());
    auto b = makeProcessor(), c = makeProcessor();
    b->setStateInformation (st.getData(), (int) st.getSize());
    c->setStateInformation (st.getData(), (int) st.getSize());
    finish (dir, name, "project", file, info, *a, *b, *c, notes);
#if COMPAT_DRUM
    if (name == "project")
    {
        // the kit alone, as a .flipkit
        const auto kitFile = dir.getChildFile ("kit.flipkit");
        if (const auto err = a->saveKit (kitFile); err.isNotEmpty())
        {
            std::printf ("saveKit: %s\n", err.toRawUTF8());
            return false;
        }
        auto ka = makeProcessor(), kb = makeProcessor(), kc = makeProcessor();
        const auto e0 = ka->openKit (kitFile), e1 = kb->openKit (kitFile), e2 = kc->openKit (kitFile);
        if (e0.isNotEmpty() || e1.isNotEmpty() || e2.isNotEmpty())
        {
            std::printf ("openKit: %s\n", e1.toRawUTF8());
            return false;
        }
        finish (dir, "kit", "kit", kitFile.getFileName(), info, *ka, *kb, *kc, drumNotes());
    }
#endif
    return true;
}

// a flip: the scene saved with saveFlip, opened by two fresh processors (plain: the rack left at its defaults)
bool makeFlip (const juce::File& dir, const juce::String& name, const juce::String& spec, bool plain, juce::String& info)
{
    setLog.clear();
    auto a = makeProcessor();
    a->setFlipFolder (dir);
    flipScene (*a, plain);
    auto notes = flipNotes (*a);
#if COMPAT_DRUM
    kitScene (*a);  // (0.6.91: a flip keeps the kit)
    for (auto& e : drumNotes())
        notes.push_back (e);
#endif
    overrides (*a, spec);
    const auto file = dir.getChildFile (name + ".flip");
    if (const auto err = a->saveFlip (file); err.isNotEmpty())
    {
        std::printf ("saveFlip: %s\n", err.toRawUTF8());
        return false;
    }
    auto b = makeProcessor(), c = makeProcessor();
    b->setFlipFolder (dir);
    c->setFlipFolder (dir);
    const auto e1 = b->openFlip (file), e2 = c->openFlip (file);
    if (e1.isNotEmpty() || e2.isNotEmpty())
    {
        std::printf ("openFlip: %s\n", e1.toRawUTF8());
        return false;
    }
    finish (dir, name, "flip", file.getFileName(), info, *a, *b, *c, notes);
    return true;
}

// make <folder> <engine> [extras]: the project, the flip (and the drum branch's kit), then each extra,
// "name:project|flip|plainflip:id=value,id=value" separated by ";" (the decided changes, played on purpose).
// COMPAT_SET="id=value,..." in the environment is set in every scene too (looking for what differs)
int make (const juce::File& dir, const juce::String& extras)
{
    dir.createDirectory();
    juce::String info;
    const auto all = juce::SystemStats::getEnvironmentVariable ("COMPAT_SET", {});
    bool ok = makeProject (dir, "project", all, info) && makeFlip (dir, "flip", all, false, info);
    juce::StringArray list;
    list.addTokens (extras, ";", {});
    for (auto& e : list)
    {
        juce::StringArray f;
        f.addTokens (e, ":", {});
        if (f.size() < 2)
            continue;
        const auto spec = (f.size() > 2 ? f[2] : juce::String()) + "," + all;
        ok = ok && (f[1] == "project" ? makeProject (dir, f[0], spec, info) : makeFlip (dir, f[0], spec, f[1] == "plainflip", info));
    }
    writeInfo (dir, info);
    std::printf ("%s", info.toRawUTF8());
    return ok ? 0 : 1;
}
}  // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto settings = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("flipper_compatgen_settings");
    settings.deleteRecursively();
    flipperplug::UserSettings::useFolderForTests (settings);
    const juce::String mode = argc > 1 ? argv[1] : "";
    if (mode == "params")
    {
        dumpParams();
        return 0;
    }
    if (mode == "make" && argc > 3)
    {
        projectEngine = argv[3];
        return make (juce::File (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2])), argc > 4 ? argv[4] : "");
    }
    std::printf ("compat_gen params | make <folder> <engine> [extras]\n");
    return 2;
}
