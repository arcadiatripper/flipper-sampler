// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
// Dev tool: loads the BUILT plugin (VST3, or AU on a Mac) the way a DAW does and checks it against the plugin code
// running in this process:
//   flipper_hosttest <path.vst3 | path.component> [...]
//   flipper_hosttest --local-au /path/to/product.component (Mac, staged bundle, no installation)
// - name, maker, version, instrument, stereo out, MIDI in, parameter count
// - no sample: notes play silence
// - a project (state with the sample) set through the host plays exactly what the in-process plugin plays
// - the host saves that project and a new instance reopens it: same output again
// - a project whose chop skips parts: the pads after them move up in the built plugin too, and the host's saved
//   project brings the same slice table back
// - a knob turned through the host (automation) sounds the same as the same knob in process; the effect rack's
//   parameters (0.5.0) reach the host by name and sound the same set through it
// - timing, the way a DAW plays live at buffer 64: a note in the middle of a block sounds from that frame on
// - a MIDI map (0.5.0) in a project: CCs and a note from the host move the bound controls at their own frames, as in
//   process; the host saves the project with its map and a new instance opens it with the same map
// - the record (0.5.0 step 6): its 7 parameters by name; played alone, scratched and cut from MIDI and moved by the
//   host's hand automation, as in process; the host keeps its settings with the project
// - black's melody pitch (0.5.0) by name
// - scratch patterns (0.5.0 step 7): scratch mode, the pattern and its length by name (94 in all since 0.5.1); pads scratched
//   from MIDI (a pad's own pattern, the picked one, the pick automated by the host) play as in process, and the host
//   keeps the pads' own patterns and the pick with the project
#include <juce_audio_processors/juce_audio_processors.h>
#include "../plugin/Source/PluginProcessor.h"
#if JUCE_MAC
 #include <AudioToolbox/AudioToolbox.h>
 #include <CoreFoundation/CoreFoundation.h>
#endif
#include <cmath>
#include <cstdio>
#include <functional>
#if JUCE_MAC
 #include "tests/LocalAU.h"
#endif

namespace
{
int failures = 0, checks = 0;
void check (bool ok, const juce::String& what, const juce::String& detail = {})
{
    ++checks;
    std::printf ("  %s  %-56s %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8(), detail.toRawUTF8());
    std::fflush (stdout);
    if (! ok)
        ++failures;
}

// two bars at 90 BPM: kick, snare, hats and a minor chord (generated)
flipper::Audio makeLoop (double sr)
{
    const double bpm = 90.0, beat = 60.0 / bpm;
    const auto n = (int64_t) std::llround (8.0 * beat * sr);
    flipper::Audio a (2, n, sr);
    juce::Random rng (11);
    for (int64_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const double inBeat = std::fmod (t, beat), inEighth = std::fmod (t, beat / 2.0);
        double x = 0.0;
        if ((int) (t / beat) % 2 == 0)
            x += 0.8 * std::sin (2.0 * juce::MathConstants<double>::pi * (50.0 + 90.0 * std::exp (-inBeat * 30.0)) * inBeat)
                 * std::exp (-inBeat * 9.0);
        else
            x += 0.5 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-inBeat * 22.0);
        x += 0.12 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-inEighth * 90.0);
        for (double f : { 220.0, 261.63, 329.63 })
            x += 0.06 * std::sin (2.0 * juce::MathConstants<double>::pi * f * t);
        a.data[0][(size_t) i] = (float) x;
        a.data[1][(size_t) i] = (float) (0.9 * x);
    }
    return a;
}

// 16 short bursts (noise and 180 Hz, falling off fast), one every 0.5 s: a marker on each, so a slice's sound starts
// exactly at its marker
flipper::Audio makeBursts (double sr)
{
    flipper::Audio a (2, 24000 * 16, sr);
    juce::Random rng (5);
    for (int h = 0; h < 16; ++h)
        for (int i = 0; i < 6000; ++i)
        {
            const double env = 0.5 * std::exp (-(double) i / 1500.0);
            const double v = env * (0.6 * (rng.nextDouble() * 2.0 - 1.0) + 0.8 * std::sin (2.0 * juce::MathConstants<double>::pi * 180.0 * i / sr));
            a.data[0][(size_t) (h * 24000 + i)] = (float) v;
            a.data[1][(size_t) (h * 24000 + i)] = (float) v;
        }
    return a;
}

// every instance gets the same host tempo: without a play head JUCE's AU host reports 120 BPM, VST3 and the
// in-process plugin report none, and synced slices would differ for that reason alone
struct FixedPlayHead final : juce::AudioPlayHead
{
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm (96.0);
        info.setTimeSignature (TimeSignature {});
        info.setIsPlaying (false);
        return info;
    }
};
FixedPlayHead playHead;

juce::RangedAudioParameter* inProcess (FlipperProcessor& p, const juce::String& id) { return p.apvts.getParameter (id); }

// a host knows a parameter by its format's id (VST3: a number), so match by name ("key")
juce::AudioProcessorParameter* hosted (juce::AudioProcessor& p, const juce::String& name)
{
    for (auto* q : p.getParameters())
        if (q->getName (100) == name)
            return q;
    return nullptr;
}

void setReal (FlipperProcessor& p, const juce::String& id, float v)
{
    auto* q = inProcess (p, id);
    q->setValueNotifyingHost (q->convertTo0to1 (v));
}

// a scene: the sample stretched to x0.75, poly, 8 equal slices (the range a little in), some tuned, one reversed,
// one quieter with a slow attack; the chop travels in the state
void scene (FlipperProcessor& p)
{
    setReal (p, "sample_speed", 0.75f);
    setReal (p, "sample_sync", 0.0f);
    setReal (p, "sample_voices", 1.0f);
    p.editChop ([] (flipperplug::Chop& c) {
        c.setRange (c.frames / 64, c.frames);
        std::vector<int64_t> pos;
        for (int k = 0; k < 8; ++k)
            pos.push_back (c.rangeStart + (c.rangeEnd - c.rangeStart) * k / 8);
        c.replaceUnlocked (pos);
        c.method = flipperplug::ChopMethod::manual;
    });
    auto slice = [&p] (int k, std::function<void (flipperplug::SliceSettings&)> f) { p.setSliceSettings ({ k }, f); };
    slice (1, [] (auto& s) { s.tune = -500; });
    slice (2, [] (auto& s) { s.tune = -300; s.level = -6.0f; s.attack = 40.0f; });
    slice (3, [] (auto& s) { s.tune = 200; s.reverse = true; });
    slice (4, [] (auto& s) { s.tune = 330; s.release = 300.0f; });
}

using Out = std::vector<std::vector<float>>;
struct Note
{
    int pad;
    int64_t on, off;
};

Out render (juce::AudioProcessor& p, const std::vector<Note>& notes, int64_t frames, int block = 512)
{
    const int channels = std::max (2, std::max (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()));
    Out out (2, std::vector<float> ((size_t) frames, 0.0f));
    juce::AudioBuffer<float> buf (channels, block);
    juce::MidiBuffer midi;
    for (int64_t pos = 0; pos < frames; pos += block)
    {
        const int n = (int) std::min<int64_t> (block, frames - pos);
        midi.clear();
        for (auto& nt : notes)
        {
            if (nt.on >= pos && nt.on < pos + n)
                midi.addEvent (juce::MidiMessage::noteOn (1, FlipperProcessor::defaultBaseNote + nt.pad, 1.0f), (int) (nt.on - pos));
            if (nt.off >= pos && nt.off < pos + n)
                midi.addEvent (juce::MidiMessage::noteOff (1, FlipperProcessor::defaultBaseNote + nt.pad), (int) (nt.off - pos));
        }
        buf.clear();
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), channels, n);
        p.processBlock (view, midi);
        for (int c = 0; c < 2; ++c)
            std::copy (view.getReadPointer (c), view.getReadPointer (c) + n, out[(size_t) c].begin() + pos);
    }
    return out;
}

