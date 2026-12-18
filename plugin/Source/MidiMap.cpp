// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "MidiMap.h"

#include <optional>

namespace flipperplug::midi
{
namespace
{
constexpr TargetInfo infos[] = {
    { "", "", Kind::knob, Where::message, nullptr, 0 },
    { "volume", "volume", Kind::knob, Where::param, "volume", 0 },
    { "loop", "sample is", Kind::seg, Where::param, "sample_loop", 2 },
    { "mode", "mode", Kind::seg, Where::param, "sample_mode", 3 },
    { "key", "tune", Kind::knob, Where::param, "sample_key", 0 },
    { "speed", "speed", Kind::knob, Where::param, "sample_speed", 0 },
    { "drums", "crisp", Kind::toggle, Where::param, "sample_drums", 0 },  // (0.7.2: its name on the screen; the id stays)
    { "sync", "follow DAW tempo", Kind::toggle, Where::param, "sample_sync", 0 },
    { "playAs", "play as", Kind::seg, Where::param, "play_mode", 2 },  // pads · melody (0.6.1; the parameter keeps scratch and fx keys from before)
    { "voices", "voices", Kind::seg, Where::param, "sample_voices", 2 },
    { "padPlays", "playback", Kind::seg, Where::param, "sample_play", 2 },
    { "filter", "filter", Kind::knob, Where::param, "fx_filter", 0 },
    { "fx.punch", "punch", Kind::knob, Where::param, "fx_punch", 0 },
    { "fx.distort", "distort", Kind::knob, Where::param, "fx_distort", 0 },
    { "fx.crush", "crush", Kind::knob, Where::param, "fx_crush", 0 },
    { "fx.tape", "tape", Kind::knob, Where::param, "fx_tape", 0 },
    { "fx.chorus", "chorus", Kind::knob, Where::param, "fx_chorus", 0 },
    { "fx.noise", "texture", Kind::knob, Where::param, "fx_noise", 0 },
    { "fx.echo", "echo", Kind::knob, Where::param, "fx_echo", 0 },
    { "fx.space", "space", Kind::knob, Where::param, "fx_space", 0 },
    { "fx.all", "fx master", Kind::knob, Where::param, "fx_all", 0 },
    { "fx.filter.on", "filter on", Kind::toggle, Where::param, "fx_filter_on", 0 },
    { "fx.punch.on", "punch on", Kind::toggle, Where::param, "fx_punch_on", 0 },
    { "fx.distort.on", "distort on", Kind::toggle, Where::param, "fx_distort_on", 0 },
    { "fx.crush.on", "crush on", Kind::toggle, Where::param, "fx_crush_on", 0 },
    { "fx.tape.on", "tape on", Kind::toggle, Where::param, "fx_tape_on", 0 },
    { "fx.chorus.on", "chorus on", Kind::toggle, Where::param, "fx_chorus_on", 0 },
    { "fx.noise.on", "texture on", Kind::toggle, Where::param, "fx_noise_on", 0 },
    { "fx.echo.on", "echo on", Kind::toggle, Where::param, "fx_echo_on", 0 },
    { "fx.space.on", "space on", Kind::toggle, Where::param, "fx_space_on", 0 },
    { "fx.on", "fx master on", Kind::toggle, Where::param, "fx_on", 0 },
    { "fx.filter.type", "filter type", Kind::seg, Where::param, "fx_filter_type", 3 },
    { "fx.filter.slope", "slope", Kind::seg, Where::param, "fx_filter_slope", 2 },
    { "fx.filter.reso", "resonance", Kind::knob, Where::param, "fx_filter_reso", 0 },
    { "fx.filter.circuit", "circuit", Kind::seg, Where::param, "fx_filter_circuit", 2 },
    { "fx.filter.place", "place", Kind::seg, Where::param, "fx_filter_place", 2 },
    { "fx.punch.mode", "punch mode", Kind::seg, Where::param, "fx_punch_mode", 2 },
    { "fx.punch.snap", "snap", Kind::knob, Where::param, "fx_punch_snap", 0 },
    { "fx.punch.mix", "punch mix", Kind::knob, Where::param, "fx_punch_mix", 0 },
    { "fx.distort.type", "distort type", Kind::seg, Where::param, "fx_distort_type", 5 },
    { "fx.distort.tone", "distort tone", Kind::knob, Where::param, "fx_distort_tone", 0 },
    { "fx.distort.focus", "focus", Kind::knob, Where::param, "fx_distort_focus", 0 },
    { "fx.distort.mix", "distort mix", Kind::knob, Where::param, "fx_distort_mix", 0 },
    { "fx.distort.flux", "distort flux", Kind::knob, Where::param, "fx_distort_flux", 0 },
    { "fx.crush.rate", "rate", Kind::knob, Where::param, "fx_crush_rate", 0 },
    { "fx.crush.smooth", "steps · smooth", Kind::seg, Where::param, "fx_crush_smooth", 2 },
    { "fx.crush.bits", "bits", Kind::knob, Where::param, "fx_crush_bits", 0 },
    { "fx.crush.mix", "crush mix", Kind::knob, Where::param, "fx_crush_mix", 0 },
    { "fx.crush.flux", "crush flux", Kind::knob, Where::param, "fx_crush_flux", 0 },
    { "fx.tape.flux", "tape flux", Kind::knob, Where::param, "fx_tape_flux", 0 },
    { "fx.chorus.speed", "chorus speed", Kind::knob, Where::param, "fx_chorus_speed", 0 },
    { "fx.chorus.range", "range", Kind::knob, Where::param, "fx_chorus_range", 0 },
    { "fx.chorus.mix", "chorus mix", Kind::knob, Where::param, "fx_chorus_mix", 0 },
    { "fx.noise.type", "texture type", Kind::seg, Where::param, "fx_noise_type", 3 },
    { "fx.noise.tone", "texture tone", Kind::knob, Where::param, "fx_noise_tone", 0 },
    { "fx.noise.flux", "texture flux", Kind::knob, Where::param, "fx_noise_flux", 0 },
    { "fx.echo.mode", "echo mode", Kind::seg, Where::param, "fx_echo_mode", 4 },
    { "fx.echo.time", "time", Kind::knob, Where::param, "fx_echo_time", 0 },
    { "fx.echo.repeats", "repeats", Kind::knob, Where::param, "fx_echo_repeats", 0 },
    { "fx.echo.tone", "echo tone", Kind::knob, Where::param, "fx_echo_tone", 0 },
    { "fx.echo.grainPitch", "grain pitch", Kind::knob, Where::param, "fx_echo_grain_pitch", 0 },
    { "fx.echo.grainRev", "grain direction", Kind::seg, Where::param, "fx_echo_grain_rev", 2 },
    { "fx.echo.sync", "echo sync · ms", Kind::seg, Where::param, "fx_echo_sync", 2 },  // (0.6.3)
    { "fx.echo.ms", "echo ms", Kind::knob, Where::param, "fx_echo_ms", 0 },
    { "fx.echo.pingpong", "echo ping-pong", Kind::toggle, Where::param, "fx_echo_pingpong", 0 },  // (0.6.4)
    { "fx.space.model", "space model", Kind::seg, Where::param, "fx_space_model", 5 },
    { "fx.space.decay", "decay", Kind::knob, Where::param, "fx_space_decay", 0 },
    { "fx.space.predelay", "pre-delay", Kind::knob, Where::param, "fx_space_predelay", 0 },
    { "fx.space.stereo", "stereo", Kind::knob, Where::param, "fx_space_stereo", 0 },
    { "fx.space.flux", "space flux", Kind::knob, Where::param, "fx_space_flux", 0 },
    { "fx.all.input", "input", Kind::knob, Where::param, "fx_all_input", 0 },
    { "fx.all.width", "width", Kind::knob, Where::param, "fx_all_width", 0 },
    { "fx.all.tone", "tone", Kind::knob, Where::param, "fx_all_tone", 0 },
    { "fx.all.output", "output", Kind::knob, Where::param, "fx_all_output", 0 },
    { "rec.start", "record start time", Kind::seg, Where::param, "rec_start", 6 },
    { "rec.stop", "record stop time", Kind::seg, Where::param, "rec_stop", 8 },
    { "rec.fader", "fader", Kind::knob, Where::param, "rec_fader", 0 },
    { "rec.curve", "fader curve", Kind::knob, Where::param, "rec_curve", 0 },
    { "rec.play", "record play", Kind::toggle, Where::param, "rec_play", 0 },
    { "rec.pattern", "pattern", Kind::seg, Where::param, "rec_pattern", 8 },
    { "rec.length", "pattern length", Kind::seg, Where::param, "rec_length", 4 },
    { "scratchMode", "scratch mode", Kind::toggle, Where::param, "scratch", 0 },  // (0.6.1: an old map's: flips the fx screen)
    { "rec.cue", "cue mode", Kind::toggle, Where::param, "rec_cue", 0 },
    { "rec.spin", "spin-down", Kind::toggle, Where::param, "rec_spin", 0 },
    { "rec.spinUp", "spin-up", Kind::toggle, Where::param, "rec_spinup", 0 },
    { "rec.push", "platter speed", Kind::knob, Where::param, "rec_push", 0 },
    { "rec.holdAll", "record hold", Kind::toggle, Where::param, "rec_hold", 0 },  // (0.6.1) a note: held while held
    { "view", "screen", Kind::seg, Where::param, "view", 2 },
    { "strip.repeat", "repeat strip", Kind::toggle, Where::param, "strip_repeat", 0 },  // (0.6.3) a note: held while held
    { "strip.repeat.rate", "repeat step", Kind::seg, Where::param, "strip_repeat_rate", 7 },
    { "strip.repeat.triplet", "triplets", Kind::toggle, Where::param, "strip_repeat_triplet", 0 },
    { "strip.filter", "filter strip", Kind::toggle, Where::param, "strip_filter", 0 },
    { "strip.filter.pos", "filter strip place", Kind::knob, Where::param, "strip_filter_pos", 0 },
    { "sample.gain", "whole sample gain", Kind::knob, Where::param, "sample_gain", 0 },  // (레네, after 0.7.2: "'전체' 샘플게인")
    { "engine", "engine", Kind::seg, Where::param, "sample_engine", 4 },
    { "xy.active", "xy fx active", Kind::toggle, Where::param, "xy_active", 0 },
    { "xy.program", "xy fx program", Kind::seg, Where::param, "xy_program", 6 },
    { "xy.x", "xy fx x", Kind::knob, Where::param, "xy_x", 0 },
    { "xy.y", "xy fx y", Kind::knob, Where::param, "xy_y", 0 },
    { "fx.echo.chip", "echo chip", Kind::toggle, Where::param, "fx_echo_chip", 0 },
    { "fx.space.tone", "space tone", Kind::knob, Where::param, "fx_space_tone", 0 },
    { "fx.tape.wow", "tape wow", Kind::knob, Where::param, "fx_tape_wow", 0 },
    { "fx.tape.flutter", "tape flutter", Kind::knob, Where::param, "fx_tape_flutter", 0 },
    { "fx.crush.mode", "crush mode", Kind::seg, Where::param, "fx_crush_mode", 3 },
    { "fx.crush.output", "crush output", Kind::seg, Where::param, "fx_crush_output", 2 },
    { "grain.position", "grain position", Kind::knob, Where::param, "grain_position", 0 },
    { "grain.size", "grain size", Kind::knob, Where::param, "grain_size", 0 },
    { "grain.density", "grain density", Kind::knob, Where::param, "grain_density", 0 },
    { "grain.rate", "grain LFO rate", Kind::knob, Where::param, "grain_rate", 0 },
    { "grain.depth", "grain LFO depth", Kind::knob, Where::param, "grain_depth", 0 },
    { "env.on", "melody envelope", Kind::toggle, Where::param, "melody_env_on", 0 },
    { "env.attack", "melody attack", Kind::knob, Where::param, "melody_env_attack", 0 },
    { "env.decay", "melody decay", Kind::knob, Where::param, "melody_env_decay", 0 },
    { "env.sustain", "melody sustain", Kind::knob, Where::param, "melody_env_sustain", 0 },
    { "env.release", "melody release", Kind::knob, Where::param, "melody_env_release", 0 },
    { "limiter", "limiter", Kind::seg, Where::param, "limit_mode", 3 },
    { "rec.stopKey", "record stop", Kind::key, Where::message, nullptr, 0 },
    { "rec.platter", "platter", Kind::knob, Where::record, nullptr, 0 },
    { "rec.hold", "hold while pressed", Kind::key, Where::record, nullptr, 0 },  // (0.6.1: was "platter hold")
    { "rec.cueSet", "set cue", Kind::key, Where::message, nullptr, 0 },
    { "rec.cueBack", "back to cue", Kind::key, Where::message, nullptr, 0 },
    { "slice.start", "slice start", Kind::knob, Where::slice, nullptr, 0 },
    { "slice.end", "slice end", Kind::knob, Where::slice, nullptr, 0 },
    { "slice.pitch", "slice pitch", Kind::knob, Where::slice, nullptr, 0 },
    { "slice.volume", "slice volume", Kind::knob, Where::slice, nullptr, 0 },
    { "slice.fadeIn", "fade in", Kind::knob, Where::slice, nullptr, 0 },
    { "slice.fadeOut", "fade out", Kind::knob, Where::slice, nullptr, 0 },
    { "slice.reverse", "reverse", Kind::toggle, Where::slice, nullptr, 0 },
    { "slice.skip", "skip", Kind::toggle, Where::message, nullptr, 0 },
    { "applyTo", "apply to", Kind::seg, Where::message, nullptr, 2 },
    { "chopBy", "chop by", Kind::seg, Where::message, nullptr, 3 },
    { "slices", "sensitivity", Kind::knob, Where::message, nullptr, 0 },  // (0.7.3: its caption; the id kept)
    { "division", "grid", Kind::seg, Where::message, nullptr, 5 },
    { "reChop", "re-chop", Kind::key, Where::message, nullptr, 0 },
    { "lazy", "lazy start", Kind::key, Where::message, nullptr, 0 },
    { "magnet", "magnet", Kind::toggle, Where::message, nullptr, 0 },
    { "pages", "pages", Kind::seg, Where::message, nullptr, 4 },
    { "undo", "undo", Kind::key, Where::message, nullptr, 0 },
    { "redo", "redo", Kind::key, Where::message, nullptr, 0 },
    { "help", "help", Kind::key, Where::message, nullptr, 0 },
    { "panic", "stop all", Kind::key, Where::message, nullptr, 0 },
    { "dice", "dice", Kind::key, Where::message, nullptr, 0 },
    { "chaos", "chaos", Kind::knob, Where::message, nullptr, 0 },
    // (0.7.1)
    { "truncate", "truncate", Kind::key, Where::message, nullptr, 0 },
    { "normalize", "normalize", Kind::key, Where::message, nullptr, 0 },
    { "preview", "preview", Kind::key, Where::message, nullptr, 0 },
    { "channels", "channels", Kind::seg, Where::message, nullptr, 5 },
    { "stereoView", "stereo view", Kind::toggle, Where::message, nullptr, 0 },
    { "fx.pad1", "fx pad 1 (cut)", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad2", "fx pad 2", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad3", "fx pad 3", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad4", "fx pad 4", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad5", "fx pad 5", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad6", "fx pad 6", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad7", "fx pad 7", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad8", "fx pad 8", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad9", "fx pad 9", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad10", "fx pad 10", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad11", "fx pad 11", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad12", "fx pad 12", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad13", "fx pad 13", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad14", "fx pad 14", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad15", "fx pad 15", Kind::key, Where::pad, nullptr, 0 },
    { "fx.pad16", "fx pad 16", Kind::key, Where::pad, nullptr, 0 },
    { "cell.volume", "cell volume", Kind::knob, Where::message, nullptr, 0 },
    { "cell.pan", "cell pan", Kind::knob, Where::message, nullptr, 0 },
    { "cell.pitch", "cell pitch", Kind::knob, Where::message, nullptr, 0 },
    { "cell.attack", "cell fade in", Kind::knob, Where::message, nullptr, 0 },
    { "cell.release", "cell fade out", Kind::knob, Where::message, nullptr, 0 },
    { "cell.engine", "cell engine", Kind::seg, Where::message, nullptr, 4 },
    { "cell.filter", "cell filter", Kind::knob, Where::message, nullptr, 0 },
    { "cell.punch", "cell punch", Kind::knob, Where::message, nullptr, 0 },
    { "cell.distort", "cell distort", Kind::knob, Where::message, nullptr, 0 },
    { "cell.crush", "cell crush", Kind::knob, Where::message, nullptr, 0 },
    { "cell.tape", "cell tape", Kind::knob, Where::message, nullptr, 0 },
    { "cell.echo", "cell echo send", Kind::knob, Where::message, nullptr, 0 },
    { "cell.space", "cell space send", Kind::knob, Where::message, nullptr, 0 },
    { "cell.preview", "cell preview", Kind::key, Where::message, nullptr, 0 },
    { "cell.normalize", "cell normalize", Kind::key, Where::message, nullptr, 0 },
    { "cell.truncate", "cell truncate", Kind::key, Where::message, nullptr, 0 },
    { "scratch.hear", "scratch!", Kind::key, Where::pad, nullptr, 0 },  // (while held, as the fx pads)
    { "scratch.zone", "scratch zone", Kind::toggle, Where::message, nullptr, 0 },
    { "slice.filter", "slice filter", Kind::knob, Where::slice, nullptr, 0 },
    { "glide", "glide", Kind::knob, Where::message, nullptr, 0 },
    { "sample.previous", "previous sample", Kind::key, Where::message, nullptr, 0 },
    { "sample.next", "next sample", Kind::key, Where::message, nullptr, 0 },
    { "cell.previous", "previous drum sample", Kind::key, Where::message, nullptr, 0 },
    { "cell.next", "next drum sample", Kind::key, Where::message, nullptr, 0 },
    { "cell.reverse", "drum reverse", Kind::toggle, Where::message, nullptr, 0 },
    { "cell.choke", "choke group", Kind::seg, Where::message, nullptr, 5 },
};
static_assert (std::size (infos) == (size_t) numTargets);

const char* encodingId (Encoding e)
{
    switch (e)
    {
        case Encoding::twos: return "rel2";
        case Encoding::offset: return "rel64";
        case Encoding::signMag: return "relsm";
        case Encoding::absolute: break;
    }
    return "abs";
}

const char* sourceId (Source s)
{
    switch (s)
    {
        case Source::note: return "note";
        case Source::bend: return "bend";
        case Source::cc14: return "cc14";
        case Source::cc: break;
    }
    return "cc";
}

std::optional<Source> sourceFromId (const juce::String& id)
{
    if (id == "cc")
        return Source::cc;
    if (id == "note")
        return Source::note;
    if (id == "bend")
        return Source::bend;
    if (id == "cc14")
        return Source::cc14;
    return std::nullopt;
}

const char* pickupId (Pickup p)
{
    switch (p)
    {
        case Pickup::jump: return "jump";
        case Pickup::catchUp: return "catch";
        case Pickup::setting: break;
    }
    return "set";
}
} // namespace

const TargetInfo& info (Target t)
{
    const int i = (int) t;
    return infos[(size_t) (i > 0 && i < numTargets ? i : 0)];
}

Target fromId (const juce::String& id)
{
    for (int i = 1; i < numTargets; ++i)
        if (id == infos[(size_t) i].id)
            return (Target) i;
    return Target::none;
}

const Binding* Map::find (Target t) const
{
    for (auto& b : binds)
        if (b.target == t)
            return &b;
    return nullptr;
}

int Map::count (Target t) const
{
    return (int) std::count_if (binds.begin(), binds.end(), [t] (const Binding& b) { return b.target == t; });
}

void Map::bind (Binding b)
{
    if (b.target == Target::none)
        return;
    const bool several = isRecordInput (b.target);
    binds.erase (std::remove_if (binds.begin(), binds.end(), [&] (const Binding& o) { return (! several && o.target == b.target) || o.sameSource (b); }),
                 binds.end());
    if (several)
        while (count (b.target) >= maxRecordSources)
            binds.erase (std::find_if (binds.begin(), binds.end(), [&] (const Binding& o) { return o.target == b.target; }));
    if (! std::isfinite (b.sensitivity) || b.sensitivity <= 0.0f)
        b.sensitivity = 1.0f;
    b.sensitivity = juce::jlimit (sensitivities.front(), sensitivities.back(), b.sensitivity);
    binds.push_back (b);
}

void Map::forget (Target t)
{
    binds.erase (std::remove_if (binds.begin(), binds.end(), [t] (const Binding& o) { return o.target == t; }), binds.end());
}

void Map::forget (const Binding& b)
{
    binds.erase (std::remove_if (binds.begin(), binds.end(), [&] (const Binding& o) { return o.target == b.target && o.sameSource (b) && o.source == b.source; }),
                 binds.end());
}

juce::String Map::toString() const
{
    juce::String s ("flipper-midi 1");
    for (auto& b : binds)
    {
        s << "\n" << info (b.target).id << "\t" << sourceId (b.source) << "\t" << (int) b.channel + 1 << "\t"
          << (int) b.number << "\t" << encodingId (b.encoding) << (b.encodingByHand ? "!" : "") << "\t" << pickupId (b.pickup);
        if (! juce::exactlyEqual (b.sensitivity, 1.0f))
            s << "\tsens=" << juce::String (b.sensitivity, 2);
        if (b.latch)
            s << "\ttoggle";  // (0.7.1; an older flipper skips it: while held)
    }
    return s;
}

Map Map::fromString (const juce::String& text)
{
    Map m;
    auto lines = juce::StringArray::fromLines (text);
    if (lines.isEmpty() || ! lines[0].startsWith ("flipper-midi "))
        return m;
    for (int i = 1; i < lines.size(); ++i)
    {
        auto f = juce::StringArray::fromTokens (lines[i], "\t", "");
        if (f.size() < 4)
            continue;
        Binding b;
        b.target = fromId (f[0]);
        const int ch = f[2].getIntValue(), num = f[3].getIntValue();
        const auto src = sourceFromId (f[1]);
        if (b.target == Target::none || ch < 1 || ch > 16 || num < 0 || num > 127 || ! src.has_value())
            continue;
        b.source = *src;
        if ((b.source == Source::cc14 && num >= 32) || (b.source == Source::bend && num != 0))
            continue;
        // a finer source moves a knob or the platter; the hold takes notes and CCs
        const auto& in = info (b.target);
        if (isFine (b.source) && (in.kind != Kind::knob || b.target == Target::platterHold))
            continue;
        b.channel = (uint8_t) (ch - 1);
        b.number = (uint8_t) num;
        const auto enc = f[4];
        b.encodingByHand = enc.endsWithChar ('!');
        const auto e = enc.trimCharactersAtEnd ("!");
        b.encoding = e == "rel2" ? Encoding::twos : e == "rel64" ? Encoding::offset : e == "relsm" ? Encoding::signMag : Encoding::absolute;
        b.pickup = f[5] == "jump" ? Pickup::jump : f[5] == "catch" ? Pickup::catchUp : Pickup::setting;
        for (int k = 6; k < f.size(); ++k)
            if (f[k].startsWith ("sens="))
                b.sensitivity = f[k].fromFirstOccurrenceOf ("=", false, false).getFloatValue();
            else if (f[k] == "toggle")
                b.latch = isHeld (b.target);
        if (b.source != Source::cc)
            b.encoding = Encoding::absolute;
        m.bind (b);
    }
    return m;
}

void makeTable (const Map& m, Table& t)
{
    t.count = 0;
    for (auto& row : t.cc)
        row.fill (-1);
    for (auto& row : t.note)
        row.fill (-1);
    t.bend.fill (-1);
    for (auto& b : m.binds)
    {
        if (t.count >= Table::maxBinds || b.target == Target::none)
            break;
        t.binds[(size_t) t.count] = b;
        const auto ch = (size_t) (b.channel & 15), num = (size_t) (b.number & 127);
        switch (b.source)
        {
            case Source::note: t.note[ch][num] = (int16_t) t.count; break;
            case Source::cc: t.cc[ch][num] = (int16_t) t.count; break;
            case Source::cc14:
                t.cc[ch][num & 31] = (int16_t) t.count;
                t.cc[ch][(num & 31) + 32] = (int16_t) t.count;
                break;
            case Source::bend: t.bend[ch] = (int16_t) t.count; break;
        }
        ++t.count;
    }
}

namespace
{
const double fadeAIn = 2000.0 / (std::exp (7.78) - 1.0);
const double fadeAOut = 5000.0 / (std::exp (8.5) - 1.0);
} // namespace

juce::NormalisableRange<float> knobRange (Target t)
{
    const auto skewed = [] (float lo, float hi, float centre, float step) {
        juce::NormalisableRange<float> r (lo, hi, step);
        r.setSkewForCentre (centre);
        return r;
    };
    if (t == Target::sliceStart || t == Target::sliceEnd)
        return { -2000.0f, 2000.0f, 0.0f, 0.3f, true };  // ±200 ms at a quarter turn from the middle
    if (t == Target::sliceFilter) return { -1.0f, 1.0f, 0.005f };
    if (t == Target::slicePitch)
        return { -2400.0f, 2400.0f, 1.0f };
    if (t == Target::sliceVolume)
        return skewed (-60.0f, 12.0f, -6.0f, 0.1f);
    // the fades (0.6.1): no dead zone at the start (the skew of 0.6.0 showed 0.0 then 0.1 ms over its first quarter):
    // v = a (e^(k x) - 1), so the first step of a drag or a controller is already a fraction of a millisecond, small
    // values get the most travel, and the middle is about 40 ms (fade in) and 70 ms (fade out). 0.01 ms steps below
    // 1 ms, 0.1 ms above. The slices keep their fades in ms: saved projects sound the same
    if (t == Target::fadeIn || t == Target::fadeOut)
    {
        // 1-byte capture fits inside libc++ std::function SBO (16 B), avoiding audio-thread heap allocations
        const bool isOut = (t == Target::fadeOut);
        const float hi = isOut ? 5000.0f : 2000.0f;
        juce::NormalisableRange<float> r (
            0.0f, hi,
            [isOut] (float, float, float x) {
                const double h = isOut ? 5000.0 : 2000.0, k = isOut ? 8.5 : 7.78, a = isOut ? fadeAOut : fadeAIn;
                return (float) juce::jlimit (0.0, h, a * (std::exp (k * (double) juce::jlimit (0.0f, 1.0f, x)) - 1.0));
            },
            [isOut] (float, float, float v) {
                const double k = isOut ? 8.5 : 7.78, a = isOut ? fadeAOut : fadeAIn;
                return (float) juce::jlimit (0.0, 1.0, std::log (1.0 + std::max (0.0, (double) v) / a) / k);
            },
            [isOut] (float, float, float v) {
                const double h = isOut ? 5000.0 : 2000.0;
                const double step = v < 1.0f ? 0.01 : 0.1;
                return (float) juce::jlimit (0.0, h, std::round ((double) v / step) * step);
            });
        r.interval = 0.01f;  // what the knob measures its widest text over (the snap above decides the steps)
        return r;
    }
    if (t == Target::slices || t == Target::chaos)
        return { 0.0f, 1.0f, 0.01f };
    return { 0.0f, 1.0f };
}

float knobDefault (Target t) { return t == Target::slices ? 0.5f : 0.0f; }

int relativeSteps (Encoding e, int v)
{
    v &= 127;
    switch (e)
    {
        case Encoding::twos: return v < 64 ? v : v - 128;
        case Encoding::offset: return v - 64;
        case Encoding::signMag: return (v & 64) != 0 ? -(v & 63) : (v & 63);
        case Encoding::absolute: break;
    }
    return 0;
}

// An absolute knob sends each value once as it turns (60, 61, 62); an endless knob sends the same few values again
// and again (1 1 1, or 65 65, or 63 63): a repeat of a small step's value says relative, and which values says the kind.
// Sign-magnitude turned left first looks like binary offset turned right (both 65): the list lets it be picked by hand.
Encoding detect (const int* v, int n)
{
    if (v == nullptr || n < 2)
        return Encoding::absolute;
    // an endless knob says the same small step again and again (1 1 1); (0.7.1, 레네's CC 21) or, turned faster, a few
    // steps that go up and down in size (1 2 4 3: no value twice in a row). An absolute knob moves one way (10 11 12
    // 13, 20 30 40 50) or flickers between two values at rest: both stay absolute
    bool repeat = false, rises = false, falls = false;
    std::array<bool, 128> seen {};
    int distinct = 0;
    for (int i = 0; i < n; ++i)
    {
        if (i > 0)
        {
            repeat = repeat || v[i] == v[i - 1];
            rises = rises || v[i] > v[i - 1];
            falls = falls || v[i] < v[i - 1];
        }
        if (const int x = v[i] & 127; ! seen[(size_t) x])
        {
            seen[(size_t) x] = true;
            ++distinct;
        }
    }
    if (! repeat && ! (rises && falls && distinct >= 3))
        return Encoding::absolute;
    bool up = false, down = false, below = false, above = false;
    for (int i = 0; i < n; ++i)
    {
        const int x = v[i];
        if (x >= 1 && x <= 15)
            up = true;
        else if (x >= 113 && x <= 127)
            down = true;
        else if (x >= 49 && x <= 63)
            below = true;
        else if (x >= 65 && x <= 79)
            above = true;
        else
            return Encoding::absolute;
    }
    if (below)
        return up || down ? Encoding::absolute : Encoding::offset;
    if (above)
        return up ? Encoding::signMag : (down ? Encoding::absolute : Encoding::offset);
    return Encoding::twos;
}

juce::String sourceText (const Binding& b, const std::function<juce::String (int)>& noteName)
{
    switch (b.source)
    {
        case Source::note: return noteName ? noteName ((int) b.number) : juce::String ((int) b.number);
        case Source::bend: return "PB";
        case Source::cc14: return "CC " + juce::String ((int) b.number) + "+" + juce::String ((int) b.number + 32);
        case Source::cc: break;
    }
    return "CC " + juce::String ((int) b.number);
}

PlatterRole platterRole (const Binding& b)
{
    if (b.target == Target::platterHold || b.source == Source::note)
        return PlatterRole::hold;
    if (b.source == Source::bend)
        return PlatterRole::wheel;
    if (b.source == Source::cc && b.encoding != Encoding::absolute)
        return PlatterRole::jog;
    return PlatterRole::touch;
}

Row defaultRow()
{
    return { Target::sliceStart, Target::sliceEnd, Target::slicePitch, Target::sliceVolume,
             Target::fadeIn, Target::fadeOut, Target::chaos, Target::filter };
}

Row presetRow (int index)
{
    if (index == 1)
        return { Target::grainPosition, Target::grainSize, Target::grainDensity, Target::key,
                 Target::grainRate, Target::grainDepth, Target::filter, Target::fxSpace };
    if (index == 2)
        return { Target::filter, Target::fxPunch, Target::fxDistort, Target::fxCrush,
                 Target::fxTape, Target::fxChorus, Target::fxEcho, Target::fxSpace };
    return defaultRow();
}

int rowPreset (const Row& order)
{
    for (int i = 0; i < 3; ++i)
        if (std::is_permutation (order.begin(), order.end(), presetRow (i).begin()))
            return i;
    return -1;
}

juce::String rowToString (const Row& r)
{
    juce::StringArray ids;
    for (auto t : r)
        ids.add (info (t).id);
    return ids.joinIntoString (" ");
}

Row rowFromString (const juce::String& text)
{
    const auto ids = juce::StringArray::fromTokens (text, " ", "");
    Row r {};
    const auto def = defaultRow();
    if (ids.size() != 8)
        return def;
    for (int i = 0; i < 8; ++i)
    {
        r[(size_t) i] = fromId (ids[i]);
    }
    return rowPreset (r) >= 0 ? r : def;
}
} // namespace flipperplug::midi