// any MIDI at its own frames (sorted)
Out renderMidi (juce::AudioProcessor& p, const std::vector<std::pair<int64_t, juce::MidiMessage>>& events, int64_t frames, int block = 512)
{
    const int channels = std::max (2, std::max (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()));
    Out out (2, std::vector<float> ((size_t) frames, 0.0f));
    juce::AudioBuffer<float> buf (channels, block);
    juce::MidiBuffer midi;
    for (int64_t pos = 0; pos < frames; pos += block)
    {
        const int n = (int) std::min<int64_t> (block, frames - pos);
        midi.clear();
        for (auto& [at, m] : events)
            if (at >= pos && at < pos + n)
                midi.addEvent (m, (int) (at - pos));
        buf.clear();
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), channels, n);
        p.processBlock (view, midi);
        for (int c = 0; c < 2; ++c)
            std::copy (view.getReadPointer (c), view.getReadPointer (c) + n, out[(size_t) c].begin() + pos);
    }
    return out;
}

double maxDiff (const Out& a, const Out& b)
{
    double d = 0.0;
    for (size_t c = 0; c < 2; ++c)
        for (size_t i = 0; i < a[c].size(); ++i)
            d = std::max (d, (double) std::abs (a[c][i] - b[c][i]));
    return d;
}

double peak (const Out& a)
{
    double p = 0.0;
    for (auto& ch : a)
        for (float v : ch)
            p = std::isfinite (v) ? std::max (p, (double) std::abs (v)) : 1e9;
    return p;
}

// --- wrapping flipper's own state the way each host format stores it
juce::MemoryBlock wrapVst3 (const juce::MemoryBlock& ours)
{
    juce::XmlElement state ("VST3PluginState");
    state.createNewChildElement ("IComponent")->addTextElement (ours.toBase64Encoding());
    juce::MemoryBlock out;
    juce::AudioProcessor::copyXmlToBinary (state, out);
    return out;
}

#if JUCE_MAC
// an AU keeps a JUCE plugin's state as data under "jucePluginState" in its class-info dictionary
juce::MemoryBlock wrapAu (juce::AudioPluginInstance& au, const juce::MemoryBlock& ours)
{
    juce::MemoryBlock current, out;
    au.getStateInformation (current);
    CFDataRef in = CFDataCreate (nullptr, (const UInt8*) current.getData(), (CFIndex) current.getSize());
    CFPropertyListRef list = CFPropertyListCreateWithData (nullptr, in, kCFPropertyListMutableContainersAndLeaves, nullptr, nullptr);
    CFRelease (in);
    if (list == nullptr)
        return out;
    if (CFGetTypeID (list) == CFDictionaryGetTypeID())
    {
        CFDataRef data = CFDataCreate (nullptr, (const UInt8*) ours.getData(), (CFIndex) ours.getSize());
        CFDictionarySetValue ((CFMutableDictionaryRef) list, CFSTR ("jucePluginState"), data);
        CFRelease (data);
        if (CFDataRef bytes = CFPropertyListCreateData (nullptr, list, kCFPropertyListBinaryFormat_v1_0, 0, nullptr))
        {
            out.append (CFDataGetBytePtr (bytes), (size_t) CFDataGetLength (bytes));
            CFRelease (bytes);
        }
    }
    CFRelease (list);
    return out;
}

juce::MemoryBlock unwrapAu (const juce::MemoryBlock& au)
{
    juce::MemoryBlock out;
    CFDataRef in = CFDataCreate (nullptr, (const UInt8*) au.getData(), (CFIndex) au.getSize());
    CFPropertyListRef list = CFPropertyListCreateWithData (nullptr, in, kCFPropertyListImmutable, nullptr, nullptr);
    CFRelease (in);
    if (list == nullptr)
        return out;
    if (CFGetTypeID (list) == CFDictionaryGetTypeID())
        if (auto data = (CFDataRef) CFDictionaryGetValue ((CFDictionaryRef) list, CFSTR ("jucePluginState"));
            data != nullptr && CFGetTypeID (data) == CFDataGetTypeID())
            out.append (CFDataGetBytePtr (data), (size_t) CFDataGetLength (data));
    CFRelease (list);
    return out;
}
#endif

// flipper's own state from what the host keeps (the plugin's state, then JUCE's private data, which flipper
// ignores)
juce::MemoryBlock unwrapVst3 (const juce::MemoryBlock& host)
{
    juce::MemoryBlock out;
    if (auto xml = juce::AudioProcessor::getXmlFromBinary (host.getData(), (int) host.getSize()))
        if (auto* component = xml->getChildByName ("IComponent"))
            out.fromBase64Encoding (component->getAllSubText());
    return out;
}

std::unique_ptr<juce::AudioPluginInstance> open (juce::AudioPluginFormat& format, const juce::PluginDescription& d, bool offline,
                                                 int block = 512)
{
    juce::String error;
    auto p = format.createInstanceFromDescription (d, 48000.0, block, error);
    if (p == nullptr)
    {
        std::printf ("  could not open: %s\n", error.toRawUTF8());
        return nullptr;
    }
    p->setPlayHead (&playHead);
    p->enableAllBuses();
    p->setNonRealtime (offline);
#if JUCE_MAC
    // JUCE's AU host does not pass setNonRealtime on (a DAW's bounce sets kAudioUnitProperty_OfflineRender itself),
    // so an AU would play its stretch and pitch bakes the real-time way
    if (auto* au = p->getAudioUnitClient())
    {
        const UInt32 on = offline ? 1 : 0;
        AudioUnitSetProperty (au->getAudioUnitHandle(), kAudioUnitProperty_OfflineRender, kAudioUnitScope_Global, 0, &on, sizeof (on));
    }
#endif
    p->prepareToPlay (48000.0, block);
    return p;
}

// where a note's sound starts: the first frame at a quarter of the loudest in the 150 ms after the note
// (-1 = something sounded before the note)
double onsetMs (const Out& out, int64_t note)
{
    const auto& x = out[0];
    for (int64_t i = 0; i < note; ++i)
        if (std::abs (x[(size_t) i]) > 1e-6f)
            return -1.0;
    float pk = 0.0f;
    for (int64_t i = note; i < std::min<int64_t> ((int64_t) x.size(), note + 7200); ++i)
        pk = std::max (pk, std::abs (x[(size_t) i]));
    for (int64_t i = note; i < (int64_t) x.size(); ++i)
        if (pk > 0.0f && std::abs (x[(size_t) i]) >= 0.25f * pk)
            return (double) (i - note) / 48.0;
    return 1e9;
}

// (0.7.0 compat) 0.6.4's parameters as its own processor listed them (tools/compat_gen.cpp): id, version hint, name, kind,
// range, steps, default
struct Param064
{
    juce::String id, name, kind;
    int steps = 0;
    double defNorm = 0.0;
};
std::vector<Param064> table064()
{
    std::vector<Param064> out;
    juce::StringArray lines;
    juce::File (juce::String::fromUTF8 (__FILE__)).getParentDirectory().getChildFile ("params_064.txt").readLines (lines);
    for (auto& l : lines)
    {
        juce::StringArray c;
        c.addTokens (l, "\t", {});
        if (l.startsWith ("#") || c.size() < 12)
            continue;
        out.push_back ({ c[1], c[3], c[4], c[9].getIntValue(), c[11].getDoubleValue() });
    }
    return out;
}

// the id JUCE's VST3 and AU wrappers give a parameter (its id's hash, the top bit off: JUCE_USE_STUDIO_ONE_COMPATIBLE_PARAMETERS)
juce::String hostId (const juce::String& id) { return juce::String ((juce::uint32) id.hashCode() & 0x7fffffffu); }

juce::AudioProcessorParameter* byHostId (juce::AudioProcessor& p, const juce::String& id)
{
    for (auto* q : p.getParameters())
        if (auto* h = dynamic_cast<juce::HostedAudioProcessorParameter*> (q); h != nullptr && h->getParameterID() == id)
            return q;
    return nullptr;
}

void compatIds (juce::AudioPluginFormat& format, juce::AudioPluginInstance& now)
{
    const auto table = table064();
    juce::StringArray missing, differ;
    for (auto& t : table)
    {
        auto* q = byHostId (now, hostId (t.id));
        if (q == nullptr)
            missing.add (t.id);
        else if (std::abs (q->getDefaultValue() - t.defNorm) > 1.0e-5 && t.id != "keys_layout")  // (steps: verified below too; 0.7.1, 레네: every key by default, a project from before keeps white keys: selftest's compat)
            differ.add (t.id + " default " + juce::String (t.defNorm, 6) + " -> " + juce::String (q->getDefaultValue(), 6));
        else if (q->isDiscrete() && t.steps > 0 && q->getNumSteps() != (t.id == "keys_pad" ? 128 : t.steps))
            differ.add (t.id + " steps " + juce::String (t.steps) + " -> " + juce::String (q->getNumSteps()));
    }
    check (table.size() == 108 && missing.isEmpty() && differ.isEmpty(), "compat: every 0.6.4 parameter under its 0.6.4 host id, same default",
           juce::String ((int) table.size() - missing.size()) + " / " + juce::String ((int) table.size()) + " " + missing.joinIntoString (", ") + " "
               + differ.joinIntoString ("; "));
    const auto oldPath = juce::SystemStats::getEnvironmentVariable ("FLIPPER_HOSTTEST_064", {});
    if (oldPath.isEmpty() || ! oldPath.endsWithIgnoreCase (now.getPluginDescription().fileOrIdentifier.fromLastOccurrenceOf (".", true, false)))
    {
        std::printf ("      (FLIPPER_HOSTTEST_064 not set for this format: the 0.6.4 build not compared)\n");
        return;
    }
    juce::OwnedArray<juce::PluginDescription> types;
    format.findAllTypesForFile (types, oldPath);
    auto old = types.isEmpty() ? nullptr : open (format, *types[0], true);
    if (old == nullptr || types[0]->version != "0.6.4")
    {
        check (false, "compat: the host opens the 0.6.4 build", oldPath + (types.isEmpty() ? juce::String() : " " + types[0]->version));
        return;
    }
    // the same normalised value, as automation sends it, reads the same in both (11 points; a choice's every step)
    int same = 0, compared = 0;
    juce::StringArray texts;
    for (auto& t : table)
    {
        auto* qo = byHostId (*old, hostId (t.id));
        auto* qn = byHostId (now, hostId (t.id));
        if (qo == nullptr || qn == nullptr)
            continue;
        bool ok = qo->getName (100) == qn->getName (100);
        juce::String first;
        if (! ok)
            first = "name \"" + qo->getName (100) + "\" -> \"" + qn->getName (100) + "\"";
        if (qo->getNumSteps() != qn->getNumSteps() || qo->isDiscrete() != qn->isDiscrete() || qo->isBoolean() != qn->isBoolean()
            || std::abs (qo->getDefaultValue() - qn->getDefaultValue()) > 1.0e-6f)
        {
            ok = false;
            first = "steps " + juce::String (qo->getNumSteps()) + " -> " + juce::String (qn->getNumSteps()) + ", default "
                    + juce::String (qo->getDefaultValue(), 6) + " -> " + juce::String (qn->getDefaultValue(), 6);
        }
        for (int k = 0; k <= 10; ++k)
        {
            const float v = (float) k / 10.0f;
            const auto a = qo->getText (v, 64), b = qn->getText (v, 64);
            if (a != b && first.isEmpty())
                first = "at " + juce::String (v, 1) + " \"" + a + "\" -> \"" + b + "\"";
            ok = ok && a == b;
        }
        ++compared;
        same += ok ? 1 : 0;
        if (! ok)
            texts.add (t.id + ": " + first);
    }
    check (compared == (int) table.size(), "compat: the 0.6.4 build and this one: every 0.6.4 parameter by its host id in both",
           juce::String (compared) + " / " + juce::String ((int) table.size()));
    // (0.7.0 words: three choices renamed, their steps and values the same)
    juce::StringArray unexpected;
    for (auto& s : texts)
        if (! s.startsWith ("black_melody:") && ! s.startsWith ("fx_space_model:") && ! s.startsWith ("limit_mode:"))
            unexpected.add (s);
    check (unexpected.isEmpty(), "compat: the same normalised value reads the same in both (but 0.7.0's three renamed choices)",
           juce::String (same) + " / " + juce::String (compared) + " alike; " + texts.joinIntoString ("; "));
}

void testFile (const juce::String& path)
{
    std::printf ("\n== %s\n", juce::File (path).getFileName().toRawUTF8());
    std::unique_ptr<juce::AudioPluginFormat> format;
    if (path.endsWithIgnoreCase (".vst3"))
        format = std::make_unique<juce::VST3PluginFormat>();
#if JUCE_MAC
    else if (path.endsWithIgnoreCase (".component"))
        format = std::make_unique<juce::AudioUnitPluginFormat>();
#endif
    if (format == nullptr)
    {
        check (false, "a known plugin format", juce::File (path).getFileName());
        return;
    }
    juce::OwnedArray<juce::PluginDescription> types;
    format->findAllTypesForFile (types, path);
    if (types.isEmpty())
    {
        check (false, "the host finds the plugin", juce::File (path).getFileName());
        return;
    }
    const auto& d = *types[0];
    const bool isAu = format->getName() == "AudioUnit";
    check (d.name == FLIPPER_PRODUCT_NAME && d.manufacturerName == "tripper" && d.version == FLIPPER_VERSION && d.isInstrument,
           "name, maker, version, instrument", d.name + " / " + d.manufacturerName + " / " + d.version + (d.isInstrument ? " / instrument" : ""));

    // the same plugin code in this process, as the reference
    FlipperProcessor ref;
    ref.setPlayHead (&playHead);
    ref.setPlayConfigDetails (0, 2, 48000.0, 512);
    ref.setNonRealtime (true);
    ref.prepareToPlay (48000.0, 512);

    auto a = open (*format, d, true);
    if (a == nullptr)
    {
        check (false, "the host opens the plugin");
        return;
    }
    int hostedParams = 0;
    for (auto* q : a->getParameters())
        hostedParams += dynamic_cast<juce::HostedAudioProcessorParameter*> (q) != nullptr ? 1 : 0;
    // (drum: a host may open it with its 16 outputs on: 32 channels)
    check ((a->getTotalNumOutputChannels() == 2 || a->getTotalNumOutputChannels() == 32) && a->acceptsMidi() && hostedParams >= ref.getParameters().size(),
           "stereo out (or the 16 outputs), MIDI in, every parameter visible",
           juce::String (a->getTotalNumOutputChannels()) + " out, " + juce::String (hostedParams) + " / "
               + juce::String (ref.getParameters().size()) + " parameters");
    // (drum) 16 stereo outputs: the main one on, 15 more the host can turn on (a multi-output instrument)
    {
        auto layout = a->getBusesLayout();
        const int buses = layout.outputBuses.size();
        for (int b = 1; b < buses; ++b)
            layout.outputBuses.getReference (b) = juce::AudioChannelSet::stereo();
        const bool all = a->setBusesLayout (layout);
        const int channels = a->getTotalNumOutputChannels();
        auto back = a->getBusesLayout();
        for (int b = 1; b < buses; ++b)
            back.outputBuses.getReference (b) = juce::AudioChannelSet::disabled();
        const bool off = a->setBusesLayout (back) && a->getTotalNumOutputChannels() == 2;
        // (whether the host can turn them off again is the host's: an AU's buses are fixed once it is made)
        check (buses == 16 && all && channels == 32, "16 stereo outputs, every one on at once",
               juce::String (buses) + " buses, all on: " + juce::String (channels) + " channels" + (off ? ", off again: 2" : ", the host keeps them on"));
    }
    // the effect rack's (0.5.0): every one reaches the host by its name
    {
        int rack = 0, named = 0;
        for (auto* q : ref.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (q); r != nullptr && r->getParameterID().startsWith ("fx_"))
            {
                ++rack;
                named += hosted (*a, r->getName (100)) != nullptr ? 1 : 0;
            }
        check (rack == 69 && named == rack, "all 69 rack parameters reach the host by name including crush mode and output",
               juce::String (named) + " / " + juce::String (rack));
    }
    // the record's (0.5.0 step 6): seven more
    {
        int found = 0;
        for (auto* name : { "record play", "record start time", "record stop time", "record hand on", "record hand", "record fader", "fader curve" })
            found += hosted (*a, name) != nullptr ? 1 : 0;
        check (found == 7, "the record's 7 parameters reach the host by name", juce::String (found) + " / 7");
    }
    // black's melody pitch (0.5.0): one more
    {
        const bool found = hosted (*a, "black melody pitch") != nullptr;
        check (found, "black's melody pitch reaches the host by name", found ? "found" : "missing");
    }
    // the safety limiter's mode (0.6.1): one more
    {
        const bool found = hosted (*a, "limiter") != nullptr;
        check (found, "the limiter's mode reaches the host by name", found ? "found" : "missing");
    }
    // scratch patterns (0.5.0 step 7): three more; 0.5.1: play mode, cue mode, spin-down, the record's speed: 94 in all
    {
        constexpr int all = 374;  // Grain position, size, density, LFO rate and depth
        constexpr int all064 = 108;
        juce::ignoreUnused (all064);  // (0.6.0: the grain echo's pitch and direction; 0.6.1: the hold, the screen, the limiter, the sample's gain; 0.6.3:
                                  // the five strips, echo's sync and ms; 0.6.4: ping-pong)
        int found = 0;
        for (auto* name : { "scratch mode", "record pattern", "record pattern length", "play mode", "record cue mode", "record spin-down",
                            "platter speed", "repeat strip", "repeat step", "repeat triplets", "filter strip", "filter strip place", "fx echo ms",
                            "xy fx active", "XY FX program select", "xy fx x", "xy fx y", "fx echo chip", "fx space tone", "fx tape wow", "fx tape flutter", "fx crush mode", "fx crush output",
                            "melody envelope", "melody attack", "melody decay", "melody sustain", "melody release", "keys slice", "grain position", "grain size", "grain density",
                            "grain LFO rate", "grain LFO depth" })
            found += hosted (*a, name) != nullptr ? 1 : 0;
        check (found == 34 && ref.getParameters().size() == all && hostedParams >= all,
               "scratch mode, strips, XY FX, echo chip, space tone, tape motion and Grain LFO reach the host by name, " + juce::String (all) + " parameters in all",
               juce::String (found) + " / 34, " + juce::String (ref.getParameters().size()) + " in all");
    }

    // (0.7.0 compat) the ids the host stores automation by: every 0.6.4 parameter (tools/params_064.txt) under the id
    // a 0.6.4 build gave it (the hash of its id's text), with the same steps and default; with FLIPPER_HOSTTEST_064
    // naming a built 0.6.4 plugin of the same format, the same normalised value reads the same in both
    if (std::getenv ("FLIPPER_TEST_LEGACY") != nullptr || std::getenv ("FLIPPER_HOSTTEST_064") != nullptr)
        compatIds (*format, *a);

    // no sample yet: silence
    std::vector<Note> notes;
    for (int pad = 0; pad < 16; ++pad)
        notes.push_back ({ pad, pad * 3000, pad * 3000 + 2000 });
    check (peak (render (*a, notes, 60000)) == 0.0, "no sample: every slice note is silent");

    // a project with a sample, set through the host
    ref.loadAudio (makeLoop (48000.0), "loop 90 bpm.wav");
    scene (ref);
    juce::MemoryBlock ours;
    ref.getStateInformation (ours);
    juce::MemoryBlock wrapped;
#if JUCE_MAC
    wrapped = isAu ? wrapAu (*a, ours) : wrapVst3 (ours);
#else
    wrapped = wrapVst3 (ours);
#endif
    a->setStateInformation (wrapped.getData(), (int) wrapped.getSize());
    const std::vector<Note> pattern { { 0, 0, 14000 },       { 1, 12000, 30000 },  { 2, 24000, 50000 },
                                      { 3, 43000, 60000 },   { 4, 58000, 100000 }, { 0, 101000, 105000 },
                                      { 2, 110000, 111000 }, { 1, 120000, -1 } };
    const int64_t frames = 170000;
    const auto want = render (ref, pattern, frames);
    const auto got = render (*a, pattern, frames);
    check (maxDiff (want, got) == 0.0 && peak (want) > 0.05, "a project with a sample plays exactly like the plugin code",
           "max diff " + juce::String (maxDiff (want, got), 9) + ", peak " + juce::String (peak (got), 3));

    // the host saves it, a new instance (a reopened session) loads it
    juce::MemoryBlock saved;
    a->getStateInformation (saved);
    auto b = open (*format, d, true);
    if (b != nullptr)
    {
        b->setStateInformation (saved.getData(), (int) saved.getSize());
        const auto again = render (*b, pattern, frames);
        check (maxDiff (want, again) == 0.0, "the host saves the project and reopens it: same output",
               juce::String ((int) saved.getSize() / 1024) + " KB in the host's project, max diff " + juce::String (maxDiff (want, again), 9));
    }

    // (0.7.0) the tail: a pad through a long echo tells the host how long it rings on after its last note, and a
    // render kept that long after it holds all of it (a freeze or a render in place keeps that much; it said 0)
    {
        FlipperProcessor tref;
        tref.setPlayHead (&playHead);
        tref.setPlayConfigDetails (0, 2, 48000.0, 512);
        tref.setNonRealtime (true);
        tref.prepareToPlay (48000.0, 512);
        tref.loadAudio (makeLoop (48000.0), "loop 90 bpm.wav");
        scene (tref);
        for (auto [id, v] : { std::pair { "fx_echo", 1.0f }, { "fx_echo_on", 1.0f }, { "fx_echo_mode", 1.0f }, { "fx_echo_sync", 1.0f },
                              { "fx_echo_ms", 400.0f }, { "fx_echo_repeats", 0.8f } })
            setReal (tref, id, v);
        juce::MemoryBlock st;
        tref.getStateInformation (st);
        auto t = open (*format, d, true);
        if (t != nullptr)
        {
#if JUCE_MAC
            const auto w = isAu ? wrapAu (*t, st) : wrapVst3 (st);
#else
            const auto w = wrapVst3 (st);
#endif
            t->setStateInformation (w.getData(), (int) w.getSize());
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);  // (its timer works the tail out)
            const double tail = t->getTailLengthSeconds();
            const int64_t off = 9600, end = off + (int64_t) (tail * 48000.0);
            const auto out = render (*t, { { 0, 0, (int) off } }, end + 24000);
            auto peakIn = [&out] (int64_t from, int64_t to) {
                double m = 0.0;
                for (auto& ch : out)
                    for (int64_t i = std::max<int64_t> (0, from); i < std::min<int64_t> (to, (int64_t) ch.size()); ++i)
                        m = std::max (m, (double) std::abs (ch[(size_t) i]));
                return m;
            };
            const double all = peakIn (0, end + 24000), ringing = peakIn (off + 48000, off + 96000), after = peakIn (end, end + 24000);
            check (tail > 2.0 && tail <= 30.0 && ringing > 0.01 * all && after < 1.0e-3 * all,
                   "a pad through a long echo reports its tail, and a render that long after the note keeps all of it",
                   juce::String (tail, 2) + " s; 1 - 2 s after the note " + juce::String (juce::Decibels::gainToDecibels (ringing / all), 1)
                       + " dB, after the tail " + juce::String (juce::Decibels::gainToDecibels (after / all), 1) + " dB");
        }
    }

    // a project whose chop skips two parts (slices 3 and 6 of 8): pads 3-6 play the parts after them, pads 7-8
    // are empty, in the built plugin as in process; the host's saved project reopens with the same slice table
    {
        FlipperProcessor sref;
        sref.setPlayHead (&playHead);
        sref.setPlayConfigDetails (0, 2, 48000.0, 512);
        sref.setNonRealtime (true);
        sref.prepareToPlay (48000.0, 512);
        sref.loadAudio (makeLoop (48000.0), "loop 90 bpm.wav");
        scene (sref);
        sref.skipSlices ({ 2, 5 });
        juce::MemoryBlock st;
        sref.getStateInformation (st);
        std::vector<Note> pads;
        for (int pad = 0; pad < 8; ++pad)
            pads.push_back ({ pad, pad * 17000, pad * 17000 + 15000 });
        const auto wantS = render (sref, pads, 8 * 17000 + 24000);
        auto s1 = open (*format, d, true);
        if (s1 != nullptr)
        {
#if JUCE_MAC
            const auto w = isAu ? wrapAu (*s1, st) : wrapVst3 (st);
#else
            const auto w = wrapVst3 (st);
#endif
            s1->setStateInformation (w.getData(), (int) w.getSize());
            const auto gotS = render (*s1, pads, 8 * 17000 + 24000);
            check (sref.sliceCount() == 6 && sref.chop().skippedCount() == 2 && maxDiff (wantS, gotS) == 0.0 && peak (wantS) > 0.05,
                   "a project with skipped parts plays exactly like the plugin code", "max diff " + juce::String (maxDiff (wantS, gotS), 9));

            juce::MemoryBlock savedS;
            s1->getStateInformation (savedS);
            auto s2 = open (*format, d, true);
            double again = 1.0;
            if (s2 != nullptr)
            {
                s2->setStateInformation (savedS.getData(), (int) savedS.getSize());
                again = maxDiff (wantS, render (*s2, pads, 8 * 17000 + 24000));
            }
            // the same slice table in flipper's code from what the host kept
#if JUCE_MAC
            const auto ours = isAu ? unwrapAu (savedS) : unwrapVst3 (savedS);
#else
            const auto ours = unwrapVst3 (savedS);
#endif
            FlipperProcessor back;
            back.setStateInformation (ours.getData(), (int) ours.getSize());
            const auto ta = flipperplug::makeTable (sref.chop()), tb = flipperplug::makeTable (back.chop());
            bool same = ta.count == 6 && tb.count == ta.count && back.chop().toString() == sref.chop().toString();
            for (int k = 0; same && k < ta.count; ++k)
                same = tb.slices[(size_t) k].start == ta.slices[(size_t) k].start && tb.slices[(size_t) k].next == ta.slices[(size_t) k].next;
            check (s2 != nullptr && again == 0.0 && same, "the host saves it and reopens it: same slice table, same output",
                   juce::String (tb.count) + " slices, " + juce::String (back.chop().skippedCount()) + " skipped, max diff " + juce::String (again, 9));
        }
        else
            check (false, "the host opens the plugin (skip project)");
    }

    // a knob turned through the host (automation) sounds the same as in process
    auto c = open (*format, d, true);
    FlipperProcessor ref2;
    ref2.setPlayHead (&playHead);
    ref2.setPlayConfigDetails (0, 2, 48000.0, 512);
    ref2.setNonRealtime (true);
    ref2.prepareToPlay (48000.0, 512);
    ref2.setStateInformation (ours.getData(), (int) ours.getSize());
    if (c != nullptr)
    {
        c->setStateInformation (wrapped.getData(), (int) wrapped.getSize());
        const juce::String id = "sample_key";
        auto* hq = hosted (*c, inProcess (ref2, id)->getName (100));
        setReal (ref2, id, 7.0f);
        if (hq != nullptr)
            hq->setValue (inProcess (ref2, id)->getValue());
        const std::vector<Note> one { { 5, 0, 30000 } };
        const auto w = render (ref2, one, 60000), g = render (*c, one, 60000);
        check (hq != nullptr && maxDiff (w, g) == 0.0 && peak (w) > 0.05, "key +7 set through the host",
               "max diff " + juce::String (maxDiff (w, g), 9));

        // trigger set through the host: a held slice stops at the next marker, as in process
        auto* hp = hosted (*c, inProcess (ref2, "sample_play")->getName (100));
        setReal (ref2, "sample_play", 1.0f);
        if (hp != nullptr)
            hp->setValue (inProcess (ref2, "sample_play")->getValue());
        const std::vector<Note> held { { 2, 0, -1 } };
        const auto wt = render (ref2, held, 90000), gt = render (*c, held, 90000);
        check (hp != nullptr && maxDiff (wt, gt) == 0.0 && peak (wt) > 0.05, "trigger (not hold) set through the host",
               "max diff " + juce::String (maxDiff (wt, gt), 9));

        // keys mode switched on through the host: a note above the base plays slice 6 higher, as in process
        int changed = 0;
        for (const char* pid : { "keys", "keys_pad", "keys_scale" })
        {
            const float v = juce::String (pid) == "keys" ? 1.0f : (juce::String (pid) == "keys_pad" ? 6.0f : 1.0f);
            setReal (ref2, pid, v);
            if (auto* q = hosted (*c, inProcess (ref2, pid)->getName (100)))
            {
                q->setValue (inProcess (ref2, pid)->getValue());
                ++changed;
            }
        }
        const std::vector<Note> up { { 4, 0, 30000 } };  // base + 4 = E3, the 3rd white key: major +4
        const auto wk = render (ref2, up, 60000), gk = render (*c, up, 60000);
        check (changed == 3 && maxDiff (wk, gk) == 0.0 && peak (wk) > 0.05, "keys mode set through the host",
               "max diff " + juce::String (maxDiff (wk, gk), 9));

        // the effect rack (0.5.0) set through the host: distort (clip), echo and space (galaxy) turned up, as in process
        int rackSet = 0;
        for (auto [pid, v] : { std::pair { "fx_distort", 0.6f }, { "fx_distort_type", 3.0f }, { "fx_echo", 0.3f }, { "fx_space", 0.4f },
                               { "fx_space_model", 2.0f }, { "fx_tape_on", 1.0f }, { "fx_tape", 0.48f },
                               { "fx_tape_wow", 0.42f }, { "fx_tape_flutter", 0.23f },
                               { "fx_crush_mode", 2.f }, { "fx_crush_output", 0.f }, { "fx_crush", 0.76f }, { "fx_crush_on", 1.f } })
        {
            setReal (ref2, pid, v);
            if (auto* q = hosted (*c, inProcess (ref2, pid)->getName (100)))
            {
                q->setValue (inProcess (ref2, pid)->getValue());
                ++rackSet;
            }
        }
        const auto wr = render (ref2, up, 90000), gr = render (*c, up, 90000);
        check (rackSet == 13 && maxDiff (wr, gr) == 0.0 && peak (wr) > 0.05, "the effect rack set through the host including both crush stages and tape motion",
               "max diff " + juce::String (maxDiff (wr, gr), 9));
    }

    // timing, the way a DAW plays live at buffer 64 (real time: a stretched slice plays live until its bake is
    // ready): a note at frame 17 of a block. The bursts start on their markers, so the sound starts with the note
    // (a 2 ms attack, then the stretch's own window)
    {
        FlipperProcessor tref;
        tref.setPlayConfigDetails (0, 2, 48000.0, 64);
        tref.prepareToPlay (48000.0, 64);
        tref.loadAudio (makeBursts (48000.0), "bursts.wav");
        tref.editChop ([] (flipperplug::Chop& c) {
            std::vector<int64_t> pos;
            for (int h = 0; h < 16; ++h)
                pos.push_back ((int64_t) h * 24000);
            c.replaceUnlocked (pos);
            c.method = flipperplug::ChopMethod::manual;
        });
        juce::String detail;
        bool ok = true;
        for (const bool classic : { true, false })
        {
            setReal (tref, "sample_mode", classic ? 1.0f : 0.0f);
            setReal (tref, "sample_sync", 0.0f);
            setReal (tref, "sample_speed", classic ? 1.0f : 0.75f);
            juce::MemoryBlock st;
            tref.getStateInformation (st);
#if JUCE_MAC
            auto t = open (*format, d, false, 64);
            const auto w = t != nullptr ? (isAu ? wrapAu (*t, st) : wrapVst3 (st)) : juce::MemoryBlock();
#else
            auto t = open (*format, d, false, 64);
            const auto w = wrapVst3 (st);
#endif
            if (t == nullptr)
            {
                ok = false;
                continue;
            }
            t->setStateInformation (w.getData(), (int) w.getSize());
            const int64_t on = 64 * 40 + 17;
            const auto out = render (*t, { { 3, on, on + 12000 } }, on + 12000, 64);
            const double ms = onsetMs (out, on);
            ok = ok && ms >= 0.0 && ms <= 3.0;
            detail << (classic ? "classic " : "stretch x0.75 live ") << juce::String (ms, 2) << " ms  ";
        }
        check (ok, "buffer 64: a note sounds from its own frame (onset)", detail.trim());
    }

    // a MIDI map in the project (0.5.0): the host's CCs (VST3 carries them as parameter changes, the plugin gets them
    // back as CCs at their frames) and a note move volume, slice pitch, slice end (an endless knob) and reverse, as in
    // process; the host keeps the map with the project
    {
        namespace fm = flipperplug::midi;
        FlipperProcessor mref;
        mref.setPlayHead (&playHead);
        mref.setPlayConfigDetails (0, 2, 48000.0, 512);
        mref.setNonRealtime (true);
        mref.prepareToPlay (48000.0, 512);
        mref.loadAudio (makeLoop (48000.0), "loop 90 bpm.wav");
        scene (mref);
        setReal (mref, "sample_mode", 1.0f);  // repitch
        fm::Map map;
        auto bind = [&map] (fm::Target t, bool note, int number, fm::Encoding e) {
            fm::Binding b;
            b.target = t;
            b.source = note ? fm::Source::note : fm::Source::cc;
            b.number = (uint8_t) number;
            b.encoding = e;
            b.pickup = fm::Pickup::jump;
            map.bind (b);
        };
        bind (fm::Target::volume, false, 21, fm::Encoding::absolute);
        bind (fm::Target::slicePitch, false, 24, fm::Encoding::absolute);
        bind (fm::Target::sliceEnd, false, 23, fm::Encoding::twos);
        bind (fm::Target::reverse, true, 36, fm::Encoding::absolute);
        mref.setMidiMap (map);
        juce::MemoryBlock st;
        mref.getStateInformation (st);
        const int base = FlipperProcessor::defaultBaseNote;
        std::vector<std::pair<int64_t, juce::MidiMessage>> ev {
            { 0, juce::MidiMessage::noteOn (1, base + 1, 1.0f) },       { 3001, juce::MidiMessage::controllerEvent (1, 24, 90) },
            { 9000, juce::MidiMessage::controllerEvent (1, 21, 70) },   { 14000, juce::MidiMessage::noteOff (1, base + 1) },
            { 15013, juce::MidiMessage::noteOn (1, base + 2, 1.0f) },   { 15600, juce::MidiMessage::controllerEvent (1, 23, 127) },
            { 15601, juce::MidiMessage::controllerEvent (1, 23, 127) }, { 21000, juce::MidiMessage::noteOn (1, 36, 1.0f) },
            { 21001, juce::MidiMessage::noteOff (1, 36) },              { 24000, juce::MidiMessage::noteOn (1, base + 2, 1.0f) },
            { 30000, juce::MidiMessage::controllerEvent (1, 21, 110) }, { 52000, juce::MidiMessage::noteOff (1, base + 2) },
        };
        const int64_t frames = 70000;
        const auto want = renderMidi (mref, ev, frames);
        std::vector<std::pair<int64_t, juce::MidiMessage>> notesOnly;
        for (auto& e : ev)
            if (e.second.isNoteOnOrOff() && e.second.getNoteNumber() != 36)
                notesOnly.push_back (e);
        FlipperProcessor plain;
        plain.setPlayHead (&playHead);
        plain.setPlayConfigDetails (0, 2, 48000.0, 512);
        plain.setNonRealtime (true);
        plain.prepareToPlay (48000.0, 512);
        plain.setStateInformation (st.getData(), (int) st.getSize());
        const auto unmoved = renderMidi (plain, notesOnly, frames);
        auto m1 = open (*format, d, true);
        if (m1 != nullptr)
        {
#if JUCE_MAC
            const auto w = isAu ? wrapAu (*m1, st) : wrapVst3 (st);
#else
            const auto w = wrapVst3 (st);
#endif
            m1->setStateInformation (w.getData(), (int) w.getSize());
            const auto got = renderMidi (*m1, ev, frames);
            check (maxDiff (want, got) == 0.0 && maxDiff (want, unmoved) > 0.01 && peak (want) > 0.05,
                   "CCs and a note on a MIDI map move volume, pitch, end, reverse as in process",
                   "max diff " + juce::String (maxDiff (want, got), 9) + ", the moves change it by " + juce::String (maxDiff (want, unmoved), 3));

            juce::MemoryBlock saved;
            m1->getStateInformation (saved);
#if JUCE_MAC
            const auto ours = isAu ? unwrapAu (saved) : unwrapVst3 (saved);
#else
            const auto ours = unwrapVst3 (saved);
#endif
            FlipperProcessor back;
            back.setStateInformation (ours.getData(), (int) ours.getSize());
            auto m2 = open (*format, d, true);
            double again = 1.0;
            if (m2 != nullptr)
            {
                m2->setStateInformation (saved.getData(), (int) saved.getSize());
                FlipperProcessor fresh;  // the moves above changed the hosted chop: compare with what the host kept
                fresh.setPlayHead (&playHead);
                fresh.setPlayConfigDetails (0, 2, 48000.0, 512);
                fresh.setNonRealtime (true);
                fresh.prepareToPlay (48000.0, 512);
                fresh.setStateInformation (ours.getData(), (int) ours.getSize());
                again = maxDiff (renderMidi (fresh, ev, frames), renderMidi (*m2, ev, frames));
            }
            check (back.midiMap().toString() == map.toString() && m2 != nullptr && again == 0.0,
                   "the host saves the MIDI map with the project and a new instance plays it the same",
                   juce::String ((int) back.midiMap().binds.size()) + " bindings back, max diff " + juce::String (again, 9));
        }
        else
            check (false, "the host opens the plugin (MIDI map)");
    }

    // the record (0.5.0 step 6): a project with play on and with DAW off plays it alone; MIDI scratches it (an
    // endless knob, the pitch wheel, a pad on its hold) and cuts it (the fader on a CC), the host's hand automation
    // (hand on, hand) moves it: the built plugin plays what the plugin code plays, and keeps the record's settings
    {
        namespace fm = flipperplug::midi;
        auto make = [] {
            auto p = std::make_unique<FlipperProcessor>();
            p->setPlayHead (&playHead);
            p->setPlayConfigDetails (0, 2, 48000.0, 512);
            p->setNonRealtime (true);
            p->prepareToPlay (48000.0, 512);
            return p;
        };
        auto rref = make();
        rref->loadAudio (makeLoop (48000.0), "loop 90 bpm.wav");
        setReal (*rref, "sample_mode", 1.0f);  // repitch
        rref->setRecordWithDaw (false);
        rref->setFaderCutIn (0.04f);
        setReal (*rref, "rec_play", 1.0f);
        setReal (*rref, "rec_curve", 0.7f);
        fm::Map map;
        auto bind = [&map] (fm::Target t, fm::Source src, int number, int channel, fm::Encoding e) {
            fm::Binding b;
            b.target = t;
            b.source = src;
            b.number = (uint8_t) number;
            b.channel = (uint8_t) (channel - 1);
            b.encoding = e;
            map.bind (b);
        };
        bind (fm::Target::platter, fm::Source::cc, 1, 1, fm::Encoding::twos);
        bind (fm::Target::platter, fm::Source::bend, 0, 1, fm::Encoding::absolute);
        bind (fm::Target::platterHold, fm::Source::note, 36, 10, fm::Encoding::absolute);
        bind (fm::Target::recFader, fm::Source::cc, 2, 1, fm::Encoding::absolute);
        rref->setMidiMap (map);
        juce::MemoryBlock st;
        rref->getStateInformation (st);

        std::vector<std::pair<int64_t, juce::MidiMessage>> ev;
        for (int i = 0; i < 12; ++i)
            ev.push_back ({ 4800 + i * 480, juce::MidiMessage::controllerEvent (1, 1, 1) });
        ev.push_back ({ 24000, juce::MidiMessage::pitchWheel (1, 16000) });
        ev.push_back ({ 36000, juce::MidiMessage::pitchWheel (1, 1000) });
        ev.push_back ({ 48000, juce::MidiMessage::pitchWheel (1, 8192) });
        ev.push_back ({ 50000, juce::MidiMessage::noteOn (10, 36, 1.0f) });
        ev.push_back ({ 60000, juce::MidiMessage::noteOff (10, 36) });
        for (int i = 0; i < 8; ++i)
            ev.push_back ({ 62003 + i * 1500, juce::MidiMessage::controllerEvent (1, 2, i % 2 == 0 ? 127 : 0) });  // (0.6.3: 0 the open left end; it ends open)
        // the host's hand: on at block 160, moved on for 20 blocks, off at block 190
        auto take = [&ev] (juce::AudioProcessor& p, const std::function<void (const char* name, float norm)>& set) {
            const int channels = std::max (2, std::max (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()));
            const int64_t frames = 110000;
            const int block = 512;
            Out out (2, std::vector<float> ((size_t) frames, 0.0f));
            juce::AudioBuffer<float> buf (channels, block);
            juce::MidiBuffer midi;
            int k = 0;
            for (int64_t pos = 0; pos < frames; pos += block, ++k)
            {
                if (k == 160)
                {
                    set ("record hand", 0.5f);
                    set ("record hand on", 1.0f);
                }
                if (k > 160 && k <= 180)
                    set ("record hand", 0.5f + 0.002f * (float) (k - 160));
                if (k == 190)
                    set ("record hand on", 0.0f);
                const int n = (int) std::min<int64_t> (block, frames - pos);
                midi.clear();
                for (auto& [at, m] : ev)
                    if (at >= pos && at < pos + n)
                        midi.addEvent (m, (int) (at - pos));
                buf.clear();
                juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), channels, n);
                p.processBlock (view, midi);
                for (int c = 0; c < 2; ++c)
                    std::copy (view.getReadPointer (c), view.getReadPointer (c) + n, out[(size_t) c].begin() + pos);
            }
            return out;
        };
        auto inproc = make();
        inproc->setStateInformation (st.getData(), (int) st.getSize());
        const auto want = take (*inproc, [&inproc] (const char* name, float norm) {
            for (auto* q : inproc->getParameters())
                if (q->getName (100) == name)
                    q->setValueNotifyingHost (norm);
        });
        auto still = make();  // the same without the host's hand: it differs
        still->setStateInformation (st.getData(), (int) st.getSize());
        const double handMoves = maxDiff (want, take (*still, [] (const char*, float) {}));
        auto h = open (*format, d, true);
        if (h != nullptr)
        {
#if JUCE_MAC
            const auto w = isAu ? wrapAu (*h, st) : wrapVst3 (st);
#else
            const auto w = wrapVst3 (st);
#endif
            h->setStateInformation (w.getData(), (int) w.getSize());
            const auto got = take (*h, [&h] (const char* name, float norm) {
                if (auto* q = hosted (*h, name))
                    q->setValue (norm);
            });
            check (maxDiff (want, got) == 0.0 && peak (want) > 0.05 && handMoves > 0.01,
                   "the record played alone, scratched and cut from MIDI, moved by the host's hand: as in process",
                   "max diff " + juce::String (maxDiff (want, got), 9) + ", peak " + juce::String (peak (want), 3) + ", the hand changes it by "
                       + juce::String (handMoves, 3));
            juce::MemoryBlock saved;
            h->getStateInformation (saved);
#if JUCE_MAC
            const auto ours = isAu ? unwrapAu (saved) : unwrapVst3 (saved);
#else
            const auto ours = unwrapVst3 (saved);
#endif
            FlipperProcessor back;
            back.setStateInformation (ours.getData(), (int) ours.getSize());
            const bool kept = ! back.getRecordWithDaw() && std::abs (back.getFaderCutIn() - 0.04f) < 1.0e-6f && back.isRecordPlaying()
                              && std::abs (back.apvts.getRawParameterValue ("rec_curve")->load() - 0.7f) < 1.0e-6f
                              && back.midiMap().count (fm::Target::platter) == 2;
            check (kept, "the host keeps the record's settings and its MIDI with the project");
        }
        else
            check (false, "the host opens the plugin (record)");
    }

    // scratch patterns (0.5.0 step 7): a project in scratch mode, a flare picked at 1/2 beat, pad 4 on its own crab;
    // MIDI notes scratch pads 2 and 4 (soft and hard) and the host turns the pick to transformer midway: the built
    // plugin plays what the plugin code plays (the DAW stopped: each starts at once), and keeps it all with the project
    {
        auto make = [] {
            auto p = std::make_unique<FlipperProcessor>();
            p->setPlayHead (&playHead);
            p->setPlayConfigDetails (0, 2, 48000.0, 512);
            p->setNonRealtime (true);
            p->prepareToPlay (48000.0, 512);
            return p;
        };
        auto sref = make();
        sref->loadAudio (makeLoop (48000.0), "loop 90 bpm.wav");
        scene (*sref);
        setReal (*sref, "scratch", 1.0f);
        setReal (*sref, "rec_pattern", 5.0f);  // flare
        setReal (*sref, "rec_length", 0.0f);   // 1/2 beat
        sref->setPadPattern (3, 7);            // pad 4: crab
        juce::MemoryBlock st;
        sref->getStateInformation (st);
        const int base = FlipperProcessor::scratchZoneNote;  // (0.6.1: the scratch zone, C-1 .. D#0)
        std::vector<std::pair<int64_t, juce::MidiMessage>> ev {
            { 3001, juce::MidiMessage::noteOn (1, base + 1, (juce::uint8) 50) },  { 40000, juce::MidiMessage::noteOff (1, base + 1) },
            { 40000, juce::MidiMessage::noteOn (1, base + 3, (juce::uint8) 127) }, { 70000, juce::MidiMessage::noteOff (1, base + 3) },
            { 72100, juce::MidiMessage::noteOn (1, base + 1, (juce::uint8) 100) }, { 100000, juce::MidiMessage::noteOff (1, base + 1) },
        };
        auto take = [&ev] (juce::AudioProcessor& p, const std::function<void (const char* name, float norm)>& set) {
            const int channels = std::max (2, std::max (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()));
            const int64_t frames = 110000;
            const int block = 512;
            Out out (2, std::vector<float> ((size_t) frames, 0.0f));
            juce::AudioBuffer<float> buf (channels, block);
            juce::MidiBuffer midi;
            int k = 0;
            for (int64_t pos = 0; pos < frames; pos += block, ++k)
            {
                if (k == 150)
                    set ("record pattern", 4.0f / 7.0f);  // transformer, from the next cycle
                const int n = (int) std::min<int64_t> (block, frames - pos);
                midi.clear();
                for (auto& [at, m] : ev)
                    if (at >= pos && at < pos + n)
                        midi.addEvent (m, (int) (at - pos));
                buf.clear();
                juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), channels, n);
                p.processBlock (view, midi);
                for (int c = 0; c < 2; ++c)
                    std::copy (view.getReadPointer (c), view.getReadPointer (c) + n, out[(size_t) c].begin() + pos);
            }
            return out;
        };
        auto inproc = make();
        inproc->setStateInformation (st.getData(), (int) st.getSize());
        const auto want = take (*inproc, [&inproc] (const char* name, float norm) {
            for (auto* q : inproc->getParameters())
                if (q->getName (100) == name)
                    q->setValueNotifyingHost (norm);
        });
        auto plain = make();  // the same with the scratch zone off: it differs
        plain->setStateInformation (st.getData(), (int) st.getSize());
        plain->setScratchZone (false);
        const auto plainOut = take (*plain, [] (const char*, float) {});
        const double scratched = maxDiff (want, plainOut);
        auto h = open (*format, d, true);
        if (h != nullptr)
        {
#if JUCE_MAC
            const auto w = isAu ? wrapAu (*h, st) : wrapVst3 (st);
#else
            const auto w = wrapVst3 (st);
#endif
            h->setStateInformation (w.getData(), (int) w.getSize());
            const auto got = take (*h, [&h] (const char* name, float norm) {
                if (auto* q = hosted (*h, name))
                    q->setValue (norm);
            });
            juce::MemoryBlock saved;
            h->getStateInformation (saved);
#if JUCE_MAC
            const auto ours = isAu ? unwrapAu (saved) : unwrapVst3 (saved);
#else
            const auto ours = unwrapVst3 (saved);
#endif
            FlipperProcessor back;
            back.setStateInformation (ours.getData(), (int) ours.getSize());
            const bool kept = back.isScratchMode() && back.recordPattern() == 4 && back.recordPatternLength() == 0
                              && back.sliceSettings (3).scratch == 7 && back.sliceSettings (1).scratch == -1;
            check (maxDiff (want, got) == 0.0 && peak (want) > 0.05 && scratched > 0.01 && kept,
                   "scratch patterns from MIDI (a pad's own, the pick automated): as in process; the project keeps them",
                   "max diff " + juce::String (maxDiff (want, got), 9) + ", peak " + juce::String (peak (want), 3) + ", pads mode differs by "
                       + juce::String (scratched, 3) + (kept ? ", kept" : ", NOT kept"));
        }
        else
            check (false, "the host opens the plugin (scratch)");
    }
    // Exercise embedded, edited samples through the built plugin and a second instance.
    for (auto kind : { flipper::Texture::vinyl, flipper::Texture::lossy, flipper::Texture::delta })
    {
        FlipperProcessor source;
        source.setPlayHead (&playHead);
        source.setPlayConfigDetails (0, 2, 48000.0, 512);
        source.setNonRealtime (true);
        source.prepareToPlay (48000.0, 512);
        source.loadAudio (makeLoop (48000), "loop 90 bpm.wav");
        scene (source);
        source.setDrumView (false);
        const auto before = source.originalSample();
        const bool started = source.printSample (kind, 2);
        for (int k = 0; k < 500 && source.isLoading(); ++k)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        if (kind == flipper::Texture::vinyl)
        {
            setReal (source, "fx_crush_on", 1);
            setReal (source, "fx_crush", 0.82f);
            setReal (source, "fx_crush_mode", 2);
            setReal (source, "sample_mode", 2);
            setReal (source, "grain_position", 0.41f);
            setReal (source, "grain_size", 82);
            setReal (source, "grain_density", 0.64f);
            setReal (source, "grain_rate", 0.25f);
            setReal (source, "grain_depth", 0.24f);
        }
        juce::MemoryBlock state;
        source.getStateInformation (state);
        if (kind == flipper::Texture::vinyl && std::getenv ("FLIPPER_EXPORT_TEST_STATE") != nullptr)
            juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("flipper_hosttest_settings")
                .getChildFile ("current.state").replaceWithData (state.getData(), state.getSize());
        auto h = open (*format, d, true);
        auto again = open (*format, d, true);
        bool ok = started && ! source.isLoading() && source.originalSample() != before && h && again;
        if (ok)
        {
#if JUCE_MAC
            const auto w = isAu ? wrapAu (*h, state) : wrapVst3 (state);
#else
            const auto w = wrapVst3 (state);
#endif
            h->setStateInformation (w.getData(), (int) w.getSize());
            juce::MemoryBlock hostState;
            h->getStateInformation (hostState);
            again->setStateInformation (hostState.getData(), (int) hostState.getSize());
            const auto reference = render (source, pattern, frames);
            ok = peak (reference) > 0.00001 && maxDiff (reference, render (*h, pattern, frames)) == 0
                && maxDiff (reference, render (*again, pattern, frames)) == 0;
        }
        check (ok, "sample print through host save and reopen " + juce::String ((int) kind));
    }
    juce::ignoreUnused (isAu);
}
} // namespace

#if JUCE_WINDOWS && defined (_MSC_VER)
// Console argv uses the current Windows code page, even for builds with /utf-8.
int wmain (int argc, wchar_t** argv)
#else
int main (int argc, char** argv)
#endif
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
    {
#if JUCE_WINDOWS && defined (_MSC_VER)
        args.add (juce::String (argv[i]));
#else
        args.add (juce::String::fromUTF8 (argv[i]));
#endif
    }
    if (args.isEmpty())
    {
        std::printf ("usage: flipper_hosttest <\"" FLIPPER_PRODUCT_NAME ".vst3\" | \"" FLIPPER_PRODUCT_NAME ".component\"> [...]\n");
#if JUCE_MAC
        std::puts ("       flipper_hosttest --local-au \"/path/to/" FLIPPER_PRODUCT_NAME ".component\"");
#endif
        return 2;
    }

    // A fresh home for this process's settings and crash markers. Two test hosts may run at once.
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("flipper_hosttest_" + juce::Uuid().toString());
    if (dir.exists() || ! dir.createDirectory())
        return 3;
    const juce::ScopeGuard cleanup { [&] { dir.deleteRecursively (false); } };
    const auto sessions = dir.getChildFile ("sessions");
#if JUCE_WINDOWS
    if (_wputenv_s (L"FLIPPER_SETTINGS_DIR", dir.getFullPathName().toWideCharPointer()) != 0
        || _wputenv_s (L"FLIPPER_SESSIONS_DIR", sessions.getFullPathName().toWideCharPointer()) != 0)
#else
    if (setenv ("FLIPPER_SETTINGS_DIR", dir.getFullPathName().toRawUTF8(), 1) != 0
        || setenv ("FLIPPER_SESSIONS_DIR", sessions.getFullPathName().toRawUTF8(), 1) != 0)
#endif
        return 3;
    juce::ScopedJuceInitialiser_GUI gui;
#if JUCE_MAC
    const bool local = args.contains ("--local-au");
    if (local)
    {
        if (args[0] != "--local-au" || args.size() != 2 || std::getenv ("FLIPPER_HOSTTEST_064") != nullptr)
        {
            std::puts ("Use --local-au with exactly one staged " FLIPPER_PRODUCT_NAME ".component and no legacy plug-in path.");
            return 2;
        }
        args.remove (0);
        if (! localAU::registerStaged (juce::File::getCurrentWorkingDirectory().getChildFile (args[0])))
        {
            std::puts ("Could not register the staged " FLIPPER_PRODUCT_NAME " AU. No installed fallback was used.");
            return 7;
        }
    }
#endif
    for (const auto& arg : args)
        testFile (juce::File::getCurrentWorkingDirectory().getChildFile (arg).getFullPathName());
#if JUCE_MAC
    if (local)
        check (localAU::calls.load() > 0, "AU instances created by the staged bundle's factory", juce::String (localAU::calls.load()));
#endif
    std::printf ("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
