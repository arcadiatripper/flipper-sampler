// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Engine checks: C++ = Python (reference data from tools/make_reference.py) and the real-time voices
// (trigger timing, block sizes, mono / poly, keys mode, the voice pool, the range's shared bake, lazy chop,
// allocations on the audio thread, extreme input, CPU), the dice chop, chop to MIDI, key detection, the effect rack and
// the record (its platter, fader and sound on every engine).
//
//     flipper_engine_tests <reference dir>
//     FLIPPER_KEYSET=<folder> flipper_engine_tests ...   key detection = the Python reference on a private key set too
#include "flipper/ChopMidi.h"
#include "flipper/Dice.h"
#include "flipper/Engine.h"
#include "flipper/Fft.h"
#include "flipper/Interp.h"
#include "flipper/KeyDetect.h"
#include "flipper/Keys.h"
#include "flipper/Limiter.h"
#include "flipper/Machine.h"
#include "flipper/Rack.h"
#include "flipper/Render.h"
#include "flipper/Scratch.h"
#include "flipper/Slicer.h"
#include "flipper/Tempo.h"

#include "dsp/fft.h"

#include <atomic>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <complex>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <new>
#include <numbers>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#if defined(__linux__)
 #include <execinfo.h>
#endif

// --- allocation counter (audio thread checks) ---------------------------------------------------------------
static thread_local bool countAllocs = false;  // only the thread that plays the audio counts
static std::atomic<long> allocs { 0 };
void* operator new (std::size_t n)
{
    if (countAllocs)
    {
#if defined(__linux__)
        if (allocs.load() == 0 && std::getenv ("FLIPPER_ALLOC_TRACE") != nullptr)
        {
            countAllocs = false;
            void* frames[32];
            const int k = backtrace (frames, 32);
            backtrace_symbols_fd (frames, k, 2);
            countAllocs = true;
        }
#endif
        allocs.fetch_add (1, std::memory_order_relaxed);
    }
    if (void* p = std::malloc (n == 0 ? 1 : n))
        return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

using namespace flipper;

namespace
{
int failures = 0, checks = 0;

void check (bool ok, const std::string& what, const std::string& detail = {})
{
    ++checks;
    if (! ok)
        ++failures;
    std::printf ("%s  %-44s %s\n", ok ? "pass" : "FAIL", what.c_str(), detail.c_str());
}

template <typename... T>
std::string fmt (const char* f, T... v)
{
    char b[160];
    std::snprintf (b, sizeof b, f, v...);
    return b;
}

Audio readF32 (const std::string& path)
{
    std::ifstream f (path, std::ios::binary);
    char magic[4] {};
    int32_t ch = 0;
    int64_t frames = 0;
    double sr = 0;
    f.read (magic, 4);
    f.read ((char*) &ch, 4);
    f.read ((char*) &frames, 8);
    f.read ((char*) &sr, 8);
    Audio a (ch, frames, sr);
    for (int c = 0; c < ch; ++c)
        f.read ((char*) a.data[(size_t) c].data(), (std::streamsize) (frames * 4));
    if (! f)
        std::printf ("cannot read %s\n", path.c_str());
    return a;
}

struct Case
{
    std::string type, id;
    std::map<std::string, std::string> kv;
    double num (const std::string& k, double def = 0.0) const
    {
        auto it = kv.find (k);
        return it == kv.end() ? def : std::stod (it->second);
    }
    std::string str (const std::string& k) const
    {
        auto it = kv.find (k);
        return it == kv.end() ? std::string() : it->second;
    }
};

std::vector<Case> readCases (const std::string& dir)
{
    std::vector<Case> out;
    std::ifstream f (dir + "/cases.txt");
    std::string line;
    while (std::getline (f, line))
    {
        std::istringstream is (line);
        Case c;
        is >> c.type >> c.id;
        std::string tok;
        while (is >> tok)
            if (auto eq = tok.find ('='); eq != std::string::npos)
                c.kv[tok.substr (0, eq)] = tok.substr (eq + 1);
        if (! c.type.empty())
            out.push_back (c);
    }
    return out;
}

std::vector<int64_t> parseList (const std::string& s)
{
    std::vector<int64_t> v;
    std::stringstream ss (s);
    std::string item;
    while (std::getline (ss, item, ','))
        if (! item.empty())
            v.push_back (std::stoll (item));
    return v;
}

struct Diff
{
    double maxAbs = 0.0, snr = 999.0, peak = 0.0;
    int64_t lenA = 0, lenB = 0;
};

// compares the overlap; snr = reference energy / difference energy (dB)
Diff compare (const Audio& ref, const Audio& got, int64_t limit = -1)
{
    Diff d;
    d.lenA = ref.frames();
    d.lenB = got.frames();
    int64_t n = std::min (ref.frames(), got.frames());
    if (limit >= 0)
        n = std::min (n, limit);
    double e = 0.0, de = 0.0;
    for (int c = 0; c < ref.channels(); ++c)
        for (int64_t i = 0; i < n; ++i)
        {
            const double a = ref.channel (c)[i], b = got.channel (c)[i];
            d.maxAbs = std::max (d.maxAbs, std::abs (a - b));
            d.peak = std::max (d.peak, std::abs (a));
            e += a * a;
            de += (a - b) * (a - b);
        }
    d.snr = de > 0 ? 10.0 * std::log10 (e / de) : 999.0;
    return d;
}

Audio trimmed (const Audio& a, int64_t frames)
{
    Audio out = a;
    for (auto& ch : out.data)
        ch.resize ((size_t) std::min<int64_t> (frames, (int64_t) ch.size()));
    return out;
}

// third-octave band energies per 4096-frame window (dB): what a listener compares. Rubber Band R3 is chaotic
// (a 1e-6 change to the input moves its bin-level spectrum to 27-33 dB), so a build with another FFT can only
// match it at this level.
double bandSnr (const Audio& ref, const Audio& got)
{
    constexpr int size = 4096, hop = 1024;
    signalsmith::fft::RealFFT<double> fft (size);
    std::vector<double> frame (size), win (size);
    for (int i = 0; i < size; ++i)
        win[(size_t) i] = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / size);
    std::vector<int> edges;
    for (double f = 40.0; f < 20000.0; f *= std::pow (2.0, 1.0 / 3.0))
        edges.push_back (std::min (size / 2, (int) std::lround (f * size / ref.sampleRate)));
    std::vector<std::complex<double>> a (size / 2), b (size / 2);
    const int64_t n = std::min (ref.frames(), got.frames());
    double e = 0.0, de = 0.0;
    for (int c = 0; c < ref.channels(); ++c)
        for (int64_t f = 0; f + size <= n; f += hop)
        {
            for (int i = 0; i < size; ++i)
                frame[(size_t) i] = ref.channel (c)[f + i] * win[(size_t) i];
            fft.fft (frame, a);
            for (int i = 0; i < size; ++i)
                frame[(size_t) i] = got.channel (c)[f + i] * win[(size_t) i];
            fft.fft (frame, b);
            for (size_t k = 0; k + 1 < edges.size(); ++k)
            {
                double ea = 0.0, eb = 0.0;
                for (int j = edges[k]; j < edges[k + 1]; ++j)
                {
                    ea += std::norm (a[(size_t) j]);
                    eb += std::norm (b[(size_t) j]);
                }
                const double ma = std::sqrt (ea), mb = std::sqrt (eb);
                e += ma * ma;
                de += (ma - mb) * (ma - mb);
            }
        }
    return de > 0.0 ? 10.0 * std::log10 (e / de) : 300.0;
}

// magnitude-spectrogram match (dB): phase vocoders built with other FFTs or compilers drift in phase while
// sounding the same, so their waveforms are compared by what is heard
double spectralSnr (const Audio& ref, const Audio& got)
{
    constexpr int size = 2048, hop = 512;
    signalsmith::fft::RealFFT<double> fft (size);
    std::vector<double> frame (size), win (size);
    for (int i = 0; i < size; ++i)
        win[(size_t) i] = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / size);
    std::vector<std::complex<double>> a (size / 2), b (size / 2);
    const int64_t n = std::min (ref.frames(), got.frames());
    double e = 0.0, de = 0.0;
    for (int c = 0; c < ref.channels(); ++c)
        for (int64_t f = 0; f + size <= n; f += hop)
        {
            for (int i = 0; i < size; ++i)
                frame[(size_t) i] = ref.channel (c)[f + i] * win[(size_t) i];
            fft.fft (frame, a);
            for (int i = 0; i < size; ++i)
                frame[(size_t) i] = got.channel (c)[f + i] * win[(size_t) i];
            fft.fft (frame, b);
            for (int k = 1; k < size / 2; ++k)
            {
                const double ma = std::abs (a[(size_t) k]), mb = std::abs (b[(size_t) k]);
                e += ma * ma;
                de += (ma - mb) * (ma - mb);
            }
        }
    return de > 0 ? 10.0 * std::log10 (e / de) : 999.0;
}

std::string describe (const Diff& d)
{
    char b[160];
    std::snprintf (b, sizeof b, "max diff %.2e  snr %6.1f dB  len %lld/%lld", d.maxAbs, d.snr, (long long) d.lenA, (long long) d.lenB);
    return b;
}

PadParams padFromCase (const Case& c, SampleInfo& info)
{
    PadParams p;
    info.mode = c.str ("mode") == "classic" ? Mode::classic : Mode::stretch;
    info.key = c.num ("key");
    info.cents = c.num ("cents");
    info.speed = c.num ("speed", 1.0);
    info.sync = c.num ("sync") != 0.0;
    p.reverse = c.num ("reverse") != 0.0;
    p.play = c.num ("loop") != 0.0 ? Play::loop : (c.num ("hold", -1) >= 0 ? Play::hold : Play::oneShot);
    p.attack = c.num ("attack", 0.002);
    p.decay = c.num ("decay", 0.0);
    p.sustain = c.num ("sustain", 1.0);
    p.release = c.num ("release", 0.03);
    p.gain = c.num ("gain", 1.0);
    info.bpm = c.num ("source_bpm", 0.0);
    info.loop = true;
    info.drums = false;
    return p;
}

// --- the real-time engine, driven like a host ------------------------------------------------------------------

struct Rig
{
    Engine engine;
    double sr;
    explicit Rig (const Audio& audio, double rate = 48000.0, int maxBlock = 4096) : sr (rate)
    {
        engine.prepare (rate, maxBlock);
        auto src = std::make_shared<Source>();
        src->audio = audio;
        src->hits = slicer::starts (slicer::transients (audio, 0.5));
        static std::atomic<uint64_t> ids { 1 };
        src->id = ids++;
        engine.setSource (src);
    }

    struct Note
    {
        int pad = 0;
        int64_t on = 0, off = -1;
        float velocity = 1.0f;
        int note = -1;  // -1 = the pad itself
        double transpose = 0.0;
        bool keys = false;  // a melody (keys mode) note
    };

    // renders `frames` frames with the given notes, in blocks of `block` (0 = random sizes)
    Audio run (const std::vector<Note>& notes, int64_t frames, int block, double hostBpm = 0.0, unsigned seed = 1,
               bool countAllocations = false)
    {
        Audio out (2, frames, sr);
        std::mt19937 rng (seed);
        std::vector<Event> events;
        events.reserve (64);
        int64_t pos = 0;
        while (pos < frames)
        {
            int n = block > 0 ? block : (int) std::uniform_int_distribution<int> (1, 1500) (rng);
            n = (int) std::min<int64_t> (n, frames - pos);
            events.clear();
            for (auto& nt : notes)
            {
                if (nt.on >= pos && nt.on < pos + n)
                    events.push_back ({ (int) (nt.on - pos), Event::Type::noteOn, nt.pad, nt.velocity, nt.note, nt.transpose, nt.keys });
                if (nt.off >= pos && nt.off < pos + n)
                    events.push_back ({ (int) (nt.off - pos), Event::Type::noteOff, nt.pad, 0.0f, nt.note });
            }
            std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b) { return a.offset < b.offset; });
            if (countAllocations)
                countAllocs = true;
            engine.process (out.data[0].data() + pos, out.data[1].data() + pos, n, events.data(), (int) events.size(), hostBpm);
            countAllocs = false;
            pos += n;
        }
        return out;
    }

    // a few silent blocks so the engine publishes what the pads want, then wait for the bakes
    void settle (double hostBpm = 0.0)
    {
        for (int i = 0; i < 4; ++i)
            run ({}, 512, 512, hostBpm);
        engine.waitUntilBaked (60.0);
        for (int i = 0; i < 2; ++i)
            run ({}, 512, 512, hostBpm);
    }
};

Audio trimTo (Audio a, int64_t n)
{
    for (auto& ch : a.data)
        ch.resize ((size_t) n, 0.0f);
    return a;
}

void pythonChecks (const std::string& dir)
{
    std::printf ("\n== C++ = Python (%s)\n", dir.c_str());
    const auto cases = readCases (dir);
    if (cases.empty())
    {
        check (false, "reference data", "no cases.txt (run tools/make_reference.py)");
        return;
    }
    std::map<std::string, Audio> inputs;
    auto input = [&] (const std::string& name) -> const Audio& {
        if (! inputs.count (name))
            inputs[name] = readF32 (dir + "/" + name + ".f32");
        return inputs[name];
    };
    double worstRepitch = 0, worstSS = 999, worstRB = 999, worstSlices = 999;
    for (auto& c : cases)
    {
        if (c.type == "repitch" || c.type == "resample")
        {
            const Audio& x = input (c.str ("input"));
            const Audio ref = readF32 (dir + "/" + c.id + ".f32");
            const Audio got = c.type == "repitch" ? interp::repitch (x, c.num ("rate")) : interp::resample (x, c.num ("rate"));
            const auto d = compare (ref, got);
            worstRepitch = std::max (worstRepitch, d.maxAbs);
            check (d.maxAbs < 2e-6 && d.lenA == d.lenB, c.id + " rate " + c.str ("rate"), describe (d));
        }
        else if (c.type == "transients")
        {
            const Audio& x = input (c.str ("input"));
            const auto want = parseList (c.str ("starts"));
            const auto got = slicer::starts (slicer::transients (x, c.num ("sens")));
            int same = 0;
            for (auto v : got)
                same += std::find (want.begin(), want.end(), v) != want.end();
            check (got == want, c.id, std::to_string (same) + "/" + std::to_string (want.size()) + " starts equal, "
                                          + std::to_string (got.size()) + " found");
        }
        else if (c.type == "tempo")
        {
            const Audio& x = input (c.str ("input"));
            const auto est = tempo::estimate (x);
            const bool ok = ! est.empty() && std::abs (est[0].bpm - c.num ("bpm")) < 1e-9 && est[0].bars == (int) c.num ("bars");
            check (ok, c.id, est.empty() ? "none" : fmt ("%.4f BPM", est[0].bpm) + " / " + std::to_string (est[0].bars) + " bars");
        }
        else if (c.type == "signalsmith" || c.type == "rubberband")
        {
            const Audio& x = input (c.str ("input"));
            const Audio ref = readF32 (dir + "/" + c.id + ".f32");
            const bool ss = c.type == "signalsmith";
            if (! ss && ! stretch::haveRubberBand())
                continue;
            const Audio got = ss ? stretch::signalsmith (x, c.num ("speed"), c.num ("semis"))
                                 : stretch::rubberband (x, c.num ("speed"), c.num ("semis"));
            const auto d = compare (ref, got);
            const double bands = ss ? 0.0 : bandSnr (ref, got);
            if (ss)
                worstSS = std::min (worstSS, d.snr);
            else
                worstRB = std::min (worstRB, bands);
            const bool lenOk = ss ? d.lenA == d.lenB : std::abs (d.lenA - d.lenB) <= 4;
            // Signalsmith: same code, same float options -> same samples. Rubber Band: pylibrb uses FFTW, the plugin
            // its built-in FFT (vDSP on the Mac), and R3 is chaotic, so compare band energies. For scale: R3 against
            // Signalsmith on the same settings is 11-20 dB.
            check ((ss ? d.snr > 90 : bands > 25) && lenOk, c.id + " speed " + fmt ("%.3f", c.num ("speed")) + " key " + c.str ("semis"),
                   describe (d) + (ss ? "" : fmt ("  bands %.1f dB, bins %.1f dB", bands, spectralSnr (ref, got))));
        }
        else if (c.type == "byslices")
        {
            const Audio& x = input (c.str ("input"));
            const Audio ref = readF32 (dir + "/" + c.id + ".f32");
            const Audio got = render::bySlices (x, c.num ("speed"), c.num ("semis"), parseList (c.str ("starts")), false);
            const auto d = compare (ref, got);
            worstSlices = std::min (worstSlices, d.snr);
            check (d.snr > 90 && d.lenA == d.lenB, c.id + " (drum switch) speed " + fmt ("%.3f", c.num ("speed")), describe (d));
        }
        else if (c.type == "note")
        {
            const Audio& x = input (c.str ("input"));
            const Audio ref = readF32 (dir + "/" + c.id + ".f32");
            render::Note nt;
            nt.pad = padFromCase (c, nt.info);
            nt.start = (int64_t) c.num ("start", 0);
            nt.end = (int64_t) c.num ("end", -1);
            nt.hostBpm = c.num ("host");
            nt.keepAttack = c.num ("keep_attack");
            const Audio got = render::note (x, nt, c.num ("hold", -1));
            const auto d = compare (ref, got);
            check (d.snr > 90 && d.lenA == d.lenB, c.id + " (offline)", describe (d));
        }
        else if (c.type == "guess")
        {
            std::string name = c.str ("name");
            for (size_t p; (p = name.find ("%20")) != std::string::npos;)
                name.replace (p, 3, " ");
            const bool loop = tempo::guessLoop ((int64_t) (3.2 * 48000), 48000, name);
            const bool drums = tempo::guessDrums ("Packs/Cookin Soul/" + name);
            check (loop == (c.num ("loop") != 0) && drums == (c.num ("drums") != 0), c.id + " " + name,
                   std::string (loop ? "loop" : "one-shot") + (drums ? ", drums" : ""));
        }
    }
    std::printf ("   worst: repitch %.1e, signalsmith %.1f dB, rubberband %.1f dB, drum slices %.1f dB\n", worstRepitch, worstSS,
                 worstRB, worstSlices);

    // the real-time engine against the Python notes
    std::printf ("\n== real-time voice = Python note\n");
    for (auto& c : cases)
    {
        if (c.type != "note" || c.num ("keep_attack") > 0)
            continue;
        const Audio& x = input (c.str ("input"));
        const Audio ref = readF32 (dir + "/" + c.id + ".f32");
        SampleInfo info;
        PadParams p = padFromCase (c, info);
        const double hold = c.num ("hold", -1);
        for (int variant = 0; variant < 2; ++variant)  // 0 = live stretch, 1 = baked (Signalsmith, as Python)
        {
            if (variant == 1 && info.mode == Mode::classic)
                continue;
            Rig rig (x);
            rig.engine.setStretchContext (false);
            rig.engine.setDeclick (false);
            rig.engine.setUseRubberBand (false);
            rig.engine.setLiveStagger (false);
            rig.engine.setBaking (variant == 1);
            rig.engine.setSampleInfo (info);
            rig.engine.setRegion (0, (int64_t) c.num ("start", 0), (int64_t) c.num ("end", -1) < 0 ? x.frames() : (int64_t) c.num ("end"));
            rig.engine.setPadParams (0, p);
            const double host = c.num ("host");
            if (variant == 1)
                rig.settle (host);
            const int64_t off = hold >= 0 ? (int64_t) (hold * 48000) : -1;
            Audio got = rig.run ({ { 0, 0, off } }, ref.frames() + 2000, 0, host, 7);
            // a loop: the Python model tiles the repitched body and releases into silence, the voice reads the
            // region round and round; compare the first pass (away from the seam)
            const int64_t limit = p.play == Play::loop ? (int64_t) ((double) ((int64_t) c.num ("end") - (int64_t) c.num ("start")) / std::pow (2.0, info.semitones() / 12.0)) - 64 : -1;
            const auto d = compare (ref, got, limit);
            // live stretch feeds the stretcher in 256-frame chunks, Python in one call: at a speed that is not
            // a whole number of input frames per chunk the hops land a fraction of a frame apart
            const bool live = variant == 0 && info.mode == Mode::stretch && resolve (p, info, host).path == Resolved::Path::stretch;
            const Audio cut = limit > 0 ? trimmed (got, limit) : got;
            const double bands = live ? bandSnr (limit > 0 ? trimmed (ref, limit) : ref, cut) : 0.0;
            check (live ? d.snr > 35 && bands > 45 : d.snr > 90,
                   c.id + (variant ? " baked" : (info.mode == Mode::classic ? " classic" : " live")),
                   describe (d) + (live ? fmt ("  bands %.1f dB", bands) : ""));
        }
    }
}

// --- engine behaviour without Python ---------------------------------------------------------------------------

Audio testLoop (double sr, double seconds)
{
    Audio a (2, (int64_t) (sr * seconds), sr);
    std::mt19937 rng (3);
    std::normal_distribution<float> noise (0.0f, 0.2f);
    for (int64_t i = 0; i < a.frames(); ++i)
    {
        const double t = (double) i / sr;
        const double beat = std::fmod (t, 0.5);
        const float hit = beat < 0.08 ? (float) std::exp (-beat * 40.0) : 0.0f;
        const float tone = (float) (0.25 * std::sin (2 * std::numbers::pi * 220.0 * t) + 0.1 * std::sin (2 * std::numbers::pi * 1760.0 * t));
        a.data[0][(size_t) i] = tone + hit * noise (rng);
        a.data[1][(size_t) i] = 0.8f * tone + hit * noise (rng);
    }
    return a;
}

// renders one note alone (for sums and cuts)
Audio alone (const Audio& src, const SampleInfo& info, const std::vector<std::pair<int64_t, int64_t>>& regions,
              const std::vector<PadParams>& pads, const std::vector<Rig::Note>& notes, int64_t frames)
{
    Rig rig (src);
    rig.engine.setSampleInfo (info);
    rig.engine.setBaking (false);
    rig.engine.setLiveStagger (false);
    for (size_t i = 0; i < regions.size(); ++i)
    {
        rig.engine.setRegion ((int) i, regions[i].first, regions[i].second);
        rig.engine.setPadParams ((int) i, pads[i]);
    }
    return rig.run (notes, frames, 512);
}

Audio mix (const Audio& a, const Audio& b)
{
    Audio y = a;
    for (size_t c = 0; c < y.data.size(); ++c)
        for (size_t i = 0; i < y.data[c].size(); ++i)
            y.data[c][i] += b.data[c][i];
    return y;
}

// largest difference in frames [from, to) (to < 0 = the end)
double diffFrom (const Audio& a, const Audio& b, int64_t from, int64_t to = -1)
{
    double d = 0.0;
    for (size_t c = 0; c < a.data.size(); ++c)
        for (size_t i = (size_t) from; i < a.data[c].size() && i < b.data[c].size() && (to < 0 || (int64_t) i < to); ++i)
            d = std::max (d, (double) std::abs (a.data[c][i] - b.data[c][i]));
    return d;
}

double peakFrom (const Audio& a, int64_t from, int64_t to = -1)
{
    double d = 0.0;
    for (auto& ch : a.data)
        for (size_t i = (size_t) from; i < ch.size() && (to < 0 || (int64_t) i < to); ++i)
            d = std::max (d, (double) std::abs (ch[i]));
    return d;
}

void engineChecks()
{
    std::printf ("\n== real-time engine\n");
    const double sr = 48000.0;
    const Audio loop = testLoop (sr, 4.0);
    SampleInfo info { 120.0, true, false };

    struct Setup
    {
        const char* name;
        SampleInfo s;
        PadParams p;
        bool baking;
    };
    SampleInfo classic = info;
    classic.mode = Mode::classic;
    classic.key = -5;
    SampleInfo live = info;
    live.speed = 0.8;
    live.key = 3;
    live.sync = false;
    SampleInfo classicLoop = live;
    classicLoop.mode = Mode::classic;
    PadParams plain, loopPad, tuned;
    loopPad.play = Play::loop;
    tuned.tune = -2;
    tuned.fine = 30;
    std::vector<Setup> setups { { "classic", classic, plain, false }, { "live stretch", live, plain, false },
                                { "baked stretch", live, plain, true }, { "classic loop", classicLoop, loopPad, false },
                                { "pad tune, stretch", live, tuned, true } };

    {
        // six stretched notes on one frame before any bake: they take turns starting their stretchers (one a
        // 256-frame chunk), the others play at their key meanwhile. The same at any block size, each note sounds
        // from its trigger, and the hand-over from key to stretch makes no step much bigger than the notes alone
        // make. (Not their sum sample for sample: stretchers started at other times sum with other phases.)
        SampleInfo poly = live;
        poly.poly = true;
        auto make = [&] {
            auto rig = std::make_unique<Rig> (loop, sr);
            rig->engine.setSampleInfo (poly);
            rig->engine.setBaking (false);
            for (int k = 0; k < 6; ++k)
            {
                rig->engine.setRegion (k, 8000 + k * 20000, 28000 + k * 20000);
                rig->engine.setPadParams (k, plain);
            }
            return rig;
        };
        std::vector<Rig::Note> chord;
        for (int k = 0; k < 6; ++k)
            chord.push_back ({ k, 1000, 30000 });
        const int64_t len = 40000;
        const Audio ref = make()->run (chord, len, 512);
        double worst = 0.0;
        for (int block : { 1, 64, 333, 0 })
            worst = std::max (worst, compare (ref, make()->run (chord, len, block, 0.0, (unsigned) block + 9)).maxAbs);
        // each note alone (it primes at once), summed
        Audio alone (2, len, sr);
        for (int k = 0; k < 6; ++k)
        {
            const Audio one = make()->run ({ chord[(size_t) k] }, len, 512);
            for (int ch = 0; ch < 2; ++ch)
                for (int64_t i = 0; i < len; ++i)
                    alone.data[(size_t) ch][(size_t) i] += one.data[(size_t) ch][(size_t) i];
        }
        auto maxStep = [] (const Audio& a, int64_t from, int64_t to) {
            double m = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int64_t i = from + 1; i < to; ++i)
                    m = std::max (m, (double) std::abs (a.data[(size_t) ch][(size_t) i] - a.data[(size_t) ch][(size_t) i - 1]));
            return m;
        };
        double onset = 0.0;
        for (int64_t i = 1000; i < 1064; ++i)
            onset = std::max (onset, (double) std::abs (ref.data[0][(size_t) i]));
        const double stepChord = maxStep (ref, 1000, 1000 + 7 * 256), stepAlone = maxStep (alone, 1000, 1000 + 7 * 256);
        check (worst == 0.0 && onset > 0.01 && stepChord <= 1.5 * stepAlone,
               "live stretch, six notes at once: they take turns priming; same at any block size, sound at once, no clicks",
               fmt ("blocks %.1e, onset %.3f, largest step %.3f (alone %.3f)", worst, onset, stepChord, stepAlone));
    }

    {
        // a short slice pitched up waiting its turn: at its key it reads the slice twice as fast as the stretched
        // time moves, so it hands over before the read runs out and still lasts as long as it does alone, without a
        // hard cut. The fifth of five notes on one frame (it waits 4 chunks, 2048 frames read of a 2000-frame
        // slice); taken out of the mix as (five notes) - (the first four), which start the same way in both
        SampleInfo poly = live;
        poly.poly = true;
        PadParams up = plain;
        up.tune = 12;
        auto make = [&] {
            auto rig = std::make_unique<Rig> (loop, sr);
            rig->engine.setSampleInfo (poly);
            rig->engine.setBaking (false);
            for (int k = 0; k < 5; ++k)
            {
                rig->engine.setRegion (k, 8000 + k * 20000, 10000 + k * 20000);
                rig->engine.setPadParams (k, up);
            }
            return rig;
        };
        std::vector<Rig::Note> five, four;
        for (int k = 0; k < 5; ++k)
            five.push_back ({ k, 1000, 20000 });
        four.assign (five.begin(), five.end() - 1);
        const int64_t len = 8000;
        const Audio all = make()->run (five, len, 512), first4 = make()->run (four, len, 512);
        const Audio alone = make()->run ({ five.back() }, len, 512);
        Audio fifth (2, len, sr);
        for (int ch = 0; ch < 2; ++ch)
            for (int64_t i = 0; i < len; ++i)
                fifth.data[(size_t) ch][(size_t) i] = all.data[(size_t) ch][(size_t) i] - first4.data[(size_t) ch][(size_t) i];
        auto lastSound = [] (const Audio& a) {
            int64_t last = 0;
            for (int64_t i = 0; i < a.frames(); ++i)
                if (std::abs (a.data[0][(size_t) i]) > 1e-4f)
                    last = i;
            return last;
        };
        auto maxStep = [] (const Audio& a) {
            double m = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int64_t i = 1; i < a.frames(); ++i)
                    m = std::max (m, (double) std::abs (a.data[(size_t) ch][(size_t) i] - a.data[(size_t) ch][(size_t) i - 1]));
            return m;
        };
        const int64_t endFifth = lastSound (fifth), endAlone = lastSound (alone);
        const double stepFifth = maxStep (fifth), stepAlone = maxStep (alone);
        check (endFifth >= endAlone - 64 && stepFifth <= 1.5 * stepAlone,
               "live stretch, a short slice pitched up waits its turn: as long as alone, no hard cut",
               fmt ("ends %lld (alone %lld), largest step %.3f (alone %.3f)", (long long) endFifth, (long long) endAlone,
                    stepFifth, stepAlone));
    }

    // block-size independence and trigger timing
    for (auto& s : setups)
    {
        auto make = [&] {
            auto rig = std::make_unique<Rig> (loop, sr);
            rig->engine.setSampleInfo (s.s);
            rig->engine.setBaking (s.baking);
            rig->engine.setRegion (0, 12000, 60000);
            rig->engine.setPadParams (0, s.p);
            if (s.baking)
                rig->settle();
            return rig;
        };
        std::vector<Rig::Note> notes { { 0, 1000, 40000 }, { 0, 70000, 90000, 0.5f } };
        const int64_t len = 120000;
        auto refRig = make();
        const Audio ref = refRig->run (notes, len, 512);
        double worst = 0.0;
        for (int block : { 1, 17, 64, 333, 4096, 0 })
        {
            auto rig = make();
            const auto d = compare (ref, rig->run (notes, len, block, 0.0, (unsigned) block + 5));
            worst = std::max (worst, d.maxAbs);
        }
        check (worst == 0.0, std::string (s.name) + ": any block size = 512", fmt ("worst %.2e", worst));

        // a hit 300 frames into a block sounds exactly 300 frames later
        auto a = make();
        auto b = make();
        const Audio x0 = a->run ({ { 0, 1024, 30000 } }, 50000, 512);
        const Audio x1 = b->run ({ { 0, 1324, 30300 } }, 50300, 512);
        double diff = 0.0, first = 0.0;
        for (int64_t i = 0; i < 49000; ++i)
            diff = std::max (diff, (double) std::abs (x0.data[0][(size_t) i] - x1.data[0][(size_t) (i + 300)]));
        for (int64_t i = 1024; i < 1100; ++i)
            first = std::max (first, (double) std::abs (x0.data[0][(size_t) i]));
        check (diff < 1e-6 && first > 1e-4, std::string (s.name) + ": sounds on the trigger sample", fmt ("shift diff %.2e", diff));
    }

    // pad tune: in the classic engine it moves the rate like the sample key; in the stretch engine the pitch only
    {
        PadParams up;
        up.tune = 7;
        SampleInfo c0 = info;
        c0.mode = Mode::classic;
        SampleInfo c7 = c0;
        c7.key = 7;
        const Audio a = alone (loop, c0, { { 12000, 60000 } }, { up }, { { 0, 0 } }, 60000);
        const Audio b = alone (loop, c7, { { 12000, 60000 } }, { plain }, { { 0, 0 } }, 60000);
        const double d = diffFrom (a, b, 0);
        const auto r = resolve (up, info, 0.0);
        check (d == 0.0 && r.ratio == 1.0 && std::abs (r.semis - 7.0) < 1e-12,
               "pad tune = sample key (classic); pitch only (stretch)", fmt ("diff %.2e, stretch ratio %.3f", d, r.ratio));
    }

    // mono / poly (the sample's): poly hits overlap (the sum of both); in mono a new hit cuts every sound, the
    // same slice or another one
    {
        const std::vector<std::pair<int64_t, int64_t>> reg { { 12000, 90000 }, { 30000, 110000 } };
        SampleInfo poly = classic, mono = classic;
        poly.poly = true;
        const Audio first = alone (loop, poly, reg, { plain, plain }, { { 0, 0 } }, 60000);
        const Audio second = alone (loop, poly, reg, { plain, plain }, { { 0, 20000 } }, 60000);
        const Audio both = alone (loop, poly, reg, { plain, plain }, { { 0, 0 }, { 0, 20000 } }, 60000);
        check (diffFrom (both, mix (first, second), 0) < 1e-6, "poly: hits overlap (sum of both)",
               fmt ("diff %.2e", diffFrom (both, mix (first, second), 0)));
        const Audio other = alone (loop, poly, reg, { plain, plain }, { { 1, 20000 } }, 60000);
        const int64_t fade = (int64_t) (0.005 * sr);
        double worst = 0.0;
        for (int next = 0; next < 2; ++next)
        {
            const Audio cut = alone (loop, mono, reg, { plain, plain }, { { 0, 0 }, { next, 20000 } }, 60000);
            const double before = diffFrom (cut, first, 0, 20000), after = diffFrom (cut, next == 0 ? second : other, 20000 + fade);
            worst = std::max ({ worst, before, after });
            worst = std::max (worst, peakFrom (cut, 0, 20000) > 0.05 ? 0.0 : 1.0);
        }
        check (worst < 1e-6, "mono: a new hit cuts every sound (5 ms fade)", fmt ("worst %.2e", worst));
    }

    // note-off releases what its note started (two notes held on one slice, poly)
    {
        PadParams hold = plain;
        hold.play = Play::hold;
        SampleInfo poly = classic;
        poly.poly = true;
        const std::vector<std::pair<int64_t, int64_t>> reg { { 0, 150000 } };
        const Audio a = alone (loop, poly, reg, { hold }, { { 0, 0, 30000, 1.0f, 60 } }, 60000);
        const Audio b = alone (loop, poly, reg, { hold }, { { 0, 10000, -1, 1.0f, 64, 4.0 } }, 60000);
        const Audio both = alone (loop, poly, reg, { hold }, { { 0, 0, 30000, 1.0f, 60 }, { 0, 10000, -1, 1.0f, 64, 4.0 } }, 60000);
        const double d = diffFrom (both, mix (a, b), 0);
        check (d < 1e-6 && peakFrom (a, 32000) == 0.0 && peakFrom (both, 40000) > 0.05, "note-off releases only its own note",
               fmt ("diff %.2e", d));
    }

    // keys mode: a note `transpose` semitones up is the offline note with that transpose (classic and stretch)
    {
        PadParams hold = plain;
        hold.play = Play::hold;
        for (int mode = 0; mode < 2; ++mode)
        {
            const SampleInfo si = mode == 0 ? classic : live;
            for (double tr : { -12.0, 5.0, 19.0 })
            {
                render::Note nt;
                nt.start = 12000;
                nt.end = 60000;
                nt.pad = hold;
                nt.info = si;
                nt.transpose = tr;
                nt.backend = stretch::haveRubberBand() ? stretch::Backend::rubberband : stretch::Backend::signalsmith;
                const Audio want = render::note (loop, nt, 0.4);
                Rig rig (loop, sr);
                rig.engine.setSampleInfo (si);
                rig.engine.setStretchContext (false);
                rig.engine.setDeclick (false);
                rig.engine.setNonRealtime (true);  // a bounce: waits for the note's bake
                rig.engine.setRegion (3, nt.start, nt.end);
                rig.engine.setPadParams (3, hold);
                const Audio got = rig.run ({ { 3, 0, (int64_t) (0.4 * sr), 1.0f, 60 + (int) tr, tr } }, want.frames() + 1000, 0);
                const auto d = compare (want, got);
                check (d.snr > 90, fmt ("keys %s note %+.0f st = offline note", mode == 0 ? "classic" : "stretch", tr), describe (d));
            }
        }
    }

    // scales: steps from the base note walk the scale
    {
        using keys::Scale;
        std::string got;
        for (int step : { -8, -1, 0, 1, 2, 3, 6, 7, 8, 15 })
            got += std::to_string (keys::semitonesFor (Scale::major, step)) + " ";
        const bool ok = got == "-13 -1 0 2 4 5 11 12 14 26 " && keys::semitonesFor (Scale::chromatic, -5) == -5
                        && keys::semitonesFor (Scale::minorPentatonic, 5) == 12 && keys::semitonesFor (Scale::minorPentatonic, -1) == -2
                        && keys::semitonesFor (Scale::minor, 2) == 3;
        check (ok, "scales: major, minor, pentatonic, chromatic", "major " + got);
    }

    // the voice pool: 48 notes at once (poly) -> 32 voices, the oldest taken over; all off goes silent
    {
        Rig rig (loop, sr, 512);
        SampleInfo polyLive = live;
        polyLive.poly = true;
        rig.engine.setSampleInfo (polyLive);
        rig.engine.setBaking (false);
        PadParams held = plain;
        held.play = Play::hold;
        for (int i = 0; i < 16; ++i)
        {
            rig.engine.setRegion (i, i * 8000, i * 8000 + 60000);
            rig.engine.setPadParams (i, held);
        }
        std::vector<Rig::Note> notes;
        for (int i = 0; i < 48; ++i)
            notes.push_back ({ i % 16, 100 + i * 50, -1, 0.6f, 40 + i, (double) (i % 7) });
        allocs = 0;
        rig.run (notes, 8192, 512, 0.0, 1, true);
        const int busy = rig.engine.voicesInUse();
        const bool lit = rig.engine.isNoteSounding (40 + 47) && ! rig.engine.isNoteSounding (40);
        Audio out (2, 512, sr);
        const Event off { 0, Event::Type::allOff };
        rig.engine.process (out.data[0].data(), out.data[1].data(), 512, &off, 1, 0.0);
        rig.run ({}, 1024, 512);
        const Audio after = rig.run ({}, 2048, 512);
        check (busy == Engine::maxVoices && lit && peakFrom (after, 0) == 0.0 && rig.engine.voicesInUse() == 0 && allocs.load() == 0,
               "voice pool: 32 voices, oldest taken over, all off", fmt ("%d voices busy, %ld allocations", busy, allocs.load()));
    }

    // allocations on the audio thread: 64 slices, retriggers, knob moves, loops, keys notes, mono / poly, the
    // range's bake, lazy chop with taps, markers moving
    {
        Rig rig (loop, sr, 512);
        SampleInfo s = info;
        s.speed = 0.85;
        s.sync = false;
        s.poly = true;
        rig.engine.setSampleInfo (s);
        rig.engine.setRange (0, loop.frames());
        for (int i = 0; i < Engine::numPads; ++i)
        {
            rig.engine.setRegion (i, i * 3000, i * 3000 + 30000);
            PadParams p;
            p.tune = i % 3 == 0 ? (i % 17) - 8 : 0;
            p.play = i % 4 == 0 ? Play::loop : Play::hold;
            p.reverse = i % 5 == 0;
            rig.engine.setPadParams (i, p);
        }
        rig.settle (96.0);
        std::vector<Rig::Note> notes;
        for (int i = 0; i < 64; ++i)
            notes.push_back ({ i, 300 + i * 1600, 300 + i * 1600 + 9000, 1.0f, -1, i % 3 == 0 ? (double) (i % 25) - 12.0 : 0.0 });
        allocs = 0;
        rig.run (notes, 120000, 512, 96.0, 1, true);
        // knob moves while notes sound, the engine switching between stretch and classic, mono and poly
        for (int k = 0; k < 20; ++k)
        {
            SampleInfo m = s;
            m.mode = k % 5 == 4 ? Mode::classic : Mode::stretch;
            m.key = (k % 7) - 3;
            m.speed = 0.9 + 0.01 * k;
            m.poly = k % 2 == 0;
            rig.engine.setSampleInfo (m);
            for (int i = 0; i < Engine::numPads; ++i)
            {
                PadParams p;
                p.tune = (k + i) % 5 - 2;
                p.play = (k + i) % 3 == 0 ? Play::loop : Play::oneShot;
                rig.engine.setPadParams (i, p);
                rig.engine.setRegion (i, i * 3000 + k * 50, i * 3000 + 30000);
            }
            rig.run ({ { k % 64, 10, 2000, 1.0f, 60 + k, (double) k - 10.0 } }, 2048, 512, 96.0, 1, true);
        }
        // lazy chop: start, taps, stop (reading the taps is the message thread's, not counted)
        Audio out (2, 512, sr);
        const Event startEv { 0, Event::Type::scanStart }, tapEv { 100, Event::Type::tap }, stopEv { 0, Event::Type::scanStop };
        countAllocs = true;
        rig.engine.process (out.data[0].data(), out.data[1].data(), 512, &startEv, 1, 96.0);
        for (int b = 0; b < 20; ++b)
            rig.engine.process (out.data[0].data(), out.data[1].data(), 512, &tapEv, 1, 96.0);
        rig.engine.process (out.data[0].data(), out.data[1].data(), 512, &stopEv, 1, 96.0);
        countAllocs = false;
        int64_t taps[64];
        const int got = rig.engine.readTaps (taps, 64);
        check (allocs.load() == 0 && got == 20, "no allocation on the audio thread",
               std::to_string (allocs.load()) + " allocations, " + std::to_string (got) + " taps");
    }

    // extreme input: NaN / Inf / huge values in the sample, every path stays finite
    {
        Audio bad = loop;
        for (int64_t i = 0; i < bad.frames(); i += 997)
            bad.data[0][(size_t) i] = (i / 997) % 3 == 0 ? NAN : ((i / 997) % 3 == 1 ? INFINITY : 1e30f);
        sanitize (bad);
        bool finite = true;
        for (const SampleInfo& si : { live, classic })
        {
            Rig rig (bad, sr);
            rig.engine.setSampleInfo (si);
            rig.engine.setRegion (0, 0, 80000);
            rig.engine.setPadParams (0, plain);
            rig.engine.setRegion (1, 0, 80000);
            rig.engine.setPadParams (1, tuned);
            const Audio y = rig.run ({ { 0, 0, 50000 }, { 1, 100, 50000, 1.0f, 72, 12.0 } }, 60000, 512);
            for (auto& ch : y.data)
                for (float v : ch)
                    finite = finite && std::isfinite (v) && std::abs (v) < 1e4f;
        }
        check (finite, "NaN / Inf in the sample -> finite output");
    }

    // empty or 1-frame pads, a pad past the end of the sample
    {
        Rig rig (loop, sr);
        rig.engine.setSampleInfo (live);
        rig.engine.setRegion (0, 100, 100);
        rig.engine.setRegion (1, 5000, 5001);
        rig.engine.setRegion (2, loop.frames() - 10, loop.frames() + 500000);
        rig.engine.setRange (loop.frames() - 100, loop.frames() + 900000);
        for (int i = 0; i < 3; ++i)
            rig.engine.setPadParams (i, plain);
        const Event scan { 0, Event::Type::scanStart };
        Audio first (2, 64, sr);
        rig.engine.process (first.data[0].data(), first.data[1].data(), 64, &scan, 1, 0.0);
        const Audio y = rig.run ({ { 0, 0, 100 }, { 1, 0, 100 }, { 2, 0, 1000 }, { -1, 3000, -1 }, { 63, 3000, -1 } }, 20000, 64);
        bool finite = true;
        for (auto& ch : y.data)
            for (float v : ch)
                finite = finite && std::isfinite (v);
        check (finite && ! rig.engine.status (1).playing && ! rig.engine.isScanning(), "empty, 1-frame and out-of-range slices and range");
    }

    // R3 bakes: a pad that sat still plays the Rubber Band render, and a bounce (offline mode) waits for it,
    // so the bounce is the sound heard while playing
    if (stretch::haveRubberBand())
    {
        PadParams held = plain;
        held.play = Play::hold;  // a one-shot ignores the note-off
        render::Note nt;
        nt.start = 12000;
        nt.end = 60000;
        nt.pad = held;
        nt.info = live;
        nt.backend = stretch::Backend::rubberband;
        const Audio want = render::note (loop, nt, 0.5);
        for (int offline = 0; offline < 2; ++offline)
        {
            Rig rig (loop, sr);
            rig.engine.setSampleInfo (live);
            rig.engine.setStretchContext (false);
            rig.engine.setDeclick (false);
            rig.engine.setUseRubberBand (true);
            rig.engine.setNonRealtime (offline == 1);
            rig.engine.setRegion (0, nt.start, nt.end);
            rig.engine.setPadParams (0, held);
            if (offline == 0)
                rig.settle();
            const bool baked = offline == 1 || rig.engine.status (0).bake == Engine::PadStatus::Bake::baked;
            const Audio got = rig.run ({ { 0, 0, (int64_t) (0.5 * sr) } }, want.frames() + 1000, 0);
            const auto d = compare (want, got);
            float tail = 0.0f;
            for (auto& ch : got.data)
                for (size_t i = (size_t) want.frames(); i < ch.size(); ++i)
                    tail = std::max (tail, std::abs (ch[i]));
            check (baked && d.snr > 90 && tail == 0.0f, offline ? "bounce waits for the R3 bake" : "R3 bake plays from the next hit",
                   describe (d));
        }

        // keys mode in real time: the first hit of a note plays live, the next one the note's own bake
        Rig rig (loop, sr);
        rig.engine.setSampleInfo (live);
        rig.engine.setStretchContext (false);
        rig.engine.setDeclick (false);
        rig.engine.setRegion (0, nt.start, nt.end);
        rig.engine.setPadParams (0, held);
        rig.settle();
        rig.run ({ { 0, 0, 2000, 1.0f, 65, 5.0 } }, 4096, 512);
        rig.settle();
        render::Note five = nt;
        five.transpose = 5.0;
        const Audio want5 = render::note (loop, five, 0.5);
        const Audio got5 = rig.run ({ { 0, 0, (int64_t) (0.5 * sr), 1.0f, 65, 5.0 } }, want5.frames() + 1000, 0);
        const auto d5 = compare (want5, got5);
        check (d5.snr > 90, "keys note bakes on its first hit, plays R3 from the next", describe (d5));
    }

    // the range's bake: slices that play the sample as it is share one bake of the range and play their part of
    // it; a tuned or reversed slice bakes on its own; moving markers (without the drum switch) bakes nothing new
    {
        Rig rig (loop, sr);
        rig.engine.setSampleInfo (live);
        rig.engine.setUseRubberBand (false);
        const int64_t r0 = 24000, r1 = 168000;
        rig.engine.setRange (r0, r1);
        const std::vector<int64_t> marks { 24000, 48000, 60000, 96000, 120000 };
        auto setSlices = [&] (const std::vector<int64_t>& m, const PadParams& last) {
            for (size_t i = 0; i < m.size(); ++i)
            {
                rig.engine.setRegion ((int) i, m[i], i + 1 < m.size() ? m[i + 1] : r1);
                rig.engine.setPadParams ((int) i, i + 1 == m.size() ? last : plain);
            }
        };
        setSlices (marks, plain);
        rig.settle();
        const int one = rig.engine.bakesDone();
        bool sharedReady = true;
        for (int i = 0; i < 5; ++i)
            sharedReady = sharedReady && rig.engine.status (i).bake == Engine::PadStatus::Bake::baked;
        // slice 2 alone, and the lazy chop playback of the whole range (both from the one bake), line up
        const Audio slice = rig.run ({ { 2, 0, -1 } }, 50000, 512);
        Audio scanOut (2, 150000, sr);
        {
            const Event ev { 0, Event::Type::scanStart };
            rig.engine.process (scanOut.data[0].data(), scanOut.data[1].data(), 512, &ev, 1, 0.0);
            const Audio rest = rig.run ({}, scanOut.frames() - 512, 512);
            for (int c = 0; c < 2; ++c)
                std::copy (rest.data[(size_t) c].begin(), rest.data[(size_t) c].end(), scanOut.data[(size_t) c].begin() + 512);
        }
        const auto from = (int64_t) std::llround ((double) (60000 - r0) / live.speed);
        const auto len = (int64_t) std::llround ((double) (96000 - r0) / live.speed) - from;
        double d = 0.0;
        for (int c = 0; c < 2; ++c)
            for (int64_t i = 200; i < len - 2000; ++i)
                d = std::max (d, (double) std::abs (slice.data[(size_t) c][(size_t) i] - scanOut.data[(size_t) c][(size_t) (from + i)]));
        check (one == 1 && sharedReady && d < 1e-6 && peakFrom (slice, 1000, 2000) > 0.01,
               "slices as they are share the range's one bake", fmt ("%d bake, slice = range part to %.2e", one, d));
        PadParams up = plain;
        up.tune = 3;
        setSlices ({ 24000, 40000, 60000, 96000, 130000 }, up);
        rig.settle();
        const int two = rig.engine.bakesDone();
        check (two == 2 && rig.engine.status (4).bake == Engine::PadStatus::Bake::baked && rig.engine.status (1).bake == Engine::PadStatus::Bake::baked,
               "markers moved: no new bake; a tuned slice bakes alone", fmt ("%d bakes in all", two));
    }

    // a range too long to bake once stretched (16 s at x0.125 = 128 s): each slice as it is bakes on its own, so
    // it plays baked (and the drum switch still changes the sound) instead of staying live for good
    {
        const Audio longLoop = testLoop (sr, 16.0);
        Audio slice6[2];
        bool baked = true;
        int bakes = 0;
        for (int drums = 0; drums < 2; ++drums)
        {
            Rig rig (longLoop, sr);
            SampleInfo s = info;
            s.speed = 0.125;
            s.sync = false;
            s.drums = drums == 1;
            rig.engine.setSampleInfo (s);
            rig.engine.setUseRubberBand (false);
            rig.engine.setLiveStagger (false);
            rig.engine.setRange (0, longLoop.frames());
            const int64_t step = longLoop.frames() / 32;
            for (int i = 0; i < 32; ++i)
            {
                rig.engine.setRegion (i, i * step, (i + 1) * step);
                rig.engine.setPadParams (i, plain);
            }
            rig.settle();
            baked = baked && rig.engine.status (6).bake == Engine::PadStatus::Bake::baked
                    && rig.engine.status (Engine::rangePad).bake == Engine::PadStatus::Bake::none;
            bakes += rig.engine.bakesDone();
            slice6[drums] = rig.run ({ { 6, 0, -1 } }, 48000, 512);
        }
        const double d = diffFrom (slice6[0], slice6[1], 0);
        check (baked && bakes >= 2 && d > 1e-3, "a range too long to bake: its slices bake on their own",
               fmt ("%d bakes, standard vs drum breaks %.3f", bakes, d));
    }

    // lazy chop: the range plays from its start, each tap gives the playback position at the tap's frame (block
    // size and engine do not matter), the playback ends at the range's end
    for (int mode = 0; mode < 3; ++mode)
    {
        SampleInfo si = mode == 0 ? classic : live;  // classic key -5; stretch live; stretch baked
        Rig rig (loop, sr);
        rig.engine.setSampleInfo (si);
        rig.engine.setBaking (mode == 2);
        const int64_t r0 = 30000, r1 = 150000;
        rig.engine.setRange (r0, r1);
        if (mode == 2)
            rig.settle();
        const double ratio = resolve (PadParams {}, si, 0.0).ratio;
        const std::vector<int64_t> at { 5000, 12345, 40001 };
        bool ok = true;
        double worst = 0.0;
        for (int block : { 512, 37 })
        {
            Audio out (2, block, sr);
            int64_t t = 0;
            const int64_t total = (int64_t) ((double) (r1 - r0) / ratio) + 4000;
            bool endedOnTime = false;
            while (t < total)
            {
                std::vector<Event> ev;
                if (t == 0)
                    ev.push_back ({ 0, Event::Type::scanStart });
                for (int64_t a : at)
                    if (a >= t && a < t + block)
                        ev.push_back ({ (int) (a - t), Event::Type::tap });
                rig.engine.process (out.data[0].data(), out.data[1].data(), block, ev.data(), (int) ev.size(), 0.0);
                t += block;
                const double expectEnd = (double) (r1 - r0) / ratio;
                if (! rig.engine.isScanning() && ! endedOnTime)
                    endedOnTime = std::abs ((double) t - expectEnd) <= block + 2;
            }
            int64_t taps[8];
            const int n = rig.engine.readTaps (taps, 8);
            ok = ok && n == 3 && endedOnTime;
            for (int i = 0; i < std::min (n, 3); ++i)
                worst = std::max (worst, std::abs ((double) taps[i] - ((double) r0 + (double) at[(size_t) i] * ratio)));
        }
        check (ok && worst <= 1.0, std::string ("lazy chop taps: ") + (mode == 0 ? "classic" : (mode == 1 ? "stretch live" : "stretch baked")),
               fmt ("worst %.1f frames off", worst));
    }

    // trigger end: a one-shot slice fades out over its release just before it ends (the next marker)
    {
        PadParams p = plain;
        p.release = 0.02;
        const int64_t a = 12000, b = 36000;
        auto render = [&] (bool declick) {
            Rig rig (loop, sr);
            rig.engine.setSampleInfo (classic);
            rig.engine.setDeclick (declick);
            rig.engine.setRegion (0, a, b);
            rig.engine.setPadParams (0, p);
            return rig.run ({ { 0, 0, -1 } }, 60000, 512);
        };
        const Audio on = render (true), off = render (false);
        const auto bodyLen = (int64_t) std::floor ((double) (b - a - 1) / std::pow (2.0, -5.0 / 12.0)) + 1;
        const auto fade = (int64_t) (0.02 * sr);
        const double before = diffFrom (on, off, 0, bodyLen - fade - 1);
        const double lastOn = peakFrom (on, bodyLen - 8, bodyLen), lastOff = peakFrom (off, bodyLen - 8, bodyLen);
        const double mid = peakFrom (on, bodyLen - fade / 2 - 64, bodyLen - fade / 2 + 64), midOff = peakFrom (off, bodyLen - fade / 2 - 64, bodyLen - fade / 2 + 64);
        check (before == 0.0 && lastOn < 0.01 * std::max (lastOff, 1e-3) && mid < 0.7 * midOff && mid > 0.2 * midOff,
               "trigger: the release fades the slice's end", fmt ("last %.4f (no fade %.4f)", lastOn, lastOff));
    }

    // CPU: 16 pads at once, live and baked, 48 kHz, 512 blocks
    for (int baked = 0; baked < 2; ++baked)
    {
        Rig rig (loop, sr, 512);
        SampleInfo s = info;
        s.speed = 0.75;
        s.sync = false;
        s.poly = true;
        rig.engine.setSampleInfo (s);
        rig.engine.setBaking (baked == 1);
        for (int i = 0; i < Engine::numPads; ++i)
        {
            rig.engine.setRegion (i, i * 9000, i * 9000 + 48000);
            PadParams p;
            p.tune = (i % 5) - 2;
            p.play = Play::loop;
            rig.engine.setPadParams (i, p);
        }
        if (baked)
            rig.settle();
        std::vector<Rig::Note> notes;
        for (int i = 0; i < 16; ++i)
            notes.push_back ({ i, 0, 48000 * 10 });
        // per block timing
        Audio out (2, 512, sr);
        std::vector<Event> ev;
        for (auto& n : notes)
            ev.push_back ({ 0, Event::Type::noteOn, n.pad, 1.0f });
        double total = 0.0, worst = 0.0;
        const int blocks = 900;  // ~9.6 s
        for (int b = 0; b < blocks; ++b)
        {
            const auto t0 = std::chrono::steady_clock::now();
            rig.engine.process (out.data[0].data(), out.data[1].data(), 512, b == 0 ? ev.data() : nullptr, b == 0 ? 16 : 0, 0.0);
            const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
            total += ms;
            if (b > 0)
                worst = std::max (worst, ms);
        }
        const double budget = 512.0 / sr * 1000.0;
        char b[160];
        std::snprintf (b, sizeof b, "average %.1f %% of real time, worst block %.0f %% (%.2f ms)", 100.0 * total / blocks / budget,
                       100.0 * worst / budget, worst);
        check (true, std::string ("cpu 16 pads ") + (baked ? "baked" : "live"), b);
    }

    // CPU: 32 slices as they are, all started in one block (poly), live and from the range's bake
    for (int baked = 0; baked < 2; ++baked)
    {
        Rig rig (loop, sr, 512);
        SampleInfo s = info;
        s.speed = 0.75;
        s.sync = false;
        s.poly = true;
        rig.engine.setSampleInfo (s);
        rig.engine.setBaking (baked == 1);
        rig.engine.setRange (0, loop.frames());
        for (int i = 0; i < 32; ++i)
        {
            rig.engine.setRegion (i, i * 6000, std::min<int64_t> (loop.frames(), i * 6000 + 48000));
            PadParams p;
            p.play = Play::hold;
            rig.engine.setPadParams (i, p);
        }
        if (baked)
            rig.settle();
        Audio out (2, 512, sr);
        std::vector<Event> ev;
        for (int i = 0; i < 32; ++i)
            ev.push_back ({ 0, Event::Type::noteOn, i, 1.0f });
        double total = 0.0, worst = 0.0;
        const int blocks = 300;
        for (int b = 0; b < blocks; ++b)
        {
            const auto t0 = std::chrono::steady_clock::now();
            rig.engine.process (out.data[0].data(), out.data[1].data(), 512, b == 0 ? ev.data() : nullptr, b == 0 ? 32 : 0, 0.0);
            const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
            total += ms;
            worst = std::max (worst, ms);
        }
        const double budget = 512.0 / sr * 1000.0;
        // one bake (a quick Signalsmith one first, then R3), none per slice
        check (baked == 0 || (rig.engine.bakesDone() <= 2 && rig.engine.status (31).bake == Engine::PadStatus::Bake::baked),
               std::string ("cpu 32 slices ") + (baked ? "from the range's bake" : "live"),
               fmt ("average %.1f %% of real time, worst block %.0f %% (%.2f ms)", 100.0 * total / blocks / budget, 100.0 * worst / budget, worst));
    }

    // a slice's settings changed under a sounding note (0.2.5): its level ramps over 5 ms (a step would click); its
    // direction and fades stay as the note started (the next note plays them)
    {
        SampleInfo flat = info;
        flat.mode = Mode::classic;
        Audio dc (2, (int64_t) (sr * 2.0), sr);
        for (auto& ch : dc.data)
            std::fill (ch.begin(), ch.end(), 0.5f);
        Rig rig (dc, sr);
        rig.engine.setSampleInfo (flat);
        rig.engine.setRegion (0, 0, 96000);
        rig.engine.setPadParams (0, plain);
        const Audio before = rig.run ({ { 0, 0, -1 } }, 9600, 512);
        PadParams quieter = plain;
        quieter.gain = 0.5;
        rig.engine.setPadParams (0, quieter);
        const Audio after = rig.run ({}, 9600, 512);
        const float last = before.data[0].back(), first = after.data[0].front(), end = after.data[0].back();
        int ramp = 0;
        float step = 0.0f;
        for (size_t i = 1; i < after.data[0].size(); ++i)
        {
            step = std::max (step, std::abs (after.data[0][i] - after.data[0][i - 1]));
            if (std::abs (after.data[0][i] - end) > 1e-5f)
                ramp = (int) i + 1;
        }
        check (last > 0.1f && std::abs (first - last) < 0.01f * last && std::abs (end / last - 0.5f) < 1e-3f && ramp >= 200 && ramp <= 300
                   && step < 0.01f * last,
               "a slice's level changed under a sounding note ramps over 5 ms (no step)",
               "ramp " + std::to_string (ramp) + " frames, largest step " + std::to_string (step / last) + " of the level");

        // direction and fade out: as the note started, also when they change under it
        auto play = [&] (bool change) {
            Rig r (loop, sr);
            r.engine.setSampleInfo (flat);
            r.engine.setRegion (0, 12000, 60000);
            r.engine.setPadParams (0, plain);
            Audio a = r.run ({ { 0, 0, 7000 } }, 6000, 512);  // the note lets go at 7000, in the second part
            if (change)
            {
                PadParams other = plain;
                other.reverse = true;
                other.release = 1.0;
                r.engine.setPadParams (0, other);
            }
            const Audio b = r.run ({}, 12000, 512);
            for (size_t c = 0; c < a.data.size(); ++c)
                a.data[c].insert (a.data[c].end(), b.data[c].begin(), b.data[c].end());
            return a;
        };
        const auto d = compare (play (false), play (true));
        check (d.snr > 120, "reverse and fade out changed under a sounding note: the note plays on as it started", describe (d));
    }
}

// --- the machines (Machine.h) ----------------------------------------------------------------------------------

Audio sine (double sr, double seconds, double hz, double amp)
{
    Audio a (2, (int64_t) (sr * seconds), sr);
    for (int64_t i = 0; i < a.frames(); ++i)
        a.data[0][(size_t) i] = a.data[1][(size_t) i] = (float) (amp * std::sin (2.0 * std::numbers::pi * hz * (double) i / sr));
    return a;
}

// one channel's spectrum over [from, from + size), Hann window: the tone (bins within 40 Hz of it), the rest from
// 50 Hz to 20 kHz, and the strongest bin outside the tone
struct Lines
{
    double tonePeak = 0.0, tone = 0.0, rest = 0.0, spur = 0.0, spurHz = 0.0;
    std::vector<double> p;
    double binHz = 1.0;
    double spurDb() const { return 10.0 * std::log10 (std::max (spur, 1e-300) / tonePeak); }
    double snrDb() const { return 10.0 * std::log10 (tone / std::max (rest, 1e-300)); }
    double toneDb() const { return 10.0 * std::log10 (std::max (tonePeak, 1e-300)); }
    double at (double hz) const  // the strongest bin within 40 Hz of hz, against the tone (dB)
    {
        double m = 0.0;
        for (size_t k = 0; k < p.size(); ++k)
            if (std::abs ((double) k * binHz - hz) <= 40.0)
                m = std::max (m, p[k]);
        return 10.0 * std::log10 (std::max (m, 1e-300) / tonePeak);
    }
};

Lines lines (const Audio& a, int64_t from, double toneHz, int size = 65536)
{
    signalsmith::fft::RealFFT<double> fft (size);
    std::vector<double> frame ((size_t) size);
    for (int i = 0; i < size; ++i)
        frame[(size_t) i] = a.channel (0)[from + i] * (0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / size));
    std::vector<std::complex<double>> s ((size_t) size / 2);
    fft.fft (frame, s);
    Lines l;
    l.binHz = a.sampleRate / size;
    l.p.resize (s.size());
    for (size_t k = 0; k < s.size(); ++k)
    {
        const double pw = std::norm (s[k]), hz = (double) k * l.binHz;
        l.p[k] = pw;
        if (std::abs (hz - toneHz) <= 40.0)
        {
            l.tone += pw;
            l.tonePeak = std::max (l.tonePeak, pw);
        }
        else if (hz >= 50.0 && hz <= 20000.0)
        {
            l.rest += pw;
            if (pw > l.spur)
            {
                l.spur = pw;
                l.spurHz = hz;
            }
        }
    }
    return l;
}

// the frequency a line at f (Hz) lands on when sampled at fs
double folded (double f, double fs)
{
    f = std::fmod (f, fs);
    return f > fs / 2 ? fs - f : f;
}

// --- black and grey from the circuit models (0.5.0) ------------------------------------------------------------

// PCM 16/24/32-bit or float WAV -> channels in -1..1 (as the circuit references read them); a 16-bit file's raw values
struct Wav
{
    std::vector<std::vector<double>> ch;
    std::vector<int> raw;
    double rate = 0.0;
    int64_t frames() const { return ch.empty() ? 0 : (int64_t) ch[0].size(); }
};

Wav readWav (const std::string& path)
{
    Wav w;
    std::ifstream f (path, std::ios::binary);
    std::vector<unsigned char> b ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    auto u32 = [&] (size_t at) { uint32_t v; std::memcpy (&v, b.data() + at, 4); return v; };
    auto u16 = [&] (size_t at) { uint16_t v; std::memcpy (&v, b.data() + at, 2); return v; };
    int tag = 1, channels = 1, bits = 16;
    for (size_t at = 12; at + 8 <= b.size();)
    {
        const std::string id ((const char*) b.data() + at, 4);
        const uint32_t size = u32 (at + 4);
        if (id == "fmt ")
        {
            tag = u16 (at + 8);
            channels = std::max (1, (int) u16 (at + 10));
            w.rate = u32 (at + 12);
            bits = u16 (at + 22);
            if (tag == 0xFFFE && size >= 26)
                tag = u16 (at + 32);
        }
        else if (id == "data")
        {
            const size_t width = (size_t) std::max (1, bits / 8), n = std::min<size_t> (size, b.size() - at - 8) / (width * (size_t) channels);
            w.ch.assign ((size_t) channels, std::vector<double> (n));
            const unsigned char* d = b.data() + at + 8;
            for (size_t k = 0; k < n; ++k)
                for (int c = 0; c < channels; ++c)
                {
                    const unsigned char* q = d + (k * (size_t) channels + (size_t) c) * width;
                    double v = 0.0;
                    if (tag == 3 && bits == 32)
                    {
                        float x;
                        std::memcpy (&x, q, 4);
                        v = x;
                    }
                    else if (bits == 16)
                    {
                        int16_t x;
                        std::memcpy (&x, q, 2);
                        v = x / 32768.0;
                        if (channels == 1)
                            w.raw.push_back (x);
                    }
                    else if (bits == 24)
                        v = (double) ((int32_t) ((uint32_t) q[0] << 8 | (uint32_t) q[1] << 16 | (uint32_t) q[2] << 24) >> 8) / 8388608.0;
                    else if (bits == 32)
                    {
                        int32_t x;
                        std::memcpy (&x, q, 4);
                        v = x / 2147483648.0;
                    }
                    w.ch[(size_t) c][k] = v;
                }
        }
        at += 8 + size + (size & 1);
    }
    return w;
}

// numbers from the references' manifest: the list (or number) under `key` in the entry of `file`, or in the top
// level's `section` when file is empty
std::vector<double> manifestNumbers (const std::string& json, const std::string& file, const std::string& key, const std::string& section = {})
{
    size_t at = file.empty() ? json.find ("\"" + section + "\": {") : json.find ("\"path\": \"" + file + "\"");
    if (at == std::string::npos)
        return {};
    const size_t stop = file.empty() ? json.find ('}', at) : json.find ("\"path\":", at + 8);
    size_t k = json.find ("\"" + key + "\":", at);
    if (k == std::string::npos || k > stop)
        return {};
    k = json.find (':', k) + 1;
    while (k < json.size() && std::isspace ((unsigned char) json[k]))
        ++k;
    std::vector<double> out;
    const bool list = json[k] == '[';
    const size_t end = list ? json.find (']', k) : k + 40;
    for (size_t i = list ? k + 1 : k; i < end && i < json.size();)
    {
        char* e = nullptr;
        const double v = std::strtod (json.c_str() + i, &e);
        if (e == json.c_str() + i)
        {
            ++i;
            continue;
        }
        out.push_back (v);
        i = (size_t) (e - json.c_str());
        if (! list)
            break;
    }
    return out;
}

// the band a listener hears: x and y band-limited to 20 kHz at once (the references' comparison: everything above 20
// kHz taken out), through one FFT of a length with small factors
void band20k (std::vector<double>& x, std::vector<double>& y, double sr)
{
    const size_t n = std::max (x.size(), y.size());
    size_t len = 1;
    for (size_t best = SIZE_MAX, a = 1; a < 4 * (n + 1); a *= 2)
        for (size_t b = a; b < 4 * (n + 1); b *= 3)
            for (size_t c = b; c < 4 * (n + 1); c *= 5)
                if (c >= n + 4096 && c < best)
                    best = len = c;
    std::vector<std::complex<double>> z (len);
    for (size_t i = 0; i < n; ++i)
        z[i] = { i < x.size() ? x[i] : 0.0, i < y.size() ? y[i] : 0.0 };
    fft::Plan plan (len);
    plan.forward (z.data());
    for (size_t k = 0; k < len; ++k)
    {
        const double f = (double) std::min (k, len - k) * sr / (double) len;
        if (f > 20000.0)
            z[k] = 0.0;
    }
    plan.inverse (z.data());
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = z[i].real() / (double) len;
    for (size_t i = 0; i < y.size(); ++i)
        y[i] = z[i].imag() / (double) len;
}

// a render against its reference, per kit mark (the silent mark absolute): the worst difference re the mark's level,
// full band and to 20 kHz; the first `skip` frames left out (the engine's 0.1 ms fade-in where a voice starts)
struct MarkDiff
{
    double full = -300.0, band = -300.0, silence = -300.0;
    int fullAt = -1, bandAt = -1;
};

MarkDiff markDiff (const std::vector<double>& ref, const std::vector<double>& got, const std::vector<double>& marks, size_t skip = 0,
                   int silentMark = 12)
{
    const size_t n = ref.size();
    std::vector<double> d (n), r = ref;
    for (size_t i = 0; i < n; ++i)
        d[i] = ref[i] - (i < got.size() ? got[i] : 0.0);
    std::vector<double> db = d, rb = r;
    band20k (rb, db, 48000.0);
    MarkDiff m;
    for (size_t k = 0; k < marks.size(); ++k)
    {
        const auto a = std::max ((size_t) marks[k], skip), b = k + 1 < marks.size() ? (size_t) marks[k + 1] : n;
        double e = 0.0, eb = 0.0, x = 0.0, xb = 0.0;
        for (size_t i = a; i < b && i < n; ++i)
        {
            e += d[i] * d[i];
            eb += db[i] * db[i];
            x += r[i] * r[i];
            xb += rb[i] * rb[i];
        }
        const double len = (double) std::max<size_t> (1, b - a);
        if ((int) k == silentMark)
        {
            m.silence = 10.0 * std::log10 (eb / len + 1e-40);
            continue;
        }
        const double full = 10.0 * std::log10 ((e + 1e-40) / (x + 1e-40)), band = 10.0 * std::log10 ((eb + 1e-40) / (xb + 1e-40));
        if (full > m.full)
        {
            m.full = full;
            m.fullAt = (int) k;
        }
        if (band > m.band)
        {
            m.band = band;
            m.bandAt = (int) k;
        }
    }
    return m;
}

// the amplitude of the tone at hz in x[from .. to) (a whole number of its cycles: no leakage from the images)
double toneAt (const std::vector<double>& x, size_t from, size_t to, double hz, double sr)
{
    double c = 0.0, s = 0.0;
    for (size_t i = from; i < to; ++i)
    {
        const double w = 2.0 * std::numbers::pi * hz * (double) i / sr;
        c += x[i] * std::cos (w);
        s += x[i] * std::sin (w);
    }
    return 2.0 * std::hypot (c, s) / (double) (to - from);
}

// the pieces against their definitions: the pitch steps, the converters, the storage, the filters, the envelope
void circuitPartChecks()
{
    std::printf ("\n== machines: black and grey, the circuit models piece by piece\n");
    using namespace machine;
    {
        // black's pitch: the measured N for every whole semitone -8 .. +7 (+6 = 182), any other pitch (cents too) the
        // nearest even N, 2 .. 512 (-12 is 64: exactly an octave; +24, 512, two)
        bool table = true, even = true, near = true;
        for (int st = -8; st <= 7; ++st)
            table = table && black::step (st) == black::tuneTable[(size_t) (st + 8)];
        double worst = 0.0;
        for (double st = -30.0; st <= 24.0; st += 0.01)
        {
            const int n = black::step (st);
            even = even && n % 2 == 0 && n >= 2 && n <= 512;
            if (std::abs (st - std::round (st)) > 1e-3 || st < -8.0 || st > 7.0)
            {
                const double want = 128.0 * std::pow (2.0, st / 12.0);
                near = near && std::abs ((double) n - want) <= 1.0 + 1e-9;
                worst = std::max (worst, std::abs ((double) n - want));
            }
        }
        check (table && even && near && black::step (6) == 182 && black::step (-12) == 64 && black::step (24) == 512 && black::step (0.2) == 130,
               "black pitch: the measured N table, else the nearest even N",
               fmt ("+6 %d, -12 %d, +24 %d, +20 c %d; farthest from 128 * 2^(st/12): %.3f", black::step (6), black::step (-12), black::step (24),
                    black::step (0.2), worst));
        check (black::ticks (1000, 128) == 1000 && black::ticks (1000, 96) == 1333 && black::ticks (1000, 192) == 666,
               "black pitch: a note's ticks (count 128 / N)", fmt ("N 96: %lld, N 192: %lld", (long long) black::ticks (1000, 96), (long long) black::ticks (1000, 192)));
    }
    {
        // black's converter rounds down (a SAR against its own DAC) and sticks at its ends; the record path inverts
        // (the input stage) and the level divides the sign back out
        const auto in = [] (double steps) { return (int32_t) std::floor (steps * 65536.0); };
        const bool floorOk = black::code (in (3.999), 1.0) == 3 && black::code (in (-0.001), 1.0) == -1 && black::code (in (0.0), 1.0) == 0
                             && black::code (in (5000.0), 1.0) == 2047 && black::code (in (-5000.0), 1.0) == -2048
                             && black::code (in (1000.6), 2.0) == 2001 && black::code (in (-1000.6), 2.0) == -2002 && black::code (in (1500.0), 2.0) == 2047;
        Audio dc (2, 48000, 48000.0);
        for (auto& ch : dc.data)
            std::fill (ch.begin(), ch.end(), 0.2501f);
        const Recording rec = machine::record (dc, 48000.0, Kind::black, false, 0.0);
        int same = 0, total = 0;
        for (int64_t i = 8000; i < 18000; ++i, ++total)
            same += black::code (rec.adc[0][(size_t) i], 1.0) == -513 ? 1 : 0;
        check (floorOk && same == total && rec.gain < 0.0 && std::abs (rec.rate - blackRate) < 1e-9,
               "black converter: rounds down, clips; the input inverts",
               fmt ("0.2501 of full scale -> code -513 at %d / %d ticks, record level %+.3f", same, total, rec.gain));
    }
    {
        // grey's 12-bit storage: every code decodes and encodes back (the negative zero aside), 4095 levels, never
        // down as the input rises; each value within half its step; a sine's signal over its error at -1, -24, -48,
        // -60 dBFS (16 bits rounded, then stored)
        bool round = true, rising = true, within = true;
        std::vector<int> levels;
        for (int c = 0; c < 4096; ++c)
            if (c != 0x800)
                round = round && grey::encode (grey::decode (c)) == c;
        int last = -40000;
        for (int x = -32768; x <= 32767; ++x)
        {
            const int y = grey::decode (grey::encode (x));
            rising = rising && y >= last;
            if (y != last)
                levels.push_back (y);
            last = y;
            const int m = std::min (std::abs (x), 32767), seg = m < 256 ? 0 : std::clamp ((int) std::floor (std::log2 ((double) m)) - 7, 0, 7);
            const int stepSize = 1 << std::max (seg - 1, 0);
            within = within && std::abs (y - (x < 0 ? -m : m)) <= std::max (stepSize / 2, stepSize == 1 ? 0 : 1);
        }
        std::string snrs;
        bool snrOk = true;
        // lower bounds (dB): at the top the 64-step segment, low down the 16-bit converter's own rounding
        const double want[4] = { 60.0, 59.0, 48.0, 36.0 };
        int k = 0;
        for (double dbfs : { -1.0, -24.0, -48.0, -60.0 })
        {
            const double amp = 32768.0 * std::pow (10.0, dbfs / 20.0);
            double e = 0.0, d = 0.0;
            for (int i = 0; i < 40000; ++i)
            {
                const double x = amp * std::sin (2.0 * std::numbers::pi * 997.0 * i / 40000.0);
                const int y = grey::value ((int32_t) std::floor (x * 32768.0), 1.0);
                e += x * x;
                d += (x - y) * (x - y);
            }
            const double snr = 10.0 * std::log10 (e / d);
            snrOk = snrOk && snr > want[k++];
            snrs += fmt (" %.1f", snr);
        }
        check (round && rising && within && levels.size() == 4095 && snrOk, "grey storage: 12-bit segments round trip, finer near 0",
               fmt ("%d levels; sine over its error at -1/-24/-48/-60 dBFS:", (int) levels.size()) + snrs + " dB");
        check (grey::step (0.0) == 65536 && grey::step (-5.0) == 49097 && grey::step (7.0) == 98193 && grey::step (-12.0) == 32768
                   && grey::step (0.01) == 65574 && grey::ticks (1000, 65536) == 1000 && grey::between (100, 200, 0x8000) == 150
                   && grey::between (100, -101, 0x8000) == -1,
               "grey pitch: round (65536 * 2^(cents / 1200)), the read rounds down",
               fmt ("-5 st %lld, +7 st %lld, +1 c %lld", (long long) grey::step (-5.0), (long long) grey::step (7.0), (long long) grey::step (0.01)));
    }
    {
        // the filters' corners: outputs 3-6 at -3 dB (7.94 / 9.64 / 11.55 / 13.10 kHz in the circuit reference),
        // unity at DC; the 40 kHz machine's LC within its 0.5 dB ripple to 18 kHz; its record and play chain
        // (pre-emphasis and LC, LC and de-emphasis) flat to 15 kHz within its ripple
        std::string corners;
        bool cornersOk = true;
        const double want[4] = { 7940.0, 9640.0, 11550.0, 13100.0 };
        for (int out = 3; out <= 6; ++out)
        {
            const Zpk& z = circuit::blackOutput (out);
            double lo = 1000.0, hi = 30000.0;
            for (int i = 0; i < 60; ++i)
            {
                const double mid = 0.5 * (lo + hi);
                (std::abs (z.response (mid)) > std::pow (10.0, -3.0103 / 20.0) ? lo : hi) = mid;
            }
            cornersOk = cornersOk && std::abs (lo - want[out - 3]) < 30.0 && std::abs (std::abs (z.response (0.0)) - 1.0) < 1e-9;
            corners += fmt (" %.0f", lo);
        }
        double ripple = 0.0, chain = 0.0;
        for (double f = 20.0; f <= 18000.0; f += 10.0)
        {
            ripple = std::max (ripple, std::abs (20.0 * std::log10 (std::abs (circuit::greyLc().response (f)))));
            if (f <= 15000.0)
            {
                const auto h = circuit::greyPreEmphasis().response (f) * circuit::greyLc().response (f) * circuit::greyLc().response (f)
                               * circuit::greyDeEmphasis().response (f);
                chain = std::max (chain, std::abs (20.0 * std::log10 (std::abs (h))));
            }
        }
        check (cornersOk, "black outputs 3-6: -3 dB where the circuit has them", "Hz:" + corners);
        check (ripple < 0.52 && chain < 1.2, "grey: the LC's ripple, the record and play chain flat",
               fmt ("LC within %.2f dB to 18 kHz, pre x LC x LC x de within %.2f dB to 15 kHz", ripple, chain));
    }
    {
        // the output stage: a step settles at its value (black, each output), a constant through grey's pulses too
        // (on average: its 40 kHz image, 70 dB down, folds to 8 kHz at 48 kHz); a 5 kHz tone held at 26 kHz through
        // output 4 comes out at the hold's and the filter's gain
        const double sr = 48000.0;
        bool dc = true;
        std::string got;
        for (auto shape : { Output::Shape::none, Output::Shape::out3, Output::Shape::out6, Output::Shape::grey })
        {
            Output o;
            const bool g = shape == Output::Shape::grey;
            o.prepare (sr, g ? greyRate : blackRate, shape);
            Output::State s;
            s.reset();
            std::vector<double> l (4800), r (4800);
            o.run (s, [] (int64_t, double& a, double& b) { a = 0.5; b = -0.25; }, l.data(), r.data(), 4800);
            double ml = 0.0, mr = 0.0;
            for (size_t i = 2400; i < 4800; ++i)
            {
                ml += l[i] / 2400.0;
                mr += r[i] / 2400.0;
            }
            // (grey within 2e-4: its modes' tables between their points)
            const double tol = g ? 2e-4 : 1e-6;
            dc = dc && std::abs (ml / 0.5 - 1.0) < tol && std::abs (mr / -0.25 - 1.0) < tol;
            got += fmt (" %.7f", ml);
        }
        Output o;
        o.prepare (sr, blackRate, Output::Shape::out4);
        Output::State s;
        s.reset();
        const double f = 5000.0;
        std::vector<double> l (48000), r (48000);
        o.run (s, [&] (int64_t j, double& a, double& b) { a = b = std::sin (2.0 * std::numbers::pi * f * (double) j / blackRate); }, l.data(), r.data(), 48000);
        const double amp = toneAt (l, 24000, 48000, f, sr), x = std::numbers::pi * f / blackRate;
        const double want = std::sin (x) / x * std::abs (circuit::blackOutput (4).response (f));
        check (dc && std::abs (20.0 * std::log10 (amp / want)) < 0.01, "output stage: unity at DC, the hold and filter at 5 kHz",
               fmt ("settles at%s; 5 kHz %.3f (hold x output 4: %.3f)", got.c_str(), amp, want));
    }
    {
        // the moving filter's envelope: towards 1 with 1 ms while the hit's 4 ms pulse lasts, then towards 0 with
        // 104 ms; run sample by sample it is the same. Closed it is 780 Hz (three poles there and one at 12.2 times:
        // -9.1 dB at 780 Hz), open 780 Hz * 2^6.11 = 54 kHz (10 kHz passes)
        const double sr = 48000.0;
        Moving m;
        m.prepare (sr, blackRate);
        const double e1 = m.envelopeAt (0.0, 0.001 * sr), e4 = m.envelopeAt (0.0, 0.004 * sr), e108 = m.envelopeAt (0.0, 0.108 * sr);
        const bool shape = std::abs (e1 - (1.0 - std::exp (-1.0))) < 2e-3 && std::abs (e4 - (1.0 - std::exp (-4.0))) < 2e-3
                           && std::abs (e108 - (1.0 - std::exp (-4.0)) * std::exp (-1.0)) < 2e-3;
        Moving::State s;
        s.reset (0.0, 0.0, 0, 0, m);
        std::vector<double> l (5184), r (5184);
        m.run (s, [] (int64_t, double& a, double& b) { a = b = 0.0; }, l.data(), r.data(), 5184);  // 108 ms
        auto through = [&] (double hz, bool open) {
            Moving::State t;
            t.reset (open ? 1.0 : 0.0, 0.0, 0, 0, m);
            t.pulseLeft = open ? (int64_t) 1 << 40 : 0;
            std::vector<double> y (24000), z (24000);
            m.run (t, [&] (int64_t j, double& a, double& b) { a = b = std::sin (2.0 * std::numbers::pi * hz * (double) j / blackRate); }, y.data(), z.data(), 24000);
            const double x = std::numbers::pi * hz / blackRate;
            return 20.0 * std::log10 (toneAt (y, 12000, 24000, hz, sr) / (std::sin (x) / x));  // the hold's own droop out
        };
        const double closed = through (780.0, false), open = through (10000.0, true);
        check (shape && std::abs (s.e - e108) < 1e-6 && std::abs (closed + 9.06) < 0.1 && open > -0.6 && open < 0.05,
               "black moving filter: the envelope's 1 ms and 104 ms, closed at 780 Hz, open past 20 kHz",
               fmt ("e at 1 / 4 / 108 ms: %.4f %.4f %.4f (run %.4f); closed %+.2f dB at 780 Hz, open %+.2f dB at 10 kHz", e1, e4, e108, s.e, closed, open));
    }
    {
        // the hiss: while a sample sounds (here a quiet constant), black's at -80 dBFS (20 Hz - 20 kHz) falling 1.5 dB an
        // octave, grey's at -86 dBFS shaped by the de-emphasis; 70 ms after the sound it is gone
        const double sr = 48000.0;
        Hiss h;
        h.prepare (sr);
        auto noise = [&] (Kind k, std::vector<double>& out) {
            h.reset();
            const int n = 96000;
            std::vector<float> l ((size_t) n), r ((size_t) n);
            for (int i = 0; i < n; ++i)
                l[(size_t) i] = r[(size_t) i] = 1e-5f;
            for (int at = 0; at < n; at += 512)
                h.process (l.data() + at, r.data() + at, std::min (512, n - at), at, k, true);
            out.assign ((size_t) n, 0.0);
            for (int i = 0; i < n; ++i)
                out[(size_t) i] = (double) l[(size_t) i] - 1e-5;
            // it stops: silence in, the hiss out within 70 ms
            std::vector<float> z (8192, 0.0f), w (8192, 0.0f);
            for (int at = 0; at < 8192; at += 512)
                h.process (z.data() + at, w.data() + at, 512, n + at, k, true);
            double tail = 0.0;
            for (int i = 3500; i < 8192; ++i)
                tail = std::max (tail, (double) std::abs (z[(size_t) i]));
            return tail;
        };
        auto density = [&] (const std::vector<double>& x, double lo, double hi) {
            constexpr int size = 8192;
            signalsmith::fft::RealFFT<double> fft (size);
            std::vector<double> frame (size);
            std::vector<std::complex<double>> s (size / 2);
            double p = 0.0;
            int bins = 0;
            for (size_t at = 4096; at + size <= x.size(); at += size / 2)
            {
                for (int i = 0; i < size; ++i)
                    frame[(size_t) i] = x[at + (size_t) i] * (0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / size));
                fft.fft (frame, s);
                for (int k = 0; k < size / 2; ++k)
                    if (const double hz = k * sr / size; hz >= lo && hz < hi)
                    {
                        p += std::norm (s[(size_t) k]);
                        ++bins;
                    }
            }
            return 10.0 * std::log10 (p / std::max (bins, 1));
        };
        std::vector<double> b, g;
        const double tailB = noise (Kind::black, b), tailG = noise (Kind::grey, g);
        auto rms = [] (const std::vector<double>& x) {
            double e = 0.0;
            for (size_t i = 9600; i < x.size(); ++i)
                e += x[i] * x[i];
            return 10.0 * std::log10 (e / (double) (x.size() - 9600));
        };
        const double lb = rms (b), lg = rms (g);
        const double tilt = (density (b, 7000.0, 9000.0) - density (b, 700.0, 900.0)) / std::log2 (8000.0 / 800.0);
        const double shapeG = density (g, 9000.0, 11000.0) - density (g, 900.0, 1100.0);
        const double wantG = 20.0 * std::log10 (std::abs (circuit::greyDeEmphasis().response (10000.0)) / std::abs (circuit::greyDeEmphasis().response (1000.0)));
        check (std::abs (lb + 80.0) < 0.5 && std::abs (lg + 86.0) < 0.5 && std::abs (tilt + 1.5) < 0.3 && std::abs (shapeG - wantG) < 1.0 && tailB == 0.0
                   && tailG == 0.0,
               "hiss: black -80 dBFS tilted, grey -86 dBFS de-emphasised, only while a sample sounds",
               fmt ("black %.1f dBFS, %.2f dB an octave; grey %.1f dBFS, 10 kHz vs 1 kHz %+.1f dB (de-emphasis %+.1f); after: %.1e", lb, tilt, lg,
                    shapeG, wantG, std::max (tailB, tailG)));
    }
}

// The circuit references (FLIPPER_CIRCUITS=<folder>: its kit/ and ref_out/; never in the repository): the kit (the
// mean of L and R) recorded at the manifest's fixed levels, played at tunes 0, -5, +7, -12. The integers (the
// converters' codes, the codes each tick plays, grey's 16-bit DAC values) the same; the analog outputs through the
// engine (hiss off) per kit mark within the band-limit's difference (the references band-limit with an ideal 24 kHz
// wall, the engine with a 0.25 ms window; the filters themselves are exact: no discretisation error).
void circuitChecks (const std::string& folder)
{
    using namespace machine;
    std::printf ("\n== machines: black and grey against the circuit references (%s)\n", folder.c_str());
    const std::string refs = folder + "/ref_out/";
    std::ifstream mf (refs + "manifest.json");
    const std::string manifest ((std::istreambuf_iterator<char> (mf)), std::istreambuf_iterator<char>());
    // the folder's layout found, not named: the kit is the wav in kit/, black's references the folder in ref_out/
    // that holds rec_codes.wav, grey's the one that holds rec_codes12.wav (the manifest's sections are named so too)
    namespace fs = std::filesystem;
    std::string kitPath, B, G;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator (folder + "/kit", ec))
        if (e.path().extension() == ".wav" && (kitPath.empty() || e.path().string() < kitPath))
            kitPath = e.path().string();
    for (const auto& e : fs::directory_iterator (refs, ec))
    {
        if (! e.is_directory (ec))
            continue;
        if (fs::exists (e.path() / "rec_codes.wav", ec))
            B = e.path().filename().string() + "/";
        if (fs::exists (e.path() / "rec_codes12.wav", ec))
            G = e.path().filename().string() + "/";
    }
    const Wav kitWav = readWav (kitPath);
    const std::string blackSection = B.empty() ? std::string() : B.substr (0, B.size() - 1);
    const std::string greySection = G.empty() ? std::string() : G.substr (0, G.size() - 1);
    const auto blackDb = manifestNumbers (manifest, "", "rec_gain_db", blackSection), greyDb = manifestNumbers (manifest, "", "rec_gain_db", greySection);
    if (manifest.empty() || kitWav.ch.size() < 2 || B.empty() || G.empty() || blackDb.size() != 1 || greyDb.size() != 1)
    {
        check (false, "circuit references: the kit and the manifest", "not found");
        return;
    }
    const double sr = 48000.0;
    const int64_t kitFrames = kitWav.frames();
    Audio kit (2, kitFrames, sr);
    for (int64_t i = 0; i < kitFrames; ++i)
        kit.data[0][(size_t) i] = kit.data[1][(size_t) i] = (float) ((kitWav.ch[0][(size_t) i] + kitWav.ch[1][(size_t) i]) / 2.0);
    const int tunes[4] = { 0, -5, 7, -12 };
    const char* tuneNames[4] = { "+0", "-5", "+7", "-12" };

    // the integers
    const Recording rb = machine::record (kit, sr, Kind::black, false, blackDb[0]), rg = machine::record (kit, sr, Kind::grey, false, greyDb[0]);
    auto codes = [] (const Wav& w, const std::vector<int>& mine, std::string& detail) {
        size_t same = 0, off1 = 0, n = std::min (w.raw.size(), mine.size());
        int worst = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const int d = std::abs (w.raw[i] - mine[i]);
            same += d == 0 ? 1 : 0;
            off1 += d == 1 ? 1 : 0;
            worst = std::max (worst, d);
        }
        detail = fmt ("%zu / %zu the same (%zu off by one, worst %d), length %zu (reference %zu)", same, w.raw.size(), off1, worst, mine.size(),
                      w.raw.size());
        return same == w.raw.size() && mine.size() == w.raw.size();
    };
    {
        std::vector<int> b, g;
        for (size_t i = 0; i < rb.adc[0].size(); ++i)
            b.push_back (black::code (rb.adc[0][i], 1.0));
        for (size_t i = 0; i < rg.adc[0].size(); ++i)
            g.push_back (grey::encode (grey::sample16 (rg.adc[0][i], 1.0)));
        std::string db, dg;
        const bool okB = codes (readWav (refs + B + "rec_codes.wav"), b, db), okG = codes (readWav (refs + G + "rec_codes12.wav"), g, dg);
        check (okB, "black record: the converter's codes as the reference", db);
        check (okG, "grey record: the stored 12-bit codes as the reference", dg);
        bool all = true;
        std::string detail;
        for (int t = 0; t < 4; ++t)
        {
            const int n = black::step (tunes[t]);
            std::vector<int> play ((size_t) black::ticks ((int64_t) b.size(), n));
            for (size_t k = 0; k < play.size(); ++k)
                play[k] = b[(size_t) ((int64_t) k * n / 128)];
            std::string d;
            all = codes (readWav (refs + B + "play_codes_t" + tuneNames[t] + ".wav"), play, d) && all;
            const int64_t inc = grey::step (tunes[t]);
            std::vector<int> s (g.size() + 1, 0);
            for (size_t i = 0; i < g.size(); ++i)
                s[i] = grey::decode (g[i]);
            std::vector<int> dac ((size_t) grey::ticks ((int64_t) g.size(), inc));
            for (size_t k = 0; k < dac.size(); ++k)
            {
                const int64_t ph = (int64_t) k * inc;
                dac[k] = grey::between (s[(size_t) (ph >> 16)], s[(size_t) (ph >> 16) + 1], ph & 0xFFFF);
            }
            std::string dg2;
            all = codes (readWav (refs + G + "play_dac16_t" + tuneNames[t] + ".wav"), dac, dg2) && all;
            detail += fmt (" %s: N %d, inc %lld;", tuneNames[t], n, (long long) inc);
        }
        check (all, "black and grey play: every tick's code and DAC value as the reference", detail);
    }

    // the analog outputs through the engine
    Rig rig (kit, sr);
    rig.engine.setHiss (false);
    rig.engine.setDeclick (false);
    int pad = 0;
    auto through = [&] (Kind kind, Filter filter, int tune, int64_t frames) {
        SampleInfo info;
        info.mode = Mode::classic;
        info.loop = false;
        info.poly = false;
        info.machine.kind = kind;
        info.machine.filter = filter;
        rig.engine.setRecordLevel (kind == Kind::black ? blackDb[0] : greyDb[0]);
        rig.engine.setSampleInfo (info);
        PadParams p;
        p.tune = tune;
        p.attack = 0.0;
        rig.engine.setRegion (pad, 0, kitFrames);
        rig.engine.setPadParams (pad, p);
        rig.settle();
        const Audio out = rig.run ({ { pad, 0, -1 } }, frames, 512);
        for (int k = 0; k < 600 && rig.engine.voicesInUse() > 0; ++k)
            rig.run ({}, 4096, 4096);
        pad = (pad + 1) % Engine::numPads;  // a pad not hit before (black's moving filter starts closed)
        bool same = true;
        for (int64_t i = 0; i < out.frames(); ++i)
            same = same && out.data[0][(size_t) i] == out.data[1][(size_t) i];
        std::vector<double> l ((size_t) out.frames());
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = out.data[0][i];
        return std::pair { l, same };
    };
    // the references keep the front end's inversion (the engine gives it back): compared with the sign turned
    auto reference = [&] (const std::string& file) {
        Wav w = readWav (refs + file);
        std::vector<double> x = w.ch.empty() ? std::vector<double> {} : w.ch[0];
        for (double& v : x)
            v = -v;
        return x;
    };
    struct Limit
    {
        const char* name;
        Filter filter;
        double full, band;
    };
    // the worst mark re its level (dB), each limit about 3 dB over what the engine gives (2026-10-16). Over the whole
    // band the band limits differ (the references keep the images up to 24 kHz, the engine's window rolls off from
    // about 21 kHz): direct about -30 dB, the filters less as they take the images down; to 20 kHz -75 to -80.
    // moving: the references' 32x oversampled filter against the engine's 4x (worst on the 5 kHz mark, 60 dB down in
    // the closed filter)
    const Limit blackOuts[] = { { "direct", Filter::none, -25.0, -72.0 }, { "out6", Filter::bright, -50.0, -74.0 }, { "out3", Filter::dark, -70.0, -74.0 },
                                { "moving", Filter::moving, -33.0, -33.0 } };
    std::string worstLine;
    for (const auto& lim : blackOuts)
    {
        bool ok = true;
        std::string detail;
        for (int t = 0; t < 4; ++t)
        {
            const auto ref = reference (B + lim.name + "_t" + tuneNames[t] + ".wav");
            const auto marks = manifestNumbers (manifest, B + lim.name + "_t" + tuneNames[t] + ".wav", "mark_starts_48k");
            const auto [got, stereo] = through (Kind::black, lim.filter, tunes[t], (int64_t) ref.size());
            const MarkDiff m = markDiff (ref, got, marks, 5);
            ok = ok && stereo && ! ref.empty() && marks.size() == 18 && m.full <= lim.full && m.band <= lim.band && m.silence < -120.0;
            detail += fmt (" %s %.0f/%.0f (mark %d, silence %.0f dBFS)", tuneNames[t], m.full, m.band, m.bandAt, m.silence);
        }
        check (ok, std::string ("black ") + lim.name + ": through the engine as the reference", "worst mark full/band dB:" + detail);
    }
    {
        // outputs 4 and 5 are not in the engine's menu: the output stage alone, on the reference's own ticks
        bool ok = true;
        std::string detail;
        for (int out = 4; out <= 5; ++out)
            for (int t = 0; t < 4; t += 3)
            {
                const std::string name = B + fmt ("out%d_t%s.wav", out, tuneNames[t]);
                const Wav codesW = readWav (refs + B + "play_codes_t" + tuneNames[t] + ".wav");
                Wav w = readWav (refs + name);
                Output o;
                o.prepare (sr, blackRate, out == 4 ? Output::Shape::out4 : Output::Shape::out5);
                Output::State s;
                s.reset();
                const double g = std::pow (10.0, blackDb[0] / 20.0);
                std::vector<double> l ((size_t) w.frames()), r ((size_t) w.frames());
                o.run (s, [&] (int64_t j, double& a, double& b) {
                    a = b = j < (int64_t) codesW.raw.size() ? codesW.raw[(size_t) j] / 2048.0 * black::level / g : 0.0;
                }, l.data(), r.data(), (int) l.size());
                const MarkDiff m = markDiff (w.ch[0], l, manifestNumbers (manifest, name, "mark_starts_48k"));
                ok = ok && m.full < -55.0 && m.band < -75.0 && m.silence < -120.0;
                detail += fmt (" out%d %s %.0f/%.0f", out, tuneNames[t], m.full, m.band);
            }
        check (ok, "black outputs 4 and 5: the output stage as the reference", "worst mark full/band dB:" + detail);
    }
    {
        // the moving filter hit at every kit mark (moving_retrig): the filter alone on the reference's ticks, each
        // hit on the oversampled frame nearest its tick
        bool ok = true;
        std::string detail;
        for (int t = 0; t < 4; ++t)
        {
            const std::string name = B + "moving_retrig_t" + tuneNames[t] + ".wav";
            const Wav codesW = readWav (refs + B + "play_codes_t" + tuneNames[t] + ".wav");
            Wav w = readWav (refs + name);
            const auto hitsAt = manifestNumbers (manifest, name, "trigger_ticks");
            Moving mv;
            mv.prepare (sr, blackRate);
            Moving::State s;
            s.reset (0.0, 0.0, 0, 0, mv);
            const double g = std::pow (10.0, blackDb[0] / 20.0), fastPerTick = mv.steps().framesPerTick();
            std::vector<double> l ((size_t) w.frames()), r ((size_t) w.frames());
            size_t next = 1;
            for (int64_t f = 0; f < w.frames();)
            {
                // run up to the host frame that holds the next hit, then set it
                int64_t until = w.frames();
                if (next < hitsAt.size())
                {
                    const auto fast = (int64_t) std::ceil (hitsAt[next] * fastPerTick);
                    if (s.hitAt < 0 && fast / mv.factor() <= f + 256)
                    {
                        s.hitAt = fast;
                        ++next;
                    }
                }
                until = std::min (until, f + 256);
                mv.run (s, [&] (int64_t j, double& a, double& b) {
                    a = b = j < (int64_t) codesW.raw.size() ? codesW.raw[(size_t) j] / 2048.0 * black::level / g : 0.0;
                }, l.data() + f, r.data() + f, (int) (until - f));
                f = until;
            }
            const MarkDiff m = markDiff (w.ch[0], l, manifestNumbers (manifest, name, "mark_starts_48k"));
            ok = ok && hitsAt.size() == 18 && m.full < -28.0 && m.silence < -110.0;
            detail += fmt (" %s %.0f (mark %d)", tuneNames[t], m.full, m.fullAt);
        }
        check (ok, "black moving, hit at every mark: the filter as the reference", "worst mark dB:" + detail);
    }
    {
        bool ok = true;
        std::string detail;
        for (int t = 0; t < 4; ++t)
        {
            const std::string name = G + "stereo_t" + tuneNames[t] + ".wav";
            const auto ref = reference (name);
            const auto [got, stereo] = through (Kind::grey, Filter::none, tunes[t], (int64_t) ref.size());
            const MarkDiff m = markDiff (ref, got, manifestNumbers (manifest, name, "mark_starts_48k"), 5);
            ok = ok && stereo && ! ref.empty() && m.full < -56.0 && m.silence < -120.0;
            detail += fmt (" %s %.0f/%.0f (mark %d, silence %.0f dBFS)", tuneNames[t], m.full, m.band, m.fullAt, m.silence);
        }
        check (ok, "grey stereo: through the engine as the reference", "worst mark full/band dB:" + detail);
    }
}

// SHA-256 of a byte string, as hex (the console references' manifest names its renders by it)
std::string sha256 (const uint8_t* data, size_t len)
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    std::vector<uint8_t> m (data, data + len);
    m.push_back (0x80);
    while (m.size() % 64 != 56)
        m.push_back (0);
    for (int i = 7; i >= 0; --i)
        m.push_back ((uint8_t) (((uint64_t) len * 8) >> (8 * i)));
    auto rot = [] (uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    for (size_t at = 0; at < m.size(); at += 64)
    {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t) m[at + 4 * (size_t) i] << 24 | (uint32_t) m[at + 4 * (size_t) i + 1] << 16 | (uint32_t) m[at + 4 * (size_t) i + 2] << 8
                   | (uint32_t) m[at + 4 * (size_t) i + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (rot (w[i - 15], 7) ^ rot (w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7]
                   + (rot (w[i - 2], 17) ^ rot (w[i - 2], 19) ^ (w[i - 2] >> 10));
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i)
        {
            const uint32_t t1 = hh + (rot (e, 6) ^ rot (e, 11) ^ rot (e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rot (a, 2) ^ rot (a, 13) ^ rot (a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::string out;
    for (uint32_t v : h)
        out += fmt ("%08x", v);
    return out;
}

// one purple voice keyed on at tick 0 over a sample's decoded blocks (the last one its end block), at a fixed 4.12 step:
// the chip's output tick by tick (machine::purple, the engine's arithmetic)
std::vector<int> purpleVoice (const std::vector<int16_t>& s, int64_t blocks, int step, int64_t ticks, double gain = 1.0)
{
    std::vector<int> out ((size_t) ticks, 0);
    const int64_t endPos = machine::purple::endPosition (blocks - 1);
    int64_t pos = 0, endTick = -1;
    auto at = [&] (int64_t k) { return k >= 0 && k < (int64_t) s.size() ? (int) s[(size_t) k] : 0; };
    for (int64_t t = machine::purple::keyOnTicks; t < ticks; ++t)
    {
        if (blocks >= 2 && (endTick < 0 || t < endTick))
        {
            const int64_t k = pos >> 12;
            out[(size_t) t] = machine::purple::level (machine::gauss::read ((int) ((pos >> 4) & 0xff), at (k), at (k + 1), at (k + 2), at (k + 3)), gain);
        }
        if (endTick < 0 && pos >= endPos)
            endTick = t + 2;
        pos += step;
    }
    return out;
}

// band-limited x moved earlier by tau frames (x (t + tau)), through one FFT (the signal silent at both ends)
std::vector<double> advance (const std::vector<double>& x, double tau)
{
    size_t len = 1;
    while (len < x.size() + 4096)
        len *= 2;
    std::vector<std::complex<double>> z (len);
    for (size_t i = 0; i < x.size(); ++i)
        z[i] = x[i];
    fft::Plan plan (len);
    plan.forward (z.data());
    for (size_t k = 0; k < len; ++k)
    {
        const double f = k <= len / 2 ? (double) k : (double) k - (double) len;
        z[k] *= std::polar (1.0, 2.0 * std::numbers::pi * f * tau / (double) len);
    }
    plan.inverse (z.data());
    std::vector<double> y (x.size());
    for (size_t i = 0; i < y.size(); ++i)
        y[i] = z[i].real() / (double) len;
    return y;
}

// a render against its reference: the worst 50 ms window of the difference re the window's level, over the whole
// band and to 20 kHz (dB). Only the windows within 40 dB of the reference's loudest one (and over -70 dBFS) count: in
// a fading tail an ideal band limit's ringing (the reference's) against a windowed one says nothing of the model
std::pair<double, double> windowDiff (const std::vector<double>& ref, const std::vector<double>& got, size_t skip = 0)
{
    const size_t n = ref.size();
    std::vector<double> d (n), r = ref;
    for (size_t i = 0; i < n; ++i)
        d[i] = ref[i] - (i < got.size() ? got[i] : 0.0);
    std::vector<double> db = d, rb = r;
    band20k (rb, db, 48000.0);
    double full = -300.0, band = -300.0;
    constexpr size_t w = 2400;
    double loudest = 0.0;
    for (size_t a = skip; a + w <= n; a += w / 2)
    {
        double x = 0.0;
        for (size_t i = a; i < a + w; ++i)
            x += r[i] * r[i];
        loudest = std::max (loudest, x);
    }
    for (size_t a = skip; a + w <= n; a += w / 2)
    {
        double e = 0.0, eb = 0.0, x = 0.0, xb = 0.0;
        for (size_t i = a; i < a + w; ++i)
        {
            e += d[i] * d[i];
            eb += db[i] * db[i];
            x += r[i] * r[i];
            xb += rb[i] * rb[i];
        }
        if (x / (double) w < 1e-7 || x < loudest * 1e-4)
            continue;  // below -70 dBFS, or 40 dB under the loudest window
        full = std::max (full, 10.0 * std::log10 ((e + 1e-40) / x));
        band = std::max (band, 10.0 * std::log10 ((eb + 1e-40) / (xb + 1e-40)));
    }
    return { full, band };
}

// The console references (FLIPPER_CIRCUITS=<folder>: the folder in it that holds kit/ and ref_out/manifest.json with the
// chip's renders, its "dsp_sha256" entries telling it from the others; never in the repository): each
// kit file (16-bit, 32 kHz) BRR-encoded and played on one voice at step 0x1000 (GAIN 0x7f, volumes 127) by the
// reference model. The integers the same: the encoder's blocks (their SHA-256), the chip's output sample for sample.
// The analog outputs (the chip's output held, through the board's lowpass and highpass, what a 48 kHz recorder takes)
// within the band-limit's difference: the references band-limit with an ideal wall at 24 kHz, the engine with a
// 0.25 ms window (the filters themselves are exact)
void purpleReferences (const std::string& folder)
{
    using namespace machine;
    namespace fs = std::filesystem;
    std::error_code ec;
    // the console's folder: the first (by name) under the circuits folder whose ref_out manifest has the chip's
    // output hashes
    std::string console;
    {
        std::vector<std::string> dirs;
        for (const auto& e : fs::directory_iterator (folder, ec))
            if (e.is_directory (ec))
                dirs.push_back (e.path().string());
        std::sort (dirs.begin(), dirs.end());
        for (const auto& d : dirs)
        {
            std::ifstream f (d + "/ref_out/manifest.json");
            const std::string m ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
            if (console.empty() && m.find ("\"dsp_sha256\"") != std::string::npos)
                console = d;
        }
    }
    std::printf ("\n== purple against the console references (%s)\n", console.empty() ? folder.c_str() : console.c_str());
    const std::string refs = console + "/ref_out/";
    std::ifstream mf (refs + "manifest.json");
    const std::string manifest ((std::istreambuf_iterator<char> (mf)), std::istreambuf_iterator<char>());
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator (console + "/kit", ec))
        if (e.path().extension() == ".wav")
            names.push_back (e.path().stem().string());
    std::sort (names.begin(), names.end());
    auto text = [&] (const std::string& section, const std::string& key) {
        const size_t at = manifest.find ("\"" + section + "\": {");
        const size_t k = at == std::string::npos ? at : manifest.find ("\"" + key + "\": \"", at);
        if (k == std::string::npos || k > manifest.find ('}', at))
            return std::string();
        const size_t from = manifest.find (": \"", k) + 3;
        return manifest.substr (from, manifest.find ('"', from) - from);
    };
    if (console.empty() || manifest.empty() || names.empty())
    {
        check (false, "console references: the kit and the manifest", "not found");
        return;
    }
    bool brrOk = true, dspOk = true;
    std::string brrDetail, dspDetail, lowDetail, boardDetail, engineDetail;
    double lowWorst = -300.0, boardWorst = -300.0, boardBand = -300.0, engineWorst = -300.0, engineBand = -300.0;
    for (const auto& name : names)
    {
        const Wav kit = readWav (console + "/kit/" + name + ".wav");
        const std::vector<double> blocksWant = manifestNumbers (manifest, "", "brr_blocks", name);
        const std::vector<double> samplesWant = manifestNumbers (manifest, "", "dsp_samples", name);
        if (kit.raw.empty() || blocksWant.size() != 1 || samplesWant.size() != 1)
        {
            check (false, "console references: " + name, "kit file or manifest entry not found");
            return;
        }
        std::vector<int16_t> x (kit.raw.begin(), kit.raw.end());
        const auto blocks = brr::encode (x.data(), (int64_t) x.size());
        const auto bytes = brr::bytes (blocks);
        const bool sameBrr = (double) blocks.size() == blocksWant[0] && sha256 (bytes.data(), bytes.size()) == text (name, "brr_sha256");
        brrOk = brrOk && sameBrr;
        brrDetail += fmt (" %s %zu blocks %s;", name.c_str(), blocks.size(), sameBrr ? "same" : "DIFFERENT");
        // the voice: key-on at the reference's third sample (its key-on reaches voice 0 two samples after the write,
        // and voice 0 is heard a sample after it is computed)
        std::vector<int16_t> dec (blocks.size() * brr::blockSamples);
        int s1 = 0, s2 = 0;
        brr::decode (blocks, dec.data(), (int64_t) dec.size(), s1, s2);
        const auto n = (int64_t) samplesWant[0];
        constexpr int64_t lead = 3;
        const auto voice = purpleVoice (dec, (int64_t) blocks.size(), 0x1000, n - lead);
        std::vector<int16_t> mine ((size_t) n, 0), stereo ((size_t) n * 2, 0);
        for (int64_t i = lead; i < n; ++i)
            mine[(size_t) i] = (int16_t) voice[(size_t) (i - lead)];
        for (int64_t i = 0; i < n; ++i)
            stereo[2 * (size_t) i] = stereo[2 * (size_t) i + 1] = mine[(size_t) i];
        const Wav dsp = readWav (refs + name + "_dsp32k_L.wav");
        size_t same = 0;
        for (size_t i = 0; i < dsp.raw.size() && i < mine.size(); ++i)
            same += dsp.raw[i] == mine[i] ? 1 : 0;
        const bool sameDsp = same == mine.size() && dsp.raw.size() == mine.size()
                             && sha256 ((const uint8_t*) stereo.data(), stereo.size() * 2) == text (name, "dsp_sha256");
        dspOk = dspOk && sameDsp;
        dspDetail += fmt (" %s %zu/%lld", name.c_str(), same, (long long) n);

        // the analog: the reference's chip output held at 32 040 Hz into the host's band, without the board (noboard)
        // and through it (board: the lowpass per voice, the highpass after)
        const Wav refBoard = readWav (refs + name + "_board48k.wav"), refPlain = readWav (refs + name + "_noboard48k.wav");
        const size_t frames = (size_t) refBoard.frames();
        auto held = [&] (Output::Shape shape) {
            Output o;
            o.prepare (48000.0, purpleRate, shape);
            Output::State st;
            st.reset();
            std::vector<double> l (frames), r (frames);
            o.run (st, [&] (int64_t j, double& a, double& b) { a = b = j < n ? (double) mine[(size_t) j] / 32768.0 : 0.0; }, l.data(), r.data(), (int) frames);
            return l;
        };
        const auto plain = held (Output::Shape::none);
        auto lowpassed = held (Output::Shape::purple);
        {
            Board board;
            board.prepare (48000.0);
            std::vector<float> l (frames), r (frames);
            board.process (l.data(), r.data(), 960, true);  // switched on (its 5 ms fade in) before the sound comes
            for (size_t i = 0; i < frames; ++i)
                l[i] = r[i] = (float) lowpassed[i];
            board.process (l.data(), r.data(), (int) frames, true);
            for (size_t i = 0; i < frames; ++i)
                lowpassed[i] = l[i];
        }
        const auto [pf, pb] = windowDiff (refPlain.ch[0], plain);
        const auto [bf, bb] = windowDiff (refBoard.ch[0], lowpassed);
        lowWorst = std::max (lowWorst, pb);
        boardWorst = std::max (boardWorst, bf);
        boardBand = std::max (boardBand, bb);
        lowDetail += fmt (" %s %.0f/%.0f", name.c_str(), pf, pb);
        boardDetail += fmt (" %s %.0f/%.0f", name.c_str(), bf, bb);

        // through the engine: the kit as a sample kept at the chip's rate (clear: the copy is the kit itself), a
        // one-shot at tune 0. The engine keys on at its first frame, the reference three samples later
        Audio src (2, (int64_t) x.size(), purpleRate);
        for (size_t i = 0; i < x.size(); ++i)
            src.data[0][i] = src.data[1][i] = (float) x[i] / 32768.0f;
        Rig rig (src, 48000.0);
        SampleInfo info;
        info.mode = Mode::classic;
        info.loop = false;
        info.poly = false;
        info.machine.kind = Kind::purple;
        info.machine.clarity = Clarity::clear;
        rig.engine.setSampleInfo (info);
        rig.engine.setRegion (0, 0, (int64_t) x.size());
        PadParams p;
        p.attack = 0.0;
        p.release = 0.0;
        rig.engine.setPadParams (0, p);
        rig.engine.setDeclick (false);  // the chip's own end, no fade of the engine's before it
        rig.settle();
        const Audio out = rig.run ({ { 0, 0, -1 } }, (int64_t) frames, 512);
        std::vector<double> got (frames);
        for (size_t i = 0; i < frames; ++i)
            got[i] = out.data[0][i];
        const auto shifted = advance (refBoard.ch[0], (double) lead * 48000.0 / purpleRate);
        const auto [ef, eb] = windowDiff (shifted, got);
        engineWorst = std::max (engineWorst, ef);
        engineBand = std::max (engineBand, eb);
        engineDetail += fmt (" %s %.0f/%.0f", name.c_str(), ef, eb);
    }
    check (brrOk, "purple BRR encoder: every kit file's blocks as the reference (SHA-256)", brrDetail);
    check (dspOk, "purple voice: the chip's output sample for sample as the reference (and its SHA-256)", "same/samples:" + dspDetail);
    // the limits (2026-10-17, set on a test kit of a kick, a snare, a hat, a clipped bass and a chord rendered by the
    // reference: to 20 kHz -69 dB at worst without the board, -74 with it and through the engine; the whole band
    // -36 at worst, the images between 20 and 24 kHz that the two band limits treat differently) about 4 to 6 dB over
    check (lowWorst < -65.0, "purple DAC: the held steps in the host's band as the reference (no board)", "worst 50 ms full/20 kHz dB:" + lowDetail);
    check (boardWorst < -30.0 && boardBand < -68.0, "purple board: lowpass and highpass as the reference", "worst 50 ms full/20 kHz dB:" + boardDetail);
    check (engineWorst < -30.0 && engineBand < -68.0, "purple through the engine (clear, tune 0) as the reference", "worst 50 ms full/20 kHz dB:" + engineDetail);
}

void machineChecks()
{
    std::printf ("\n== machines: black\n");
    const double sr = 48000.0, fs = machine::blackRate;
    SampleInfo black;
    black.mode = Mode::classic;
    black.loop = false;
    black.machine.kind = machine::Kind::black;
    SampleInfo clean = black;
    clean.machine.kind = machine::Kind::clean;

    // one note of the whole sample on pad 0, after the copy is made (hiss off: what the steps leave)
    auto note = [&] (const Audio& src, const SampleInfo& info, const PadParams& p, int64_t frames, bool hiss = true) {
        Rig rig (src, sr);
        rig.engine.setHiss (hiss);
        rig.engine.setSampleInfo (info);
        rig.engine.setRegion (0, 0, src.frames());
        rig.engine.setPadParams (0, p);
        rig.settle();
        return rig.run ({ { 0, 0, -1 } }, frames, 512);
    };
    const int64_t from = 8192;

    {
        // pitched up a fifth, black reads the sample under the read position (drop-sample): the held steps at the
        // sample's rate, sped up, fold back around the machine's rate. The strongest lines land where they predict
        // ((fs - f) r and (fs + f) r folded at fs), about 30 dB under the tone; clean (sinc) leaves none. r is the
        // machine's step N / 128 (+7: 192, exactly 1.5)
        const Audio src = sine (sr, 3.0, 1000.0, 0.5);
        PadParams up;
        up.tune = 7;
        const double r = machine::black::step (7) / 128.0, tone = 1000.0 * r;
        const double a1 = folded ((fs - 1000.0) * r, fs), a2 = folded ((fs + 1000.0) * r, fs);
        const Lines b = lines (note (src, black, up, from + 65536), from, tone);
        const Lines c = lines (note (src, clean, up, from + 65536), from, tone);
        const bool where = std::abs (b.spurHz - a1) < 3.0 || std::abs (b.spurHz - a2) < 3.0;
        check (where && b.spurDb() > -40.0 && b.spurDb() < -24.0 && c.spurDb() < -70.0,
               "black +7: drop-sample lines where predicted, clean none",
               fmt ("black %.1f dB at %.1f Hz (predicted %.1f / %.1f), clean %.1f dB", b.spurDb(), b.spurHz, a1, a2, c.spurDb()));
    }
    {
        // the DAC holds each sample with no smoothing after it: a 10 kHz tone has its image at fs - 10 kHz,
        // about 4 dB under it (the held step's sinc); clean has none
        const Audio src = sine (sr, 2.0, 10000.0, 0.5);
        const Lines b = lines (note (src, black, PadParams(), from + 65536), from, 10000.0);
        const Lines c = lines (note (src, clean, PadParams(), from + 65536), from, 10000.0);
        check (std::abs (b.spurHz - (fs - 10000.0)) < 3.0 && b.spurDb() > -8.0 && b.spurDb() < -2.0 && c.spurDb() < -70.0,
               "black: the DAC's image at 26.04 kHz - f stays",
               fmt ("black %.1f dB at %.1f Hz, clean %.1f dB", b.spurDb(), b.spurHz, c.spurDb()));
    }
    {
        // 12 bits at the record level: a quiet tone (-40 dBFS) goes into the converter at the automatic level (its
        // peak at -0.5 dBFS), so it is about 70 dB over the steps and as loud as clean. The drive (세기) at -24 dB puts
        // it 24 dB lower into the converter (the steps 24 dB coarser) at the same loudness; +24 dB clips it hard, a
        // square's 2.6 dB louder than the sine. Hiss off (it would cover the steps)
        const Audio src = sine (sr, 2.0, 1000.0, 0.01);
        auto at = [&] (double drive) {
            SampleInfo s = black;
            s.machine.drive = drive;
            return lines (note (src, s, PadParams(), from + 65536, false), from, 1000.0);
        };
        const Lines d0 = at (0.0), dn = at (-24.0), dp = at (24.0);
        const Lines c = lines (note (src, clean, PadParams(), from + 65536, false), from, 1000.0);
        check (d0.snrDb() > 60.0 && dn.snrDb() < d0.snrDb() - 18.0 && dn.snrDb() > d0.snrDb() - 30.0 && std::abs (d0.toneDb() - c.toneDb()) < 0.5
                   && c.snrDb() > 80.0,
               "black: 12-bit steps at the record level, coarser with the drive down",
               fmt ("over the steps: %.1f dB (drive -24: %.1f), clean %.1f; %+.2f dB against clean", d0.snrDb(), dn.snrDb(), c.snrDb(),
                    d0.toneDb() - c.toneDb()));
        const double up = dp.toneDb() - d0.toneDb(), down = dn.toneDb() - d0.toneDb();
        check (up > 2.0 && up < 3.2 && std::abs (down) < 0.3, "black drive: +24 dB clips hard (a square), -24 dB as loud",
               fmt ("%+.2f dB, %+.2f dB", up, down));
    }
    {
        // a loud tone driven 24 dB into the converter sticks at its ends (near a square: the 3rd harmonic about
        // -9.5 dB); at 0 dB it stays clean
        const Audio src = sine (sr, 2.0, 1000.0, 0.5);
        SampleInfo hot = black;
        hot.machine.drive = 24.0;
        const Lines h = lines (note (src, hot, PadParams(), from + 65536), from, 1000.0);
        const Lines n = lines (note (src, black, PadParams(), from + 65536), from, 1000.0);
        check (h.at (3000.0) > -11.0 && h.at (3000.0) < -8.0 && n.at (3000.0) < -40.0, "black drive +24 dB clips hard (3rd harmonic)",
               fmt ("%.1f dB, at 0 dB %.1f dB", h.at (3000.0), n.at (3000.0)));
    }
    {
        // the output filter: dark under bright under none (energy of the steps between samples), and the moving
        // filter opens on the hit and closes over the note
        Audio noise (2, (int64_t) (sr * 2.0), sr);
        std::mt19937 rng (5);
        std::normal_distribution<float> g (0.0f, 0.2f);
        for (auto& ch : noise.data)
            for (auto& v : ch)
                v = g (rng);
        auto bright = [] (const Audio& a, int64_t f0, int64_t f1) {
            double e = 0.0, d = 0.0;
            for (int64_t i = f0 + 1; i < f1; ++i)
            {
                const double x = a.data[0][(size_t) i], dx = x - a.data[0][(size_t) i - 1];
                e += x * x;
                d += dx * dx;
            }
            return d / std::max (e, 1e-30);
        };
        double v[4] {};
        Audio moving;
        for (int f = 0; f < 4; ++f)
        {
            SampleInfo s = black;
            s.machine.filter = (machine::Filter) f;
            const Audio out = note (noise, s, PadParams(), 40000);
            v[f] = bright (out, 2000, 12000);
            if (s.machine.filter == machine::Filter::moving)
                moving = out;
        }
        const double early = bright (moving, 0, 1200), late = bright (moving, 24000, 36000);
        check (v[2] < v[1] && v[1] < v[0] && late < 0.25 * early, "black filters: dark < bright < none, moving closes",
               fmt ("none %.3f bright %.3f dark %.3f, moving %.3f -> %.3f", v[0], v[1], v[2], early, late));
    }

    // a phrase of notes on black: poly, pitched, reversed, a loop let go, the moving filter, the drive
    const Audio loop = testLoop (sr, 4.0);
    SampleInfo phrase = black;
    phrase.loop = true;
    phrase.poly = true;
    phrase.machine.filter = machine::Filter::moving;
    phrase.machine.drive = 6.0;
    auto setUp = [&] (Rig& rig) {
        rig.engine.setSampleInfo (phrase);
        for (int k = 0; k < 6; ++k)
        {
            PadParams p;
            p.tune = std::array<double, 6> { 0, 7, -5, 12, -12, 24 }[(size_t) k];
            p.reverse = k == 2;
            p.play = k == 4 ? Play::loop : k == 3 ? Play::hold : Play::oneShot;
            p.release = 0.05;
            rig.engine.setRegion (k, 2000 + k * 20000, 22000 + k * 20000);
            rig.engine.setPadParams (k, p);
        }
    };
    std::vector<Rig::Note> notes;
    for (int k = 0; k < 6; ++k)
        notes.push_back ({ k, 1000 + k * 3001, k == 3 || k == 4 ? 30000 : -1, 1.0f - 0.1f * (float) k });
    const int64_t len = 60000;
    auto phraseAt = [&] (int block, bool offline = false) {
        Rig rig (loop, sr);
        setUp (rig);
        if (offline)
        {
            rig.engine.setNonRealtime (true);  // a bounce: no settle, the first note waits for the copy
            rig.run ({}, 3072, 512);           // (as many frames as settle plays: the hiss counts frames)
        }
        else
            rig.settle();
        return rig.run (notes, len, block, 0.0, (unsigned) block + 3);
    };
    const Audio ref = phraseAt (512);
    {
        double worst = 0.0;
        for (int block : { 1, 64, 333, 0 })
            worst = std::max (worst, compare (ref, phraseAt (block)).maxAbs);
        check (worst < 1e-6 && peakFrom (ref, 1000) > 0.05, "black: the same at any block size", fmt ("max diff %.2e", worst));
        check (peakFrom (ref, 0, 1000) == 0.0 && peakFrom (ref, 1000, 1002) > 0.0, "black: silent before the hit, sounds on it",
               fmt ("before %.2e, first frames %.2e", peakFrom (ref, 0, 1000), peakFrom (ref, 1000, 1002)));
        const auto d = compare (ref, phraseAt (0, true));
        check (d.maxAbs < 1e-6, "black: a bounce sounds as played (it waits for the copy)", describe (d));
    }
    {
        // the engine switched under sounding notes at 20000 (to clean), 30000 (to black) and 40000 (to clean):
        // each a 5 ms crossfade, no step bigger than black or clean alone make there, or than the switched sound makes
        // once its crossfade is over (black's pitch is on its own grid: +7 is 1.5, -5 is 0.75, so after a
        // while its voices are elsewhere in the loop than clean's, and its sound there is its own)
        auto maxStep = [] (const Audio& a, int64_t f0, int64_t f1) {
            double m = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int64_t i = std::max<int64_t> (1, f0); i < f1; ++i)
                    m = std::max (m, (double) std::abs (a.data[(size_t) ch][(size_t) i] - a.data[(size_t) ch][(size_t) i - 1]));
            return m;
        };
        auto timeline = [&] (std::array<machine::Kind, 4> kinds) {
            Rig rig (loop, sr);
            setUp (rig);
            Audio out (2, 0, sr);
            for (int k = 0; k < 4; ++k)
            {
                SampleInfo s = phrase;
                s.machine.kind = kinds[(size_t) k];
                rig.engine.setSampleInfo (s);
                if (k == 0)
                    rig.settle();
                const int64_t at = k == 0 ? 0 : 10000 + 10000 * k, n = k == 0 ? 20000 : 10000;
                std::vector<Rig::Note> part;
                for (auto nt : notes)
                    part.push_back ({ nt.pad, nt.on - at, nt.off >= 0 ? nt.off - at : -1, nt.velocity });
                const Audio b = rig.run (part, n, 512);
                for (size_t c = 0; c < 2; ++c)
                    out.data[c].insert (out.data[c].end(), b.data[c].begin(), b.data[c].end());
            }
            return out;
        };
        using K = machine::Kind;
        const Audio switched = timeline ({ K::black, K::clean, K::black, K::clean });
        const Audio allBlack = timeline ({ K::black, K::black, K::black, K::black });
        const Audio allClean = timeline ({ K::clean, K::clean, K::clean, K::clean });
        double worst = 0.0;
        std::string at;
        for (int64_t w : { 20000, 30000, 40000 })
        {
            const double got = maxStep (switched, w - 10, w + 600);
            const double alone = std::max ({ maxStep (allBlack, w - 10, w + 600), maxStep (allClean, w - 10, w + 600),
                                             maxStep (switched, w + 240, w + 2400) });
            worst = std::max (worst, got / std::max (alone, 1e-9));
            at += fmt (" %.3f/%.3f", got, alone);
        }
        check (worst < 1.5 && peakFrom (switched, 20000, 32000) > 0.05, "black <-> clean under sounding notes: crossfaded",
               "largest step / alone:" + at);
        if (std::getenv ("FLIPPER_DEBUG_SWITCH") != nullptr)
            for (int64_t i = 29990; i < 30600; ++i)
                std::printf ("DBG %lld %.5f %.5f %.5f | %.5f %.5f %.5f\n", (long long) i, switched.data[0][(size_t) i], allBlack.data[0][(size_t) i],
                             allClean.data[0][(size_t) i], switched.data[1][(size_t) i], allBlack.data[1][(size_t) i], allClean.data[1][(size_t) i]);
        Rig rig (loop, sr);
        setUp (rig);
        rig.settle();
        rig.run (notes, 40000, 512);

        // afterwards clean plays as a fresh clean engine (the copy and the output stage gone from the sound)
        SampleInfo s = phrase;
        s.machine.kind = machine::Kind::clean;
        rig.engine.setSampleInfo (s);
        rig.run ({}, 12000, 512);  // everything rings out
        const Audio after = rig.run ({ notes[1] }, 20000, 512);
        Rig fresh (loop, sr);
        setUp (fresh);
        fresh.engine.setSampleInfo (s);
        fresh.settle();
        const Audio want = fresh.run ({ notes[1] }, 20000, 512);
        const auto d = compare (want, after);
        check (d.maxAbs < 1e-6, "clean after black plays as clean", describe (d));
    }
    {
        // no allocation on the audio thread: notes, the filter, drive and engine changing under them
        Rig rig (loop, sr);
        setUp (rig);
        rig.settle();
        allocs = 0;
        rig.run (notes, 40000, 512, 0.0, 1, true);
        for (int k = 0; k < 12; ++k)
        {
            SampleInfo s = phrase;
            s.machine.filter = (machine::Filter) (k % 4);
            s.machine.drive = (double) (k % 5) * 12.0 - 24.0;
            s.machine.kind = k % 6 == 5 ? machine::Kind::clean : machine::Kind::black;
            rig.engine.setSampleInfo (s);
            rig.run ({ { k % 6, 10, 3000, 1.0f, 60 + k } }, 4096, 512, 0.0, 1, true);
        }
        check (allocs.load() == 0, "black: no allocation on the audio thread", std::to_string (allocs.load()) + " allocations");
    }

    // --- stretch mode: the stretcher makes the time (speed / p, no transpose), the machine the pitch: it reads that
    // bake at p the way it reads its copy (레네 2026-10-15, decision 2)
    std::printf ("\n== machines: black in stretch mode\n");
    SampleInfo sBlack = black;
    sBlack.mode = Mode::stretch;
    sBlack.sync = false;
    sBlack.speed = 0.75;
    SampleInfo sClean = sBlack;
    sClean.machine.kind = machine::Kind::clean;
    auto lastLoud = [] (const Audio& a) {
        for (int64_t i = a.frames() - 1; i >= 0; --i)
            if (std::abs (a.data[0][(size_t) i]) > 1e-3f || std::abs (a.data[1][(size_t) i]) > 1e-3f)
                return i;
        return (int64_t) -1;
    };
    {
        // +7 at 0.75 speed: the tone at 1000 Hz * p with black's drop-sample lines where the repitch test has them,
        // and the length of the stretch (n / 0.75), not of the pitch (n / p)
        const Audio src = sine (sr, 3.0, 1000.0, 0.5);
        PadParams up;
        up.tune = 7;
        const double r = machine::black::step (7) / 128.0, tone = 1000.0 * r;
        const double a1 = folded ((fs - 1000.0) * r, fs), a2 = folded ((fs + 1000.0) * r, fs);
        const Audio bOut = note (src, sBlack, up, (int64_t) (sr * 4.3));
        const Audio cOut = note (src, sClean, up, (int64_t) (sr * 4.3));
        const Lines b = lines (bOut, from, tone), c = lines (cOut, from, tone);
        const bool where = std::abs (b.spurHz - a1) < 3.0 || std::abs (b.spurHz - a2) < 3.0;
        // (the clean stretcher has its own sidebands near the tone, none where the machine's lines are)
        const double cAt = std::max (c.at (a1), c.at (a2));
        check (where && b.spurDb() > -40.0 && b.spurDb() < -24.0 && cAt < -60.0 && b.toneDb() > c.toneDb() - 3.0,
               "black stretch +7: the machine makes the pitch (drop-sample lines), clean none",
               fmt ("black %.1f dB at %.1f Hz (predicted %.1f / %.1f), clean there %.1f dB", b.spurDb(), b.spurHz, a1, a2, cAt));
        const double want = (double) src.frames() / 0.75;
        const auto lb = lastLoud (bOut), lc = lastLoud (cOut);
        check (std::abs ((double) lb - want) < 0.005 * sr && std::abs ((double) lc - want) < 0.005 * sr,
               "black stretch: as long as the stretch says (n / speed)",
               fmt ("black %lld, clean %lld, want %.0f frames", (long long) lb, (long long) lc, want));
    }
    {
        // a new key and the note at once: the machine's bridge plays it at the key's pitch from the hit (no stretcher
        // to wait for), the time running on at the stretch's speed; the bake takes over where that time is
        // 1000 Hz for 12000 frames, then 500 Hz: the bridge (the key's speed) reaches the second tone at frame 8010,
        // the stretched time (0.75) at 16000
        Audio src = sine (sr, 2.0, 1000.0, 0.5);
        const Audio low = sine (sr, 2.0, 500.0, 0.5);
        for (size_t c = 0; c < 2; ++c)
            std::copy (low.data[c].begin() + 12000, low.data[c].end(), src.data[c].begin() + 12000);
        Rig rig (src, sr);
        rig.engine.setSampleInfo (sBlack);
        rig.engine.setRegion (0, 0, src.frames());
        rig.engine.setPadParams (0, PadParams());
        rig.settle();
        PadParams up;
        up.tune = 7;
        rig.engine.setPadParams (0, up);
        const Audio head = rig.run ({ { 0, 0, -1 } }, 16384, 512);
        rig.engine.waitUntilBaked (60.0);
        const Audio tail = rig.run ({}, 130000, 512);
        const double r = machine::black::step (7) / 128.0;
        // the head: the first tone at its pitch, then the second (the bridge read at the key's speed); after the
        // bake took over, the second tone again where the stretched time reaches it
        const Lines h1 = lines (head, 0, 1000.0 * r, 4096), h2 = lines (head, 10000, 500.0 * r, 4096);
        const Lines t = lines (tail, 40000, 500.0 * r, 65536);
        const double a1 = folded ((fs - 500.0) * r, fs), a2 = folded ((fs + 500.0) * r, fs);
        const bool line = std::abs (t.spurHz - a1) < 3.0 || std::abs (t.spurHz - a2) < 3.0;
        check (peakFrom (head, 0, 64) > 0.0 && h1.snrDb() > 20.0 && h2.snrDb() > 20.0 && line && t.spurDb() < -24.0,
               "black stretch, a new key: the bridge plays the machine's pitch at once, then the bake",
               fmt ("bridge %.1f / %.1f dB over the rest, bake's line %.1f dB at %.1f Hz", h1.snrDb(), h2.snrDb(), t.spurDb(), t.spurHz));
        Audio all = head;
        for (size_t c = 0; c < 2; ++c)
            all.data[c].insert (all.data[c].end(), tail.data[c].begin(), tail.data[c].end());
        const double want = (double) src.frames() / 0.75;
        check (std::abs ((double) lastLoud (all) - want) < 0.005 * sr, "black stretch: the bridge keeps the stretched time",
               fmt ("ends at %lld, want %.0f", (long long) lastLoud (all), want));
    }

    // a phrase in stretch mode: pad 0 plays its part of the range's bake, the others their own (tuned, reversed, a
    // loop let go, held), at 0.8 speed
    SampleInfo sPhrase = phrase;
    sPhrase.mode = Mode::stretch;
    sPhrase.sync = false;
    sPhrase.speed = 0.8;
    auto setUpS = [&] (Rig& rig, const SampleInfo& info) {
        setUp (rig);
        rig.engine.setSampleInfo (info);
        rig.engine.setRange (0, loop.frames());
    };
    auto stretchPhrase = [&] (int block, bool offline = false) {
        Rig rig (loop, sr);
        setUpS (rig, sPhrase);
        if (offline)
        {
            rig.engine.setNonRealtime (true);
            rig.run ({}, 3072, 512);
        }
        else
            rig.settle();
        return rig.run (notes, len, block, 0.0, (unsigned) block + 3);
    };
    const Audio sRef = stretchPhrase (512);
    {
        double worst = 0.0;
        for (int block : { 1, 333, 0 })
            worst = std::max (worst, compare (sRef, stretchPhrase (block)).maxAbs);
        check (worst < 1e-6 && peakFrom (sRef, 1000) > 0.05, "black stretch: the same at any block size", fmt ("max diff %.2e", worst));
        const auto d = compare (sRef, stretchPhrase (0, true));
        check (d.maxAbs < 1e-6, "black stretch: a bounce sounds as played (it waits for the bakes)", describe (d));
    }
    {
        // clean -> black -> clean under sounding notes (their bakes not made yet: the bridge, then the bakes), and
        // once black's bakes are made, black plays as a fresh black does
        auto maxStep = [] (const Audio& a, int64_t f0, int64_t f1) {
            double m = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int64_t i = std::max<int64_t> (1, f0); i < f1; ++i)
                    m = std::max (m, (double) std::abs (a.data[(size_t) ch][(size_t) i] - a.data[(size_t) ch][(size_t) i - 1]));
            return m;
        };
        auto timeline = [&] (std::array<machine::Kind, 3> kinds) {
            Rig rig (loop, sr);
            Audio out (2, 0, sr);
            for (int k = 0; k < 3; ++k)
            {
                SampleInfo s = sPhrase;
                s.machine.kind = kinds[(size_t) k];
                if (k == 0)
                {
                    setUpS (rig, s);
                    rig.settle();
                }
                rig.engine.setSampleInfo (s);
                const int64_t at = k == 0 ? 0 : 10000 + 10000 * k, n = k == 0 ? 20000 : 10000;
                std::vector<Rig::Note> part;
                for (auto nt : notes)
                    part.push_back ({ nt.pad, nt.on - at, nt.off >= 0 ? nt.off - at : -1, nt.velocity });
                const Audio b = rig.run (part, n, 512);
                for (size_t c = 0; c < 2; ++c)
                    out.data[c].insert (out.data[c].end(), b.data[c].begin(), b.data[c].end());
            }
            return out;
        };
        using K = machine::Kind;
        const Audio switched = timeline ({ K::clean, K::black, K::clean });
        const Audio allBlack = timeline ({ K::black, K::black, K::black });
        const Audio allClean = timeline ({ K::clean, K::clean, K::clean });
        double worst = 0.0;
        std::string at;
        for (int64_t w : { 20000, 30000 })
        {
            const double got = maxStep (switched, w - 10, w + 600);
            // (0.6.4: the machine's copy is made ahead, so the switch to black happens here, to its bridge, whose
            // drop-sample read at the key's pitch steps more than its bake: the seam against what comes after it too)
            const double alone = std::max ({ maxStep (allBlack, w - 10, w + 600), maxStep (allClean, w - 10, w + 600),
                                             maxStep (switched, w + 600, w + 3000) });
            worst = std::max (worst, got / std::max (alone, 1e-9));
            at += fmt (" %.3f/%.3f", got, alone);
        }
        check (worst < 1.5 && peakFrom (switched, 20000, 32000) > 0.05, "black stretch <-> clean under sounding notes: crossfaded",
               "largest step / alone:" + at);

        Rig rig (loop, sr);
        setUpS (rig, sPhrase);
        SampleInfo c = sPhrase;
        c.machine.kind = K::clean;
        rig.engine.setSampleInfo (c);
        rig.settle();
        rig.run ({ notes[1] }, 20000, 512);
        rig.engine.setSampleInfo (sPhrase);
        rig.settle();
        rig.run ({}, 12000, 512);
        const Audio after = rig.run ({ notes[1], notes[3] }, 30000, 512);
        Rig fresh (loop, sr);
        setUpS (fresh, sPhrase);
        fresh.settle();
        const Audio want = fresh.run ({ notes[1], notes[3] }, 30000, 512);
        const auto d = compare (want, after);
        check (d.maxAbs < 1e-3 && peakFrom (after, 1000) > 0.05, "black picked after clean: its bakes come, it plays as a fresh black",
               describe (d) + " (the hiss counts frames)");
    }
    {
        // no allocation on the audio thread in stretch mode: notes, a new key (the bridge), drive and the engine
        // changing under them
        Rig rig (loop, sr);
        setUpS (rig, sPhrase);
        rig.settle();
        allocs = 0;
        rig.run (notes, 40000, 512, 0.0, 1, true);
        for (int k = 0; k < 12; ++k)
        {
            SampleInfo s = sPhrase;
            s.machine.drive = (double) (k % 5) * 12.0 - 24.0;
            s.machine.kind = k % 6 == 5 ? machine::Kind::clean : machine::Kind::black;
            s.key = (double) (k % 3);
            rig.engine.setSampleInfo (s);
            rig.run ({ { k % 6, 10, 3000, 1.0f, 60 + k } }, 4096, 512, 0.0, 1, true);
        }
        check (allocs.load() == 0, "black stretch: no allocation on the audio thread", std::to_string (allocs.load()) + " allocations");
    }
}

// --- grey's storage, purple's BRR and gaussian read, piece by piece ------------------------------------------------

// signal over error (dB) of b against a
double snrOf (const std::vector<float>& a, const std::vector<float>& b)
{
    double e = 0.0, d = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
    {
        e += (double) a[i] * a[i];
        d += ((double) a[i] - b[i]) * ((double) a[i] - b[i]);
    }
    return d > 0.0 ? 10.0 * std::log10 (e / d) : 300.0;
}

void machinePartChecks()
{
    std::printf ("\n== machines: grey's storage, purple's BRR and gaussian read\n");
    {
        // grey's 12 bits (sign, segment, mantissa): symmetric, steps of 1/32768 near 0 (16 times finer than black's
        // 12 bits linear) and 64/32768 at full scale
        bool symmetric = true;
        int nearZero = 1 << 20, nearTop = 0, last = machine::grey::decode (machine::grey::encode (-32767));
        for (int x = -32766; x <= 32767; ++x)
        {
            const int q = machine::grey::decode (machine::grey::encode (x));
            symmetric = symmetric && machine::grey::decode (machine::grey::encode (-x)) == -q;
            if (q != last)
            {
                if (std::abs (q) < 160)
                    nearZero = std::min (nearZero, q - last);
                if (std::abs (q) > 20000)
                    nearTop = std::max (nearTop, q - last);
            }
            last = q;
        }
        check (symmetric && nearZero == 1 && nearTop == 64, "grey's 12 bits: symmetric, finer near 0, coarser at the top",
               fmt ("step near 0 %d/32768, at the top %d/32768 (black: 16)%s", nearZero, nearTop, symmetric ? "" : ", not symmetric"));
    }
    {
        // the decoder's arithmetic: the shift, the filters' shifts (15/16 s1: 2000 -> 937), a sum past 16 bits clamps
        // and then wraps to 15 (61/32 s1 - 15/16 s2 from 16000, -16000: 45500 -> 32767 -> -1), a shift past 12 keeps
        // only the sign
        using machine::brr::decodeOne;
        const bool ok = decodeOne (7, 12, 0, 0, 0) == 2 * 14336 && decodeOne (-8, 12, 0, 0, 0) == -32768 && decodeOne (-1, 0, 0, 0, 0) == -2
                        && decodeOne (0, 4, 1, 2000, 0) == 2 * 937 && decodeOne (0, 0, 2, 32000, -32000) == -2
                        && decodeOne (5, 13, 0, 0, 0) == 0 && decodeOne (-5, 15, 0, 0, 0) == -4096;
        check (ok, "purple BRR: the decoder's arithmetic (filters, clamp, 15-bit wrap)",
               fmt ("%d %d %d %d %d", decodeOne (7, 12, 0, 0, 0), decodeOne (0, 4, 1, 2000, 0), decodeOne (0, 0, 2, 32000, -32000),
                    decodeOne (5, 13, 0, 0, 0), decodeOne (-5, 15, 0, 0, 0)));
    }
    {
        // a known signal: 64 blocks decoded from chosen filters, shifts and nibbles (each block with a nibble past
        // -4..3, so no smaller shift can make it; the first plain, as the chip's history is empty at key-on and the
        // encoder keeps it so). The encoder finds every block's filter and shift and every nibble, and flags the last
        std::mt19937 rng (21);
        std::vector<machine::brr::Block> made;
        std::vector<float> x;
        int s1 = 0, s2 = 0;
        while (made.size() < 64)
        {
            machine::brr::Block b;
            b.header = (uint8_t) ((3 + (int) (rng() % 9)) << 4 | (made.empty() ? 0 : (int) (rng() % 4) << 2));
            int a1 = s1, a2 = s2;
            bool wide = false, fits = true;
            std::vector<float> part;
            for (int j = 0; j < machine::brr::blockSamples; ++j)
            {
                b.nibble[j] = (int8_t) ((int) (rng() % 16) - 8);
                wide = wide || b.nibble[j] < -4 || b.nibble[j] > 3;
                const int v = machine::brr::decodeOne (b.nibble[j], b.shift(), b.filter(), a1, a2);
                fits = fits && std::abs (v >> 1) < 12000;
                a2 = a1;
                a1 = v;
                part.push_back ((float) (v >> 1) / 16384.0f);
            }
            if (! wide || ! fits)
                continue;
            made.push_back (b);
            x.insert (x.end(), part.begin(), part.end());
            s1 = a1;
            s2 = a2;
        }
        const auto got = machine::brr::encode (x.data(), (int64_t) x.size());
        int same = 0, nibbles = 0;
        for (size_t k = 0; k < got.size() && k < made.size(); ++k)
        {
            same += (got[k].header & ~3) == made[k].header ? 1 : 0;
            for (int j = 0; j < machine::brr::blockSamples; ++j)
                nibbles += got[k].nibble[j] == made[k].nibble[j] ? 1 : 0;
        }
        std::vector<float> back (x.size());
        int d1 = 0, d2 = 0;
        machine::brr::decode (got, back.data(), (int64_t) back.size(), d1, d2);
        double worst = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            worst = std::max (worst, (double) std::abs (x[i] - back[i]));
        check (same == 64 && nibbles == 64 * 16 && worst == 0.0 && got.size() == 64 && (got.back().header & 3) == 1,
               "purple BRR: the encoder finds a known signal's filters and shifts",
               fmt ("%d/64 headers, %d/1024 nibbles, max error %.2e", same, nibbles, worst));
    }
    {
        // the round trip: a sine is far over its noise (the prediction filters follow it), noise only by the 4 bits
        // and their shift; silence stays silent. Each block takes the filter that suits it
        const double fs = 16000.0;
        auto run = [&] (const std::vector<float>& x, int hist[4]) {
            auto b = machine::brr::encode (x.data(), (int64_t) x.size());
            for (auto& blk : b)
                ++hist[blk.filter()];
            std::vector<float> y (x.size());
            int s1 = 0, s2 = 0;
            machine::brr::decode (b, y.data(), (int64_t) y.size(), s1, s2);
            return std::pair { snrOf (x, y), y };
        };
        std::vector<float> sine (32000), quiet (32000), noise (32000), silence (4000, 0.0f);
        std::mt19937 rng (7);
        std::normal_distribution<float> g (0.0f, 0.2f);
        for (size_t i = 0; i < sine.size(); ++i)
        {
            sine[i] = (float) (0.5 * std::sin (2.0 * std::numbers::pi * 440.0 * (double) i / fs));
            quiet[i] = (float) (0.01 * std::sin (2.0 * std::numbers::pi * 1000.0 * (double) i / fs));
            noise[i] = std::clamp (g (rng), -1.0f, 1.0f);
        }
        int hs[4] {}, hq[4] {}, hn[4] {}, h0[4] {};
        const double snrSine = run (sine, hs).first, snrQuiet = run (quiet, hq).first, snrNoise = run (noise, hn).first;
        const auto [s0, y0] = run (silence, h0);
        const bool silent = *std::max_element (y0.begin(), y0.end()) == 0.0f
                            && *std::min_element (y0.begin(), y0.end()) == 0.0f && h0[0] == (int) silence.size() / 16;
        const int predicted = hs[2] + hs[3], plain = hn[0] + hn[1];
        check (snrSine > 40.0 && snrQuiet > 30.0 && snrNoise > 15.0 && snrNoise < 25.0 && silent,
               "purple BRR round trip: sines and noise within their bounds",
               fmt ("sine %.1f dB, quiet sine %.1f dB, noise %.1f dB, silence %s", snrSine, snrQuiet, snrNoise, silent ? "silent" : "not silent"));
        check (predicted > 0.9 * 2000 && plain > 0.6 * 2000, "purple BRR: sines take the predicting filters, noise the plain ones",
               fmt ("sine filters 0-3: %d %d %d %d; noise: %d %d %d %d", hs[0], hs[1], hs[2], hs[3], hn[0], hn[1], hn[2], hn[3]));
    }
    {
        // a loop: its first block is encoded from the history its end leaves, so read on from the end it is as close
        // as the rest of it (from silence it would start with a jump); every value is a 15-bit sample
        const int n = 16000;
        std::vector<float> x (n);
        for (int i = 0; i < n; ++i)
            x[(size_t) i] = (float) (0.6 * std::sin (2.0 * std::numbers::pi * 25.0 * i / n) + 0.2 * std::sin (2.0 * std::numbers::pi * 300.0 * i / n));
        std::vector<float> loop = x, once = x;
        machine::brr::roundTrip (loop.data(), n, true);
        machine::brr::roundTrip (once.data(), n, false);
        auto err = [&] (const std::vector<float>& y, int from, int to) {
            double m = 0.0;
            for (int i = from; i < to; ++i)
                m = std::max (m, (double) std::abs (y[(size_t) i] - x[(size_t) i]));
            return m;
        };
        const double seamLoop = err (loop, 0, 16), seamOnce = err (once, 0, 16), rest = err (loop, 16, n);
        bool steps = true;
        for (float v : loop)
            steps = steps && v * 16384.0f == std::nearbyint (v * 16384.0f);
        check (seamLoop <= 2.0 * rest && steps, "purple BRR: a loop's seam is as close as the rest of it",
               fmt ("first block %.2e (once from silence %.2e), the rest %.2e", seamLoop, seamOnce, rest));
    }
    {
        // the gaussian table: rising from 0 to 1305, the four weights at every phase about unity (2048: within 1),
        // a constant reads as itself at every phase, the impulse response symmetric
        const int16_t* t = machine::gauss::table();
        bool rising = t[0] == 0 && t[511] == 1305;
        for (int i = 1; i < 512; ++i)
            rising = rising && t[i] >= t[i - 1];
        int lo = 1 << 20, hi = 0;
        bool dc = true, mirror = true;
        for (int p = 0; p < 256; ++p)
        {
            const int sum = t[255 - p] + t[511 - p] + t[256 + p] + t[p];
            lo = std::min (lo, sum);
            hi = std::max (hi, sum);
            const int c = machine::gauss::read (p, 20000, 20000, 20000, 20000);
            dc = dc && std::abs (c - 20000) <= 24;
            mirror = mirror && machine::gauss::read (p, 0, 16000, 0, 0) == machine::gauss::read (255 - p, 0, 0, 16000, 0);
        }
        check (rising && lo >= 2047 && hi <= 2049 && dc && mirror, "purple gaussian: the table's four weights sum to unity at every phase",
               fmt ("sums %d..%d (2048 = 1), constant in = out %s, symmetric %s", lo, hi, dc ? "yes" : "no", mirror ? "yes" : "no"));
    }
    {
        // the pitch step: 4.12 fixed point, one sample a tick = 4096, never past 0x3FFF (just under 4x)
        using machine::gauss::step;
        const bool ok = step (1.0) == 4096 && step (2.0) == 8192 && step (0.0625) == 256 && step (4.0) == 0x3FFF && step (8.0) == 0x3FFF
                        && step (3.9) == 15974 && step (std::nan ("")) == 1 && step (-1.0) == 1;
        check (ok, "purple pitch step: 4.12 fixed point, clamped to 0x3FFF",
               fmt ("1x %d, 2x %d, 4x %d, 3.9x %d", step (1.0), step (2.0), step (4.0), step (3.9)));
    }
}

// purple's pieces without the console references: the BRR layout and the encoder's first block, the gaussian read's
// 16-bit wrap, the voice's key-on, levels and end, the pitch steps at the three clarities, the board's lowpass
// (-3 dB at 11.6 kHz) and highpass (15.9 Hz) and their discretisation at the host's rate, the polarity
void purpleChecks()
{
    using namespace machine;
    std::printf ("\n== purple: the console's sound chip and board, piece by piece\n");
    {
        // nine bytes a block: the header, then the nibbles two a byte, high first; the first block plain (filter 0),
        // the last one flagged end (1) or loop (3)
        std::vector<float> x (64);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = (float) (0.4 * std::sin (0.3 * (double) i));
        const auto once = brr::encode (x.data(), 64), loop = brr::encode (x.data(), 64, 1);
        const auto b = brr::bytes (once);
        bool layout = b.size() == 4 * 9;
        for (size_t k = 0; k < once.size() && layout; ++k)
        {
            layout = b[k * 9] == once[k].header;
            for (int i = 0; i < 16; i += 2)
                layout = layout && b[k * 9 + 1 + (size_t) i / 2] == (uint8_t) ((once[k].nibble[i] & 15) << 4 | (once[k].nibble[i + 1] & 15));
        }
        const bool flags = once[0].filter() == 0 && (once[3].header & 3) == 1 && (once[1].header & 3) == 0 && (loop[3].header & 3) == 3
                           && loop[0].filter() == 0;
        check (layout && flags, "purple BRR: nine bytes a block, the first plain, the end and loop flags",
               fmt ("filters %d %d %d %d, last header %02x (loop %02x)", once[0].filter(), once[1].filter(), once[2].filter(), once[3].filter(),
                    once[3].header, loop[3].header));
    }
    {
        // the first three products wrap at 16 bits before the fourth: three full-scale samples of one sign pop to the
        // other (-32768 x3 -> +32752, +32767 x3 -> -32756); a sum that fits stays
        const int neg = gauss::read (0, -32768, -32768, -32768, 0), pos = gauss::read (0, 32767, 32767, 32767, 0);
        const int fits = gauss::read (128, 10000, 10000, 10000, 10000);
        check (neg == 32752 && pos == -32756 && std::abs (fits - 10000) <= 12, "purple gaussian: the chip's 16-bit wrap",
               fmt ("%d, %d, a constant 10000 -> %d", neg, pos, fits));
    }
    {
        // the voice's levels: envelope 2032, volume 127, master 127 (0 dB of drive), the drive on the volume: down
        // keeps fewer bits, up clips hard at the mix
        const int full = purple::level (32766), half = purple::level (-16384), up = purple::level (20000, 4.0), down = purple::level (1000, 1.0 / 16.0);
        check (full == 32004 && half == -16003 && up == 32511 && down == 60, "purple voice: the chip's levels and the drive on them",
               fmt ("32766 -> %d, -16384 -> %d, x4 20000 -> %d, /16 1000 -> %d", full, half, up, down));
    }
    {
        // the pitch: the clarities keep the sample at the chip's rate, half and a quarter of it (32 040, 16 020, 8010
        // Hz), so tune 0 reads 4096, 2048 and 1024 a tick exactly; -5 st at normal rounds to 1534 (2048 * 2^(-5/12))
        const double c = readStep (Kind::purple, RecordSpeed::normal, storeRate (Kind::purple, Clarity::clear), 1.0, 1.0);
        const double n = readStep (Kind::purple, RecordSpeed::normal, storeRate (Kind::purple, Clarity::normal), 1.0, 1.0);
        const double m = readStep (Kind::purple, RecordSpeed::normal, storeRate (Kind::purple, Clarity::muffled), 1.0, 1.0);
        const double d5 = readStep (Kind::purple, RecordSpeed::normal, storeRate (Kind::purple, Clarity::normal), 1.0, std::exp2 (-5.0 / 12.0));
        check (purpleRate == 32040.0 && c * 4096.0 == 4096.0 && n * 4096.0 == 2048.0 && m * 4096.0 == 1024.0 && std::llround (d5 * 4096.0) == 1534,
               "purple pitch: 4096, 2048, 1024 at tune 0 (clear, normal, muffled), 1534 at -5 st", fmt ("%g %g %g %g", c * 4096.0, n * 4096.0, m * 4096.0, d5 * 4096.0));
    }
    {
        // the board: the lowpass -3 dB at 11.6 kHz (its poles 8.04 kHz and 16.18 kHz Q 1.118), unity at DC; the
        // highpass -3 dB at 15.9 Hz. Held ticks of a 10 kHz tone through the lowpass at 48 kHz come out as the analog
        // response times the hold's sinc says (the discretisation exact); the highpass after it the same at 15.9 Hz
        const Zpk& lp = circuit::purpleBoard();
        const double at116 = 20.0 * std::log10 (std::abs (lp.response (11600.0))), dc = std::abs (lp.response (0.0));
        const double f0 = 10000.0 * 32040.0 / 32040.0;
        Output o;
        o.prepare (48000.0, purpleRate, Output::Shape::purple);
        Output::State st;
        st.reset();
        const int frames = 96000;
        std::vector<double> l (frames), r (frames);
        o.run (st, [&] (int64_t j, double& a, double& b) { a = b = 0.5 * std::sin (2.0 * std::numbers::pi * f0 * (double) j / purpleRate); },
               l.data(), r.data(), frames);
        std::vector<double> tail (l.begin() + 48000, l.end());
        const double got = 20.0 * std::log10 (toneAt (tail, 0, tail.size(), f0, 48000.0) / 0.5);
        const double x = std::numbers::pi * f0 / purpleRate;
        const double want = 20.0 * std::log10 (std::abs (lp.response (f0)) * std::sin (x) / x);
        Board board;
        board.prepare (48000.0);
        std::vector<float> hl (frames), hr (frames);
        for (int i = 0; i < frames; ++i)
            hl[(size_t) i] = hr[(size_t) i] = (float) (0.5 * std::sin (2.0 * std::numbers::pi * circuit::purpleHighpassHz * i / 48000.0));
        board.process (hl.data(), hr.data(), frames, true);
        std::vector<double> ht (hl.begin() + 48000, hl.end());
        const double hp = 20.0 * std::log10 (toneAt (ht, 0, ht.size(), circuit::purpleHighpassHz, 48000.0) / 0.5);
        check (std::abs (at116 + 3.0) < 0.05 && std::abs (dc - 1.0) < 1e-9 && std::abs (got - want) < 0.05 && std::abs (hp + 3.01) < 0.05,
               "purple board: lowpass -3 dB at 11.6 kHz, highpass -3 dB at 15.9 Hz, exact at 48 kHz",
               fmt ("11.6 kHz %.2f dB; 10 kHz held %.3f dB (analog x hold %.3f); 15.9 Hz %.2f dB", at116, got, want, hp));
    }
    {
        // through the engine: a positive step (the sample at +0.5 from its start) comes out positive (the board's
        // inversion given back), silent through the key-on (five ticks: 7.5 frames at 48 kHz) and half way up the
        // board's delay later (its poles: about 29 us, 1.4 frames); a one-shot of 1600 samples (100 blocks) at clear
        // keys off where the chip does, its last block carrying the end flag: position 393 * 4 reached on tick 1577,
        // silent from two ticks on (1579 ticks from the hit, 2365.5 frames; 28 samples not heard)
        const double sr = 48000.0;
        Audio src (2, 4800, purpleRate);
        for (auto& ch : src.data)
            std::fill (ch.begin(), ch.end(), 0.5f);
        Rig rig (src, sr);
        SampleInfo info;
        info.mode = Mode::classic;
        info.loop = false;
        info.machine.kind = Kind::purple;
        info.machine.clarity = Clarity::clear;
        rig.engine.setSampleInfo (info);
        rig.engine.setRegion (0, 0, 4800);
        PadParams p;
        p.attack = 0.0;
        rig.engine.setPadParams (0, p);
        rig.settle();
        const Audio out = rig.run ({ { 0, 0, -1 } }, 4800, 512);
        double cross = -1.0;
        for (int i = 1; i < 100 && cross < 0.0; ++i)
            if (out.data[0][(size_t) i] >= 0.244f)
                cross = i - 1 + (0.244 - out.data[0][(size_t) i - 1]) / (out.data[0][(size_t) i] - out.data[0][(size_t) i - 1]);
        const double at20 = out.data[0][20], early = peakFrom (out, 0, 4);
        // (the 15.9 Hz highpass lets the held level down, so the end is found against a region one block longer: the
        // two the same until the shorter one keys off)
        auto oneShot = [&] (int64_t samples) {
            Rig other (src, sr);
            other.engine.setSampleInfo (info);
            other.engine.setRegion (1, 0, samples);
            other.engine.setPadParams (1, p);
            other.engine.setDeclick (false);  // no fade of the engine's own before the region's end
            other.settle();
            return other.run ({ { 1, 0, -1 } }, 3000, 512);
        };
        const Audio shorter = oneShot (1600), longer = oneShot (1616);
        double lastLoud = -1.0;
        for (int64_t i = 0; i < shorter.frames() && lastLoud < 0.0; ++i)
            if (std::abs (shorter.data[0][(size_t) i] - longer.data[0][(size_t) i]) > 1e-3)
                lastLoud = (double) i;
        check (at20 > 0.45 && cross > 8.2 && cross < 9.4 && early < 0.01 && lastLoud > 2359.0 && lastLoud < 2368.0,
               "purple through the engine: in phase, silent through the key-on, a one-shot ends at its end block",
               fmt ("frame 20 %+.3f, half way at frame %.2f (key-on 7.49), first frames %.3f, one-shot keys off at frame %.0f", at20, cross, early, lastLoud));
    }
}

// --- grey and purple in the engine -----------------------------------------------------------------------------

// The checks every machine passes on a phrase of notes (poly, pitched, reversed, a loop let go, held, its drive),
// in repitch and in stretch mode: any block size, silent before the hit, a bounce sounds as played, a switch to clean
// and back under sounding notes is crossfaded, no allocation on the audio thread
void phraseChecks (machine::Kind kind, machine::Clarity clarity, const char* name, bool stretch,
                   machine::RecordSpeed speed = machine::RecordSpeed::normal)
{
    const double sr = 48000.0;
    const Audio loop = testLoop (sr, 4.0);
    SampleInfo phrase;
    phrase.mode = stretch ? Mode::stretch : Mode::classic;
    phrase.sync = false;
    phrase.speed = 0.8;
    phrase.loop = true;
    phrase.poly = true;
    phrase.machine.kind = kind;
    phrase.machine.clarity = clarity;
    phrase.machine.speed = speed;
    phrase.machine.drive = 6.0;
    auto setUp = [&] (Rig& rig, const SampleInfo& info) {
        rig.engine.setSampleInfo (info);
        rig.engine.setRange (0, loop.frames());
        for (int k = 0; k < 6; ++k)
        {
            PadParams p;
            p.tune = std::array<double, 6> { 0, 7, -5, 12, -12, 24 }[(size_t) k];
            p.reverse = k == 2;
            p.play = k == 4 ? Play::loop : k == 3 ? Play::hold : Play::oneShot;
            p.release = 0.05;
            rig.engine.setRegion (k, 2000 + k * 20000, 22000 + k * 20000);
            rig.engine.setPadParams (k, p);
        }
    };
    std::vector<Rig::Note> notes;
    for (int k = 0; k < 6; ++k)
        notes.push_back ({ k, 1000 + k * 3001, k == 3 || k == 4 ? 30000 : -1, 1.0f - 0.1f * (float) k });
    const int64_t len = 60000;
    auto phraseAt = [&] (int block, bool offline = false) {
        Rig rig (loop, sr);
        setUp (rig, phrase);
        if (offline)
        {
            rig.engine.setNonRealtime (true);  // a bounce: no settle, the first note waits for the copy (and bakes)
            rig.run ({}, 3072, 512);
        }
        else
            rig.settle();
        return rig.run (notes, len, block, 0.0, (unsigned) block + 3);
    };
    const std::string mode = std::string (name) + (stretch ? " stretch" : "");
    const Audio ref = phraseAt (512);
    {
        double worst = 0.0;
        for (int block : { 1, 333, 0 })
            worst = std::max (worst, compare (ref, phraseAt (block)).maxAbs);
        bool finite = true;
        for (auto& ch : ref.data)
            for (float v : ch)
                finite = finite && std::isfinite (v);
        check (worst < 1e-6 && peakFrom (ref, 1000) > 0.05 && finite, mode + ": the same at any block size", fmt ("max diff %.2e", worst));
        // (grey's level meets its pulses before the filter, as on the machine: the attack starts at 0, so the pulse on
        // the hit frame is silent and the next, 1.2 frames on, is the first heard)
        check (peakFrom (ref, 0, 1000) == 0.0 && peakFrom (ref, 1000, 1003) > 0.0, mode + ": silent before the hit, sounds on it",
               fmt ("before %.2e, first frames %.2e", peakFrom (ref, 0, 1000), peakFrom (ref, 1000, 1003)));
        const auto d = compare (ref, phraseAt (0, true));
        check (d.maxAbs < 1e-6, mode + ": a bounce sounds as played", describe (d));
    }
    {
        // to clean and back under sounding notes at 20000, 30000 and 40000: each a 5 ms crossfade, no step bigger than
        // the machine or clean alone make there
        auto maxStep = [] (const Audio& a, int64_t f0, int64_t f1) {
            double m = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int64_t i = std::max<int64_t> (1, f0); i < f1; ++i)
                    m = std::max (m, (double) std::abs (a.data[(size_t) ch][(size_t) i] - a.data[(size_t) ch][(size_t) i - 1]));
            return m;
        };
        using K = machine::Kind;
        auto timeline = [&] (std::array<K, 4> kinds) {
            Rig rig (loop, sr);
            Audio out (2, 0, sr);
            for (int k = 0; k < 4; ++k)
            {
                SampleInfo s = phrase;
                s.machine.kind = kinds[(size_t) k];
                if (k == 0)
                {
                    setUp (rig, s);
                    rig.settle();
                }
                rig.engine.setSampleInfo (s);
                const int64_t at = k == 0 ? 0 : 10000 + 10000 * k, n = k == 0 ? 20000 : 10000;
                std::vector<Rig::Note> part;
                for (auto nt : notes)
                    part.push_back ({ nt.pad, nt.on - at, nt.off >= 0 ? nt.off - at : -1, nt.velocity });
                const Audio b = rig.run (part, n, 512);
                for (size_t c = 0; c < 2; ++c)
                    out.data[c].insert (out.data[c].end(), b.data[c].begin(), b.data[c].end());
            }
            return out;
        };
        const Audio switched = timeline ({ kind, K::clean, kind, K::clean });
        const Audio allMachine = timeline ({ kind, kind, kind, kind });
        const Audio allClean = timeline ({ K::clean, K::clean, K::clean, K::clean });
        double worst = 0.0;
        std::string at;
        for (int64_t w : { 20000, 30000, 40000 })
        {
            const double got = maxStep (switched, w - 10, w + 600);
            const double alone = std::max (maxStep (allMachine, w - 10, w + 600), maxStep (allClean, w - 10, w + 600));
            worst = std::max (worst, got / std::max (alone, 1e-9));
            at += fmt (" %.3f/%.3f", got, alone);
        }
        check (worst < 1.5 && peakFrom (switched, 20000, 32000) > 0.05, mode + " <-> clean under sounding notes: crossfaded",
               "largest step / alone:" + at);
    }
    {
        // no allocation on the audio thread: notes, a new key, the drive, the engine (and purple's clarity, the record
        // speed) changing
        Rig rig (loop, sr);
        setUp (rig, phrase);
        rig.settle();
        allocs = 0;
        rig.run (notes, 40000, 512, 0.0, 1, true);
        for (int k = 0; k < 12; ++k)
        {
            SampleInfo s = phrase;
            s.machine.drive = (double) (k % 5) * 12.0 - 24.0;
            s.machine.kind = k % 6 == 5 ? machine::Kind::clean : (k % 6 == 3 ? machine::Kind::black : kind);
            s.machine.clarity = (machine::Clarity) (k % 3);
            s.machine.speed = (machine::RecordSpeed) (k % 4 == 1 ? 1 : (k % 4 == 3 ? 2 : (int) speed));
            s.key = (double) (k % 3);
            rig.engine.setSampleInfo (s);
            rig.run ({ { k % 6, 10, 3000, 1.0f, 60 + k } }, 4096, 512, 0.0, 1, true);
        }
        check (allocs.load() == 0, mode + ": no allocation on the audio thread", std::to_string (allocs.load()) + " allocations");
    }
}

void greyPurpleChecks()
{
    const double sr = 48000.0;
    SampleInfo grey;
    grey.mode = Mode::classic;
    grey.loop = false;
    grey.machine.kind = machine::Kind::grey;
    SampleInfo purple = grey;
    purple.machine.kind = machine::Kind::purple;
    SampleInfo black = grey;
    black.machine.kind = machine::Kind::black;
    SampleInfo clean = grey;
    clean.machine.kind = machine::Kind::clean;
    auto note = [&] (const Audio& src, const SampleInfo& info, const PadParams& p, int64_t frames, bool hiss = true) {
        Rig rig (src, sr);
        rig.engine.setHiss (hiss);
        rig.engine.setSampleInfo (info);
        rig.engine.setRegion (0, 0, src.frames());
        rig.engine.setPadParams (0, p);
        rig.settle();
        return rig.run ({ { 0, 0, -1 } }, frames, 512);
    };
    auto withDrive = [] (SampleInfo s, double d) {
        s.machine.drive = d;
        return s;
    };
    auto withClarity = [] (SampleInfo s, machine::Clarity c) {
        s.machine.clarity = c;
        return s;
    };
    auto finiteWith = [&] (const SampleInfo& info) {
        // NaN, Inf and huge values in the sample (sanitized as the plugin does) -> a finite output, pitched and plain
        const Audio loop = testLoop (sr, 2.0);
        Audio bad = loop;
        for (int64_t i = 0; i < bad.frames(); i += 997)
            bad.data[0][(size_t) i] = (i / 997) % 3 == 0 ? NAN : ((i / 997) % 3 == 1 ? INFINITY : 1e30f);
        sanitize (bad);
        Rig rig (bad, sr);
        rig.engine.setSampleInfo (info);
        PadParams tuned;
        tuned.tune = 12;
        rig.engine.setRegion (0, 0, 80000);
        rig.engine.setPadParams (0, PadParams());
        rig.engine.setRegion (1, 0, 80000);
        rig.engine.setPadParams (1, tuned);
        rig.settle();
        const Audio y = rig.run ({ { 0, 0, 50000 }, { 1, 100, 50000, 1.0f, 72, 12.0 } }, 60000, 512);
        bool finite = true;
        for (auto& ch : y.data)
            for (float v : ch)
                finite = finite && std::isfinite (v) && std::abs (v) < 1e4f;
        return finite;
    };
    const int64_t from = 8192;

    std::printf ("\n== machines: grey\n");
    {
        // pitched up a fifth, grey reads between its samples (a straight line, the 16-bit fraction rounded down): its
        // strongest lines land where black's drop-sample ones would ((fs - f) r and (fs + f) r folded at fs) but
        // about 50 dB down, not 30; clean leaves none
        const double fs = machine::greyRate;
        const Audio src = sine (sr, 3.0, 3000.0, 0.5);
        PadParams up;
        up.tune = 7;
        const double r = machine::grey::step (7) / 65536.0, tone = 3000.0 * r;
        const double a1 = folded ((fs - 3000.0) * r, fs), a2 = folded ((fs + 3000.0) * r, fs);
        const Lines g = lines (note (src, grey, up, from + 65536), from, tone);
        const Lines c = lines (note (src, clean, up, from + 65536), from, tone);
        const bool where = std::abs (g.spurHz - a1) < 3.0 || std::abs (g.spurHz - a2) < 3.0;
        check (where && g.spurDb() > -60.0 && g.spurDb() < -40.0 && c.spurDb() < -60.0, "grey +7: its interpolation's lines where predicted, clean none",
               fmt ("grey %.1f dB at %.1f Hz (predicted %.1f / %.1f), clean %.1f dB", g.spurDb(), g.spurHz, a1, a2, c.spurDb()));
    }
    {
        // 40 kHz keeps a 15 kHz tone (black's 26 kHz cannot hold it), about as loud as clean: the DAC's short pulses
        // do not droop as held steps do, and the record and play filters (pre-emphasis, LC, LC, de-emphasis) are
        // flat within a dB. black's anti-alias filter is 34 dB down at 15 kHz (its passband ends at 13 kHz): what is
        // left folds to 11 kHz, its image back at 15 kHz about 40 dB down
        const Audio src = sine (sr, 2.0, 15000.0, 0.5);
        const Lines g = lines (note (src, grey, PadParams(), from + 65536), from, 15000.0);
        const Lines b = lines (note (src, black, PadParams(), from + 65536), from, 15000.0);
        const Lines c = lines (note (src, clean, PadParams(), from + 65536), from, 15000.0);
        const double down = g.toneDb() - c.toneDb(), gone = b.toneDb() - c.toneDb();
        check (std::abs (down) < 1.0 && gone < -36.0, "grey: 40 kHz keeps 15 kHz (black does not), about as loud as clean",
               fmt ("grey %+.1f dB, black %+.1f dB against clean", down, gone));
    }
    {
        // 12 bits in segments: a quiet tone (38 dB under the record level: the drive at -38 dB) far over its steps
        // (black's linear steps are coarse there, grey's as fine as 16 bits), a loud one (at the record level, -0.5
        // dBFS) nearer them than black's. The tone is not a divisor of either rate (the steps' error spreads as
        // noise), its harmonics are left out, the hiss is off
        const double hz = 1003.7;
        auto snr = [&] (const SampleInfo& s, double drive) {
            const Lines l = lines (note (sine (sr, 2.0, hz, 0.5), withDrive (s, drive), PadParams(), from + 65536, false), from, hz);
            double rest = 0.0;
            for (size_t k = 0; k < l.p.size(); ++k)
            {
                const double f = (double) k * l.binHz, h = std::round (f / hz);
                if (f >= 50.0 && f <= 20000.0 && std::abs (f - h * hz) > 40.0)
                    rest += l.p[k];
            }
            return 10.0 * std::log10 (l.tone / std::max (rest, 1e-300));
        };
        const double gq = snr (grey, -38.0), bq = snr (black, -38.0), gl = snr (grey, 0.0), bl = snr (black, 0.0);
        check (gq > bq + 15.0 && gl < bl - 5.0, "grey: quieter is cleaner, louder grittier than black's 12 bits",
               fmt ("noise under the tone 38 dB under the record level: grey %.1f dB, black %.1f; at it: grey %.1f, black %.1f", gq, bq, gl, bl));
    }
    {
        // the drive: +24 dB clips hard (a square: 2.6 dB louder than the sine at the record level; the clip comes
        // after the pre-emphasis, so the de-emphasis takes 3 dB more off its 3rd harmonic: about -12.5 dB), -24 dB
        // as loud
        const Audio quiet = sine (sr, 2.0, 1000.0, 0.01), loud = sine (sr, 2.0, 1000.0, 0.5);
        const Lines d0 = lines (note (quiet, grey, PadParams(), from + 65536), from, 1000.0);
        const Lines dp = lines (note (quiet, withDrive (grey, 24.0), PadParams(), from + 65536), from, 1000.0);
        const Lines dn = lines (note (quiet, withDrive (grey, -24.0), PadParams(), from + 65536), from, 1000.0);
        const Lines h = lines (note (loud, withDrive (grey, 24.0), PadParams(), from + 65536), from, 1000.0);
        const Lines n = lines (note (loud, grey, PadParams(), from + 65536), from, 1000.0);
        const double up = dp.toneDb() - d0.toneDb(), down = dn.toneDb() - d0.toneDb();
        check (up > 2.0 && up < 3.2 && std::abs (down) < 0.3 && h.at (3000.0) > -15.0 && h.at (3000.0) < -10.0 && n.at (3000.0) < -40.0,
               "grey drive: +24 dB clips hard, -24 dB as loud",
               fmt ("%+.2f dB, %+.2f dB; 3rd harmonic %.1f dB (at 0 dB %.1f)", up, down, h.at (3000.0), n.at (3000.0)));
    }
    check (finiteWith (grey) && finiteWith ([&] { SampleInfo s = grey; s.mode = Mode::stretch; s.sync = false; s.speed = 0.75; return s; }()),
           "grey: NaN / Inf in the sample -> finite output");
    phraseChecks (machine::Kind::grey, machine::Clarity::normal, "grey", false);

    std::printf ("\n== machines: grey in stretch mode\n");
    {
        // +7 at 0.75: the machine's pitch (its interpolation's line where the repitch test has it, over what clean's
        // stretcher leaves there), the stretch's length
        const double fs = machine::greyRate;
        SampleInfo sGrey = grey;
        sGrey.mode = Mode::stretch;
        sGrey.sync = false;
        sGrey.speed = 0.75;
        const Audio src = sine (sr, 3.0, 3000.0, 0.5);
        PadParams up;
        up.tune = 7;
        const double r = machine::grey::step (7) / 65536.0, tone = 3000.0 * r;
        const double a1 = folded ((fs - 3000.0) * r, fs), a2 = folded ((fs + 3000.0) * r, fs);
        const Audio out = note (src, sGrey, up, (int64_t) (sr * 4.3));
        SampleInfo sClean = sGrey;
        sClean.machine.kind = machine::Kind::clean;
        const Lines g = lines (out, from, tone), c = lines (note (src, sClean, up, (int64_t) (sr * 2.0)), from, tone);
        const double gAt = std::max (g.at (a1), g.at (a2)), cAt = std::max (c.at (a1), c.at (a2));
        const bool where = gAt > -60.0 && gAt > cAt + 10.0;
        int64_t last = -1;
        for (int64_t i = out.frames() - 1; i >= 0 && last < 0; --i)
            if (std::abs (out.data[0][(size_t) i]) > 1e-3f)
                last = i;
        const double want = (double) src.frames() / 0.75;
        check (where && std::abs ((double) last - want) < 0.005 * sr, "grey stretch +7: the machine's pitch, the stretch's length",
               fmt ("line %.1f dB at %.1f / %.1f Hz (clean there %.1f), ends at %lld (want %.0f)", gAt, a1, a2, cAt, (long long) last, want));
    }
    phraseChecks (machine::Kind::grey, machine::Clarity::normal, "grey", true);

    std::printf ("\n== machines: purple\n");
    using machine::Clarity;
    {
        // the pitch at each clarity: +7 on a 500 Hz tone is 749 Hz kept at 32, 16 or 8 kHz (the step in 4.12 fixed
        // point moves it by less than a cent)
        const Audio src = sine (sr, 3.0, 500.0, 0.5);
        PadParams up;
        up.tune = 7;
        const double want = 500.0 * std::pow (2.0, 7.0 / 12.0);
        std::string got;
        bool ok = true;
        for (auto c : { Clarity::clear, Clarity::normal, Clarity::muffled })
        {
            const Lines l = lines (note (src, withClarity (purple, c), up, from + 65536), from, want);
            size_t peak = 0;
            for (size_t k = 1; k < l.p.size(); ++k)
                if (l.p[k] > l.p[peak])
                    peak = k;
            // the peak bin and its neighbours' centre of gravity
            const double hz = ((double) peak + 0.5 * (l.p[peak + 1] - l.p[peak - 1]) / (2.0 * l.p[peak] - l.p[peak + 1] - l.p[peak - 1])) * l.binHz;
            ok = ok && std::abs (hz - want) < 1.0 && l.snrDb() > 20.0;
            got += fmt (" %.2f Hz (%.0f dB)", hz, l.snrDb());
        }
        check (ok, "purple pitch: +7 at every clarity", fmt ("want %.2f Hz:", want) + got);
    }
    {
        // just under 4x at most: at clear (32 kHz, a step of one sample a tick) +24 and +29 st play the same pitch, a
        // fraction under four times the tone; at normal (16 kHz) +29 still rises
        const Audio src = sine (sr, 3.0, 200.0, 0.5);
        auto peakHz = [&] (const SampleInfo& s, double tune) {
            PadParams p;
            p.tune = tune;
            const Lines l = lines (note (src, s, p, from + 65536), from, 800.0);
            size_t peak = 1;
            for (size_t k = 1; k + 1 < l.p.size(); ++k)
                if (l.p[k] > l.p[peak])
                    peak = k;
            return ((double) peak + 0.5 * (l.p[peak + 1] - l.p[peak - 1]) / (2.0 * l.p[peak] - l.p[peak + 1] - l.p[peak - 1])) * l.binHz;
        };
        const double c24 = peakHz (withClarity (purple, Clarity::clear), 24.0), c29 = peakHz (withClarity (purple, Clarity::clear), 29.0);
        const double n29 = peakHz (withClarity (purple, Clarity::normal), 29.0);
        const double top = 200.0 * 0x3FFF / 4096.0;
        check (std::abs (c24 - top) < 1.0 && std::abs (c29 - top) < 1.0 && n29 > top * 1.3, "purple: the highest notes stop rising (4.12, under 4x)",
               fmt ("clear +24 %.2f Hz, +29 %.2f Hz (top %.2f); normal +29 %.2f Hz", c24, c29, top, n29));
    }
    {
        // clarity: noise played at each is darker the lower the rate it is kept at; a 6 kHz tone at clear is about
        // 4 dB under clean: the gaussian read (-2.2 dB), the held ticks (-0.5), the board's lowpass (-1.2), the chip's
        // levels (-0.2); black's held steps alone much less
        Audio noise (2, (int64_t) (sr * 2.0), sr);
        std::mt19937 rng (5);
        std::normal_distribution<float> g (0.0f, 0.2f);
        for (auto& ch : noise.data)
            for (auto& v : ch)
                v = g (rng);
        auto bright = [] (const Audio& a, int64_t f0, int64_t f1) {
            double e = 0.0, d = 0.0;
            for (int64_t i = f0 + 1; i < f1; ++i)
            {
                const double x = a.data[0][(size_t) i], dx = x - a.data[0][(size_t) i - 1];
                e += x * x;
                d += dx * dx;
            }
            return d / std::max (e, 1e-30);
        };
        double v[3] {};
        for (int c = 0; c < 3; ++c)
            v[c] = bright (note (noise, withClarity (purple, (Clarity) c), PadParams(), 40000), 2000, 30000);
        const double vc = bright (note (noise, clean, PadParams(), 40000), 2000, 30000);
        const Audio tone = sine (sr, 2.0, 6000.0, 0.5);
        const double p6 = lines (note (tone, withClarity (purple, Clarity::clear), PadParams(), from + 65536), from, 6000.0).toneDb();
        const double b6 = lines (note (tone, black, PadParams(), from + 65536), from, 6000.0).toneDb();
        const double c6 = lines (note (tone, clean, PadParams(), from + 65536), from, 6000.0).toneDb();
        check (v[2] < v[1] && v[1] < v[0] && v[0] < vc && p6 - c6 < -3.5 && p6 - c6 > -5.0 && b6 - c6 > -1.5,
               "purple: muffled < normal < clear < clean, the gaussian read's soft top",
               fmt ("clear %.3f normal %.3f muffled %.3f (clean %.3f); 6 kHz: purple %+.1f dB, black %+.1f dB", v[0], v[1], v[2], vc, p6 - c6, b6 - c6));
    }
    {
        // the 4-bit BRR: a 1 kHz tone at clear is well over its noise, far from clean's
        const Audio src = sine (sr, 2.0, 1000.0, 0.5);
        const Lines p = lines (note (src, withClarity (purple, Clarity::clear), PadParams(), from + 65536), from, 1000.0);
        const Lines c = lines (note (src, clean, PadParams(), from + 65536), from, 1000.0);
        check (p.snrDb() > 30.0 && p.snrDb() < c.snrDb() - 20.0, "purple: the 4-bit BRR's noise under a tone",
               fmt ("purple %.1f dB, clean %.1f dB", p.snrDb(), c.snrDb()));
    }
    {
        // the drive on the voice's volume, while the BRR copy stays: +24 dB a quiet tone 24 dB louder, a loud one
        // clipped hard at the chip's 16-bit mix (near a square: the 3rd harmonic about -9.5 dB); -24 dB as loud (fewer
        // bits, given back after)
        const Audio quiet = sine (sr, 2.0, 1000.0, 0.01), loud = sine (sr, 2.0, 1000.0, 0.5);
        const SampleInfo p = withClarity (purple, Clarity::clear);
        const Lines d0 = lines (note (quiet, p, PadParams(), from + 65536), from, 1000.0);
        const Lines dp = lines (note (quiet, withDrive (p, 24.0), PadParams(), from + 65536), from, 1000.0);
        const Lines dn = lines (note (quiet, withDrive (p, -24.0), PadParams(), from + 65536), from, 1000.0);
        const Lines h = lines (note (loud, withDrive (p, 24.0), PadParams(), from + 65536), from, 1000.0);
        const Lines n = lines (note (loud, p, PadParams(), from + 65536), from, 1000.0);
        const double up = dp.toneDb() - d0.toneDb(), down = dn.toneDb() - d0.toneDb();
        check (std::abs (up - 24.0) < 0.3 && std::abs (down) < 0.5 && h.at (3000.0) > -11.0 && h.at (3000.0) < -8.0 && n.at (3000.0) < -35.0,
               "purple drive: +24 dB 24 dB louder and clipped hard, -24 dB as loud",
               fmt ("%+.2f dB, %+.2f dB; 3rd harmonic %.1f dB (at 0 dB %.1f)", up, down, h.at (3000.0), n.at (3000.0)));
    }
    {
        // a new clarity under sounding notes: the note plays on at the old one until the new copy is made, then
        // crossfades to it (no step bigger than either alone); afterwards a note plays as a fresh purple at it
        const Audio loop = testLoop (sr, 4.0);
        SampleInfo s = withClarity (purple, Clarity::normal);
        s.loop = true;
        PadParams held;
        held.play = Play::loop;
        auto maxStep = [] (const Audio& a, int64_t f0, int64_t f1) {
            double m = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int64_t i = std::max<int64_t> (1, f0); i < f1; ++i)
                    m = std::max (m, (double) std::abs (a.data[(size_t) ch][(size_t) i] - a.data[(size_t) ch][(size_t) i - 1]));
            return m;
        };
        auto run = [&] (Clarity second, bool wait) {
            Rig rig (loop, sr);
            rig.engine.setSampleInfo (s);
            rig.engine.setRegion (0, 0, loop.frames());
            rig.engine.setPadParams (0, held);
            rig.settle();
            Audio out = rig.run ({ { 0, 100, -1 } }, 24000, 512);
            rig.engine.setSampleInfo (withClarity (s, second));
            Audio b = rig.run ({}, 512, 512);  // asks for the new copy
            if (wait)
                rig.engine.waitUntilBaked (30.0);
            const Audio c = rig.run ({}, 24000, 512);
            for (size_t ch = 0; ch < 2; ++ch)
            {
                out.data[ch].insert (out.data[ch].end(), b.data[ch].begin(), b.data[ch].end());
                out.data[ch].insert (out.data[ch].end(), c.data[ch].begin(), c.data[ch].end());
            }
            return out;
        };
        const Audio changed = run (Clarity::muffled, true), stays = run (Clarity::normal, true);
        Rig fresh (loop, sr);
        fresh.engine.setSampleInfo (withClarity (s, Clarity::muffled));
        fresh.engine.setRegion (0, 0, loop.frames());
        fresh.engine.setPadParams (0, held);
        fresh.settle();
        const Audio alone = fresh.run ({ { 0, 100, -1 } }, 48512, 512);
        const double step = maxStep (changed, 24000, 25000), ownSteps = std::max (maxStep (stays, 24000, 25000), maxStep (alone, 24000, 25000));
        const double differs = diffFrom (changed, stays, 26000, 48000);
        check (step < 1.5 * ownSteps && differs > 1e-2 && peakFrom (changed, 24000) > 0.05,
               "purple: a new clarity under a sounding note, crossfaded to it",
               fmt ("largest step %.3f (normal or muffled alone %.3f), after it differs by %.3f", step, ownSteps, differs));
    }
    for (auto c : { Clarity::clear, Clarity::muffled })
        check (finiteWith (withClarity (purple, c)), fmt ("purple (%s): NaN / Inf in the sample -> finite output", c == Clarity::clear ? "clear" : "muffled"));
    phraseChecks (machine::Kind::purple, Clarity::normal, "purple", false);

    std::printf ("\n== machines: purple in stretch mode\n");
    {
        // +7 at 0.75: the machine's pitch at each clarity, the stretch's length; a new clarity bakes again (the next
        // note plays it), the old bake plays until then
        const Audio src = sine (sr, 3.0, 500.0, 0.5);
        PadParams up;
        up.tune = 7;
        const double want = 500.0 * std::pow (2.0, 7.0 / 12.0), len = (double) src.frames() / 0.75;
        std::string got;
        bool ok = true;
        for (auto c : { Clarity::clear, Clarity::muffled })
        {
            SampleInfo s = withClarity (purple, c);
            s.mode = Mode::stretch;
            s.sync = false;
            s.speed = 0.75;
            const Audio out = note (src, s, up, (int64_t) (sr * 4.3));
            const Lines l = lines (out, from, want);
            int64_t last = -1;
            for (int64_t i = out.frames() - 1; i >= 0 && last < 0; --i)
                if (std::abs (out.data[0][(size_t) i]) > 1e-3f)
                    last = i;
            ok = ok && l.snrDb() > 20.0 && std::abs ((double) last - len) < 0.005 * sr;
            got += fmt (" %s: %.0f dB over the rest, ends at %lld;", c == Clarity::clear ? "clear" : "muffled", l.snrDb(), (long long) last);
        }
        check (ok, "purple stretch +7: the machine's pitch, the stretch's length", fmt ("want %.0f frames:", len) + got);
    }
    {
        SampleInfo s = withClarity (purple, Clarity::normal);
        s.mode = Mode::stretch;
        s.sync = false;
        s.speed = 0.8;
        s.loop = true;
        const Audio loop = testLoop (sr, 2.0);
        PadParams up;
        up.tune = 3;
        Rig rig (loop, sr);
        rig.engine.setSampleInfo (s);
        rig.engine.setRegion (0, 0, 40000);
        rig.engine.setPadParams (0, up);
        rig.settle();
        const Audio before = rig.run ({ { 0, 0, -1 } }, 40000, 512);
        rig.run ({}, 24000, 512);  // it rings out
        const int bakes = rig.engine.bakesDone();
        rig.engine.setSampleInfo (withClarity (s, Clarity::muffled));
        rig.settle();
        const bool baked = rig.engine.bakesDone() > bakes;
        const Audio after = rig.run ({ { 0, 0, -1 } }, 40000, 512);
        Rig fresh (loop, sr);
        fresh.engine.setSampleInfo (withClarity (s, Clarity::muffled));
        fresh.engine.setRegion (0, 0, 40000);
        fresh.engine.setPadParams (0, up);
        fresh.settle();
        const Audio want = fresh.run ({ { 0, 0, -1 } }, 40000, 512);
        const auto d = compare (want, after);
        check (baked && d.snr > 60.0 && diffFrom (before, after, 0) > 1e-2, "purple stretch: a new clarity bakes again, the next note plays it",
               describe (d) + " against a fresh muffled purple");
    }
    phraseChecks (machine::Kind::purple, Clarity::normal, "purple", true);
}

// --- the record speed (0.5.0) ------------------------------------------------------------------------------------

// The trick of sampling a 33 rpm record at 45 or 78 rpm: the source sped up before the machine's record path, the play
// pitch moved down by as much (Machine.h: speedUp, speedBack). Key and tempo stay; what the machine keeps changes
void recordSpeedChecks()
{
    using machine::Kind;
    using machine::RecordSpeed;
    std::printf ("\n== machines: the record speed\n");
    const double sr = 48000.0;
    const RecordSpeed speeds[3] = { RecordSpeed::normal, RecordSpeed::at45, RecordSpeed::at78 };
    const char* speedNames[3] = { "normal", "45", "78" };
    const Kind kinds[3] = { Kind::black, Kind::grey, Kind::purple };
    const char* kindNames[3] = { "black", "grey", "purple" };
    auto cents = [] (double ratio) { return 1200.0 * std::log2 (ratio); };
    // the speed the machine plays the source at, at a key (semitones), against normal (cents): its own steps at the
    // key with the compensation added (black N / 128, grey's phase step, purple's 4.12 step at normal clarity: 16 kHz
    // kept, 32 kHz read) times the speed-up, over its steps at the key alone
    auto leftover = [&] (Kind k, RecordSpeed s, double key = 0.0, machine::Clarity clarity = machine::Clarity::normal) {
        const double up = machine::speedUp (k, s, clarity), back = machine::speedBack (k, s);
        if (k == Kind::black)
            return cents (machine::black::step (key + back) * up / machine::black::step (key));
        if (k == Kind::grey)
            return cents ((double) machine::grey::step (key + back) * up / (double) machine::grey::step (key));
        const double p = std::pow (2.0, key / 12.0), perTick = machine::storeRate (k, clarity) / machine::purpleRate;
        return cents (machine::gauss::step (perTick * p / up) * up / (double) machine::gauss::step (perTick * p));
    };
    {
        bool codes = true;
        for (int k = 0; k < 4; ++k)
            for (int c = 0; c < 3; ++c)
                for (int s = 0; s < 3; ++s)
                {
                    const auto kind = (Kind) k;
                    const uint8_t code = machine::copyCode (kind, (machine::Clarity) c, speeds[s]);
                    codes = codes && machine::kindOf (code) == kind
                            && machine::speedOf (code) == (kind == Kind::clean ? RecordSpeed::normal : speeds[s])
                            && machine::clarityOf (code) == (kind == Kind::purple ? (machine::Clarity) c : machine::Clarity::clear);
                }
        const bool steps = machine::black::step (machine::speedBack (Kind::black, RecordSpeed::at45)) == 96
                           && machine::black::step (machine::speedBack (Kind::black, RecordSpeed::at78)) == 54
                           && machine::grey::step (machine::speedBack (Kind::grey, RecordSpeed::at45)) == 48533
                           && machine::grey::step (machine::speedBack (Kind::grey, RecordSpeed::at78)) == 28036
                           && machine::gauss::step (0.5 / machine::speedUp (Kind::purple, RecordSpeed::at45)) == 1536
                           && machine::gauss::step (0.5 / machine::speedUp (Kind::purple, RecordSpeed::at78)) == 875
                           && machine::gauss::step (0.25 / machine::speedUp (Kind::purple, RecordSpeed::at78, machine::Clarity::muffled)) == 438
                           && machine::speedUp (Kind::clean, RecordSpeed::at78) == 1.0 && machine::speedBack (Kind::purple, RecordSpeed::at78) == 0.0;
        // 0.5.0 (after the record speed's first build): 78 is recorded at the factor the machine's step gives back
        // exactly (black 128 / 54 for 2.34 had left 22 cents; grey 1.8, purple muffled 1.6), so only grey's 45 (0.4 c) is left
        std::string left;
        double worst = 0.0;
        for (int k = 0; k < 3; ++k)
        {
            left += fmt (" %s %+.2f / %+.2f;", kindNames[k], leftover (kinds[k], RecordSpeed::at45), leftover (kinds[k], RecordSpeed::at78));
            for (int c = 0; c < 3; ++c)
                for (int s = 1; s < 3; ++s)
                    if (! (kinds[k] == Kind::grey && s == 1))
                        worst = std::max (worst, std::abs (leftover (kinds[k], speeds[s], 0.0, (machine::Clarity) c)));
        }
        left += fmt (" purple muffled 78 %+.2f; black 78 up %.5f", leftover (Kind::purple, RecordSpeed::at78, 0.0, machine::Clarity::muffled),
                     machine::speedUp (Kind::black, RecordSpeed::at78));
        check (codes && steps && worst < 1e-6 && std::abs (leftover (Kind::grey, RecordSpeed::at45)) < 1.0
                   && std::abs (machine::speedUp (Kind::black, RecordSpeed::at78) - 128.0 / 54.0) < 1e-12,
               "record speed: the copy's code keeps it, the machines' steps give it back (black N 96 and 54, nothing left at 78)",
               "cents left at 45 / 78:" + left);
    }

    // one note of the whole sample on pad 0 (hiss off), after the copy (and the bakes) are made; a key: a keys-mode
    // note that many semitones up, played as a bounce (it waits for its bake)
    auto note = [&] (const Audio& src, SampleInfo info, int64_t frames, double key = 0.0) {
        Rig rig (src, sr);
        rig.engine.setHiss (false);
        rig.engine.setSampleInfo (info);
        rig.engine.setRegion (0, 0, src.frames());
        rig.engine.setPadParams (0, PadParams());
        rig.settle();
        if (key != 0.0)
        {
            rig.engine.setNonRealtime (true);
            return rig.run ({ { 0, 0, -1, 1.0f, 60 + (int) key, key, true } }, frames, 512);
        }
        return rig.run ({ { 0, 0, -1 } }, frames, 512);
    };
    // the tone's frequency near `near`: the peak bin and its neighbours (exact for a Hann window)
    auto peakHz = [] (const Audio& a, int64_t from, double near) {
        const Lines l = lines (a, from, near);
        size_t peak = 1;
        for (size_t k = 1; k + 1 < l.p.size(); ++k)
            if (std::abs ((double) k * l.binHz - near) < 0.1 * near && l.p[k] > l.p[peak])
                peak = k;
        const double a0 = std::sqrt (l.p[peak - 1]), a1 = std::sqrt (l.p[peak]), a2 = std::sqrt (l.p[peak + 1]);
        return ((double) peak + 2.0 * (a2 - a0) / (a0 + 2.0 * a1 + a2)) * l.binHz;
    };
    auto lastLoud = [] (const Audio& a) {
        for (int64_t i = a.frames() - 1; i >= 0; --i)
            if (std::abs (a.data[0][(size_t) i]) > 1e-2f)
                return i;
        return (int64_t) -1;
    };

    // key and tempo: a 1 kHz tone of 3 s, its pitch (the peak) and its length at 45 and 78 against normal. classic:
    // pitch and time move together by what the machine's steps leave (one copy for every note); stretch (0.8 speed):
    // each bake is recorded at the speed that makes the steps give exactly what they give at normal, so pitch and
    // length are the same. keys: a note +5, in classic and in stretch
    {
        const Audio tone = sine (sr, 3.0, 1000.0, 0.5);
        for (int mode = 0; mode < 4; ++mode)
            for (int k = 0; k < 3; ++k)
            {
                const bool stretched = mode == 1 || mode == 3;
                SampleInfo s;
                s.mode = stretched ? Mode::stretch : Mode::classic;
                s.sync = false;
                s.speed = stretched ? 0.8 : 1.0;
                s.loop = false;
                s.machine.kind = kinds[k];
                const double key = mode >= 2 ? 5.0 : 0.0;
                const auto frames = (int64_t) (sr * (stretched ? 4.4 : 3.6));
                const double near = 1000.0 * std::pow (2.0, key / 12.0);
                double hz[3] {}, len[3] {};
                for (int sp = 0; sp < 3; ++sp)
                {
                    s.machine.speed = speeds[sp];
                    const Audio out = note (tone, s, frames, key);
                    hz[sp] = peakHz (out, 8192, near);
                    len[sp] = (double) lastLoud (out);
                }
                bool ok = len[0] > 0.0;
                std::string detail = fmt ("normal %.3f Hz, %.0f frames;", hz[0], len[0]);
                for (int sp = 1; sp < 3; ++sp)
                {
                    // (black's melody notes play exact: nothing left from its steps)
                    const bool exactNote = key != 0.0 && kinds[k] == Kind::black && Engine::melodyExactDefault;
                    const double want = stretched || exactNote ? 0.0 : leftover (kinds[k], speeds[sp], key);
                    const double pitch = cents (hz[sp] / hz[0]), tempo = cents (len[0] / len[sp]);
                    ok = ok && std::abs (pitch - want) < 0.3 && std::abs (tempo - want) < 1.0;
                    detail += fmt (" %s: pitch %+.2f c, tempo %+.2f c (want %+.2f);", speedNames[sp], pitch, tempo, want);
                }
                const char* modeName = mode == 0 ? "classic" : (mode == 1 ? "stretch" : (mode == 2 ? "keys +5 classic" : "keys +5 stretch"));
                check (ok, fmt ("record speed, %s, %s: 45 and 78 keep the key and the tempo", modeName, kindNames[k]), detail);
            }
    }
    // what changes: the band the machine keeps falls by the speed-up, and the read steps through fewer samples. Tones
    // through classic at each speed, their level against clean (dB) and the strongest line beside them. The reference
    // model (the circuits folder's ref, the same tones sped up with a polyphase resampler; 2026-10-16) gives the same
    // to 0.1 dB: black 11 kHz at 45 -36.6, 6 kHz at 78 -23.6 (at 2.34; at 128 / 54 since the 0.5.0 fix: 5.5 kHz -6.9,
    // 6 kHz -27.0, 7 kHz -89.7); grey 12 kHz at 45 -3.6, 8 kHz at 78 -9.9 (at 2.34); the lines under 1 kHz black -25.4
    // (45) and -22.3 (78), grey -70.2 (45), under 8 kHz grey -19.9 (45)
    {
        SampleInfo s;
        s.mode = Mode::classic;
        s.loop = false;
        const int64_t from = 8192;
        struct Probe
        {
            Kind kind;
            int speed;
            double hz, lo, hi;  // the tone's level within [lo, hi] dB against clean
            bool spur;          // or the strongest line beside it within [lo, hi] dB of the tone
        };
        const Probe probes[] = {
            { Kind::black, 0, 13000.0, -8.0, 0.0, false },     { Kind::black, 0, 16000.0, -200.0, -50.0, false },
            { Kind::black, 1, 10000.0, -14.0, 0.0, false },    { Kind::black, 1, 11000.0, -39.5, -33.5, false },
            { Kind::black, 1, 12000.0, -200.0, -55.0, false }, { Kind::black, 2, 5500.0, -8.0, 0.0, false },
            { Kind::black, 2, 6000.0, -30.0, -24.0, false },   { Kind::black, 2, 7000.0, -200.0, -65.0, false },
            { Kind::black, 1, 1000.0, -28.5, -22.5, true },    { Kind::black, 2, 1000.0, -25.5, -19.5, true },
            { Kind::grey, 0, 18000.0, -3.0, 1.0, false },      { Kind::grey, 1, 13000.0, -6.0, 0.0, false },
            { Kind::grey, 1, 12000.0, -5.2, -2.2, false },     { Kind::grey, 1, 16000.0, -200.0, -50.0, false },
            { Kind::grey, 2, 8000.0, -12.0, -8.0, false },     { Kind::grey, 2, 9000.0, -200.0, -38.0, false },
            { Kind::grey, 1, 1000.0, -74.0, -66.0, true },     { Kind::grey, 1, 8000.0, -23.0, -17.0, true },
        };
        for (int k = 0; k < 2; ++k)
            for (bool spur : { false, true })
            {
                bool ok = true;
                std::string detail;
                for (const auto& pr : probes)
                {
                    if (pr.kind != kinds[k] || pr.spur != spur)
                        continue;
                    const Audio tone = sine (sr, 1.6, pr.hz, 0.5);
                    SampleInfo c = s;
                    c.machine.kind = Kind::clean;
                    s.machine.kind = pr.kind;
                    s.machine.speed = speeds[pr.speed];
                    // (where the tone comes out: the cents the steps leave)
                    const double at = pr.hz * std::pow (2.0, leftover (pr.kind, speeds[pr.speed]) / 1200.0);
                    const Lines l = lines (note (tone, s, from + 65536), from, at);
                    const double v = spur ? l.spurDb() : l.toneDb() - lines (note (tone, c, from + 65536), from, pr.hz).toneDb();
                    ok = ok && v >= pr.lo && v <= pr.hi;
                    detail += spur ? fmt (" %s: %.0f Hz %.1f dB (at %.0f Hz);", speedNames[pr.speed], pr.hz, v, l.spurHz)
                                   : fmt (" %s: %.0f Hz %.1f dB;", speedNames[pr.speed], pr.hz, v);
                }
                check (ok, spur ? fmt ("record speed, %s: the lines beside a tone at 45 and 78, as the reference model", kindNames[k])
                                : fmt ("record speed, %s: the top end falls at 45 and 78, as the reference model", kindNames[k]),
                       detail);
            }
    }
    {
        // a new record speed under a sounding note: it plays on at the old one until the new copy is made, then
        // crossfades to it (no step bigger than either alone); afterwards it differs from what it was
        const Audio loop = testLoop (sr, 4.0);
        SampleInfo s;
        s.mode = Mode::classic;
        s.loop = true;
        s.machine.kind = Kind::black;
        s.machine.speed = RecordSpeed::at45;
        PadParams held;
        held.play = Play::loop;
        auto maxStep = [] (const Audio& a, int64_t f0, int64_t f1) {
            double m = 0.0;
            for (int ch = 0; ch < 2; ++ch)
                for (int64_t i = std::max<int64_t> (1, f0); i < f1; ++i)
                    m = std::max (m, (double) std::abs (a.data[(size_t) ch][(size_t) i] - a.data[(size_t) ch][(size_t) i - 1]));
            return m;
        };
        auto run = [&] (RecordSpeed second) {
            Rig rig (loop, sr);
            rig.engine.setSampleInfo (s);
            rig.engine.setRegion (0, 0, loop.frames());
            rig.engine.setPadParams (0, held);
            rig.settle();
            Audio out = rig.run ({ { 0, 100, -1 } }, 24000, 512);
            SampleInfo t = s;
            t.machine.speed = second;
            rig.engine.setSampleInfo (t);
            const Audio b = rig.run ({}, 512, 512);  // asks for the new copy
            rig.engine.waitUntilBaked (30.0);
            const Audio c = rig.run ({}, 24000, 512);
            for (size_t ch = 0; ch < 2; ++ch)
            {
                out.data[ch].insert (out.data[ch].end(), b.data[ch].begin(), b.data[ch].end());
                out.data[ch].insert (out.data[ch].end(), c.data[ch].begin(), c.data[ch].end());
            }
            return out;
        };
        const Audio changed = run (RecordSpeed::at78), stays = run (RecordSpeed::at45);
        const double step = maxStep (changed, 24000, 25000), ownSteps = maxStep (stays, 24000, 25000);
        const double differs = diffFrom (changed, stays, 26000, 48000);
        check (step < 1.5 * ownSteps && differs > 1e-2 && peakFrom (changed, 24000) > 0.05,
               "record speed: a new one under a sounding note, crossfaded to it",
               fmt ("largest step %.3f (at 45 alone %.3f), after it differs by %.3f", step, ownSteps, differs));
    }
    phraseChecks (Kind::black, machine::Clarity::normal, "black at 78", true, RecordSpeed::at78);
    phraseChecks (Kind::grey, machine::Clarity::normal, "grey at 45", false, RecordSpeed::at45);
    phraseChecks (Kind::purple, machine::Clarity::muffled, "purple at 78", false, RecordSpeed::at78);
}

// --- black's melody notes at their exact pitch (0.5.0) -------------------------------------------------------------

// the frequency of the tone near `near` in a's first channel from `from` (the peak bin and its neighbours, exact for a
// Hann window)
double toneHz (const Audio& a, int64_t from, double near, int size = 65536)
{
    const Lines l = lines (a, from, near, size);
    size_t peak = 1;
    for (size_t k = 1; k + 1 < l.p.size(); ++k)
        if (std::abs ((double) k * l.binHz - near) < 0.1 * near && l.p[k] > l.p[peak])
            peak = k;
    const double a0 = std::sqrt (l.p[peak - 1]), a1 = std::sqrt (l.p[peak]), a2 = std::sqrt (l.p[peak + 1]);
    return ((double) peak + 2.0 * (a2 - a0) / (a0 + 2.0 * a1 + a2)) * l.binHz;
}

// black reads with an address counter that steps N / 128 samples a tick (N even, the measured table for -8 .. +7): a
// melody note away from the root lands up to 27 cents off an octave down and about 50 two octaves down. Melody notes
// (Event::keys) play at their exact pitch with a 20-bit phase step (Engine::setMelodyExact, on by default); pads mode
// and the key knob keep the grid; the key chip's cents follow whichever plays (machine::pitchCents)
// black's melody pitch (멜로디 음정, 0.5.0): a choice in the engine's settings (machine::Melody). exact: every melody
// note at its pitch; machine: every one on the N / 128 grid (the measured table -8 .. +7, the even-N rule further);
// machine range: the grid for whole semitones -8 .. +7 from the sample's pitch, exact for the rest and for any cents.
// Repitch and keep tempo alike; pads mode keeps the grid whatever the choice; the chip's cents (pitchCents) agree
void melodyPitchChecks()
{
    using machine::Kind;
    using machine::RecordSpeed;
    using machine::Clarity;
    using machine::Melody;
    std::printf ("\n== machines: black's melody pitch (exact, machine, machine range)\n");
    const double sr = 48000.0;
    auto cents = [] (double ratio) { return 1200.0 * std::log2 (ratio); };
    const char* names[] = { "exact", "machine", "machine range" };
    {
        // the rule itself: onGrid and the chip's cents per choice
        bool ok = true;
        for (int st = -30; st <= 14; ++st)
            for (double c : { 0.0, 0.3 })
            {
                const double x = st + c;
                const bool table = c == 0.0 && st >= -8 && st <= 7;
                ok = ok && ! machine::black::onGrid (Melody::exact, x) && machine::black::onGrid (Melody::machine, x)
                     && machine::black::onGrid (Melody::range, x) == table;
                const double grid = machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, x, false, false);
                const double exact = machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, x, true, false);
                ok = ok && machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, x, Melody::exact, false) == exact
                     && machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, x, Melody::machine, false) == grid
                     && machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, x, Melody::range, false) == (table ? grid : exact);
            }
        ok = ok && ! machine::black::onGrid (Melody::range, std::nan ("")) && machine::black::onGrid (Melody::range, -8.0)
             && ! machine::black::onGrid (Melody::range, -8.0000001 - 1e-5) && machine::black::onGrid (Melody::range, 7.0)
             && ! machine::black::onGrid (Melody::range, 8.0) && machine::Settings().melody == Melody::exact
             && machine::pitchCents (Kind::grey, Clarity::normal, RecordSpeed::normal, -13.0, Melody::exact, false)
                    == machine::pitchCents (Kind::grey, Clarity::normal, RecordSpeed::normal, -13.0, false, false);
        check (ok, "melody pitch: the grid per choice (range: whole semitones -8 .. +7 only), the chip's cents follow it, exact by default",
               fmt ("-13 st: grid %+.1f c; -8 table %+.1f c; grey unaffected",
                    machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, -13.0, Melody::machine, false),
                    machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, -8.0, Melody::range, false)));
    }
    // a 1 kHz tone, the key knob at -1; melody notes an octave and two down (-13 and -25 from the sample), at -7 (-8: the
    // table's end), at the root (-1), +5 and +8 (+7, the table's top) and +9 (+8: past it); one more with the key at -1 and
    // 30 cents (no whole semitone anywhere: range is exact)
    const Audio tone = sine (sr, 2.5, 1000.0, 0.5);
    struct Case { int t; double cents; };
    const Case cases[] = { { -24, 0.0 }, { -12, 0.0 }, { -7, 0.0 }, { 0, 0.0 }, { 5, 0.0 }, { 8, 0.0 }, { 9, 0.0 }, { -12, 30.0 }, { 0, 30.0 } };
    for (int stretched = 0; stretched < 2; ++stretched)
        for (int m = 0; m < 3; ++m)
        {
            bool ok = true;
            std::string detail;
            for (const Case& k : cases)
            {
                SampleInfo s;
                s.mode = stretched ? Mode::stretch : Mode::classic;
                s.sync = false;
                s.speed = stretched ? 0.8 : 1.0;
                s.loop = false;
                s.key = -1.0;
                s.cents = k.cents;
                s.machine.kind = Kind::black;
                s.machine.melody = (Melody) m;
                Rig rig (tone, sr);
                rig.engine.setHiss (false);
                rig.engine.setSampleInfo (s);
                rig.engine.setRegion (0, 0, tone.frames());
                rig.engine.setPadParams (0, PadParams());
                rig.settle();
                rig.engine.setNonRealtime (true);
                const double st = k.t - 1.0 + k.cents / 100.0;
                const double want = 1000.0 * std::pow (2.0, st / 12.0);
                const Audio out = rig.run ({ { 0, 0, -1, 1.0f, 60 + k.t, (double) k.t, true } }, 8192 + 65536, 512);
                const double err = cents (toneHz (out, 8192, want) / want);
                const double expect = machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, st, (Melody) m, stretched != 0);
                const bool grid = machine::black::onGrid ((Melody) m, st);
                ok = ok && std::isfinite (err) && std::abs (err - expect) < 0.3 && (grid || std::abs (err) < 0.3);
                if (k.cents == 0.0 && (k.t == -24 || k.t == -12 || k.t == -7 || k.t == 9))
                    detail += fmt (" %+d: %+.2f c (%s);", k.t, err, grid ? "grid" : "exact");
            }
            check (ok, fmt ("black melody pitch %s, %s: notes where the choice puts them", names[m], stretched ? "keep tempo" : "repitch"), detail);
        }
    {
        // pads mode keeps the grid whatever the choice: a slice tuned -13 and one tuned -1 (pitch knob, no keys flag)
        bool ok = true;
        std::string detail;
        for (int m = 0; m < 3; ++m)
            for (double tune : { -13.0, -1.0 })
            {
                SampleInfo s;
                s.mode = Mode::classic;
                s.loop = false;
                s.machine.kind = Kind::black;
                s.machine.melody = (Melody) m;
                Rig rig (tone, sr);
                rig.engine.setHiss (false);
                rig.engine.setSampleInfo (s);
                rig.engine.setRegion (0, 0, tone.frames());
                PadParams p;
                p.tune = tune;
                rig.engine.setPadParams (0, p);
                rig.settle();
                const double want = 1000.0 * std::pow (2.0, tune / 12.0);
                const double err = cents (toneHz (rig.run ({ { 0, 0, -1 } }, 8192 + 65536, 512), 8192, want) / want);
                const double grid = machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, tune, false, false);
                ok = ok && std::abs (err - grid) < 0.3;
                if (tune == -13.0)
                    detail += fmt (" %s: %+.2f c;", names[m], err);
            }
        check (ok, "black melody pitch: pads mode keeps the grid under every choice", detail);
    }
    {
        // switched while a melody note holds: the next note follows (the read is set when a note starts and as it plays)
        SampleInfo s;
        s.mode = Mode::classic;
        s.loop = false;
        s.machine.kind = Kind::black;
        Rig rig (tone, sr);
        rig.engine.setHiss (false);
        rig.engine.setSampleInfo (s);
        rig.engine.setRegion (0, 0, tone.frames());
        rig.engine.setPadParams (0, PadParams());
        rig.settle();
        const double want = 1000.0 * std::pow (2.0, -13.0 / 12.0);
        const double a = cents (toneHz (rig.run ({ { 0, 0, -1, 1.0f, 47, -13.0, true } }, 8192 + 65536, 512), 8192, want) / want);
        s.machine.melody = Melody::machine;
        rig.engine.setSampleInfo (s);
        const double b = cents (toneHz (rig.run ({ { 0, 0, -1, 1.0f, 47, -13.0, true } }, 8192 + 65536, 512), 8192, want) / want);
        const double grid = machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, -13.0, false, false);
        check (std::abs (a) < 0.3 && std::abs (b - grid) < 0.3, "black melody pitch: a change reaches the next note",
               fmt ("exact %+.2f c, then machine %+.2f c (grid %+.2f)", a, b, grid));
    }
}

void melodyExactChecks()
{
    using machine::Kind;
    using machine::RecordSpeed;
    using machine::Clarity;
    std::printf ("\n== machines: black's melody notes at their exact pitch\n");
    const double sr = 48000.0;
    auto cents = [] (double ratio) { return 1200.0 * std::log2 (ratio); };
    {
        // the grid's cents (what the chip adds): -1 st is N 122 (+16.8 c), -12 N 64 (0), -13 N 60 (-11.9 c); an exact note
        // none; at 78 the copy is recorded so tune 0 is exact, a bake leaves what normal leaves
        auto pc = [] (double st, bool exact, bool bake = false, RecordSpeed sp = RecordSpeed::normal) {
            return machine::pitchCents (Kind::black, Clarity::normal, sp, st, exact, bake);
        };
        double worst1 = 0.0, worst2 = 0.0, worstExact = 0.0;
        for (int st = -24; st <= 12; ++st)
        {
            (st >= -12 ? worst1 : worst2) = std::max (st >= -12 ? worst1 : worst2, std::abs (pc (st, false)));
            for (int sp = 0; sp < 3; ++sp)
                worstExact = std::max (worstExact, std::abs (pc (st, true, false, (RecordSpeed) sp)));
        }
        const bool grid = std::abs (pc (-1, false) - (cents (122.0 / 128.0) + 100.0)) < 1e-9 && std::abs (pc (-12, false)) < 1e-9
                          && std::abs (pc (-13, false) - (cents (60.0 / 128.0) + 1300.0)) < 1e-9 && std::abs (pc (0, false, false, RecordSpeed::at78)) < 1e-9
                          && std::abs (pc (-1, false, true, RecordSpeed::at78) - pc (-1, false)) < 1e-9;
        check (grid && worstExact < 0.02 && worst1 > 20.0 && worst2 > 20.0
                   && std::abs (machine::pitchCents (Kind::clean, Clarity::normal, RecordSpeed::normal, -7.0, false, false)) < 1e-12,
               "black's grid: the cents a note leaves (pitchCents), none when exact",
               fmt ("-1 st %+.1f c, -13 %+.1f; worst -12 .. +12 %.1f, -24 .. -13 %.1f; exact %.3f", pc (-1, false), pc (-13, false), worst1,
                    worst2, worstExact));
    }
    // a 1 kHz tone; the key knob at -1 (N 122 on the grid); melody notes at their transposes, in repitch and in keep
    // tempo (0.8), with exact notes on and off; and a pads-mode slice tuned by as much (keys = false)
    const Audio tone = sine (sr, 2.5, 1000.0, 0.5);
    const int transposes[] = { -24, -19, -13, -1, 0, 5 };
    for (int stretched = 0; stretched < 2; ++stretched)
        for (int exact = 1; exact >= 0; --exact)
        {
            double worst = 0.0;
            std::string detail;
            bool ok = true;
            for (int t : transposes)
            {
                SampleInfo s;
                s.mode = stretched ? Mode::stretch : Mode::classic;
                s.sync = false;
                s.speed = stretched ? 0.8 : 1.0;
                s.loop = false;
                s.key = -1.0;
                s.machine.kind = Kind::black;
                Rig rig (tone, sr);
                rig.engine.setHiss (false);
                rig.engine.setMelodyExact (exact != 0);
                rig.engine.setSampleInfo (s);
                rig.engine.setRegion (0, 0, tone.frames());
                rig.engine.setPadParams (0, PadParams());
                rig.settle();
                rig.engine.setNonRealtime (true);  // (a keep-tempo note waits for its bake)
                const double want = 1000.0 * std::pow (2.0, (t - 1.0) / 12.0);
                const Audio out = rig.run ({ { 0, 0, -1, 1.0f, 60 + t, (double) t, true } }, 8192 + 65536, 512);
                const double err = cents (toneHz (out, 8192, want) / want);
                const double grid = machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, t - 1.0, false, stretched != 0);
                const double expect = exact ? 0.0 : grid;
                ok = ok && std::abs (err - expect) < 0.3;
                worst = std::max (worst, std::abs (err));
                if (t == -24 || t == -13 || t == -1)
                    detail += fmt (" %+d: %+.2f c (grid %+.1f);", t, err, grid);
            }
            check (ok, fmt ("black melody notes, %s, exact %s: %s", stretched ? "keep tempo" : "repitch", exact ? "on" : "off",
                            exact ? "at their pitch" : "on the grid"),
                   detail + fmt (" worst %.2f c", worst));
        }
    {
        // pads mode keeps the grid with exact notes on: a slice tuned -13 (N 60 with the key knob at 0) and the key knob
        // at -1 alone (N 122); a pads note with a transpose but no keys flag too
        SampleInfo s;
        s.mode = Mode::classic;
        s.loop = false;
        s.machine.kind = Kind::black;
        auto play = [&] (double key, double tune) {
            SampleInfo i = s;
            i.key = key;
            Rig rig (tone, sr);
            rig.engine.setHiss (false);
            rig.engine.setSampleInfo (i);
            rig.engine.setRegion (0, 0, tone.frames());
            PadParams p;
            p.tune = tune;
            rig.engine.setPadParams (0, p);
            rig.settle();
            const double want = 1000.0 * std::pow (2.0, (key + tune) / 12.0);
            return cents (toneHz (rig.run ({ { 0, 0, -1 } }, 8192 + 65536, 512), 8192, want) / want);
        };
        const double a = play (0.0, -13.0), b = play (-1.0, 0.0);
        const double ga = machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, -13.0, false, false);
        const double gb = machine::pitchCents (Kind::black, Clarity::normal, RecordSpeed::normal, -1.0, false, false);
        check (Engine::melodyExactDefault && std::abs (a - ga) < 0.3 && std::abs (b - gb) < 0.3,
               "black pads mode and the key knob keep the grid (exact notes on)",
               fmt ("slice -13: %+.2f c (grid %+.2f), key -1: %+.2f c (grid %+.2f)", a, ga, b, gb));
    }
    {
        // at 78, tune 0 is exact now in repitch (it was 22 cents low and 1.3 % slow): pitch and length against normal
        SampleInfo s;
        s.mode = Mode::classic;
        s.loop = false;
        s.machine.kind = Kind::black;
        double hz[2] {}, len[2] {};
        for (int k = 0; k < 2; ++k)
        {
            s.machine.speed = k == 0 ? RecordSpeed::normal : RecordSpeed::at78;
            Rig rig (tone, sr);
            rig.engine.setHiss (false);
            rig.engine.setSampleInfo (s);
            rig.engine.setRegion (0, 0, tone.frames());
            rig.engine.setPadParams (0, PadParams());
            rig.settle();
            const Audio out = rig.run ({ { 0, 0, -1 } }, (int64_t) (sr * 2.8), 512);
            hz[k] = toneHz (out, 8192, 1000.0);
            for (int64_t i = out.frames() - 1; i >= 0; --i)
                if (std::abs (out.data[0][(size_t) i]) > 1e-2f)
                {
                    len[k] = (double) i;
                    break;
                }
        }
        const double pitch = cents (hz[1] / hz[0]), tempo = cents (len[0] / len[1]);
        check (std::abs (pitch) < 0.3 && std::abs (tempo) < 1.0, "black at 78, repitch: tune 0 plays at normal's pitch and tempo",
               fmt ("pitch %+.2f c, tempo %+.2f c (was -22.3 c and 1.3 %% slow)", pitch, tempo));
    }
}

// The circuits folder's 45 rpm listening files (listen/45rpm): the original, and black (output 7-8) and grey at normal
// and at 45, the reference model's renders (the original sped up with a polyphase resampler, recorded at the automatic
// level, played at -5 and -5.2 st). The engine plays the original through each, its own way (the speed-up inside its
// record path), compared with the sign turned (the references keep the front end's inversion): over the whole band
// and to 20 kHz (the references keep the images to 24 kHz, the engine's output rolls off from about 21 kHz)
void recordSpeedReferences (const std::string& folder)
{
    using machine::Kind;
    using machine::RecordSpeed;
    namespace fs = std::filesystem;
    const std::string dir = folder + "/listen/45rpm";
    std::printf ("\n== machines: the record speed against the 45 rpm references (%s)\n", dir.c_str());
    std::string original;
    struct File
    {
        Kind kind;
        RecordSpeed speed;
        std::string path, name;
    };
    std::vector<File> files;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator (dir, ec))
    {
        const std::string name = e.path().filename().string();
        if (e.path().extension() != ".wav")
            continue;
        if (name.find ("original") != std::string::npos)
            original = e.path().string();
        else if (name.find ("black") != std::string::npos || name.find ("grey") != std::string::npos)
            files.push_back ({ name.find ("black") != std::string::npos ? Kind::black : Kind::grey,
                               name.find ("45") != std::string::npos ? RecordSpeed::at45 : RecordSpeed::normal, e.path().string(), name });
    }
    std::sort (files.begin(), files.end(), [] (const File& a, const File& b) { return a.name < b.name; });
    const Wav src = readWav (original);
    if (src.ch.empty() || files.size() != 4)
    {
        check (false, "record speed references: the original and four renders", "not found in " + dir);
        return;
    }
    const double sr = 48000.0;
    Audio audio (2, src.frames(), sr);
    for (int64_t i = 0; i < src.frames(); ++i)
        audio.data[0][(size_t) i] = audio.data[1][(size_t) i] = (float) src.ch[0][(size_t) i];
    // the difference against the reference's level (dB), each limit about 3 dB over what the engine gives (2026-10-16):
    // black -42 over the whole band (the images), -87.5 to 20 kHz at normal and -77 at 45 (the two resamplers differ:
    // the reference's polyphase filter, the engine's record path; its codes are no longer all the same); grey -71 and
    // -65.5
    struct Limit
    {
        Kind kind;
        RecordSpeed speed;
        double full, band;
    };
    const Limit limits[] = { { Kind::black, RecordSpeed::normal, -38.0, -84.0 }, { Kind::black, RecordSpeed::at45, -38.0, -74.0 },
                             { Kind::grey, RecordSpeed::normal, -67.0, -68.0 }, { Kind::grey, RecordSpeed::at45, -62.0, -62.0 } };
    for (const auto& f : files)
    {
        Rig rig (audio, sr);
        rig.engine.setHiss (false);
        rig.engine.setDeclick (false);
        SampleInfo info;
        info.mode = Mode::classic;
        info.loop = false;
        info.machine.kind = f.kind;
        info.machine.speed = f.speed;
        rig.engine.setSampleInfo (info);
        PadParams p;
        p.attack = 0.0;
        rig.engine.setRegion (0, 0, audio.frames());
        rig.engine.setPadParams (0, p);
        rig.settle();
        const Wav w = readWav (f.path);
        const Audio out = rig.run ({ { 0, 0, -1 } }, w.frames(), 512);
        std::vector<double> ref = w.ch[0], got ((size_t) out.frames());
        for (double& v : ref)
            v = -v;
        for (size_t i = 0; i < got.size(); ++i)
            got[i] = out.data[0][i];
        // the whole file, and where the two line up: without the last half second (the original is cut off at full
        // level there; the engine fades a note's end over 0.1 ms where the reference stops)
        const MarkDiff whole = markDiff (ref, got, { 0.0 }, 0, -1);
        ref.resize (ref.size() - 24000);
        got.resize (ref.size());
        const MarkDiff m = markDiff (ref, got, { 0.0 }, 0, -1);
        double lim = 0.0, limBand = 0.0;
        for (const auto& l : limits)
            if (l.kind == f.kind && l.speed == f.speed)
            {
                lim = l.full;
                limBand = l.band;
            }
        check (m.full <= lim && m.band <= limBand, "record speed: " + f.name + " through the engine as the reference",
               fmt ("difference %.1f dB over the whole band, %.1f dB to 20 kHz (with the end: %.1f / %.1f)", m.full, m.band, whole.full, whole.band));
    }
}

// the drum switch's first guess from the folder and file names, Korean words composed (NFC) and decomposed (NFD,
// as macOS hands Finder's names over)
// --- the dice chop (0.5.0) ------------------------------------------------------------------------------------

// a drum-like loop: 2 s, a loud hit every quarter second and a soft one between (decaying 180 Hz tones and a click
// of noise), so the hits have clear ranks and the waveform clear zero crossings
Audio diceLoop (double sr = 48000.0)
{
    Audio a (2, (int64_t) (2.0 * sr), sr);
    dice::Random noise (7);
    for (int k = 0; k < 16; ++k)
    {
        const auto at = (int64_t) std::llround (k * 0.125 * sr);
        const float amp = k % 2 == 0 ? 0.9f : (k % 4 == 1 ? 0.3f : 0.18f);
        for (int64_t i = 0; i < (int64_t) (0.11 * sr) && at + i < a.frames(); ++i)
        {
            const double t = (double) i / sr;
            const float env = amp * (float) std::exp (-t * 30.0);
            const float click = i < 96 ? (float) (noise.unit() * 2.0 - 1.0) * amp : 0.0f;
            const float v = env * (float) std::sin (2.0 * std::numbers::pi * 180.0 * t) + click;
            a.data[0][(size_t) (at + i)] += v;
            a.data[1][(size_t) (at + i)] += 0.8f * v;
        }
    }
    return a;
}

bool crossingAt (const Audio& a, int64_t p)
{
    auto sum = [&] (int64_t i) { return a.data[0][(size_t) i] + a.data[1][(size_t) i]; };
    auto cross = [&] (int64_t i) {  // between i - 1 and i
        if (i < 1 || i >= a.frames())
            return false;
        const float x = sum (i - 1), y = sum (i);
        return (x <= 0.0f && y >= 0.0f) || (x >= 0.0f && y <= 0.0f);
    };
    return cross (p) || cross (p + 1);
}

void diceChecks()
{
    std::printf ("\n== dice chop\n");
    const double sr = 48000.0;
    const auto audio = diceLoop (sr);
    const auto hits = slicer::transients (audio, 1.0);
    const auto near = (int64_t) (0.01 * sr);
    dice::Request base;
    base.rangeStart = 0;
    base.rangeEnd = audio.frames();
    base.slices = 8;
    base.hits = hits;
    base.sampleRate = sr;
    base.audio = &audio;
    auto with = [&] (double chaos, uint64_t seed) {
        auto r = base;
        r.chaos = chaos;
        r.seed = seed;
        return r;
    };
    auto onHit = [&] (int64_t p, const std::vector<slicer::Hit>& among) {
        for (auto& h : among)
            if (p <= h.start + near && p >= h.start - near)
                return true;
        return false;
    };
    check (hits.size() >= 12, "the test loop has its hits", fmt ("%d hits", (int) hits.size()));

    // same request, same chop; another seed, another chop
    {
        bool same = true, differs = false;
        for (double chaos : { 0.0, 0.3, 0.5, 0.8, 1.0 })
        {
            const auto a = dice::choose (with (chaos, 42)), b = dice::choose (with (chaos, 42));
            same = same && a == b;
            for (uint64_t seed = 1; seed < 6 && ! differs; ++seed)
                differs = dice::choose (with (chaos, seed)) != a;
        }
        check (same, "same seed, chaos and sample: the same starts");
        check (differs, "another seed: other starts");
    }

    // the slice count and slice 1 at the range's start, at every chaos
    {
        bool ok = true;
        std::string bad;
        for (int c = 0; c <= 10; ++c)
            for (uint64_t seed = 1; seed <= 8; ++seed)
            {
                const auto got = dice::choose (with (c / 10.0, seed));
                if (got.size() != 8 || got.front() != 0)
                {
                    ok = false;
                    bad = fmt ("chaos %d %%, seed %d: %d starts", c * 10, (int) seed, (int) got.size());
                }
            }
        check (ok, "8 slices asked: 8 starts, slice 1 at the start", bad);
    }

    // chaos 0: only the strongest hits (the top 1.5 x as many as it needs), spread out
    {
        auto ranked = hits;
        std::stable_sort (ranked.begin(), ranked.end(), [] (auto& a, auto& b) { return a.margin > b.margin; });
        ranked.erase (std::remove_if (ranked.begin(), ranked.end(), [&] (auto& h) { return h.start < near; }), ranked.end());
        const auto top = std::vector<slicer::Hit> (ranked.begin(), ranked.begin() + std::min<size_t> (ranked.size(), 11));
        bool strong = true;
        double widest = 0.0;
        for (uint64_t seed = 1; seed <= 20; ++seed)
        {
            auto got = dice::choose (with (0.0, seed));
            for (size_t i = 1; i < got.size(); ++i)
                strong = strong && onHit (got[i], top);
            std::sort (got.begin(), got.end());
            got.push_back (audio.frames());
            for (size_t i = 1; i < got.size(); ++i)
                widest = std::max (widest, (double) (got[i] - got[i - 1]) / sr);
        }
        check (strong, "chaos 0 %: every start on one of the strongest hits");
        // (an even slice: 0.25 s; the hits' margins do not rank every loud hit over every soft one)
        check (widest < 0.25 * 2.1, "chaos 0 %: fairly even (no slice over twice an even one)", fmt ("widest %.3f s", widest));
    }

    // 50 %: weaker hits too, still on hits; 100 %: anywhere
    {
        auto ranked = hits;
        std::stable_sort (ranked.begin(), ranked.end(), [] (auto& a, auto& b) { return a.margin > b.margin; });
        ranked.erase (std::remove_if (ranked.begin(), ranked.end(), [&] (auto& h) { return h.start < near; }), ranked.end());
        const auto top = std::vector<slicer::Hit> (ranked.begin(), ranked.begin() + std::min<size_t> (ranked.size(), 11));
        bool allOnHits = true, weaker = false;
        int onAny = 0, total = 0;
        for (uint64_t seed = 1; seed <= 20; ++seed)
        {
            const auto half = dice::choose (with (0.5, seed));
            for (size_t i = 1; i < half.size(); ++i)
            {
                allOnHits = allOnHits && onHit (half[i], hits);
                weaker = weaker || ! onHit (half[i], top);
            }
            const auto wild = dice::choose (with (1.0, seed));
            for (size_t i = 1; i < wild.size(); ++i, ++total)
                onAny += onHit (wild[i], hits) ? 1 : 0;
        }
        check (allOnHits && weaker, "chaos 50 %: on hits, weaker ones too", weaker ? "" : "never a weaker hit");
        check (onAny * 2 < total, "chaos 100 %: starts not tied to the hits", fmt ("%d of %d near a hit", onAny, total));
    }

    // every start but the range's own on a zero crossing, at every chaos; and at least minDistance apart
    {
        bool zero = true, apart = true;
        for (int c = 0; c <= 10; ++c)
            for (uint64_t seed = 1; seed <= 6; ++seed)
            {
                auto r = with (c / 10.0, seed);
                auto got = dice::choose (r);
                for (size_t i = 1; i < got.size(); ++i)
                    zero = zero && crossingAt (audio, got[i]);
                std::sort (got.begin(), got.end());
                for (size_t i = 1; i < got.size(); ++i)
                    apart = apart && got[i] - got[i - 1] >= r.minGap;
            }
        check (zero, "every new start on a zero crossing (100 % too)");
        check (apart, "starts at least the chop's gap apart");
    }

    // staying markers and skipped parts: none inside a skipped part, none near a staying marker, the count kept
    {
        auto r = with (0.6, 9);
        r.slices = 10;
        // a locked marker at 0.6 s; a skipped part from 1.0 s to 1.3 s (its two markers stay)
        const int64_t lockAt = (int64_t) (0.6 * sr), skipA = (int64_t) (1.0 * sr), skipB = (int64_t) (1.3 * sr);
        r.staying = { lockAt, skipA, skipB };
        r.skipped = { { skipA, skipB } };
        bool ok = true;
        int count = 0;
        for (uint64_t seed = 1; seed <= 12; ++seed)
        {
            r.seed = seed;
            r.chaos = (double) (seed % 4) / 3.0;
            const auto got = dice::choose (r);
            count = (int) got.size();
            const auto d = dice::minDistance (r);
            for (auto p : got)
            {
                ok = ok && ! (p >= skipA && p < skipB);
                for (auto s : r.staying)
                    ok = ok && std::abs (p - s) >= std::min<int64_t> (d, r.minGap);
            }
            // two of the ten slices are the staying ones (the lock, the skipped part's end)
            ok = ok && count == 8;
        }
        check (ok, "locks and skipped parts stay, the count kept", fmt ("%d new starts", count));
    }

    // no room: a range too short for its slices gives fewer starts (each still fits), and odd input is safe
    {
        auto r = with (0.5, 3);
        r.rangeStart = 1000;
        r.rangeEnd = 1000 + 64 * 20;  // room for 40 starts at most (32 frames apart)
        r.slices = 64;
        const auto got = dice::choose (r);
        auto sorted = got;
        std::sort (sorted.begin(), sorted.end());
        bool fits = ! got.empty() && (int) got.size() < 64;
        for (size_t i = 0; i < sorted.size(); ++i)
            fits = fits && sorted[i] >= r.rangeStart && sorted[i] < r.rangeEnd && (i == 0 || sorted[i] - sorted[i - 1] >= r.minGap);
        check (fits, "no room: fewer starts, each where it fits", fmt ("%d starts", (int) got.size()));
        auto odd = with (std::numeric_limits<double>::quiet_NaN(), 5);
        const auto nan = dice::choose (odd);
        odd.chaos = 0.0;
        odd.audio = nullptr;
        const auto noAudio = dice::choose (odd);
        dice::Request empty;
        check (nan == dice::choose (with (0.0, 5)) && noAudio.size() == 8 && dice::choose (empty).empty(),
               "NaN chaos is 0 %, no audio: no snap, an empty range: nothing");
    }

    // the zero crossing the magnet and the dice share: -1 never goes past pos
    {
        bool ok = true;
        const float* ch[2] { audio.channel (0), audio.channel (1) };
        for (int64_t p = 1000; p < audio.frames(); p += 4999)
        {
            const auto before = slicer::zeroCrossing (ch, 2, audio.frames(), p, near, -1);
            const auto either = slicer::zeroCrossing (ch, 2, audio.frames(), p, near, 0);
            ok = ok && before <= p && before >= p - near - 1 && std::abs (either - p) <= near + 1;
        }
        check (ok, "zero crossing: at or before, or the nearest, within 10 ms");
    }
}

// --- chop to MIDI (0.5.0) -------------------------------------------------------------------------------------

// a small reader of standard MIDI files, enough for what chopmidi::write makes (the first track)
struct ReadMidi
{
    bool ok = false;
    int format = -1, tracks = 0, division = 0, numerator = 0, denominator = 0;
    uint32_t micros = 0;  // the tempo event's microseconds a beat
    std::string name;
    struct N
    {
        int note = 0, velocity = 0;
        int64_t on = 0, off = -1;
    };
    std::vector<N> notes;  // in the order they start
    int64_t end = -1;      // the end of the track
};

ReadMidi readMidi (const std::vector<uint8_t>& b)
{
    ReadMidi m;
    size_t i = 0;
    auto u8 = [&] { return i < b.size() ? (int) b[i++] : -1; };
    auto u16 = [&] {
        const int hi = u8(), lo = u8();
        return (hi << 8) | lo;
    };
    auto u32 = [&] {
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k)
            v = (v << 8) | (uint32_t) (u8() & 0xff);
        return v;
    };
    auto varLen = [&] {
        uint32_t v = 0;
        int c = 0;
        do
        {
            c = u8();
            v = (v << 7) | (uint32_t) (c & 0x7f);
        } while (c >= 0x80);
        return v;
    };
    auto tag = [&] (const char* t) {
        const bool same = i + 4 <= b.size() && std::equal (t, t + 4, b.begin() + (long) i);
        i += 4;
        return same;
    };
    if (! tag ("MThd") || u32() != 6)
        return m;
    m.format = u16();
    m.tracks = u16();
    m.division = u16();
    if (! tag ("MTrk"))
        return m;
    // (the length first: "i + u32()" read i before or after u32 moved it, as the compiler pleased; clang on the Mac
    // read it before and put the end 4 bytes short, 0.5.1)
    const uint32_t trackBytes = u32();
    const size_t end = i + trackBytes;
    if (end > b.size())
        return m;
    int64_t tick = 0;
    std::map<int, size_t> open;
    while (i < end)
    {
        tick += varLen();
        const int status = u8();
        if (status == 0xff)
        {
            const int type = u8();
            const auto len = varLen();
            const std::vector<uint8_t> data (b.begin() + (long) i, b.begin() + (long) std::min (end, i + len));
            i += len;
            if (type == 0x03)
                m.name.assign (data.begin(), data.end());
            else if (type == 0x51 && data.size() == 3)
                m.micros = ((uint32_t) data[0] << 16) | ((uint32_t) data[1] << 8) | data[2];
            else if (type == 0x58 && data.size() == 4)
            {
                m.numerator = data[0];
                m.denominator = 1 << data[1];
            }
            else if (type == 0x2f)
            {
                m.end = tick;
                break;
            }
        }
        else if ((status & 0xf0) == 0x90 || (status & 0xf0) == 0x80)
        {
            const int note = u8(), velocity = u8();
            if ((status & 0xf0) == 0x90 && velocity > 0)
            {
                open[note] = m.notes.size();
                m.notes.push_back ({ note, velocity, tick, -1 });
            }
            else if (open.count (note) != 0)
            {
                m.notes[open[note]].off = tick;
                open.erase (note);
            }
        }
        else
            return m;  // nothing else is written
    }
    m.ok = m.end >= 0 && i == end && open.empty();
    return m;
}

void chopMidiChecks()
{
    std::printf ("\n== chop to MIDI\n");
    auto near = [] (double a, double b) { return std::abs (a - b) < 1.0e-9 * std::max (1.0, std::abs (b)); };
    SampleInfo loop;
    loop.bpm = 90.0;
    loop.loop = true;
    loop.mode = Mode::stretch;
    loop.speed = 0.75;

    // the timing rule, mode by mode: beats a second of the sample lasts, and the tempo they are counted at
    {
        auto synced = loop;
        synced.sync = true;
        bool same = true;
        for (double host : { 63.5, 90.0, 120.0, 140.0, 174.0 })
        {
            const auto t = chopmidi::timing (synced, host);
            same = same && near (t.beatsPerSecond, 90.0 / 60.0) && near (t.tempo, host);
        }
        check (same, "follow DAW tempo: the loop's own beats at any tempo", "1.5 beats a second of a 90 BPM loop");
        auto kept = loop;
        kept.sync = false;
        const auto a = chopmidi::timing (kept, 120.0), b = chopmidi::timing (kept, 100.0);
        check (near (a.beatsPerSecond, 120.0 / (60.0 * 0.75)) && near (b.beatsPerSecond, 100.0 / (60.0 * 0.75)) && near (a.tempo, 120.0),
               "keep tempo x0.75: the stretched loop, in beats at the DAW's tempo", fmt ("%.4f, %.4f", a.beatsPerSecond, b.beatsPerSecond));
        auto classic = loop;
        classic.mode = Mode::classic;
        classic.sync = true;  // repitch never follows the DAW
        classic.key = -5.0;
        classic.cents = 2.0;
        const double rate = std::pow (2.0, (-5.0 + 0.02) / 12.0);
        const auto c = chopmidi::timing (classic, 120.0);
        check (near (c.beatsPerSecond, 120.0 / (60.0 * rate)), "repitch -5 st +2 ct: time and pitch together, at the DAW's tempo",
               fmt ("%.4f beats a second", c.beatsPerSecond));
        // no tempo from the host: the loop's own as it plays (its beats); a one-shot: 120 BPM
        const auto none = chopmidi::timing (kept, 0.0);
        auto oneShot = kept;
        oneShot.loop = false;
        const auto shot = chopmidi::timing (oneShot, std::numeric_limits<double>::quiet_NaN());
        check (near (none.tempo, 67.5) && near (none.beatsPerSecond, 1.5) && near (shot.tempo, 120.0) && near (shot.beatsPerSecond, 120.0 / 45.0),
               "no host tempo: the loop's own as it plays; a one-shot: 120 BPM", fmt ("%.2f BPM, %.2f BPM", none.tempo, shot.tempo));
        // the voice's limits: x8 at most (a 20 BPM loop following 300 BPM plays at x8, not x15)
        auto slow = synced;
        slow.bpm = 20.0;
        const auto lim = chopmidi::timing (slow, 300.0);
        check (near (lim.beatsPerSecond, 300.0 / (60.0 * 8.0)), "the ratio's limits as the voice has them (x8)");
    }

    // the clip: slice n is firstNote + n - 1 in order, from the range's start, a skipped gap left empty, the ends
    // where the slices stop (a trim, an extension past the next start)
    chopmidi::Clip clip;
    clip.sampleRate = 48000.0;
    clip.rangeStart = 4800;            // 0.1 s in: beat 0
    clip.rangeEnd = 4800 + 4 * 48000;  // 4 s: 6 beats at 1.5 beats a second
    clip.firstNote = 60;
    clip.timing = { 120.0, 1.5 };
    clip.name = "dusty loop chop";
    clip.slices = { { 4800, 4800 + 24000 },            // 0.5 s: 0.75 beat
                    { 4800 + 24000, 4800 + 40000 },    // trimmed 8000 frames before the next start
                    { 4800 + 48000, 4800 + 100000 },   // after a skipped part, ringing on past the next start
                    { 4800 + 96000, 4800 + 192000 } }; // to the range's end
    {
        const auto n = chopmidi::notes (clip);
        auto ticks = [] (double seconds) { return (int64_t) std::llround (seconds * 1.5 * 960.0); };
        const bool order = n.size() == 4 && n[0].note == 60 && n[1].note == 61 && n[2].note == 62 && n[3].note == 63;
        const bool times = order && n[0].on == 0 && n[0].off == ticks (0.5) && n[1].on == ticks (0.5) && n[1].off == ticks (40000.0 / 48000.0)
                           && n[2].on == ticks (1.0) && n[2].off == ticks (100000.0 / 48000.0) && n[3].on == ticks (2.0) && n[3].off == ticks (4.0);
        check (order && times && chopmidi::length (clip) == 6 * 960,
               "notes: pad 1's note up, in order, from the range's start, gaps empty, ending where the slices stop",
               fmt ("%d notes, %lld ticks", (int) n.size(), (long long) chopmidi::length (clip)));
    }

    // the file read back: format 0, 960 a beat, the name, the tempo, 4/4, the same notes at 127, the end at the range's
    {
        const auto bytes = chopmidi::write (clip);
        const auto m = readMidi (bytes);
        const auto n = chopmidi::notes (clip);
        bool same = m.notes.size() == n.size();
        for (size_t k = 0; same && k < n.size(); ++k)
            same = m.notes[k].note == n[k].note && m.notes[k].on == n[k].on && m.notes[k].off == n[k].off && m.notes[k].velocity == 127;
        check (m.ok && m.format == 0 && m.tracks == 1 && m.division == 960 && m.name == clip.name && m.micros == 500000 && m.numerator == 4
                   && m.denominator == 4 && same && m.end == 6 * 960,
               "the file: format 0, its name, 120 BPM, 4/4, the notes at 127, the end at the range's end", fmt ("%d bytes", (int) bytes.size()));
    }

    // notes past 127 are left out (pad 1 high up); a long clip (delta times of several bytes); odd input stays whole
    {
        auto high = clip;
        high.firstNote = 125;
        high.slices.push_back ({ 4800 + 150000, 4800 + 192000 });
        const auto m = readMidi (chopmidi::write (high));
        const bool cut = m.ok && m.notes.size() == 3 && m.notes[0].note == 125 && m.notes[2].note == 127;
        auto longClip = clip;
        longClip.rangeEnd = 4800 + (int64_t) 600 * 48000;  // ten minutes: 864000 ticks
        longClip.slices = { { 4800, 4800 + 10 }, { 4800 + (int64_t) 299 * 48000, 4800 + (int64_t) 600 * 48000 } };
        const auto l = readMidi (chopmidi::write (longClip));
        const bool far = l.ok && l.end == 864000 && l.notes.size() == 2 && l.notes[0].off == 1 && l.notes[1].on == (int64_t) 299 * 1440;
        auto odd = clip;
        odd.sampleRate = std::numeric_limits<double>::quiet_NaN();
        odd.timing = { 0.0, std::numeric_limits<double>::infinity() };
        const auto o = readMidi (chopmidi::write (odd));
        check (cut, "notes past 127 are left out (pad 1 at 125: 125, 126, 127)");
        check (far, "a ten-minute range: long delta times read back; a 10-frame slice is still a tick long");
        check (o.ok && o.micros == 500000 && o.notes.size() == 4, "a NaN rate, no tempo: the file stays whole (120 BPM)");
    }
}

void guessChecks()
{
    std::printf ("\n== guesses\n");
    const std::string drumNfc = "\xEB\x93\x9C\xEB\x9F\xBC", breakNfc = "\xEB\xB8\x8C\xEB\xA0\x88\xEC\x9D\xB4\xED\x81\xAC";
    const std::string drumNfd = "\xE1\x84\x83\xE1\x85\xB3\xE1\x84\x85\xE1\x85\xA5\xE1\x86\xB7";
    const std::string breakNfd = "\xE1\x84\x87\xE1\x85\xB3\xE1\x84\x85\xE1\x85\xA6\xE1\x84\x8B\xE1\x85\xB5\xE1\x84\x8F\xE1\x85\xB3";
    bool ok = true;
    std::string got;
    for (const auto& path : { "/Users/musician/Samples/" + drumNfc + " " + breakNfc + "/soul_loop_01.wav",
                              "/Users/musician/Samples/" + drumNfd + " " + breakNfd + "/soul_loop_01.wav",
                              "/Users/musician/Samples/loops/" + breakNfc + " 01.wav", "/Users/musician/Samples/loops/" + breakNfd + " 01.wav",
                              "/Users/musician/Samples/" + drumNfd + "/a.wav" })
    {
        const bool d = tempo::guessDrums (path);
        ok = ok && d;
        got += d ? "1" : "0";
    }
    const bool none = ! tempo::guessDrums ("/Users/musician/Samples/keys/soul_loop_01.wav");
    check (ok && none, "drum words in Korean, composed and decomposed (macOS)", got + (none ? ", keys 0" : ", keys 1"));
}

// --- key detection (0.5.0) ---------------------------------------------------------------------------------------

// a note with five partials, a 10 ms attack and a slow decay, `cents` from equal temperament (A = 440 Hz)
void addNote (std::vector<float>& out, int64_t at, int midi, double seconds, double sr, double cents, double amp = 0.2)
{
    const double f0 = 440.0 * std::pow (2.0, (midi - 69) / 12.0 + cents / 1200.0);
    const auto n = (int64_t) (seconds * sr);
    if ((int64_t) out.size() < at + n)
        out.resize ((size_t) (at + n), 0.0f);
    const double partials[][2] { { 1, 1.0 }, { 2, 0.5 }, { 3, 0.3 }, { 4, 0.2 }, { 5, 0.12 } };
    for (int64_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        double y = 0.0;
        for (auto& p : partials)
            if (f0 * p[0] < sr / 2.0)
                y += p[1] * std::sin (2.0 * std::numbers::pi * f0 * p[0] * t);
        out[(size_t) (at + i)] += (float) (amp * y * std::min (1.0, t / 0.01) * std::exp (-t * 0.8));
    }
}

// I IV V I (minor: i iv V i, the V major as in harmonic minor), the tonic chords twice as long, a bass note under each
std::vector<float> progression (int tonic, bool minor, double sr, double cents)
{
    std::vector<float> out;
    int64_t at = 0;
    const struct { int step; bool minor; double seconds; } chords[] { { 0, minor, 2.0 }, { 5, minor, 1.0 }, { 7, false, 1.0 }, { 0, minor, 2.0 } };
    for (auto& c : chords)
    {
        const int root = (tonic + c.step) % 12;
        for (int iv : { 0, c.minor ? 3 : 4, 7 })
            addNote (out, at, root + 60 + iv, c.seconds, sr, cents);
        addNote (out, at, root + 36, c.seconds, sr, cents, 0.3);
        at += (int64_t) (c.seconds * sr);
    }
    return out;
}

void keyChecks()
{
    std::printf ("\n== key detection\n");
    using namespace keydetect;
    auto shown = [] (const Result& r) { return r.known ? keyName (r.top[0]) + fmt (" %+.1f c", r.tuningCents) : std::string ("unknown"); };
    auto wellFormed = [] (const Result& r) {
        bool ok = std::isfinite (r.tuningCents) && std::isfinite (r.confidence) && std::isfinite (r.contrast) && r.tuningCents >= -50.0
                  && r.tuningCents <= 50.0;
        for (double v : r.chroma)
            ok = ok && std::isfinite (v) && v >= 0.0;
        for (auto& c : r.top)
            ok = ok && std::isfinite (c.score) && (r.known ? c.tonic >= 0 && c.tonic < 12 : c.tonic == -1);
        return ok;
    };

    check (fftSizeFor (22050.0) == 8192 && fftSizeFor (44100.0) == 16384 && fftSizeFor (48000.0) == 16384 && fftSizeFor (96000.0) == 32768
               && fftSizeFor (11025.0) == 4096 && fftSizeFor (0.0) == 8192,
           "the frame: about 0.37 s, a power of two at each rate", "8192 at 22.05 kHz, 16384 at 44.1 and 48, 32768 at 96");
    {
        std::string names;
        for (int t = 0; t < 12; ++t)
            names += keyName (t, t % 2 == 1) + " ";
        check (names == "C C#m D D#m E Fm F# Gm G# Am A# Bm " && keyName (-1, false).empty() && keyName (12, true).empty(),
               "key names: sharps, minor as m", names);
    }
    {
        // the profiles themselves score 1 at their own tonic, the minor one 1 + the bias
        std::array<double, 12> major {}, minor {};
        for (int i = 0; i < 12; ++i)
        {
            major[(size_t) ((i + 7) % 12)] = majorProfile[(size_t) i];  // G major
            minor[(size_t) ((i + 9) % 12)] = minorProfile[(size_t) i];  // A minor
        }
        const auto a = scores (major), b = scores (minor);
        const auto flat = scores ({ 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 });
        check (std::abs (a[7] - 1.0) < 1e-12 && std::abs (b[12 + 9] - (1.0 + minorBias)) < 1e-12 && std::isnan (flat[0]),
               "scores: Pearson against each rotation, minor + 0.04", fmt ("G %.6f, Am %.6f", a[7], b[21]));
    }

    // every key, as a chord progression detuned -40 .. +40 cents
    const double detunes[] { -40.0, -27.0, -13.0, 0.0, 13.0, 27.0, 40.0 };
    for (int minor = 0; minor < 2; ++minor)
    {
        int right = 0;
        double worst = 0.0, closest = 1.0;
        std::string missed;
        for (int t = 0; t < 12; ++t)
        {
            const double cents = detunes[(t + 6 * minor) % 7];
            const auto x = progression (t, minor == 1, 22050.0, cents);
            const auto r = detect (x.data(), (int64_t) x.size(), 22050.0);
            const bool ok = r.known && r.top[0].tonic == t && r.top[0].minor == (minor == 1);
            right += ok ? 1 : 0;
            if (! ok)
                missed += keyName (t, minor == 1) + " -> " + shown (r) + " ";
            worst = std::max (worst, std::abs (r.tuningCents - cents));
            closest = std::min (closest, r.confidence);
        }
        check (right == 12 && worst < 1.5, std::string ("12 ") + (minor ? "minor" : "major") + " keys: progressions, detuned -40 .. +40 c",
               fmt ("%d / 12, tuning off by %.2f c at worst, least lead %.3f ", right, worst, closest) + missed);
    }
    {
        // the same at the plugin's rates: the frame grows with the rate, the answers stay
        bool ok = true;
        std::string got;
        for (double sr : { 44100.0, 48000.0, 96000.0 })
            for (auto [t, minor, cents] : { std::tuple { 5, true, -22.0 }, std::tuple { 10, false, 31.0 }, std::tuple { 1, true, 8.0 } })
            {
                const auto x = progression (t, minor, sr, cents);
                const auto r = detect (x.data(), (int64_t) x.size(), sr);
                ok = ok && r.known && r.top[0].tonic == t && r.top[0].minor == minor && std::abs (r.tuningCents - cents) < 1.5;
                got += shown (r) + " ";
            }
        check (ok, "44.1, 48 and 96 kHz: the same keys and cents", got);
    }
    {
        // one sustained tone: its pitch class is the tonic (major or minor), its cents found
        bool ok = true;
        std::string got;
        for (auto [midi, cents] : { std::pair { 69, 0.0 }, std::pair { 60, 17.0 }, std::pair { 64, -33.0 }, std::pair { 55, 45.0 } })
        {
            std::vector<float> x;
            addNote (x, 0, midi, 3.0, 22050.0, cents);
            const auto r = detect (x.data(), (int64_t) x.size(), 22050.0);
            ok = ok && r.known && r.top[0].tonic == midi % 12 && std::abs (r.tuningCents - cents) < 1.0 && wellFormed (r);
            got += shown (r) + " ";
        }
        check (ok, "single sustained tones: the tone is the tonic, its cents", got);
    }
    {
        std::vector<float> silence (22050 * 3, 0.0f);
        const auto r = detect (silence.data(), (int64_t) silence.size(), 22050.0);
        check (! r.known && r.peaks == 0 && r.tuningCents == 0.0 && wellFormed (r), "silence: unknown, no NaN", fmt ("%d frames", r.frames));
    }
    {
        std::vector<float> click (22050 * 3, 0.0f);
        click[22050] = 1.0f;
        std::vector<float> noise (22050 * 3);
        std::mt19937 rng (5);
        std::normal_distribution<float> nd (0.0f, 0.1f);
        for (auto& v : noise)
            v = nd (rng);
        const auto a = detect (click.data(), (int64_t) click.size(), 22050.0), b = detect (noise.data(), (int64_t) noise.size(), 22050.0);
        check (! a.known && ! b.known && wellFormed (a) && wellFormed (b) && a.contrast < minContrast && b.contrast < minContrast,
               "a click and white noise: nothing tonal, unknown", fmt ("contrast %.2f and %.2f (a key from %.0f)", a.contrast, b.contrast, minContrast));
    }
    {
        // very short: nothing, one frame, a tenth of a second (one frame, padded)
        const auto x = progression (2, false, 22050.0, 0.0);
        const auto none = detect (x.data(), 0, 22050.0), one = detect (x.data() + 30000, 1, 22050.0),
                   tenth = detect (x.data() + 1000, 2205, 22050.0), nothing = detect (nullptr, 100, 22050.0),
                   noRate = detect (x.data(), 22050, 0.0);
        check (! none.known && ! one.known && ! nothing.known && ! noRate.known && tenth.frames == 1 && wellFormed (none) && wellFormed (one)
                   && wellFormed (tenth) && wellFormed (noRate),
               "very short input: unknown or one padded frame, never NaN", "0.1 s: " + shown (tenth));
    }
    {
        // NaN and Inf in the input count as silence there: the same key; nothing but NaN: unknown
        auto x = progression (7, true, 22050.0, -12.0);
        const auto clean = detect (x.data(), (int64_t) x.size(), 22050.0);
        for (size_t i = 0; i < x.size(); i += 997)
            x[i] = i % 3 == 0 ? std::numeric_limits<float>::quiet_NaN() : (i % 3 == 1 ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity());
        const auto dirty = detect (x.data(), (int64_t) x.size(), 22050.0);
        std::vector<float> nan (22050, std::numeric_limits<float>::quiet_NaN());
        const auto none = detect (nan.data(), (int64_t) nan.size(), 22050.0);
        Audio big (2, 22050 * 2, 22050.0);
        for (auto& ch : big.data)
            std::fill (ch.begin(), ch.end(), 3.0e38f);
        const auto huge = detect (big, 0, big.frames());
        check (dirty.known && dirty.top[0] == Candidate { 7, true, dirty.top[0].score } && clean.top[0].tonic == 7 && std::abs (dirty.tuningCents - clean.tuningCents) < 1.0
                   && ! none.known && wellFormed (dirty) && wellFormed (none) && wellFormed (huge),
               "NaN / Inf in the input: the same key, never NaN", shown (clean) + " / " + shown (dirty));
    }
    {
        // the range only: C major in the first half, F# minor in the second, a stereo file at 48 kHz
        const auto a = progression (0, false, 48000.0, 0.0), b = progression (6, true, 48000.0, 20.0);
        Audio two (2, (int64_t) (a.size() + b.size()), 48000.0);
        for (int c = 0; c < 2; ++c)
        {
            std::copy (a.begin(), a.end(), two.data[(size_t) c].begin());
            std::copy (b.begin(), b.end(), two.data[(size_t) c].begin() + (std::ptrdiff_t) a.size());
        }
        const auto first = detect (two, 0, (int64_t) a.size()), second = detect (two, (int64_t) a.size(), two.frames()),
                   outside = detect (two, two.frames() + 10, two.frames() + 100), backwards = detect (two, 5000, 100);
        check (first.known && first.top[0] == Candidate { 0, false, first.top[0].score } && second.known
                   && second.top[0] == Candidate { 6, true, second.top[0].score } && std::abs (second.tuningCents - 20.0) < 1.5 && ! outside.known
                   && ! backwards.known,
               "the work range only (a stereo mix)", "first half " + shown (first) + ", second " + shown (second));
    }
    {
        // a long range: its first 90 s (as many frames as 90 s make)
        std::vector<float> x;
        for (int k = 0; k < 17; ++k)
        {
            auto p = progression (9, false, 11025.0, 0.0);
            x.insert (x.end(), p.begin(), p.end());
        }
        const auto r = detect (x.data(), (int64_t) x.size(), 11025.0);
        const int n = fftSizeFor (11025.0);
        const int expected = (int) ((int64_t) (maxSeconds * 11025.0) - n) / (n / 4) + 1;
        check (r.frames == expected && x.size() > maxSeconds * 11025.0 && r.known && r.top[0].tonic == 9,
               "a long range: its first 90 s", fmt ("%.0f s in, %d frames read", (double) x.size() / 11025.0, r.frames));
    }
    {
        // the key it sounds in with the key knob: the tuning carried along, a tie towards the recording
        auto said = [] (int t, bool m, double tuning, double semis) {
            const auto s = soundsIn (t, m, tuning, semis);
            return keyName (s.tonic, s.minor) + fmt ("%+.0f/%d", s.cents, s.steps);
        };
        const std::string got = said (5, true, -22.0, -2.0) + " " + said (5, true, -22.0, -2.3) + " " + said (5, true, -22.0, 0.0) + " "
                                + said (11, false, 30.0, 0.3) + " " + said (0, false, -50.0, 0.0) + " " + said (0, false, 50.0, 0.0) + " "
                                + said (0, false, -50.0, -0.001) + " " + said (9, true, 10.0, 12.0) + " " + said (2, false, 0.0, -24.0);
        const auto none = soundsIn (-1, false, 0.0, 3.0), odd = soundsIn (4, false, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity());
        check (got == "D#m-22/-2 Dm+48/-3 Fm-22/0 C-40/1 C-50/0 C+50/0 B+50/-1 Am+10/12 D+0/-24" && none.tonic == -1 && odd.tonic == 4 && odd.cents == 0.0,
               "the key it sounds in: the knob's semitones and cents, the tuning carried", got);
    }
    {
        // a new range cancels the analysis: the stop function is asked every frame
        const auto x = progression (4, true, 22050.0, 0.0);
        int asked = 0;
        const auto r = detect (x.data(), (int64_t) x.size(), 22050.0, [&asked] { return ++asked > 3; });
        check (! r.known && asked == 4 && r.frames == 3 && wellFormed (r), "stopped: unknown at once", fmt ("%d frames before it stopped", r.frames));
    }
}

// The private key set (never in the repository): FLIPPER_KEYSET=<folder with k000.wav ..>, ref_results.json in it or
// next to it (the Python reference's answer for each file: tuning, top 3, scores, chroma, the label from its name)
struct KeyRef
{
    std::string file, label;
    double tuning = 0.0;
    std::vector<std::string> top3;
    std::vector<double> scores, chroma;
};

std::vector<KeyRef> readKeyRefs (const std::string& path)
{
    std::ifstream f (path);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string s = ss.str();
    std::vector<KeyRef> out;
    size_t i = 0;
    auto skip = [&] {
        while (i < s.size() && std::isspace ((unsigned char) s[i]))
            ++i;
    };
    auto str = [&] {
        skip();
        std::string v;
        if (i < s.size() && s[i] == '"')
            for (++i; i < s.size() && s[i] != '"'; ++i)
                v += s[i];
        ++i;
        return v;
    };
    auto num = [&] {
        skip();
        size_t used = 0;
        const double v = std::stod (s.substr (i, 40), &used);
        i += used;
        return v;
    };
    auto list = [&] (auto&& item) {
        skip();
        ++i;  // [
        for (;;)
        {
            skip();
            if (s[i] == ']')
            {
                ++i;
                return;
            }
            item();
            skip();
            if (s[i] == ',')
                ++i;
        }
    };
    for (;;)
    {
        const auto at = s.find ("\"file\"", i);
        if (at == std::string::npos)
            break;
        KeyRef r;
        i = at;
        for (int field = 0; field < 6; ++field)
        {
            const auto key = str();
            skip();
            ++i;  // :
            if (key == "file")
                r.file = str();
            else if (key == "label")
                r.label = str();
            else if (key == "tuning_cents")
                r.tuning = num();
            else if (key == "top3")
                list ([&] { r.top3.push_back (str()); });
            else if (key == "scores")
                list ([&] { r.scores.push_back (num()); });
            else if (key == "chroma")
                list ([&] { r.chroma.push_back (num()); });
            skip();
            if (s[i] == ',')
                ++i;
        }
        out.push_back (r);
    }
    return out;
}

// 16-bit PCM WAV, any channels (mixed to mono)
std::vector<float> readWav16 (const std::string& path, double& rate)
{
    std::ifstream f (path, std::ios::binary);
    std::vector<char> b ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    auto u32 = [&] (size_t at) { uint32_t v; std::memcpy (&v, b.data() + at, 4); return v; };
    auto u16 = [&] (size_t at) { uint16_t v; std::memcpy (&v, b.data() + at, 2); return v; };
    std::vector<float> out;
    int channels = 1, bits = 0;
    for (size_t at = 12; at + 8 <= b.size();)
    {
        const std::string id (b.data() + at, 4);
        const uint32_t size = u32 (at + 4);
        if (id == "fmt ")
        {
            channels = u16 (at + 10);
            rate = u32 (at + 12);
            bits = u16 (at + 22);
        }
        else if (id == "data" && bits == 16 && channels > 0)
        {
            const size_t n = std::min<size_t> (size, b.size() - at - 8) / (size_t) (2 * channels);
            out.resize (n);
            for (size_t k = 0; k < n; ++k)
            {
                double sum = 0.0;
                for (int c = 0; c < channels; ++c)
                    sum += (int16_t) u16 (at + 8 + (k * (size_t) channels + (size_t) c) * 2) / 32768.0;
                out[k] = (float) (sum / channels);
            }
        }
        at += 8 + size + (size & 1);
    }
    return out;
}

// the label as the reference writes keys (flats as sharps): "Bb" -> "A#", "Ebm" -> "D#m"
std::string sharpKey (std::string k)
{
    const bool minor = ! k.empty() && k.back() == 'm';
    if (minor)
        k.pop_back();
    const std::map<std::string, std::string> alias { { "Db", "C#" }, { "Eb", "D#" }, { "Gb", "F#" }, { "Ab", "G#" }, { "Bb", "A#" },
                                                      { "Cb", "B" }, { "Fb", "E" }, { "E#", "F" }, { "B#", "C" } };
    if (auto it = alias.find (k); it != alias.end())
        k = it->second;
    return k + (minor ? "m" : "");
}

void keysetChecks (const std::string& folder)
{
    std::printf ("\n== key detection: C++ = Python on the private key set (%s)\n", folder.c_str());
    auto refs = readKeyRefs (folder + "/ref_results.json");
    if (refs.empty())
        refs = readKeyRefs (folder + "/../ref_results.json");
    if (refs.empty())
    {
        check (false, "key set: ref_results.json", "not found in the folder or next to it");
        return;
    }
    int sameTop = 0, sameTop3 = 0, tuned = 0, files = 0, exact = 0, top2 = 0, top3 = 0, refExact = 0, refTop2 = 0, refTop3 = 0;
    double worstTuning = 0.0, worstScore = 0.0, worstChroma = 0.0, seconds = 0.0;
    std::string differ;
    const auto t0 = std::chrono::steady_clock::now();
    for (const auto& ref : refs)
    {
        double rate = 0.0;
        const auto x = readWav16 (folder + "/" + ref.file, rate);
        if (x.empty() || ref.top3.size() != 3 || ref.scores.size() != 3 || ref.chroma.size() != 12)
            continue;
        ++files;
        seconds += (double) x.size() / rate;
        const auto r = keydetect::detect (x.data(), (int64_t) x.size(), rate);
        std::vector<std::string> got;
        for (auto& c : r.top)
            got.push_back (keydetect::keyName (c));
        const bool top1 = r.known && got[0] == ref.top3[0];
        sameTop += top1 ? 1 : 0;
        sameTop3 += r.known && got == ref.top3 ? 1 : 0;
        if (! top1 && differ.size() < 120)
            differ += ref.file + " " + got[0] + " (" + ref.top3[0] + ") ";
        const double dt = std::abs (r.tuningCents - ref.tuning);
        tuned += dt <= 1.0 ? 1 : 0;
        worstTuning = std::max (worstTuning, dt);
        for (size_t k = 0; k < 3 && r.known; ++k)
            if (got[k] == ref.top3[k])
                worstScore = std::max (worstScore, std::abs (r.top[k].score - ref.scores[k]));
        for (size_t k = 0; k < 12; ++k)
            worstChroma = std::max (worstChroma, std::abs (r.chroma[k] - ref.chroma[k]));
        const auto label = sharpKey (ref.label);
        exact += got[0] == label ? 1 : 0;
        top2 += got[0] == label || got[1] == label ? 1 : 0;
        top3 += got[0] == label || got[1] == label || got[2] == label ? 1 : 0;
        refExact += ref.top3[0] == label ? 1 : 0;
        refTop2 += ref.top3[0] == label || ref.top3[1] == label ? 1 : 0;
        refTop3 += ref.top3[0] == label || ref.top3[1] == label || ref.top3[2] == label ? 1 : 0;
    }
    const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
    const auto pct = [files] (int n) { return 100.0 * n / std::max (1, files); };
    check (files == (int) refs.size() && sameTop >= 0.97 * files, "key set: the same top key as Python (>= 97 %)",
           fmt ("%d / %d files (%.1f %%), all three in order %d", sameTop, files, pct (sameTop), sameTop3) + (differ.empty() ? "" : "; " + differ));
    check (tuned == files, "key set: the same tuning as Python (within 1 c)",
           fmt ("%d / %d, worst %.4f c; scores off by %.1e, chroma by %.1e", tuned, files, worstTuning, worstScore, worstChroma));
    check (std::abs (pct (exact) - pct (refExact)) <= 2.0 && std::abs (pct (top2) - pct (refTop2)) <= 2.0 && std::abs (pct (top3) - pct (refTop3)) <= 2.0,
           "key set: against the labels as Python scores",
           fmt ("exact %.1f %%, top-2 %.1f %%, top-3 %.1f %% (Python %.1f / %.1f / %.1f)", pct (exact), pct (top2), pct (top3), pct (refExact),
                pct (refTop2), pct (refTop3)));
    check (ms < 1000.0 * seconds / 20.0, "key set: faster than 20x real time", fmt ("%.0f s of audio in %.2f s", seconds, ms / 1000.0));
}
// --- the effect rack (0.5.0) -------------------------------------------------------------------------------------

namespace rackt
{
// a drum loop at 120 BPM with a bass under it (peaks about -3 dBFS), the same every time
void loop (std::vector<float>& L, std::vector<float>& R, double sr, double seconds)
{
    const auto n = (size_t) (sr * seconds);
    L.assign (n, 0.0f);
    R.assign (n, 0.0f);
    std::mt19937 rng (5);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    const double beat = 0.5 * sr;
    for (size_t i = 0; i < n; ++i)
    {
        const double b = (double) i / beat, t = (b - std::floor (b)) * 0.5;
        const float kick = (float) (std::sin (2.0 * std::numbers::pi * (50.0 + 80.0 * std::exp (-t * 30.0)) * t) * std::exp (-t * 8.0));
        const float snare = ((int) b % 2 == 1) ? u (rng) * (float) std::exp (-t * 25.0) * 0.5f : 0.0f;
        const double h8 = b * 2.0 - std::floor (b * 2.0);
        const float hat = u (rng) * (float) std::exp (-h8 * 15.0) * 0.15f;
        const float bass = 0.2f * (float) std::sin (2.0 * std::numbers::pi * 55.0 * (double) i / sr);
        L[i] = 0.5f * (kick + snare + hat) + bass;
        R[i] = 0.5f * (kick + snare * 0.9f + hat * 1.1f) + bass;
    }
}

struct PadAt
{
    int64_t frame;
    fx::Pad pad;
    bool down;
};
struct SetAt
{
    int64_t frame;
    fx::Settings settings;
};

struct Out
{
    std::vector<float> l, r;
    long allocs = 0;
    double seconds = 0.0;  // in process
};

Out render (const fx::Settings& s, const std::vector<float>& L, const std::vector<float>& R, double sr, int block,
            double startBeat = 0.0, double bpm = 120.0, std::vector<PadAt> pads = {}, std::vector<SetAt> sets = {},
            fx::Rack* keep = nullptr)
{
    fx::Rack own;
    auto& rack = keep != nullptr ? *keep : own;
    rack.prepare (sr, 4096);
    rack.set (s);
    Out o { L, R };
    const auto n = (int64_t) L.size();
    int64_t t = 0;
    size_t pi = 0, si = 0;
    while (t < n)
    {
        while (pi < pads.size() && pads[pi].frame <= t)
        {
            if (pads[pi].down)
                rack.padDown (pads[pi].pad);
            else
                rack.padUp (pads[pi].pad);
            ++pi;
        }
        while (si < sets.size() && sets[si].frame <= t)
            rack.set (sets[si++].settings);
        int64_t end = std::min<int64_t> (n, t + block);
        if (pi < pads.size() && pads[pi].frame < end)
            end = pads[pi].frame;
        if (si < sets.size() && sets[si].frame < end)
            end = sets[si].frame;
        const fx::Transport tr { startBeat + (double) t * bpm / 60.0 / sr, bpm };
        const long before = allocs.load();
        countAllocs = true;
        const auto t0 = std::chrono::steady_clock::now();
        rack.process (o.l.data() + t, o.r.data() + t, (int) (end - t), tr);
        o.seconds += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        countAllocs = false;
        o.allocs += allocs.load() - before;
        t = end;
    }
    return o;
}

bool same (const Out& a, const Out& b)
{
    return a.l.size() == b.l.size() && std::memcmp (a.l.data(), b.l.data(), a.l.size() * sizeof (float)) == 0
           && std::memcmp (a.r.data(), b.r.data(), a.r.size() * sizeof (float)) == 0;
}

bool sameAs (const Out& a, const std::vector<float>& L, const std::vector<float>& R)
{
    return a.l.size() == L.size() && std::memcmp (a.l.data(), L.data(), L.size() * sizeof (float)) == 0
           && std::memcmp (a.r.data(), R.data(), R.size() * sizeof (float)) == 0;
}

double energy (const std::vector<float>& x, size_t from = 0, size_t to = SIZE_MAX)
{
    double s = 0.0;
    to = std::min (to, x.size());
    for (size_t i = from; i < to; ++i)
        s += (double) x[i] * x[i];
    return s;
}

// how far apart, dB under the input
double diffDb (const Out& o, const std::vector<float>& L, const std::vector<float>& R)
{
    double d = 0.0;
    for (size_t i = 0; i < L.size(); ++i)
        d += (double) (o.l[i] - L[i]) * (o.l[i] - L[i]) + (double) (o.r[i] - R[i]) * (o.r[i] - R[i]);
    return 10.0 * std::log10 ((d + 1e-30) / (energy (L) + energy (R) + 1e-30));
}

bool finite (const Out& o)
{
    for (size_t i = 0; i < o.l.size(); ++i)
        if (! std::isfinite (o.l[i]) || ! std::isfinite (o.r[i]))
            return false;
    return true;
}

struct Case
{
    std::string name;
    fx::Settings s;
};

// every slot and every model, at a middle setting
std::vector<Case> cases()
{
    using namespace fx;
    std::vector<Case> c;
    auto add = [&] (const std::string& name, Slot slot, float amount, auto&& tweak) {
        Settings s;
        s.amount[(size_t) slot] = amount;
        tweak (s);
        c.push_back ({ name, s });
    };
    auto none = [] (Settings&) {};
    add ("filter LP 12 clean", Slot::filter, 0.6f, none);
    add ("filter LP 24 ladder", Slot::filter, 0.6f, [] (Settings& s) { s.filter24 = true, s.filterCircuit = Circuit::ladder, s.filterReso = 0.7f; });
    add ("filter BP 24", Slot::filter, 0.5f, [] (Settings& s) { s.filterType = FilterType::bp, s.filter24 = true; });
    add ("filter HP 12 ladder, at the end", Slot::filter, 0.5f,
         [] (Settings& s) { s.filterType = FilterType::hp, s.filterCircuit = Circuit::ladder, s.filterEnd = true; });
    add ("punch feedback", Slot::punch, 0.7f, none);
    add ("punch classic", Slot::punch, 0.7f, [] (Settings& s) { s.punchMode = PunchMode::classic, s.punchSnap = 0.0f, s.punchMix = 0.6f; });
    static const char* distortNames[] { "soft", "tube", "fuzz", "clip", "fold" };
    static_assert (std::size (distortNames) == numDistortTypes);
    for (int t = 0; t < numDistortTypes; ++t)
        add (std::string ("distort ") + distortNames[t], Slot::distort, 0.6f, [t] (Settings& s) {
            s.distortType = (DistortType) t;
            s.distortTone = t == 1 ? -0.5f : 0.3f;
            s.distortFocus = t == 3 ? 0.5f : 0.0f;
            s.distortFlux = 0.5f;
            s.distortMix = t == 4 ? 0.7f : 1.0f;
        });
    add ("crush steps", Slot::crush, 0.8f, [] (Settings& s) { s.crushFlux = 0.5f; });
    add ("crush smooth", Slot::crush, 0.8f, [] (Settings& s) { s.crushSmooth = true, s.crushBits = 5.0f; });
    add ("tape", Slot::tape, 0.8f, [] (Settings& s) { s.tapeFlux = 0.5f; });
    add ("chorus", Slot::chorus, 0.7f, none);
    static const char* noiseNames[] { "wear", "cassette", "vinyl" };
    static_assert (std::size (noiseNames) == numNoiseTypes);
    for (int t = 0; t < numNoiseTypes; ++t)
        add (std::string ("noise ") + noiseNames[t], Slot::noise, 0.8f, [t] (Settings& s) {
            s.noiseType = (NoiseType) t;
            s.noiseTone = 0.4f;
            s.noiseFlux = 0.5f;
        });
    static const char* echoNames[] { "tape", "digital", "grain", "chip" };
    static_assert (std::size (echoNames) == numEchoModes);
    for (int m = 0; m < numEchoModes; ++m)
        add (std::string ("echo ") + echoNames[m], Slot::echo, 0.6f, [m] (Settings& s) {
            s.echoMode = (EchoMode) m;
            s.echoRepeats = 0.6f;
        });
    static const char* spaceNames[] { "room", "rock", "galaxy", "light", "tiny" };
    static_assert (std::size (spaceNames) == numSpaceModels);
    for (int m = 0; m < numSpaceModels; ++m)
        add (std::string ("space ") + spaceNames[m], Slot::space, 0.5f, [m] (Settings& s) {
            s.spaceModel = (SpaceModel) m;
            s.spacePredelay = 40.0f;
            s.spaceStereo = 1.4f;
            s.spaceFlux = 0.5f;
        });
    add ("all input", Slot::all, 1.0f, [] (Settings& s) { s.allInput = 0.6f; });
    add ("all width 160 %", Slot::all, 1.0f, [] (Settings& s) { s.allWidth = 1.6f; });
    add ("all width 40 %, tone, output", Slot::all, 1.0f, [] (Settings& s) { s.allWidth = 0.4f, s.allTone = 0.5f, s.allOutput = -3.0f; });
    return c;
}

// all ten slots on (the default models unless given), every big knob at `amount`
fx::Settings allTen (float amount = 0.5f)
{
    fx::Settings s;
    for (int i = 0; i < fx::numSlots - 1; ++i)
        s.amount[(size_t) i] = amount;
    s.allInput = 0.3f;
    s.allWidth = 1.3f;
    s.allTone = 0.2f;
    s.allOutput = -1.0f;
    s.distortFlux = s.crushFlux = s.tapeFlux = s.noiseFlux = s.spaceFlux = 0.4f;
    return s;
}
} // namespace rackt

void rackChecks()
{
    using namespace fx;
    std::printf ("\n== the effect rack\n");
    const double sr = 48000.0;
    std::vector<float> L, R;
    rackt::loop (L, R, sr, 4.0);

    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        std::vector<float> tone ((size_t) (rate * 2));
        for (size_t i = 0; i < tone.size(); ++i)
            tone[i] = 0.2f * (float) std::sin (6.283185307179586 * 440.0 * (double) i / rate);
        Settings dry;
        dry.amount[(size_t) Slot::tape] = 0.45f;
        auto wow = dry, flutter = dry, both = dry;
        wow.tapeWow = flutter.tapeFlutter = 0.7f;
        both.tapeWow = both.tapeFlutter = 1.0f;
        auto a = rackt::render (dry, tone, tone, rate, 128);
        auto b = rackt::render (wow, tone, tone, rate, 128);
        auto c = rackt::render (flutter, tone, tone, rate, 128);
        auto d = rackt::render (both, tone, tone, rate, 512);
        auto e = rackt::render (both, tone, tone, rate, 77);
        double slow = 0, fast = 0, diff = 0;
        bool finite = true;
        for (size_t i = 0; i < tone.size(); ++i)
        {
            slow += std::abs (a.l[i] - b.l[i]);
            fast += std::abs (a.l[i] - c.l[i]);
            diff += std::abs (b.l[i] - c.l[i]);
            finite &= std::isfinite (d.l[i]) && std::isfinite (d.r[i]);
        }
        check (finite && slow > 1 && fast > 1 && diff > 1 && d.l == e.l && d.r == e.r && d.allocs == 0 && e.allocs == 0,
               "tape: independent wow and flutter, stable across blocks, no allocations",
               fmt ("%.0f Hz, 77 / 512 frames, allocations %ld / %ld", rate, d.allocs, e.allocs));
    }
    // (0.6.0) the slots' order: the default order is the slots as listed; another order changes the sound and is the
    // same at any block size; a list that is not every slot once plays the default
    {
        Settings plain = rackt::allTen (0.5f), moved = plain, broken = plain;
        moved.order = { 8, 7, 6, 5, 4, 3, 2, 1, 0 };
        broken.order = { 0, 0, 2, 3, 4, 5, 6, 7, 8 };
        const auto a = rackt::render (plain, L, R, sr, 512), b = rackt::render (moved, L, R, sr, 512), c = rackt::render (moved, L, R, sr, 77),
                   d = rackt::render (broken, L, R, sr, 512);
        double ab = 0.0, bc = 0.0, ad = 0.0;
        for (size_t i = 0; i < L.size(); ++i)
        {
            ab = std::max (ab, (double) std::abs (a.l[i] - b.l[i]));
            bc = std::max (bc, (double) std::abs (b.l[i] - c.l[i]));
            ad = std::max (ad, (double) std::abs (a.l[i] - d.l[i]));
        }
        check (ab > 0.01 && bc == 0.0 && ad == 0.0 && b.allocs == 0, "rack: the slots' order (reversed changes it, any block size, a bad list plays the default)",
               fmt ("reversed %.3f, blocks 512 / 77 %.1e, bad list %.1e", ab, bc, ad));
    }
    // (0.7.1, 레네: "echo tone in digital does nothing") the echo's tone heard in every mode: a noise burst, the echo at
    // 1/4 (0.5 s at 120); the first repeat's brightness (the share of its energy in sample-to-sample change) at tone
    // -1, 0, +1, and the third repeat's; with repeats all the way up and either end of the tone, it never grows
    {
        std::vector<float> nl (5 * 48000, 0.0f), nr (5 * 48000, 0.0f);
        uint32_t seed = 7;
        for (size_t i = 0; i < 4800; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            nl[i] = nr[i] = 0.5f * ((float) (seed >> 8) / 8388608.0f - 1.0f);
        }
        auto bright = [] (const std::vector<float>& x, size_t a, size_t b) {
            double e = 0.0, d = 0.0;
            for (size_t i = a + 1; i < b; ++i)
            {
                e += (double) x[i] * x[i];
                d += (double) (x[i] - x[i - 1]) * (x[i] - x[i - 1]);
            }
            return e > 1.0e-12 ? d / e : 0.0;
        };
        std::string table;
        bool heard = true, bounded = true;
        const char* names[] { "tape", "digital (ping-pong)", "digital (straight)", "grain", "chip" };
        const EchoMode modes[] { EchoMode::tape, EchoMode::digital, EchoMode::digital, EchoMode::grain, EchoMode::chip };
        for (int m = 0; m < 5; ++m)
        {
            double b1[3] {}, b3[3] {}, firstRepeatEnergy[3] {};
            for (int k = 0; k < 3; ++k)
            {
                Settings g;
                g.amount[(size_t) Slot::echo] = 1.0f;
                g.echoMode = modes[m];
                g.echoPingPong = m == 1;
                g.echoTime = 6;  // 1/4: 0.5 s at 120
                g.echoRepeats = 0.4f;
                g.echoTone = (float) (k - 1);
                const auto o = rackt::render (g, nl, nr, sr, 512);
                std::vector<float> wet (o.l.size());
                for (size_t i = 0; i < wet.size(); ++i)
                    wet[i] = o.l[i] + o.r[i];
                b1[k] = bright (wet, 24000 + 600, 24000 + 4200);
                for (size_t i = 18000; i < 38000; ++i)
                    firstRepeatEnergy[k] += (double) wet[i] * wet[i];
                b3[k] = bright (wet, 72000 + 600, 72000 + 4200);
            }
            table += fmt ("%s: first %.3f / %.3f / %.3f, third %.3f / %.3f / %.3f; ", names[m], b1[0], b1[1], b1[2], b3[0], b3[1], b3[2]);
            heard = heard && b1[2] > 1.5 * b1[0] && b1[0] < b1[1] && b1[1] < b1[2];
            heard = heard && firstRepeatEnergy[0] < 0.06 * firstRepeatEnergy[1];
            // repeats all the way up, either end of the tone: each second's peak no higher than the first echo's
            for (const float tone : { -1.0f, 1.0f })
            {
                Settings g;
                g.amount[(size_t) Slot::echo] = 1.0f;
                g.echoMode = modes[m];
                g.echoPingPong = m == 1;
                g.echoTime = 6;
                g.echoRepeats = 1.0f;
                g.echoTone = tone;
                const auto o = rackt::render (g, nl, nr, sr, 512);
                double first = 0.0, last = 0.0;
                for (size_t i = 24000; i < 48000; ++i)
                    first = std::max (first, (double) std::max (std::abs (o.l[i]), std::abs (o.r[i])));
                for (size_t i = 4 * 48000; i < o.l.size(); ++i)
                    last = std::max (last, (double) std::max (std::abs (o.l[i]), std::abs (o.r[i])));
                bounded = bounded && std::isfinite (last) && last <= first * 1.0001 + 1.0e-6;
            }
        }
        std::printf ("    echo tone: %s\n", table.c_str());
        check (heard && bounded, "rack: the echo's tone is heard in every mode (darker at -1, brighter at +1, from the first repeat), never growing at full repeats",
               table);
    }
    // (0.6.0) grain echo: its grains an octave up sound an octave up; reversed, they differ from forward
    {
        std::vector<float> sl (96000, 0.0f), sr2 (96000, 0.0f);
        for (size_t i = 0; i < 12000; ++i)
            sl[i] = sr2[i] = (float) (0.5 * std::sin (2.0 * std::numbers::pi * 300.0 * (double) i / sr));
        auto grain = [&] (float pitch, bool rev) {
            Settings g;
            g.amount[(size_t) Slot::echo] = 1.0f;
            g.echoMode = EchoMode::grain;
            g.echoTime = 6;  // 1/4: 0.5 s at 120
            g.echoRepeats = 0.0f;
            g.echoGrainPitch = pitch;
            g.echoGrainReverse = rev;
            return rackt::render (g, sl, sr2, sr, 512);
        };
        // the echo's zero crossings from 0.55 s (after the dry tone) for 0.1 s
        auto hz = [&] (const rackt::Out& o) {
            int crossings = 0;
            for (size_t i = 26400; i < 26400 + 4800; ++i)
                crossings += (o.l[i - 1] < 0.0f && o.l[i] >= 0.0f) ? 1 : 0;
            return crossings * 10.0;
        };
        const auto same = grain (0.0f, false), up = grain (12.0f, false), back = grain (0.0f, true);
        double diff = 0.0;
        for (size_t i = 24000; i < 40000; ++i)
            diff = std::max (diff, (double) std::abs (same.l[i] - back.l[i]));
        check (std::abs (hz (same) - 300.0) < 40.0 && std::abs (hz (up) - 600.0) < 60.0 && diff > 0.01,
               "rack: grain echo pitch (+12: an octave up) and reverse", fmt ("%.0f Hz, +12: %.0f Hz, reversed differs %.3f", hz (same), hz (up), diff));
        // (0.6.0 check) at the ends of the pitch (+24 reads four times as fast, -24 reversed walks far back) and the
        // shortest echo time: finite, the same at blocks 77 and 4096, and something comes back
        {
            bool ok = true;
            std::string bad;
            for (auto [pitch, rev] : { std::pair { 24.0f, false }, { 24.0f, true }, { -24.0f, true }, { -24.0f, false } })
            {
                Settings g;
                g.amount[(size_t) Slot::echo] = 1.0f;
                g.echoMode = EchoMode::grain;
                g.echoTime = 0;  // 1/16: 0.125 s at 120, the shortest
                g.echoRepeats = 0.8f;
                g.echoGrainPitch = pitch;
                g.echoGrainReverse = rev;
                const auto a = rackt::render (g, sl, sr2, sr, 77), b = rackt::render (g, sl, sr2, sr, 4096);
                double peak = 0.0;
                for (size_t i = 12000; i < 48000; ++i)
                    peak = std::max (peak, (double) std::abs (a.l[i]));
                if (! rackt::same (a, b) || ! rackt::finite (a) || peak < 0.01)
                {
                    ok = false;
                    bad += fmt ("%+.0f%s: %s, echo peak %.3f; ", pitch, rev ? " rev" : "", rackt::same (a, b) ? "same" : "DIFFER", peak);
                }
            }
            check (ok, "rack: grain echo at +24 / -24, forward and reversed, 1/16: finite, blocks 77 and 4096 the same", ok ? "the same, bit for bit" : bad);
        }
    }

    // off: not computed, the sound as it was, bit for bit
    {
        Settings off;
        Settings rackOff = rackt::allTen (0.7f);
        rackOff.on = false;
        Settings lampsOff = rackt::allTen (0.7f);
        lampsOff.lamp.fill (false);
        lampsOff.allInput = 0.0f, lampsOff.allWidth = 1.0f, lampsOff.allTone = 0.0f, lampsOff.allOutput = 0.0f;
        Settings allZero = rackt::allTen (0.7f);
        allZero.amount[(size_t) Slot::all] = 0.0f;
        allZero.allInput = 0.0f, allZero.allWidth = 1.0f, allZero.allTone = 0.0f, allZero.allOutput = 0.0f;
        bool ok = true;
        std::string which;
        for (auto* s : { &off, &rackOff, &lampsOff, &allZero })
        {
            Rack rack;
            const auto o = rackt::render (*s, L, R, sr, 512, 0.0, 120.0, {}, {}, &rack);
            if (! rackt::sameAs (o, L, R) || ! rack.idle())
            {
                ok = false;
                which += " case" + std::to_string (s == &off ? 0 : s == &rackOff ? 1 : s == &lampsOff ? 2 : 3);
            }
        }
        check (ok, "rack off: the dry sound, bit for bit", ok ? "knobs at 0, fx on off, lamps off, all at 0" : which);
    }

    // each slot and model: changes the sound, finite, the same twice, the same at any block size, no allocation
    for (const auto& c : rackt::cases())
    {
        const auto a = rackt::render (c.s, L, R, sr, 512);
        const auto b = rackt::render (c.s, L, R, sr, 512);
        const auto odd = rackt::render (c.s, L, R, sr, 77);
        const auto big = rackt::render (c.s, L, R, sr, 2048);
        const double d = rackt::diffDb (a, L, R);
        const double least = -40.0;
        const bool ok = rackt::finite (a) && d > least && rackt::same (a, b) && rackt::same (a, odd) && rackt::same (a, big) && a.allocs == 0;
        check (ok, "rack " + c.name,
               fmt ("%+.1f dB from dry, twice %s, blocks 77 / 2048 %s, %ld allocations", d, rackt::same (a, b) ? "same" : "DIFFER",
                    rackt::same (a, odd) && rackt::same (a, big) ? "same" : "DIFFER", a.allocs));
    }

    // NaN and Inf in: nothing out of the rack but numbers, and it plays on
    {
        auto bl = L, br = R;
        for (int i = 1000; i < 1100; ++i)
            bl[(size_t) i] = std::numeric_limits<float>::quiet_NaN();
        br[5000] = std::numeric_limits<float>::infinity();
        bl[7000] = -std::numeric_limits<float>::infinity();
        br[9000] = 1.0e30f;
        bool ok = true;
        std::string bad;
        auto cs = rackt::cases();
        cs.push_back ({ "all ten", rackt::allTen() });
        for (const auto& c : cs)
        {
            const auto o = rackt::render (c.s, bl, br, sr, 256);
            const auto clean = rackt::render (c.s, L, R, sr, 256);
            const bool alive = rackt::energy (o.l, 48000, 96000) > 0.25 * rackt::energy (clean.l, 48000, 96000);
            if (! rackt::finite (o) || ! alive)
            {
                ok = false;
                bad += " " + c.name;
            }
        }
        check (ok, "rack NaN / Inf / 1e30 in", ok ? fmt ("%d cases finite and playing on", (int) cs.size()) : bad);
    }

    // all ten on: any block size and rate gives the same sound (pads pressed in the middle too)
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        std::vector<float> l2, r2;
        rackt::loop (l2, r2, rate, 3.0);
        auto s = rackt::allTen();
        s.noiseType = NoiseType::hiss;
        s.echoMode = EchoMode::grain;
        s.padKicksIn = 1;
        const auto f = [rate] (double sec) { return (int64_t) (sec * rate); };
        const std::vector<rackt::PadAt> pads { { f (0.3), Pad::stutter8, true }, { f (0.9), Pad::stutter8, false },
                                               { f (1.0), Pad::cut16, true }, { f (1.4), Pad::cut16, false },
                                               { f (1.5), Pad::lowpass, true }, { f (2.0), Pad::lowpass, false },
                                               { f (2.1), Pad::echo, true }, { f (2.3), Pad::echo, false } };
        std::vector<rackt::Out> outs;
        for (int block : { 32, 77, 512, 2048 })
            outs.push_back (rackt::render (s, l2, r2, rate, block, 0.0, 120.0, pads));
        const bool ok = rackt::same (outs[0], outs[1]) && rackt::same (outs[0], outs[2]) && rackt::same (outs[0], outs[3]);
        check (ok, fmt ("rack all ten at %.1f kHz: blocks 32 · 77 · 512 · 2048", rate / 1000.0), ok ? "the same, bit for bit" : "DIFFER");
    }

    // switching on and off and a knob thrown across: no step bigger than the sound's own
    {
        std::vector<float> sl (L.size()), sr2 (L.size());
        for (size_t i = 0; i < sl.size(); ++i)
            sl[i] = sr2[i] = 0.5f * (float) std::sin (2.0 * std::numbers::pi * 220.0 * (double) i / sr);
        bool ok = true;
        std::string worst;
        for (const auto& c : rackt::cases())
        {
            if (c.name.rfind ("noise", 0) == 0)
                continue;  // noise is a step of its own
            auto on = c.s, off = Settings {}, more = c.s;
            for (int i = 0; i < numSlots - 1; ++i)
                more.amount[(size_t) i] = std::min (1.0f, more.amount[(size_t) i] * 1.6f);
            const auto o = rackt::render (off, sl, sr2, sr, 512, 0.0, 120.0, {},
                                          { { 24000, on }, { 60000, more }, { 96000, off } });
            const auto steady = rackt::render (on, sl, sr2, sr, 512);
            const auto steadyMore = rackt::render (more, sl, sr2, sr, 512);
            auto maxStep = [] (const std::vector<float>& x, size_t from, size_t to) {
                float m = 0.0f;
                for (size_t i = std::max<size_t> (1, from); i < to; ++i)
                    m = std::max (m, std::abs (x[i] - x[i - 1]));
                return m;
            };
            const float dry = maxStep (sl, 0, sl.size());
            const float wet = std::max (maxStep (steady.l, 12000, steady.l.size()), maxStep (steadyMore.l, 12000, steadyMore.l.size()));
            const float around = std::max ({ maxStep (o.l, 23900, 25200), maxStep (o.l, 59900, 61200), maxStep (o.l, 95900, 97200) });
            const float allowed = 1.25f * std::max (dry, wet) + 0.01f;
            if (around > allowed)
            {
                ok = false;
                worst += fmt (" %s (%.3f > %.3f)", c.name.c_str(), around, allowed);
            }
        }
        check (ok, "rack on · knob thrown · off: no click", ok ? "every slot within its own steps" : worst);
    }

    // noise: only while the sound plays, gone within 0.15 s of the end
    for (int t = 0; t < numNoiseTypes; ++t)
    {
        std::vector<float> bl (L.size(), 0.0f), br (L.size(), 0.0f);
        for (size_t i = 0; i < (size_t) (sr * 1.0); ++i)
            bl[i] = br[i] = L[i];
        Settings s;
        s.amount[(size_t) Slot::noise] = 1.0f;
        s.noiseType = (NoiseType) t;
        const auto o = rackt::render (s, bl, br, sr, 512);
        double tail = 0.0;
        for (size_t i = (size_t) (sr * 1.15); i < bl.size(); ++i)
            tail = std::max (tail, (double) std::max (std::abs (o.l[i]), std::abs (o.r[i])));
        double added = 0.0;
        for (size_t i = 0; i < (size_t) sr; ++i)
            added += std::abs (o.l[i] - bl[i]);
        static const char* names[] { "wear", "cassette", "vinyl" };
        check (tail == 0.0 && added > 0.01, std::string ("rack noise ") + names[t] + " only while it plays",
               fmt ("added %.3f while playing, %.2g after 0.15 s", added, tail));
    }

    // A quiet take should not be buried under a fixed-level noise source.
    for (auto m : { NoiseType::hiss, NoiseType::crackle })
    {
        Settings s;
        s.noiseType = m;
        s.amount[(size_t) Slot::noise] = 1.0f;
        auto quiet = L;
        for (auto& x : quiet) x *= 0.002f;
        const auto a = rackt::render (s, quiet, quiet, sr, 77);
        const auto b = rackt::render (s, quiet, quiet, sr, 512);
        const double ratio = rackt::energy (a.l, 0, 48000) / rackt::energy (quiet, 0, 48000);
        check (rackt::same (a, b) && ratio > 0.25 && ratio < 2, m == NoiseType::hiss ? "quiet cassette" : "quiet vinyl",
               fmt ("energy ratio to dry %.2f", ratio));
    }

    // flux and noise come from the DAW's beat: the same place in the song sounds the same, another place differs
    {
        auto s = rackt::allTen();
        s.noiseType = NoiseType::hiss;
        const auto a = rackt::render (s, L, R, sr, 512, 16.0);
        const auto b = rackt::render (s, L, R, sr, 333, 16.0);
        const auto c = rackt::render (s, L, R, sr, 512, 23.0);
        check (rackt::same (a, b) && ! rackt::same (a, c), "rack flux and noise follow the DAW's beat",
               "from beat 16 twice the same, from beat 23 another");
    }

    // --- the fx pads
    const double fpb = sr / 2.0;  // 120 BPM
    // stutter 1/4 kicking in on the next beat: live until the beat, then that beat over and over
    {
        Settings s;
        s.padKicksIn = 2;
        const auto o = rackt::render (s, L, R, sr, 512, 0.3, 120.0, { { 4800, Pad::stutter4, true }, { 4800 + 4 * 24000, Pad::stutter4, false } });
        const auto start = (int64_t) std::llround ((1.0 - 0.3) * fpb), len = (int64_t) fpb, fade = (int64_t) (0.001 * sr);
        bool live = true, repeat = true;
        for (int64_t i = 0; i < start + len; ++i)
            live = live && o.l[(size_t) i] == L[(size_t) i];
        for (int k = 1; k < 3; ++k)
            for (int64_t i = fade; i < len; ++i)
                repeat = repeat && o.l[(size_t) (start + k * len + i)] == L[(size_t) (start + i)];
        check (live && repeat, "fx pad stutter 1/4 on the beat", fmt ("starts at frame %lld (beat 1), repeats %lld frames", (long long) start, (long long) len));
    }
    // kicks in on the next 16th, at once; the last stutter wins; let go: the live sound again
    {
        Settings s;
        s.padKicksIn = 1;
        const auto o = rackt::render (s, L, R, sr, 300, 0.0, 120.0,
                                      { { 7000, Pad::stutter16, true }, { 40000, Pad::stutter8, true }, { 70000, Pad::stutter8, false },
                                        { 90000, Pad::stutter16, false } });
        const int64_t q = (int64_t) (fpb / 4), start = (7000 / q + 1) * q, start2 = (40000 / q + 1) * q;
        bool first = true, second = true, back = true;
        for (int64_t i = 100; i < q; ++i)
            first = first && o.l[(size_t) (start + 2 * q + i)] == L[(size_t) (start + i)];
        for (int64_t i = 100; i < 2 * q; ++i)
            second = second && o.l[(size_t) (start2 + 2 * q + i)] == L[(size_t) (start2 + i)];
        // stutter 1/16 back from 70000 (held since 7000, it starts afresh at once), live from 90000 + 5 ms
        for (int64_t i = 90000 + (int64_t) (0.006 * sr); i < 120000; ++i)
            back = back && o.l[(size_t) i] == L[(size_t) i];
        check (first && second && back, "fx pad stutters: 16th grid, last one wins, back to live",
               fmt ("%s %s %s", first ? "1/16 ok" : "1/16 WRONG", second ? "1/8 ok" : "1/8 WRONG", back ? "live ok" : "live WRONG"));
    }
    // now: at the press; rev plays the sound backwards; half at half speed; stop is silent a beat later
    {
        Settings s;
        const int64_t p = 50000, x = (int64_t) (0.006 * sr);
        const auto rev = rackt::render (s, L, R, sr, 512, 0.0, 120.0, { { p, Pad::rev, true } });
        const auto half = rackt::render (s, L, R, sr, 512, 0.0, 120.0, { { p, Pad::half, true } });
        const auto stop = rackt::render (s, L, R, sr, 512, 0.0, 120.0, { { p, Pad::stop, true } });
        bool r = true, h = true, st = true;
        for (int64_t k = x; k < 30000; ++k)
            r = r && rev.l[(size_t) (p + k)] == L[(size_t) (p - k)];
        for (int64_t k = x; k < 15000; ++k)
            h = h && half.l[(size_t) (p + 2 * k)] == L[(size_t) (p + k)];
        for (int64_t k = (int64_t) fpb + 1; k < (int64_t) fpb + 20000; ++k)
            st = st && stop.l[(size_t) (p + k)] == 0.0f;
        check (r && h && st, "fx pads rev · half · stop", fmt ("rev %s, half %s, stop %s", r ? "ok" : "WRONG", h ? "ok" : "WRONG", st ? "ok" : "WRONG"));
    }
    // cut 1/8: open the first half of each 8th, closed the second (1 ms ramps), on the DAW's grid
    {
        Settings s;
        const auto o = rackt::render (s, L, R, sr, 512, 0.0, 120.0, { { 0, Pad::cut8, true }, { 4 * 24000, Pad::cut8, false } });
        const int64_t eighth = 12000, ramp = (int64_t) (0.0011 * sr);
        bool ok = true;
        for (int64_t e = 0; e < 8; ++e)
        {
            for (int64_t i = e * eighth + ramp; i < e * eighth + eighth / 2; ++i)
                ok = ok && o.l[(size_t) i] == L[(size_t) i];
            for (int64_t i = e * eighth + eighth / 2 + ramp; i < (e + 1) * eighth; ++i)
                ok = ok && o.l[(size_t) i] == 0.0f;
        }
        check (ok, "fx pad cut 1/8 on the grid", "open, shut, open... every 8th note");
    }
    // latch: a press holds it, the next press lets go
    {
        Settings s;
        s.padLatch = true;
        Rack rack;
        const auto o = rackt::render (s, L, R, sr, 512, 0.0, 120.0,
                                      { { 10000, Pad::cut, true }, { 10100, Pad::cut, false }, { 60000, Pad::cut, true }, { 60100, Pad::cut, false } },
                                      {}, &rack);
        bool ok = true;
        for (int64_t i = 10200; i < 60000; ++i)
            ok = ok && o.l[(size_t) i] == 0.0f;
        for (int64_t i = 60200; i < 90000; ++i)
            ok = ok && o.l[(size_t) i] == L[(size_t) i];
        check (ok && rack.padsLit() == 0, "fx pad latch", "on with a press, off with the next");
    }
    // LP: closes over a beat, gone again after release; the throw rings on and then stops; crush hard while held
    {
        Settings s;
        Rack rack;
        const auto o = rackt::render (s, L, R, sr, 512, 0.0, 120.0, { { 24000, Pad::lowpass, true }, { 60000, Pad::lowpass, false } }, {}, &rack);
        // the highs: the second difference (a 12 dB per octave high pass)
        double hiDry = 0.0, hiWet = 0.0;
        for (int64_t i = 48000; i < 60000; ++i)
        {
            const auto k = (size_t) i;
            hiDry += std::pow (L[k] - 2.0f * L[k - 1] + L[k - 2], 2.0f);
            hiWet += std::pow (o.l[k] - 2.0f * o.l[k - 1] + o.l[k - 2], 2.0f);
        }
        bool back = true;
        for (int64_t i = 60000 + (int64_t) (0.07 * sr); i < 96000; ++i)
            back = back && o.l[(size_t) i] == L[(size_t) i];
        check (hiWet < 0.01 * hiDry && back, "fx pad LP", fmt ("highs %.0f %% after a beat, the dry sound 70 ms after release", 100.0 * hiWet / hiDry));
    }
    {
        Settings s;
        std::vector<float> bl (L.size(), 0.0f), br (L.size(), 0.0f);
        for (size_t i = 0; i < 30000; ++i)
            bl[i] = br[i] = L[i];
        Rack rack;
        const auto o = rackt::render (s, bl, br, sr, 512, 0.0, 120.0, { { 0, Pad::echo, true }, { 20000, Pad::echo, false } }, {}, &rack);
        const double tail = rackt::energy (o.l, 40000, 120000);
        const bool stopped = ! rack.slotRunning (Slot::echo);
        check (tail > 1.0 && stopped, "fx pad echo throw", fmt ("tail energy %.1f after the sound, the echo off again: %s", tail, stopped ? "yes" : "NO"));
    }
    {
        Settings s;
        Rack rack;
        const auto o = rackt::render (s, L, R, sr, 512, 0.0, 120.0, { { 24000, Pad::crush, true }, { 72000, Pad::crush, false } }, {}, &rack);
        double d = 0.0;
        for (int64_t i = 30000; i < 72000; ++i)
            d += std::abs (o.l[(size_t) i] - L[(size_t) i]);
        bool back = true;
        for (int64_t i = 90000; i < 120000; ++i)
            back = back && o.l[(size_t) i] == L[(size_t) i];
        check (d > 10.0 && back && ! rack.slotRunning (Slot::crush), "fx pad crush", fmt ("changed %.0f while held, the dry sound after", d));
    }
    {
        // (0.5.2) the crush pad adds no noise floor: silence stays silence, and a quiet sound (-50 dBFS) comes out about as
        // loud as it went in (its steps count against its own level; before, a fixed 6-bit grid buried it in noise)
        Settings s;
        std::vector<float> ql (120000, 0.0f), qr (120000, 0.0f);
        for (size_t i = 60000; i < ql.size(); ++i)
            ql[i] = qr[i] = (float) (0.00316 * std::sin (2.0 * std::numbers::pi * 220.0 * (double) i / sr));
        const auto o = rackt::render (s, ql, qr, sr, 512, 0.0, 120.0, { { 0, Pad::crush, true } }, {});
        double silent = 0.0, in = 0.0, out = 0.0;
        for (size_t i = 2000; i < 60000; ++i)
            silent = std::max (silent, (double) std::abs (o.l[i]));
        for (size_t i = 70000; i < 120000; ++i)
        {
            in += (double) ql[i] * ql[i];
            out += (double) o.l[i] * o.l[i];
        }
        const double ratio = 10.0 * std::log10 (out / in);
        check (silent == 0.0 && std::abs (ratio) < 3.0, "fx pad crush: no noise floor (silence stays silent, a quiet sound keeps its level)",
               fmt ("silence peak %.1e, -50 dBFS sine %+.1f dB", silent, ratio));
    }

    // CPU, 48 kHz, 512-frame blocks: each model alone, all ten on, all off
    {
        std::vector<float> l10, r10;
        rackt::loop (l10, r10, sr, 10.0);
        auto cpu = [&] (const Settings& s) {
            double best = 1e9;
            for (int k = 0; k < 2; ++k)
                best = std::min (best, rackt::render (s, l10, r10, sr, 512).seconds);
            return 100.0 * best / 10.0;
        };
        std::map<std::string, std::string> rows;
        for (const auto& c : rackt::cases())
        {
            const auto slot = c.name.substr (0, c.name.find (' '));
            rows[slot] += fmt ("%s%s %.2f", rows[slot].empty() ? "" : ", ", c.name.substr (c.name.find (' ') + 1).c_str(), cpu (c.s));
        }
        for (const auto& [slot, row] : rows)
            check (true, "cpu rack " + slot, row + " %");
        const double ten = cpu (rackt::allTen());
        auto heavy = rackt::allTen();
        heavy.distortType = DistortType::fold;
        heavy.spaceModel = SpaceModel::rock;
        heavy.echoMode = EchoMode::tape;
        heavy.noiseType = NoiseType::dust;
        const double heavyTen = cpu (heavy);
        const double off = cpu (Settings {});
        check (ten < 5.0, "cpu rack all ten on (< 5 % of a core)", fmt ("%.2f %% (heaviest models: %.2f %%)", ten, heavyTen));
        check (off < 0.05, "cpu rack all off", fmt ("%.3f %%", off));
    }
}

} // namespace

// --- the record (0.5.0 step 6): the platter, the fader, the record's sound on every engine ------------------------

namespace rec
{
// a scripted take: the record's settings and inputs at their frames (as the plugin gives them), rendered in blocks of
// any size (0 = random); a block is split where the settings change (the plugin renders up to a move, then sets it)
struct Take
{
    struct Act
    {
        int64_t at = 0;
        bool isSettings = false;
        record::Settings s;
        Event e;  // offset: ignored (at is the frame)
        bool isInfo = false;
        SampleInfo info;
    };
    std::vector<Act> acts;
    void set (int64_t at, const record::Settings& s) { acts.push_back ({ at, true, s, {}, false, {} }); }
    void input (int64_t at, record::Input in, double value, int source = 0)
    {
        acts.push_back ({ at, false, {}, Event::recordInput (0, in, value, source), false, {} });
    }
    void sound (int64_t at, const SampleInfo& i) { acts.push_back ({ at, false, {}, {}, true, i }); }
    void event (int64_t at, const Event& e) { acts.push_back ({ at, false, {}, e, false, {} }); }
};

struct Deck
{
    Engine engine;
    double sr;
    int64_t start, end;
    double beat0 = std::numeric_limits<double>::quiet_NaN();  // the DAW's beat at frame 0 (playing), NaN = stopped
    int64_t done = 0;                                           // frames rendered by earlier runs
    Deck (const Audio& audio, double rate, int64_t rangeStart, int64_t rangeEnd, const SampleInfo& info, bool offline = true)
        : sr (rate), start (rangeStart), end (rangeEnd)
    {
        engine.prepare (rate, 4096);
        auto src = std::make_shared<Source>();
        src->audio = audio;
        static std::atomic<uint64_t> ids { 1000 };
        src->id = ids++;
        engine.setSource (src);
        engine.setNonRealtime (offline);
        engine.setSampleInfo (info);
        engine.setRange (rangeStart, rangeEnd);
        // the slices: eight across the range (black's moving filter opens on them)
        const int64_t n = (rangeEnd - rangeStart) / 8;
        for (int k = 0; k < 8; ++k)
            engine.setRegion (k, rangeStart + k * n, rangeStart + (k + 1) * n);
    }
    // renders the take; `status` (optional) gets the record's status after each block's last frame, by frame
    Audio run (Take take, int64_t frames, int block, double hostBpm = 0.0, unsigned seed = 7, bool countAllocations = false,
               std::vector<std::pair<int64_t, Engine::RecordStatus>>* status = nullptr, double* seconds = nullptr)
    {
        // (at a frame, the settings first: the plugin sets its parameters before the block's MIDI)
        std::stable_sort (take.acts.begin(), take.acts.end(), [] (const Take::Act& a, const Take::Act& b) {
            const bool sa = a.isSettings || a.isInfo, sb = b.isSettings || b.isInfo;
            return a.at != b.at ? a.at < b.at : (sa && ! sb);
        });
        Audio out (2, frames, sr);
        std::mt19937 rng (seed);
        std::vector<Event> events;
        events.reserve (256);
        size_t next = 0;
        int64_t pos = 0;
        while (pos < frames)
        {
            // the settings and sound at this frame, before the block
            while (next < take.acts.size() && take.acts[next].at <= pos && (take.acts[next].isSettings || take.acts[next].isInfo))
            {
                if (take.acts[next].isSettings)
                    engine.setRecord (take.acts[next].s);
                else
                    engine.setSampleInfo (take.acts[next].info);
                ++next;
            }
            int n = block > 0 ? block : (int) std::uniform_int_distribution<int> (1, 1500) (rng);
            n = (int) std::min<int64_t> (n, frames - pos);
            events.clear();
            size_t k = next;
            for (; k < take.acts.size(); ++k)
            {
                const auto& a = take.acts[k];
                if (a.at >= pos + n)
                    break;
                if (a.isSettings || a.isInfo)
                {
                    n = (int) std::max<int64_t> (1, a.at - pos);  // the block ends where the settings move
                    break;
                }
                Event e = a.e;
                e.offset = (int) (a.at - pos);
                events.push_back (e);
            }
            while (! events.empty() && events.back().offset >= n)
                events.pop_back();
            next += events.size();
            if (std::isfinite (beat0))
                engine.setBeat (beat0 + (double) (done + pos) * (hostBpm > 0.0 ? hostBpm : 120.0) / 60.0 / sr, true);
            if (countAllocations)
                countAllocs = true;
            const auto t0 = std::chrono::steady_clock::now();
            engine.process (out.data[0].data() + pos, out.data[1].data() + pos, n, events.data(), (int) events.size(), hostBpm);
            if (seconds != nullptr)
                *seconds += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            countAllocs = false;
            pos += n;
            if (status != nullptr)
                status->push_back ({ pos, engine.recordStatus() });
        }
        done += frames;
        return out;
    }
};

record::Settings playing (bool on = true)
{
    record::Settings s;
    s.motor = on;
    s.stopSeconds = 0.0;
    return s;
}

double rms (const Audio& a, int64_t from, int64_t to)
{
    double e = 0.0;
    int64_t n = 0;
    for (int64_t i = from; i < to && i < a.frames(); ++i, ++n)
        e += (double) a.data[0][(size_t) i] * a.data[0][(size_t) i];
    return n > 0 ? std::sqrt (e / (double) n) : 0.0;
}

bool finiteAudio (const Audio& a)
{
    for (auto& ch : a.data)
        for (float x : ch)
            if (! std::isfinite (x))
                return false;
    return true;
}

bool equal (const Audio& a, const Audio& b) { return a.data == b.data; }

double largestStep (const Audio& a, int64_t from, int64_t to)
{
    double m = 0.0;
    for (int ch = 0; ch < 2; ++ch)
        for (int64_t i = std::max<int64_t> (1, from); i < to && i < a.frames(); ++i)
            m = std::max (m, (double) std::abs (a.data[(size_t) ch][(size_t) i] - a.data[(size_t) ch][(size_t) i - 1]));
    return m;
}

// a loop with a steady 220 Hz tone and a quieter 1760 Hz one (pitch checks), and a beat of noise hits
Audio toneLoop (double sr, double seconds)
{
    Audio a (2, (int64_t) (sr * seconds), sr);
    std::mt19937 rng (5);
    std::normal_distribution<float> noise (0.0f, 0.05f);
    for (int64_t i = 0; i < a.frames(); ++i)
    {
        const double t = (double) i / sr;
        const double beat = std::fmod (t, 0.5);
        const float hit = beat < 0.03 ? (float) std::exp (-beat * 60.0) : 0.0f;
        const float tone = (float) (0.3 * std::sin (2 * std::numbers::pi * 220.0 * t) + 0.05 * std::sin (2 * std::numbers::pi * 1760.0 * t));
        a.data[0][(size_t) i] = tone + hit * noise (rng);
        a.data[1][(size_t) i] = tone + hit * noise (rng);
    }
    return a;
}

SampleInfo engineInfo (machine::Kind kind, bool stretch = false)
{
    SampleInfo s { 120.0, true, false };
    s.mode = stretch ? Mode::stretch : Mode::classic;
    s.machine.kind = kind;
    return s;
}

const char* kindName (machine::Kind k)
{
    switch (k)
    {
        case machine::Kind::clean: return "clean";
        case machine::Kind::grey: return "grey";
        case machine::Kind::black: return "black";
        case machine::Kind::purple: return "purple";
        case machine::Kind::cyan: return "cyan";
    }
    return "?";
}
} // namespace rec

void recordChecks()
{
    using record::Input;
    std::printf ("\n== the record: platter, fader, the record's sound\n");
    const double sr = 48000.0;

    // --- the platter alone -------------------------------------------------------------------------------------
    {
        record::Platter p;
        p.prepare (sr);
        p.setMotor (true, 0.0, 0.5);
        const double first = p.step();
        for (int i = 1; i < (int) (1.8 * sr); ++i)
            p.step();
        check (first == 1.0 && std::abs (p.turns() - 1.0) < 1e-9, "platter: 33 1/3 rpm, full speed on the first frame (at once)",
               fmt ("first %.3f, 1.8 s = %.9f turns", first, p.turns()));
        // stop like a tape over the stop time: a straight line from 1 to 0, half the groove of the time
        p.setMotor (false, 0.0, 0.5);
        const double p0 = p.position();
        double worst = 0.0;
        int64_t stopped = -1;
        for (int i = 0; i < (int) sr; ++i)
        {
            const double v = p.step();
            if (i < (int) (0.5 * sr) - 2)
                worst = std::max (worst, std::abs (v - (1.0 - (double) (i + 1) / (0.5 * sr))));
            if (v == 0.0 && stopped < 0)
                stopped = i;
        }
        check (worst < 1e-3 && std::abs ((double) stopped / sr - 0.5) < 0.001 && std::abs (p.position() - p0 - 0.25) < 0.001,
               "platter: stop slows like a tape over the stop time", fmt ("line off %.1e, stopped at %.4f s, %.4f s of groove", worst, (double) stopped / sr, p.position() - p0));
        // start over the start time (1/8 beat at 120 = 62.5 ms): a straight line up
        p.setMotor (true, 0.0625, 0.5);
        worst = 0.0;
        for (int i = 0; i < (int) (0.0625 * sr); ++i)
            worst = std::max (worst, std::abs (p.step() - (double) (i + 1) / (0.0625 * sr)));
        check (worst < 1e-3 && std::abs (p.step() - 1.0) < 1e-9, "platter: start rises over the start time", fmt ("line off %.1e", worst));
        // at once: stops within 25 ms (the slipmat's catch), no step
        p.setMotor (false, 0.0, 0.0);
        int frames = 0;
        while (p.step() > 0.0 && frames < (int) sr)
            ++frames;
        check (std::abs ((double) frames / sr - 0.025) < 0.0005, "platter: stop at once takes 25 ms", fmt ("%.2f ms", 1000.0 * frames / sr));
    }
    {
        // the hand: grabs where the record is (it stops within ms, never comes back), moves it by the hand's moves
        record::Platter p;
        p.prepare (sr);
        p.setMotor (true, 0.0, 0.0);
        for (int i = 0; i < 4800; ++i)
            p.step();
        const double at = p.position();
        p.setGrab (true, 7.3);  // the hand is anywhere: only its moves count
        double last = p.position(), back = 0.0;
        for (int i = 0; i < (int) (0.3 * sr); ++i)
        {
            p.step();
            back = std::max (back, last - p.position());
            last = p.position();
        }
        const double stop = p.position() - at;
        check (back <= 0.0 && std::abs (stop - 1.0 / (2.0 * std::numbers::pi * record::handHz)) < 1e-4 && std::abs (p.speed()) < 1e-6,
               "platter: a hand stops it where it is (no jump back)", fmt ("%.2f ms on, back %.1e", 1000.0 * stop, back));
        const double held = p.position();
        p.setHand (7.4);
        double fastest = 0.0;
        for (int i = 0; i < (int) (0.5 * sr); ++i)
            fastest = std::max (fastest, std::abs (p.step()));
        check (std::abs (p.position() - held - 0.18) < 1e-6 && fastest <= record::handMaxSpeed + 1e-9,
               "platter: the hand moves it as much as the hand (relative)", fmt ("+0.1 turn = %.6f s, fastest %.1fx", p.position() - held, fastest));
        p.setGrab (false, 7.4);
        int frames = 0;
        while (std::abs (p.step() - 1.0) > 1e-9 && frames < (int) sr)
            ++frames;
        check ((double) frames / sr <= 0.0251, "platter: let go, it catches the motor within 25 ms", fmt ("%.2f ms", 1000.0 * frames / sr));
    }
    {
        // MIDI's ways: jog (hand on while it turns), touch (no jump), the wheel, hold
        record::Platter p;
        p.prepare (sr);
        p.setMotor (true, 0.0, 0.0);
        for (int i = 0; i < 4800; ++i)
            p.step();
        double at = p.position();
        for (int k = 0; k < 10; ++k)
        {
            p.jog (0.01);  // ten ticks, one every 10 ms
            for (int i = 0; i < 480; ++i)
                p.step();
        }
        const bool heldThen = p.handOn();
        for (int i = 0; i < (int) (0.05 * sr); ++i)
            p.step();
        const double moved = p.position() - at - 1.0 / (2.0 * std::numbers::pi * record::handHz);
        for (int i = 0; i < (int) (0.2 * sr); ++i)
            p.step();
        check (heldThen && std::abs (moved - 0.18) < 0.005 && ! p.handOn() && std::abs (p.speed() - 1.0) < 1e-9,
               "platter: an endless knob turns it, a pause lets go", fmt ("10 x 0.01 turn = %.4f s, then %.2fx", moved, p.speed()));
        p.touch (2, 0.9);  // a strip touched far from 0: grabs, no jump (it stops where a turning record stops)
        at = p.position();
        for (int i = 0; i < 2400; ++i)
        {
            p.step();
            if (i % 480 == 0)
                p.touch (2, 0.9);
        }
        const double grabbed = p.position() - at;
        at = p.position();
        p.touch (2, 0.95);
        for (int i = 0; i < 4800; ++i)
        {
            p.step();
            if (i % 480 == 0 && i > 0)
                p.touch (2, 0.95);
        }
        check (grabbed < 1.0 / (2.0 * std::numbers::pi * record::handHz) + 0.001 && std::abs (p.position() - at - 0.09) < 0.002, "platter: a touch strip grabs without a jump, moves it",
               fmt ("%.4f s on the touch, +0.05 turn = %.4f s", grabbed, p.position() - at));
        for (int i = 0; i < (int) (0.3 * sr); ++i)
            p.step();
        p.wheel (1.0);
        for (int i = 0; i < 4800; ++i)
            p.step();
        const double up = p.speed();
        p.wheel (-1.0);
        for (int i = 0; i < 9600; ++i)
            p.step();
        const double down = p.speed();
        p.wheel (0.0);
        for (int i = 0; i < 4800; ++i)
            p.step();
        check (std::abs (up - 2.0) < 1e-9 && std::abs (down + 1.0) < 1e-9 && std::abs (p.speed() - 1.0) < 1e-9,
               "platter: the pitch wheel pushes to 2x, pulls to -1x, centre 1x", fmt ("%.2f, %.2f, %.2f", up, down, p.speed()));
        p.hold (5, true);
        for (int i = 0; i < 9600; ++i)
            p.step();
        const double stopped = p.speed();
        p.hold (5, false);
        for (int i = 0; i < 2400; ++i)
            p.step();
        check (std::abs (stopped) < 1e-3 && std::abs (p.speed() - 1.0) < 1e-9, "platter: a pad holds it while pressed",
               fmt ("%.4f held, %.2f let go", stopped, p.speed()));
        // nonsense in: still a number
        p.jog (std::numeric_limits<double>::quiet_NaN());
        p.touch (1, std::numeric_limits<double>::infinity());
        p.wheel (std::numeric_limits<double>::quiet_NaN());
        p.setMotor (true, std::numeric_limits<double>::quiet_NaN(), -1.0);
        p.setHand (std::numeric_limits<double>::quiet_NaN());
        bool fine = true;
        for (int i = 0; i < 4800; ++i)
            fine = fine && std::isfinite (p.step()) && std::isfinite (p.position());
        check (fine, "platter: NaN and Inf inputs stay out");
    }

    // --- the fader -----------------------------------------------------------------------------------------------
    {
        using record::faderGain;
        const double in = record::defaultCutIn;
        bool monotonic = true;
        for (double c : { 0.0, 0.25, 0.5, 0.75, 1.0 })
        {
            double last = -1.0;
            for (int i = 0; i <= 1000; ++i)
            {
                const double g = faderGain (i / 1000.0, c, in, false);
                monotonic = monotonic && g >= last - 1e-12 && g >= 0.0 && g <= 1.0;
                last = g;
            }
        }
        const double closed = faderGain (in, 1.0, in, false), justPast = faderGain (in + 0.001, 1.0, in, false),
                     sharpOpen = faderGain (in + record::sharpWidth * (1.0 - in), 1.0, in, false), smoothMid = faderGain (0.51, 0.0, in, false),
                     rev = faderGain (0.0, 1.0, in, true), revClosed = faderGain (1.0, 1.0, in, true), nan = faderGain (std::nan (""), std::nan (""), std::nan (""), false);
        check (monotonic && closed == 0.0 && justPast > 0.0 && sharpOpen > 0.9999 && std::abs (smoothMid - std::sqrt (0.5)) < 0.01 && rev > 0.9999
                   && revClosed == 0.0 && nan == 1.0,
               "fader: curve smooth .. sharp, cut-in, reverse", fmt ("cut-in %.0f %%, sharp open at %.1f %%, smooth middle %.3f", in * 100.0, (in + record::sharpWidth * (1.0 - in)) * 100.0, smoothMid));
        check (faderGain (0.019, 1.0, in, false) == 0.0 && faderGain (0.05, 1.0, 0.04, false) > 0.0 && faderGain (0.05, 1.0, 0.06, false) == 0.0,
               "fader: no sound before the cut-in");
        record::Ramp r;
        r.prepare (sr, record::faderSeconds);
        r.reset (0.0);
        r.set (1.0);
        int frames = 0;
        while (r.next() < 1.0 && frames < 1000)
            ++frames;
        check ((double) (frames + 1) / sr < 0.001, "fader: smoothed in under 1 ms", fmt ("%.2f ms", 1000.0 * (frames + 1) / sr));
    }

    // --- the record's sound ----------------------------------------------------------------------------------------
    const Audio loop = rec::toneLoop (sr, 4.0);
    const int64_t rs = 24000, re = 24000 + 96000;  // the range: 2 s from 0.5 s
    {
        // clean repitch, key 0: the needle reads the sample as it is from where it is, looping in the range
        rec::Deck d (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        rec::Take t;
        t.set (1000, rec::playing());
        const Audio out = d.run (t, 1000 + 96000 + 48000, 512);
        double off = 0.0;
        for (int64_t i = 1200; i < 1000 + 96000 + 48000; ++i)
        {
            const int64_t src = rs + (i - 1000) % 96000;
            off = std::max (off, (double) std::abs (out.data[0][(size_t) i] - loop.data[0][(size_t) src]));
        }
        // the start: no larger step than the sample's own there (the read level rises over 2 ms)
        const double startStep = rec::largestStep (out, 990, 1200), own = rec::largestStep (loop, rs, rs + 200);
        check (off < 1e-5 && rec::rms (out, 0, 1000) == 0.0 && startStep <= own,
               "record: play reads the range from the needle, loops in it", fmt ("off %.1e, start's largest step %.3f (the sample's %.3f)", off, startStep, own));
    }
    {
        // repitch at key +12: the needle moves twice as fast (the range's rate), the tone an octave up
        SampleInfo s = rec::engineInfo (machine::Kind::clean);
        s.key = 12;
        rec::Deck d (loop, sr, rs, re, s);
        rec::Take t;
        t.set (0, rec::playing());
        std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
        const Audio out = d.run (t, 48000, 480, 0.0, 1, false, &st);
        const double needle = st.back().second.needle, hz = toneHz (out, 4800, 440.0, 32768);
        check (std::abs (needle - (double) (rs + 96000 - 0)) < 2.0 || std::abs (needle - (double) rs) < 2.0 || std::abs (needle - (rs + std::fmod (96000.0, 96000.0))) < 2.0,
               "record: repitch +12 moves the needle at twice the speed", fmt ("needle %.1f after 1 s (range %lld..%lld)", needle, (long long) rs, (long long) re));
        check (std::abs (hz - 440.0) < 0.5, "record: repitch +12 plays an octave up", fmt ("%.2f Hz", hz));
    }

    // every engine: forwards, backwards and pushed, in repitch and keep tempo
    for (machine::Kind kind : { machine::Kind::clean, machine::Kind::grey, machine::Kind::black, machine::Kind::purple })
        for (bool stretch : { false, true })
        {
            SampleInfo s = rec::engineInfo (kind, stretch);
            if (stretch)
                s.key = 2;  // the bake: 2 st up at the host's tempo
            const double host = stretch ? 132.0 : 0.0;
            auto render = [&] (double wheel, std::vector<std::pair<int64_t, Engine::RecordStatus>>* st = nullptr) {
                rec::Deck d (loop, sr, rs, re, s);
                rec::Take t;
                t.set (0, rec::playing());
                t.input (0, Input::wheel, wheel);
                return d.run (t, 72000, 512, host, 1, false, st);
            };
            std::vector<std::pair<int64_t, Engine::RecordStatus>> fw, bw, up;
            const Audio forwards = render (0.0, &fw), backwards = render (-1.0, &bw), pushed = render (1.0, &up);
            const double tone = 220.0 * (stretch ? std::pow (2.0, 2.0 / 12.0) : 1.0);
            const double hzF = toneHz (forwards, 24000, tone, 32768), hzB = toneHz (backwards, 24000, tone, 32768),
                         hzU = toneHz (pushed, 24000, 2.0 * tone, 32768);
            const double rate = stretch ? 132.0 / 120.0 : 1.0;  // source frames a frame at 1x
            auto travel = [&] (const std::vector<std::pair<int64_t, Engine::RecordStatus>>& v) {
                // the needle's way from 0.5 s to 1 s (it wraps in the range)
                double a = 0.0, b = 0.0;
                for (auto& [f, x] : v)
                {
                    if (f == 24064)
                        a = x.needle;
                    if (f == 36352)
                        b = x.needle;
                }
                double d = b - a;
                if (d > 48000.0)
                    d -= 96000.0;
                if (d < -48000.0)
                    d += 96000.0;
                return d / (12288.0 * rate);
            };
            const double tf = travel (fw), tb = travel (bw), tu = travel (up);
            const double lf = 20.0 * std::log10 (rec::rms (forwards, 24000, 72000) + 1e-12), lb = 20.0 * std::log10 (rec::rms (backwards, 24000, 72000) + 1e-12);
            const double cents = 1200.0 * std::log2 (hzF / tone), centsB = 1200.0 * std::log2 (hzB / tone), centsU = 1200.0 * std::log2 (hzU / (2.0 * tone));
            // (keep tempo: the bake's own pitch, Rubber Band's on a loop with noise hits, a few cents off: the pads play
            // the same bake, checked below)
            const double tol = stretch ? 8.0 : (kind == machine::Kind::black ? 30.0 : (kind == machine::Kind::clean ? 1.0 : 5.0));
            check (rec::finiteAudio (forwards) && rec::finiteAudio (backwards) && std::abs (cents) < tol && std::abs (centsB) < tol && std::abs (centsU) < tol
                       && std::abs (tf - 1.0) < 0.01 && std::abs (tb + 1.0) < 0.01 && std::abs (tu - 2.0) < 0.02 && std::abs (lf - lb) < 1.5,
                   std::string ("record: ") + rec::kindName (kind) + (stretch ? " keep tempo" : " repitch") + ": forwards, backwards, 2x",
                   fmt ("needle %.3f / %.3f / %.3f x, tone %+.1f / %+.1f / %+.1f ct, level %.1f / %.1f dB", tf, tb, tu, cents, centsB, centsU, lf, lb));
        }

    {
        // keep tempo: the record at 1x reads the range's bake as the pads play it (the same frames)
        SampleInfo s = rec::engineInfo (machine::Kind::clean, true);
        s.key = 2;
        rec::Deck d (loop, sr, rs, re, s), p (loop, sr, rs, re, s);
        rec::Take t, u;
        t.set (0, rec::playing());
        Event on;
        on.pad = 0;
        u.event (0, on);
        const Audio deck = d.run (t, 10000, 512, 132.0), pad = p.run (u, 10000, 512, 132.0);
        const Diff diff = compare (deck, pad);
        double off = 0.0;
        for (int64_t i = 200; i < 9000; ++i)
            off = std::max (off, (double) std::abs (deck.data[0][(size_t) i] - pad.data[0][(size_t) i]));
        check (off < 1e-5 && diff.peak > 0.1, "record: keep tempo at 1x plays the range's bake as the pads do",
               fmt ("largest difference %.1e", off));
    }

    {
        // bounce = live: one take (play, a drop, the host's grab and hand moves, MIDI jog, strip, wheel and hold, the fader
        // chopping, a stop) rendered twice, and at other block sizes: the same to the sample, on every engine
        for (machine::Kind kind : { machine::Kind::clean, machine::Kind::grey, machine::Kind::black, machine::Kind::purple })
            for (bool stretch : { false, true })
            {
                SampleInfo s = rec::engineInfo (kind, stretch);
                if (kind == machine::Kind::black)
                    s.machine.filter = stretch ? machine::Filter::moving : machine::Filter::bright;
                rec::Take t;
                record::Settings on = rec::playing();
                on.stopSeconds = 0.5;
                t.set (100, on);
                t.input (9000, Input::drop, (double) rs + 30000.0);
                record::Settings grab = on;
                grab.grab = true;
                grab.hand = 3.0;
                t.set (20000, grab);
                for (int k = 1; k <= 20; ++k)
                {
                    grab.hand = 3.0 + 0.05 * std::sin (k * 0.7);
                    t.set (20000 + k * 480, grab);
                }
                t.set (31000, on);
                for (int k = 0; k < 12; ++k)
                    t.input (40000 + k * 300, Input::jog, k < 6 ? 0.02 : -0.02);
                for (int k = 0; k < 16; ++k)
                    t.input (52000 + k * 200, Input::touch, 0.2 + 0.1 * std::sin (k * 0.5), 1);
                t.input (60000, Input::wheel, -0.8);
                t.input (64000, Input::wheel, 0.4);
                t.input (66000, Input::wheel, 0.0);
                t.input (68000, Input::hold, 1.0, 2);
                t.input (70000, Input::hold, 0.0, 2);
                record::Settings chop = on;
                for (int k = 0; k < 16; ++k)
                {
                    chop.fader = (k & 1) ? 0.0 : 1.0;
                    t.set (74000 + k * 600, chop);
                }
                record::Settings stop = chop;
                stop.motor = false;
                t.set (86000, stop);
                const int64_t len = 100000;
                rec::Deck a (loop, sr, rs, re, s), b (loop, sr, rs, re, s);
                const double host = stretch ? 132.0 : 0.0;
                const Audio ref = a.run (t, len, 512, host), again = b.run (t, len, 512, host);
                double worst = compare (ref, again).maxAbs;
                for (int block : { 1, 64, 333, 2048, 0 })
                {
                    rec::Deck c (loop, sr, rs, re, s);
                    worst = std::max (worst, compare (ref, c.run (t, len, block, host, (unsigned) block + 3)).maxAbs);
                }
                check (worst == 0.0 && rec::finiteAudio (ref) && rec::rms (ref, 1000, 9000) > 0.01,
                       std::string ("record: bounce = live, ") + rec::kindName (kind) + (stretch ? " keep tempo" : " repitch"),
                       fmt ("same twice and at blocks 1 .. 2048, random: largest difference %.1e", worst));
            }
    }

    {
        // the fader: closed is silent within 1 ms; sharp opens on a hair; the cut pad and the fader both close it
        rec::Deck d (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        rec::Take t;
        record::Settings s = rec::playing();
        t.set (0, s);
        s.fader = 0.0;
        t.set (24000, s);
        s.fader = 0.1;
        t.set (36000, s);
        const Audio out = d.run (t, 48000, 512);
        const double closed = rec::rms (out, 24000 + 48, 36000), open = rec::rms (out, 36000 + 48, 48000), before = rec::rms (out, 12000, 24000);
        check (closed == 0.0 && std::abs (20.0 * std::log10 (open / before)) < 0.01, "record: the fader closes it within 1 ms, sharp opens it at 10 %",
               fmt ("closed %.1e, 10 %% open %.2f dB", closed, 20.0 * std::log10 (open / before)));

        // cut pad + fader: the rack after the engine (as in the plugin); the record sounds only where both are open
        rec::Deck e (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        fx::Rack rack;
        rack.prepare (sr, 512);
        rack.set ({});
        rec::Take u;
        record::Settings f = rec::playing();
        u.set (0, f);
        for (int k = 0; k < 8; ++k)
        {
            f.fader = (k & 1) ? 0.0 : 1.0;
            u.set (4800 + k * 2400, f);
        }
        Audio mixOut (2, 48000, sr);
        int64_t pos = 0;
        std::vector<int64_t> cuts { 6000, 9000, 15000, 18000 };
        const Audio raw = e.run (u, 48000, 512);
        mixOut = raw;
        bool cutHeld = false;
        for (pos = 0; pos < 48000; pos += 600)
        {
            const bool want = (pos >= 6000 && pos < 9000) || (pos >= 15000 && pos < 18000);
            if (want != cutHeld)
            {
                if (want)
                    rack.padDown (fx::Pad::cut);
                else
                    rack.padUp (fx::Pad::cut);
                cutHeld = want;
            }
            rack.process (mixOut.data[0].data() + pos, mixOut.data[1].data() + pos, 600, { (double) pos / 24000.0, 120.0 });
        }
        auto quiet = [&] (int64_t a, int64_t b) { return rec::rms (mixOut, a, b) < 1e-4; };
        auto loud = [&] (int64_t a, int64_t b) { return rec::rms (mixOut, a, b) > 0.05; };
        // fader open 4800-7200, closed 7200-9600, open 9600-12000 ... ; cut 6000-9000, 15000-18000
        check (loud (5000, 5900) && quiet (6500, 7100) && quiet (7400, 9000) && loud (9800, 11900) && quiet (12300, 14300)
                   && loud (14500, 14900) && quiet (15500, 16700),
               "record: the cut pad and the fader chop it together (transformer)");
    }

    {
        // (0.6.1) the cue is set by "set cue" alone: a drop (stopped or playing) and a hand let go never move it; each
        // DAW start takes the needle back to it
        rec::Deck d (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        rec::Take t;
        t.input (100, Input::drop, (double) rs + 40000.0);   // stopped: the needle only
        t.input (150, Input::cueHere, 0.0);                  // the cue where the needle is
        t.input (160, Input::drop, (double) rs + 50000.0);   // a drop after it: the needle only
        t.input (200, Input::transport, 1.0);
        t.set (200, rec::playing());
        t.input (24000, Input::drop, (double) rs + 70000.0);  // while it plays: not the cue
        t.input (30000, Input::transport, 0.0);
        t.set (30000, rec::playing (false));
        t.input (40000, Input::transport, 1.0);
        t.set (40000, rec::playing());
        std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
        d.run (t, 41000, 100, 0.0, 1, false, &st);
        double at40 = 0.0, cue = 0.0, cue170 = 0.0;
        for (auto& [f, x] : st)
        {
            if (f == 200)
                cue170 = x.cue;
            if (f == 40100)
            {
                at40 = x.needle;
                cue = x.cue;
            }
        }
        check (std::abs (cue170 - (rs + 40000.0)) < 1e-6 && std::abs (cue - (rs + 40000.0)) < 1e-6 && std::abs (at40 - (rs + 40100.0)) < 1.0,
               "record: only set cue sets the cue (a drop never), a DAW start takes the needle back to it",
               fmt ("cue %.0f then %.0f, needle %.0f after 100 frames", cue170 - rs, cue - rs, at40 - rs));
        // the hand let go while the DAW is stopped: the cue stays (0.6.1; before, it moved to where the hand let go)
        rec::Deck e (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        rec::Take u;
        record::Settings g;
        g.grab = true;
        g.hand = 0.0;
        u.set (100, g);
        g.hand = 0.2;
        u.set (2000, g);
        g.grab = false;
        u.set (12000, g);
        std::vector<std::pair<int64_t, Engine::RecordStatus>> st2;
        e.run (u, 13000, 500, 0.0, 1, false, &st2);
        const double moved = st2.back().second.cue - (double) rs, needleMoved = st2.back().second.needle - (double) rs;
        check (std::abs (moved) < 1e-6 && needleMoved > 0.19 * 1.8 * sr, "record: a hand let go (DAW stopped) moves the needle, never the cue",
               fmt ("cue %.1f frames on, needle %.0f", moved, needleMoved));
    }

    {
        // (0.6.1) following the song: a cue set while the DAW is stopped is where the next DAW start begins (wherever the
        // DAW starts), set cue while it plays keeps the needle where it is (no jump), back to cue jumps to the cue and
        // runs on from there; the same at any block size
        auto take = [&] (int block) {
            rec::Deck d (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
            d.beat0 = std::numeric_limits<double>::quiet_NaN();
            record::Settings f = rec::playing (false);
            f.sync = true;
            rec::Take t;
            t.set (0, f);
            t.input (100, Input::drop, (double) rs + 30000.0);
            t.input (200, Input::cueHere, 0.0);
            std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
            d.run (t, 1000, block, 120.0, 1, false, &st);
            // the DAW starts at beat 37 (a bar in, somewhere in the song): the record from the cue
            d.beat0 = 37.0 - (double) d.done * 2.0 / sr;
            rec::Take u;
            f.motor = true;
            u.set (0, f);
            u.input (0, Input::transport, 1.0);
            u.input (24000, Input::cueHere, 0.0);   // half a second in: the cue here, the needle stays
            u.input (48000, Input::toCue, 0.0);     // a second in: back to it
            std::vector<std::pair<int64_t, Engine::RecordStatus>> st2;
            auto out = d.run (u, 72000, block, 120.0, 1, false, &st2);
            return std::make_pair (out, st2);
        };
        const auto [a, sa] = take (512);
        auto needleAt = [] (const std::vector<std::pair<int64_t, Engine::RecordStatus>>& st, int64_t frame) {
            for (auto& [f, x] : st)
                if (f >= frame)
                    return std::make_pair (x.needle, x.cue);
            return std::make_pair (0.0, 0.0);
        };
        const auto n512 = needleAt (sa, 512), n24k = needleAt (sa, 24064), n47k = needleAt (sa, 47616), n48k = needleAt (sa, 48128);
        // the range's frames a frame at speed 1 (keep tempo: at the DAW's 120); the range loops
        const double k = sa.back().second.framesPerTurn / (record::secondsPerTurn * sr), n = (double) (re - rs);
        auto at = [&] (double x) { return (double) rs + std::fmod (x - (double) rs, n); };
        auto near = [&] (double x, double want) { const double d = std::abs (x - at (want)); return std::min (d, n - d) < 2.0; };
        const bool fromCue = near (n512.first, rs + 30000.0 + 512.0 * k);
        const double setAt = rs + 30000.0 + 24000.0 * k;
        const bool kept = near (n24k.first, rs + 30000.0 + 24064.0 * k) && near (n24k.second, setAt);
        const bool back = near (n47k.first, rs + 30000.0 + 47616.0 * k) && near (n48k.first, setAt + 128.0 * k);
        check (fromCue && kept && back, "record: following the song, a DAW start begins at the cue, set cue keeps the needle, back to cue runs from the cue",
               fmt ("start %.0f, set cue %.0f (cue %.0f), before back %.0f, after %.0f", n512.first - rs, n24k.first - rs, n24k.second - rs,
                    n47k.first - rs, n48k.first - rs));
        // no jump where the cue was set: the largest step around frame 24000 is no bigger than the take's elsewhere
        const double around = rec::largestStep (a, 23900, 24200), elsewhere = rec::largestStep (a, 20000, 23800);
        check (around <= elsewhere * 1.5 + 1e-4, "record: set cue while following makes no jump in the sound", fmt ("step %.4f vs %.4f", around, elsewhere));
        bool same = true;
        for (int block : { 1, 7, 333, 4096 })
        {
            const auto [b, sb] = take (block);
            same = same && rec::equal (a, b);
        }
        check (same, "record: following the song with the cue's keys sounds the same at any block size");
    }

    {
        // (0.6.1) the hold on the record: the motor off over the hold's stop time (the record slows to a stop); let go, it
        // spins up over the hold's start time
        rec::Deck d (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        rec::Take t;
        record::Settings h = rec::playing();
        h.brakeStopSeconds = 0.5;
        h.brakeStartSeconds = 0.25;
        t.set (0, h);
        h.brake = true;
        t.set (4800, h);
        h.brake = false;
        t.set (48000, h);
        std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
        auto out = d.run (t, 72000, 256, 0.0, 1, false, &st);
        auto speedAt = [&] (int64_t frame) {
            for (auto& [f, x] : st)
                if (f >= frame)
                    return x.speed;
            return -1.0;
        };
        check (std::abs (speedAt (4800 + 12000) - 0.5) < 0.02 && speedAt (4800 + 25000) == 0.0 && rec::rms (out, 30000, 47000) < 1e-5
                   && std::abs (speedAt (48000 + 6000) - 0.5) < 0.02 && std::abs (speedAt (48000 + 13000) - 1.0) < 1e-9,
               "record: the hold slows it to a stop over its stop time, let go it spins up over its start time",
               fmt ("%.2f, %.2f, rms %.1e, %.2f, %.2f", speedAt (16800), speedAt (29800), rec::rms (out, 30000, 47000), speedAt (54000), speedAt (61000)));
    }

    {
        // (0.6.1) the hold for the rest (record::Brake): untouched while off, slows to silence over its stop time, spins
        // up over its start time and joins the live sound again exactly; the same at any block size; NaN in: silence
        std::vector<float> L (96000), R (96000);
        for (size_t i = 0; i < L.size(); ++i)
        {
            L[i] = (float) (0.5 * std::sin (2.0 * std::numbers::pi * 220.0 * (double) i / sr));
            R[i] = (float) (0.4 * std::sin (2.0 * std::numbers::pi * 330.0 * (double) i / sr));
        }
        auto run = [&] (int block) {
            record::Brake b;
            b.prepare (sr);
            std::vector<float> l = L, r = R;
            int64_t pos = 0;
            std::mt19937 rng (3);
            while (pos < (int64_t) l.size())
            {
                int n = block > 0 ? block : std::uniform_int_distribution<int> (1, 999) (rng);
                // the settings move at 4800 (on) and 48000 (off): the block ends there
                for (int64_t edge : { (int64_t) 4800, (int64_t) 48000 })
                    if (pos < edge && pos + n > edge)
                        n = (int) (edge - pos);
                n = (int) std::min<int64_t> (n, (int64_t) l.size() - pos);
                b.set (pos >= 4800 && pos < 48000, 0.25, 0.5);
                b.process (l.data() + pos, r.data() + pos, n);
                pos += n;
            }
            return std::make_pair (l, r);
        };
        const auto [l, r] = run (512);
        bool untouched = true, joined = true;
        for (int i = 0; i < 4800; ++i)
            untouched = untouched && l[(size_t) i] == L[(size_t) i] && r[(size_t) i] == R[(size_t) i];
        for (int i = 48000 + 12000 + 300; i < 96000; ++i)
            joined = joined && l[(size_t) i] == L[(size_t) i] && r[(size_t) i] == R[(size_t) i];
        double held = 0.0;
        for (int i = 4800 + 24300; i < 48000; ++i)
            held = std::max (held, (double) std::abs (l[(size_t) i]));
        bool same = true;
        for (int block : { 1, 7, 64, 4096, 0 })
        {
            const auto [l2, r2] = run (block);
            same = same && l2 == l && r2 == r;
        }
        record::Brake nb;
        nb.prepare (sr);
        nb.set (true, 0.0, 0.0);
        float nl[64], nr[64];
        for (int i = 0; i < 64; ++i)
            nl[i] = nr[i] = i % 2 == 0 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
        nb.process (nl, nr, 64);
        bool finite = true;
        for (int i = 0; i < 64; ++i)
            finite = finite && std::isfinite (nl[i]) && std::isfinite (nr[i]);
        check (untouched && held == 0.0 && joined && same && finite,
               "brake: untouched while off, silent once stopped, back on the live sound after its start, any block size, NaN safe",
               fmt ("untouched %d, held peak %.1e, joined %d, same %d, finite %d", (int) untouched, held, (int) joined, (int) same, (int) finite));
    }

    {
        // MIDI at its frame: a hold at frame 30123 of a block stops the record from there, not at the block's start
        rec::Deck d (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        rec::Take t;
        t.set (0, rec::playing());
        t.input (30123, Input::hold, 1.0);
        std::vector<std::pair<int64_t, Engine::RecordStatus>> a, b;
        rec::Deck d2 (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        const Audio x = d.run (t, 36000, 4096, 0.0, 1, false, &a), y = d2.run (t, 36000, 7, 0.0, 1, false, &b);
        rec::Deck d3 (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        rec::Take free;
        free.set (0, rec::playing());
        const Audio z = d3.run (free, 36000, 512);
        const double before = compare (x, z, 30124).maxAbs, after = compare (x, z).maxAbs;
        int64_t silent = -1;
        for (int64_t i = 35999; i >= 0 && x.data[0][(size_t) i] == 0.0f; --i)
            silent = i;
        // (a heavy record since 0.5.1: the hand's 14 Hz spring brings it under the quiet speed in about 45 ms)
        check (compare (x, y).maxAbs == 0.0 && before == 0.0 && after > 0.0 && silent > 30123 && silent < 30123 + 3000,
               "record: a MIDI hold acts at its own frame, the held record falls silent",
               fmt ("blocks 4096 and 7 the same; untouched to frame 30123, silent %.1f ms after the hold", 1000.0 * (double) (silent - 30123) / sr));
    }

    {
        // a new sample while the record plays: the record fades out over 5 ms and stays silent until the new sample
        // comes (the next block), the needle at the range's start, and plays on from there (it never waits for the
        // record to stop)
        rec::Deck d (loop, sr, rs, re, rec::engineInfo (machine::Kind::clean));
        rec::Take t;
        t.set (0, rec::playing());
        d.run (t, 24000, 512);
        auto next = std::make_shared<Source>();
        next->audio = rec::toneLoop (sr, 4.0);
        next->id = 4242;
        d.engine.setSource (next);
        std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
        const Audio out = d.run (t, 9600, 512, 0.0, 1, false, &st);
        const double needle = st.back().second.needle;
        int64_t gap = 0;
        for (int64_t i = 0; i < 4096; ++i)
            gap += out.data[0][(size_t) i] == 0.0f ? 1 : 0;
        check (needle > (double) rs + 9600.0 - 2048.0 && needle < (double) rs + 9600.0 && rec::rms (out, 4800, 9600) > 0.01 && gap < 1100,
               "record: a new sample while it plays comes within a block (the needle at the range's start), it plays on",
               fmt ("needle %.0f frames into the range after 9600, %lld silent frames", needle - (double) rs, (long long) gap));
    }

    {
        // no allocation while it plays and is scratched (every engine), nonsense in stays out
        long worst = 0;
        bool fine = true;
        for (machine::Kind kind : { machine::Kind::clean, machine::Kind::grey, machine::Kind::black, machine::Kind::purple })
            for (bool stretch : { false, true })
            {
                SampleInfo s = rec::engineInfo (kind, stretch);
                s.machine.filter = machine::Filter::moving;
                rec::Deck d (loop, sr, rs, re, s, false);
                rec::Take warm;
                warm.set (0, rec::playing());
                d.run (warm, 4096, 512, stretch ? 132.0 : 0.0);  // the first blocks publish what it wants
                d.engine.waitUntilBaked (60.0);
                d.run (warm, 1024, 512, stretch ? 132.0 : 0.0);  // (and take what came)
                rec::Take t;
                record::Settings on = rec::playing();
                t.set (0, on);
                for (int k = 0; k < 40; ++k)
                    t.input (2000 + k * 300, Input::jog, (k % 8 < 4) ? 0.03 : -0.03);
                t.input (20000, Input::wheel, -1.0);
                t.input (30000, Input::touch, 0.5, 3);
                t.input (30500, Input::touch, 0.7, 3);
                allocs = 0;
                const Audio out = d.run (t, 40000, 256, stretch ? 132.0 : 0.0, 1, true);
                worst = std::max (worst, allocs.load());
                fine = fine && rec::finiteAudio (out);
            }
        check (worst == 0 && fine, "record: no allocation on the audio thread while it plays and scratches", fmt ("%ld allocations", worst));

        rec::Deck d (loop, sr, rs, re, rec::engineInfo (machine::Kind::grey));
        rec::Take t;
        record::Settings s = rec::playing();
        const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
        s.fader = nan;
        s.curve = inf;
        s.cutIn = nan;
        s.startSeconds = nan;
        s.stopSeconds = -inf;
        t.set (0, s);
        s.grab = true;
        s.hand = nan;
        t.set (5000, s);
        s.hand = inf;
        t.set (6000, s);
        t.input (7000, Input::jog, nan);
        t.input (7100, Input::touch, inf, 9);
        t.input (7200, Input::touch, -inf, -1);
        t.input (7300, Input::wheel, nan);
        t.input (7400, Input::drop, inf);
        t.input (7500, Input::drop, nan);
        const Audio out = d.run (t, 20000, 512);
        check (rec::finiteAudio (out), "record: NaN and Inf settings and inputs stay out");
    }

    {
        // CPU: 10 s of the record playing and scratched (a knob back and forth), 48 kHz, 512-frame blocks
        std::string row;
        double worst = 0.0;
        for (machine::Kind kind : { machine::Kind::clean, machine::Kind::grey, machine::Kind::black, machine::Kind::purple })
            for (bool stretch : { false, true })
            {
                SampleInfo s = rec::engineInfo (kind, stretch);
                if (kind == machine::Kind::black)
                    s.machine.filter = machine::Filter::moving;
                rec::Deck d (loop, sr, rs, re, s, false);
                rec::Take warm;
                warm.set (0, rec::playing());
                d.run (warm, 4096, 512, stretch ? 132.0 : 0.0);
                d.engine.waitUntilBaked (60.0);
                d.run (warm, 1024, 512, stretch ? 132.0 : 0.0);
                rec::Take t;
                t.set (0, rec::playing());
                for (int k = 0; k < 400; ++k)
                    t.input (48000 + k * 1000, Input::jog, (k % 10 < 5) ? 0.04 : -0.04);
                double seconds = 0.0;
                d.run (t, (int64_t) (10 * sr), 512, stretch ? 132.0 : 0.0, 1, false, nullptr, &seconds);
                const double pct = 100.0 * seconds / 10.0;
                worst = std::max (worst, pct);
                row += fmt ("%s%s %s %.2f", row.empty() ? "" : ", ", rec::kindName (kind), stretch ? "keep" : "repitch", pct);
            }
        check (true, "cpu record playing and scratched", row + " %");
        check (worst < 5.0, "cpu record under 5 % of a core", fmt ("%.2f %%", worst));
    }
}

// --- scratch patterns (0.5.0 step 7, flipper/Scratch.h) -----------------------------------------------------------

namespace scr
{
// a pad hit in scratch mode (or its release) for a take
Event hit (int pad, float velocity = 1.0f, bool on = true)
{
    Event e;
    e.type = on ? Event::Type::noteOn : Event::Type::noteOff;
    e.pad = pad;
    e.velocity = velocity;
    e.note = 60 + pad;
    e.scratch = on;
    return e;
}

record::Settings pick (int shape, double beats)
{
    record::Settings s;
    s.pattern = shape;
    s.patternBeats = beats;
    return s;
}

// a steady 440 Hz tone (every slice the same: the fader and the hand are what is heard)
Audio steady (double sr, double seconds)
{
    Audio a (2, (int64_t) (sr * seconds), sr);
    for (int64_t i = 0; i < a.frames(); ++i)
    {
        const auto x = (float) (0.5 * std::sin (2.0 * std::numbers::pi * 440.0 * (double) i / sr));
        a.data[0][(size_t) i] = x;
        a.data[1][(size_t) i] = x;
    }
    return a;
}

// the first frame two renders differ at (max: none)
int64_t firstDifference (const Audio& a, const Audio& b)
{
    const int64_t n = std::min (a.frames(), b.frames());
    for (int64_t i = 0; i < n; ++i)
        for (size_t ch = 0; ch < 2; ++ch)
            if (a.data[ch][(size_t) i] != b.data[ch][(size_t) i])
                return i;
    return a.frames() == b.frames() ? std::numeric_limits<int64_t>::max() : n;
}

// a steady level (a sample of DC: what comes out is the record's read level, by the hand's speed, times the fader,
// with no waveform in the way: a tone slows to nothing at each turn of the hand)
Audio level (double sr, double seconds)
{
    Audio a (2, (int64_t) (sr * seconds), sr);
    for (auto& ch : a.data)
        std::fill (ch.begin(), ch.end(), 0.5f);
    return a;
}

// sounds in [from, to): where the level (0.25 ms means) rises over 30 % of the loudest after falling under 10 %, and
// where each starts
std::vector<int64_t> bursts (const Audio& a, int64_t from, int64_t to, double loudest)
{
    std::vector<int64_t> at;
    bool on = false;
    for (int64_t i = from; i + 12 <= to; i += 12)
    {
        const double l = rec::rms (a, i, i + 12);
        if (! on && l > 0.3 * loudest)
        {
            at.push_back (i);
            on = true;
        }
        else if (on && l < 0.1 * loudest)
            on = false;
    }
    return at;
}
} // namespace scr

void scratchChecks()
{
    using scratch::Shape;
    std::printf ("\n== scratch patterns: eight shapes, the DAW's tempo and grid, hold and let go\n");
    const double sr = 48000.0;
    const char* names[] { "baby", "forward", "chirp", "tear", "transformer", "flare", "2-click flare", "crab" };

    // --- the shapes as data: the hand and the fader against the table ---------------------------------------------
    {
        bool ends = true, reach = true, named = true;
        for (int k = 0; k < scratch::numShapes; ++k)
        {
            const auto& d = scratch::shapeDef (k);
            ends = ends && scratch::hand (d, 0.0) == 0.0 && std::abs (scratch::hand (d, 0.999999)) < 1e-6 && scratch::hand (d, 1.0) == 0.0;
            double top = 0.0;
            for (int i = 0; i <= 1000; ++i)
                top = std::max (top, scratch::hand (d, i / 1000.0));
            reach = reach && std::abs (top - 1.0) < 1e-6;
            named = named && std::string (d.name) == names[k];
        }
        check (ends && reach && named && scratch::numShapes == 8,
               "scratch shapes: eight, named, each starts and ends at the slice's start and pushes the whole stroke");
    }
    {
        // where the fader is open (1) or shut (0), sampled through a 1-beat cycle with no travel
        auto open = [] (Shape s, double u, double beats = 1.0) { return scratch::fader (scratch::shapeDef (s), u, beats, 0.0) > 0.5; };
        auto all = [&] (Shape s, double a, double b, bool want, double beats = 1.0) {
            for (double u = a; u <= b; u += 0.001)
                if (open (s, u, beats) != want)
                    return false;
            return true;
        };
        const bool baby = all (Shape::baby, 0.0, 0.999, true);
        const bool forward = all (Shape::forward, 0.001, 0.499, true) && all (Shape::forward, 0.501, 0.999, false);
        const bool chirp = all (Shape::chirp, 0.0, 0.359, true) && all (Shape::chirp, 0.361, 0.639, false) && all (Shape::chirp, 0.641, 0.999, true);
        const bool flare = all (Shape::flare, 0.0, 0.219, true) && all (Shape::flare, 0.221, 0.279, false) && all (Shape::flare, 0.281, 0.719, true)
                           && all (Shape::flare, 0.721, 0.779, false) && all (Shape::flare, 0.781, 0.999, true);
        auto clicks = [&] (Shape s) {
            std::array<double, 40> at {};
            std::array<bool, 40> up {};
            const int n = scratch::edges (scratch::shapeDef (s), 1.0, at, up);
            int shut = 0, inPush = 0;
            for (int i = 0; i < n; ++i)
                if (up[(size_t) i])
                    inPush += at[(size_t) i] < 0.5 ? 1 : 0;
                else
                    ++shut;
            return std::pair { shut, inPush };
        };
        // 2-click flare: four clicks shut, two in each stroke (three sounds a stroke); crab: four taps open, all on the push
        const auto two = clicks (Shape::twoClickFlare), crab = clicks (Shape::crab);
        const bool crabPull = all (Shape::crab, 0.41, 0.999, false);
        // tear: the push in two with a pause (the hand still at half the stroke from 0.18 to 0.3)
        const auto& tear = scratch::shapeDef (Shape::tear);
        const bool pause = std::abs (scratch::hand (tear, 0.18) - 0.5) < 1e-9 && std::abs (scratch::hand (tear, 0.24) - 0.5) < 1e-9
                           && std::abs (scratch::hand (tear, 0.3) - 0.5) < 1e-9 && scratch::hand (tear, 0.4) > 0.5 && scratch::hand (tear, 0.1) < 0.5;
        // transformer: open on every 16th, whatever the cycle (4 a beat, 8 in 2 beats, 2 in half a beat)
        auto gates = [] (double beats) {
            std::array<double, 40> at {};
            std::array<bool, 40> up {};
            const int n = scratch::edges (scratch::shapeDef (Shape::transformer), beats, at, up);
            int opens = 0;
            bool onGrid = true;
            for (int i = 0; i < n; ++i)
                if (up[(size_t) i])
                {
                    ++opens;
                    const double inBeats = at[(size_t) i] * beats / scratch::gridBeats;  // in 16ths
                    onGrid = onGrid && std::abs (inBeats - std::floor (inBeats) - 0.05) < 1e-6;
                }
            return onGrid ? opens : -1;
        };
        check (baby && forward && chirp && flare && two.first == 4 && crab.second == 4 && crab.first == 4 && crabPull && pause
                   && gates (1.0) == 4 && gates (2.0) == 8 && gates (0.5) == 2 && gates (4.0) == 16,
               "scratch shapes: the fader shuts where the table says (forward's pull, chirp's far turn, flare's click), tear's pause, "
               "crab's four taps on the push, transformer on the 16ths",
               fmt ("2-click flare %d clicks; crab %d taps (%d on the push); transformer 16ths: %d / %d / %d / %d gates at 1/2, 1, 2, 4 beats",
                    two.first, crab.first, crab.second, gates (0.5), gates (1.0), gates (2.0), gates (4.0)));
        // the stroke: the slice's length, kept to 0.35 .. 1.4 cycles, by the hit (30 % at the softest), never faster than 7.5x
        const auto& baby_ = scratch::shapeDef (Shape::baby);
        const bool stroke = std::abs (scratch::stroke (baby_, 0.25, 0.5, 1.0) - 0.25) < 1e-12 && std::abs (scratch::stroke (baby_, 0.01, 0.5, 1.0) - 0.175) < 1e-12
                            && std::abs (scratch::stroke (baby_, 9.0, 0.5, 1.0) - 0.7) < 1e-12 && std::abs (scratch::stroke (baby_, 0.25, 0.5, 0.0) - 0.075) < 1e-12
                            && std::isfinite (scratch::stroke (baby_, std::nan (""), std::nan (""), std::nan ("")));
        // the steepest move (sampled) and the fastest push: never over maxSpeed, the longest stroke on every shape
        bool steep = true;
        double fastest = 0.0;
        for (int k = 0; k < scratch::numShapes; ++k)
        {
            const auto& d = scratch::shapeDef (k);
            double m = 0.0;
            for (int i = 0; i < 100000; ++i)
                m = std::max (m, std::abs (scratch::hand (d, (i + 1) / 100000.0) - scratch::hand (d, i / 100000.0)) * 100000.0);
            steep = steep && std::abs (m - scratch::steepest (d)) < 0.01 * scratch::steepest (d);
            for (double cycle : { 0.05, 0.5, 4.0 })
                fastest = std::max (fastest, scratch::stroke (d, 99.0, cycle, 1.0) * scratch::steepest (d) / cycle);
        }
        // the grid: the nearest 16th; before it waits, after it joins
        const auto a = scratch::startAt (1.13), b = scratch::startAt (1.27), c = scratch::startAt (2.0), d = scratch::startAt (2.0 - 1e-9);
        const bool grid = std::abs (a.wait - 0.12) < 1e-9 && a.into == 0.0 && b.wait == 0.0 && std::abs (b.into - 0.02) < 1e-9
                          && c.wait == 0.0 && c.into == 0.0 && d.wait == 0.0 && d.into == 0.0;
        check (stroke && grid && steep && fastest <= scratch::maxSpeed + 1e-9,
               "scratch: the stroke (slice length, 0.35 .. 1.4 cycles, hit strength, never over 7.5x) and the 16th grid (wait or join)",
               fmt ("fastest push %.2fx", fastest));
    }

    const Audio tone = scr::steady (sr, 4.0);
    const int64_t rs = 0, re = 96000;  // the range: 2 s, eight slices of 0.25 s
    auto deck = [&] (machine::Kind kind = machine::Kind::clean, bool stretch = false, bool offline = true) {
        auto d = std::make_unique<rec::Deck> (tone, sr, rs, re, rec::engineInfo (kind, stretch), offline);
        return d;
    };

    // --- the shapes heard: sounds a cycle at 120 BPM, 1 beat (24000 frames), a steady level: each push and pull, the
    // hand's stops (its turns, tear's pause) and the fader's cuts part them -------------------------------------------
    {
        const int want[] { 2, 1, 2, 3, 4, 4, 6, 4 };
        const Audio flat = scr::level (sr, 4.0);
        std::string detail;
        bool ok = true;
        for (int k = 0; k < scratch::numShapes; ++k)
        {
            rec::Deck d (flat, sr, rs, re, rec::engineInfo (machine::Kind::clean), true);
            rec::Take t;
            t.set (0, scr::pick (k, 1.0));
            t.event (0, scr::hit (2));
            const Audio out = d.run (t, 24000 * 4, 512, 120.0);
            double loudest = 0.0;
            for (int64_t i = 0; i + 12 <= out.frames(); i += 12)
                loudest = std::max (loudest, rec::rms (out, i, i + 12));
            std::string counts;
            int pull = 0;
            for (int c = 1; c < 3; ++c)
            {
                const auto b = scr::bursts (out, c * 24000, (c + 1) * 24000, loudest);
                ok = ok && (int) b.size() == want[k];
                counts += fmt ("%s%d", counts.empty() ? "" : "/", (int) b.size());
                for (auto f : b)
                    pull += f - c * 24000 < 12000 ? 0 : 1;
            }
            if (k == (int) Shape::crab || k == (int) Shape::forward)
            {
                ok = ok && pull == 0;  // nothing starts on the pull
                counts += pull == 0 ? " (push only)" : fmt (" (%d on the pull)", pull);
            }
            detail += fmt ("%s%s %s", detail.empty() ? "" : ", ", names[k], counts.c_str());
        }
        check (ok, "scratch shapes heard: baby 2 sounds a cycle, forward 1, chirp 2, tear 3, transformer 4 (16ths), flare 4, 2-click flare 6, crab 4 (push only)",
               detail);
    }

    // --- tempo: a cycle is its beats at the DAW's tempo, at several tempos and lengths --------------------------------
    {
        std::string detail;
        bool ok = true;
        for (double bpm : { 90.0, 120.0, 174.3 })
            for (double beats : scratch::lengths)
            {
                auto d = deck();
                d->beat0 = 0.0;  // on the beat
                rec::Take t;
                t.set (0, scr::pick (0, beats));
                t.event (0, scr::hit (1));
                const double cycle = beats * 60.0 / bpm * sr;
                std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
                d->run (t, (int64_t) (cycle * 3.2), 8, bpm, 1, false, &st);
                std::vector<int64_t> wraps;
                for (size_t i = 1; i < st.size(); ++i)
                    if (st[i].second.scratching && st[i].second.phase < st[i - 1].second.phase)
                        wraps.push_back (st[i].first);
                double off = 0.0;
                for (size_t k = 0; k < wraps.size(); ++k)
                    off = std::max (off, std::abs ((double) wraps[k] - (double) (k + 1) * cycle));
                const bool fine = wraps.size() == 3 && off <= 8.0;
                ok = ok && fine;
                if (! fine || beats == 1.0)
                    detail += fmt ("%s%.1f BPM %.1f beats: %d wraps, off by %.1f frames", detail.empty() ? "" : "; ", bpm, beats, (int) wraps.size(), off);
            }
        check (ok, "scratch: a cycle is 1/2, 1, 2 beats or a bar at the DAW's tempo (90, 120, 174.3 BPM)", detail);
    }

    // --- the grid: a hit just before a 16th waits for it, just after joins in time; the DAW stopped: at once ----------
    {
        // (the frame it started on: where the status first shows it, less the frames it has moved through its cycle)
        auto firstOn = [&] (double beat0, double& phase, double into = 0.0) {
            auto d = deck();
            d->beat0 = beat0;
            rec::Take t;
            t.set (0, scr::pick (0, 1.0));
            t.event (100, scr::hit (3));
            std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
            d->run (t, 6000, 1, 120.0, 1, false, &st);
            for (auto& [f, x] : st)
                if (x.scratching)
                {
                    phase = x.phase;
                    return f - (int64_t) std::llround ((x.phase - into) * 24000.0);
                }
            return (int64_t) -1;
        };
        double p1 = 0.0, p2 = 0.0, p3 = 0.0;
        // the hit at frame 100: beat 1.13 + 100 frames (0.0041667 beats) -> the 16th at 1.25 is 2780 frames on
        const int64_t before = firstOn (1.13, p1);
        // beat 1.27 at the hit: 0.02 beats past 1.25, it starts at once that far into its cycle
        const int64_t after = firstOn (1.27 - 100.0 / 24000.0, p2, 0.02);
        // stopped (no beat): at once from the cycle's start
        const int64_t stopped = firstOn (std::numeric_limits<double>::quiet_NaN(), p3);
        const int64_t wantBefore = 100 + std::llround ((1.25 - (1.13 + 100.0 / 24000.0)) * 24000.0);
        check (before == wantBefore && after == 100 && std::abs (p2 - (0.02 + 1.0 / 24000.0)) < 1e-6 && stopped == 100 && std::abs (p3 - 1.0 / 24000.0) < 1e-9,
               "scratch: starts on the DAW's 16ths (a hit before one waits, a hit after joins in time); the DAW stopped: at once",
               fmt ("early hit starts at %lld (want %lld), late hit at %lld phase %.5f, stopped at %lld", (long long) before, (long long) wantBefore,
                    (long long) after, p2, (long long) stopped));
    }

    // --- hold repeats, let go stops at once; the needle at the slice; the cue and a DAW start left alone --------------
    {
        auto d = deck();
        d->beat0 = 0.0;
        rec::Take t;
        t.set (0, scr::pick (0, 1.0));
        t.event (0, scr::hit (4));
        t.input (30000, record::Input::transport, 1.0);  // a DAW start mid-pattern: the needle stays with the pattern
        t.event (60100, scr::hit (4, 0.0f, false));
        std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
        const Audio out = d->run (t, 72000, 100, 120.0, 1, false, &st);
        int wraps = 0;
        bool onSlice = true, held = false;
        double cueBefore = -1.0, cueAfter = -1.0;
        for (size_t i = 1; i < st.size(); ++i)
        {
            const auto& x = st[i].second;
            if (x.scratching && x.phase < st[i - 1].second.phase)
                ++wraps;
            if (x.scratching)
            {
                onSlice = onSlice && x.scratchPad == 4 && x.needle >= 48000.0 - 1.0 && x.needle <= 48000.0 + 12000.0 + 1.0;
                held = held || x.hand;
            }
            if (st[i].first == 200)
                cueBefore = x.cue;
            if (st[i].first == 72000)
                cueAfter = x.cue;
        }
        const bool stopped = ! st.back().second.scratching && std::abs (st.back().second.speed) < 1e-12;
        // silent from 3 ms after the release (the read level's 2 ms slew), not before
        const double tail = rec::rms (out, 60100 + 144, 72000), lastCycle = rec::rms (out, 48000, 60000);
        check (wraps == 2 && onSlice && held && stopped && tail < 1e-6 && lastCycle > 0.05 && cueAfter == cueBefore,
               "scratch: held, it repeats on its slice (the platter's hand on); let go, it stops at once; the cue stays",
               fmt ("%d new cycles in 2.5, after the release rms %.1e (the last cycle %.3f), cue %.0f -> %.0f", wraps, tail, lastCycle, cueBefore, cueAfter));
    }

    // --- velocity: harder hits push further ------------------------------------------------------------------------
    {
        std::string detail;
        bool ok = true;
        double full = 0.0;
        for (float v : { 1.0f, 0.5f, 0.1f })
        {
            auto d = deck();
            rec::Take t;
            t.set (0, scr::pick (0, 1.0));
            t.event (0, scr::hit (2, v));  // (slice 3: 24000 .. 36000)
            std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
            d->run (t, 24000, 16, 120.0, 1, false, &st);
            double far = 0.0;
            for (auto& [f, x] : st)
                if (x.scratching)
                    far = std::max (far, x.needle - 24000.0);
            if (v == 1.0f)
                full = far;
            const double want = 12000.0 * (scratch::softest + (1.0 - scratch::softest) * v);  // the slice is 0.25 s = the stroke
            ok = ok && std::abs (far - want) < 0.01 * want;
            detail += fmt ("%s%.1f: %.0f frames (want %.0f)", detail.empty() ? "" : ", ", v, far, want);
        }
        check (ok && full > 0.0, "scratch: a harder hit pushes the record further (velocity 1, 0.5, 0.1)", detail);
    }

    // --- a pad's own shape, the record row's pick at the next cycle ----------------------------------------------------
    {
        auto d = deck();
        PadParams own;
        own.scratch = (int) Shape::crab;
        d->engine.setPadParams (5, own);
        rec::Take t;
        t.set (0, scr::pick ((int) Shape::forward, 1.0));
        t.event (0, scr::hit (5));
        t.event (30000, scr::hit (5, 0.0f, false));
        t.event (30000, scr::hit (6));
        t.set (40000, scr::pick ((int) Shape::chirp, 1.0));
        std::vector<std::pair<int64_t, Engine::RecordStatus>> st;
        d->run (t, 60000, 100, 120.0, 1, false, &st);
        int at10 = -1, at35 = -1, at45 = -1, at55 = -1;
        for (auto& [f, x] : st)
        {
            if (f == 10000)
                at10 = x.pattern;
            if (f == 35000)
                at35 = x.pattern;
            if (f == 45000)
                at45 = x.pattern;
            if (f == 55000)
                at55 = x.pattern;
        }
        check (at10 == (int) Shape::crab && at35 == (int) Shape::forward && at45 == (int) Shape::forward && at55 == (int) Shape::chirp,
               "scratch: a pad's own shape wins; the record row's pick reaches a running pattern at its next cycle",
               fmt ("pad 6 crab: %s; pad 7: %s, picked chirp mid-cycle: %s, next cycle %s", at10 >= 0 ? names[at10] : "-", at35 >= 0 ? names[at35] : "-",
                    at45 >= 0 ? names[at45] : "-", at55 >= 0 ? names[at55] : "-"));
    }

    // --- bounce = live: the same twice, at any block size, on every engine and mode ------------------------------------
    {
        std::string detail;
        bool ok = true;
        for (machine::Kind kind : { machine::Kind::clean, machine::Kind::grey, machine::Kind::black, machine::Kind::purple })
            for (bool stretch : { false, true })
            {
                rec::Take t;
                t.set (0, scr::pick ((int) Shape::flare, 0.5));
                t.event (3000, scr::hit (1, 0.8f));
                t.event (30017, scr::hit (1, 0.0f, false));
                t.event (30017, scr::hit (6, 1.0f));
                t.set (41111, scr::pick ((int) Shape::transformer, 2.0));
                t.event (70001, scr::hit (6, 0.0f, false));
                auto render = [&] (int block, unsigned seed) {
                    auto d = deck (kind, stretch);
                    if (kind == machine::Kind::black)
                    {
                        SampleInfo s = rec::engineInfo (kind, stretch);
                        s.machine.filter = machine::Filter::moving;
                        d->engine.setSampleInfo (s);
                    }
                    d->beat0 = 0.37;
                    return d->run (t, 80000, block, 132.0, seed);
                };
                const Audio a = render (512, 1), b = render (512, 1), c = render (0, 3), e = render (37, 1);
                const double loud = rec::rms (a, 3000, 70000);
                const int64_t first = std::min ({ scr::firstDifference (a, b), scr::firstDifference (a, c), scr::firstDifference (a, e) });
                const bool same = first == std::numeric_limits<int64_t>::max();
                ok = ok && same && loud > 0.02 && rec::finiteAudio (a);
                detail += fmt ("%s%s %s %s %.3f", detail.empty() ? "" : ", ", rec::kindName (kind), stretch ? "keep" : "repitch",
                               same ? "same" : fmt ("DIFFERS from frame %lld", (long long) first).c_str(), loud);
            }
        check (ok, "scratch: bounce = live (twice the same; blocks 512, random and 37), every engine in repitch and keep tempo", detail);
    }

    // --- no allocation, nonsense stays out -----------------------------------------------------------------------------
    {
        long worst = 0;
        bool fine = true;
        for (machine::Kind kind : { machine::Kind::clean, machine::Kind::grey, machine::Kind::black, machine::Kind::purple })
            for (bool stretch : { false, true })
            {
                auto d = deck (kind, stretch, false);
                d->beat0 = 0.0;
                rec::Take warm;
                warm.set (0, rec::playing (false));
                d->run (warm, 4096, 512, 132.0);
                d->engine.waitUntilBaked (60.0);
                d->run (warm, 1024, 512, 132.0);
                rec::Take t;
                for (int k = 0; k < 24; ++k)
                {
                    t.set (k * 1500, scr::pick (k % scratch::numShapes, scratch::lengths[(size_t) (k % 4)]));
                    t.event (k * 1500 + 7, scr::hit (k % 8, 0.3f + 0.03f * (float) k));
                    t.event (k * 1500 + 1400, scr::hit (k % 8, 0.0f, false));
                }
                allocs = 0;
                const Audio out = d->run (t, 40000, 256, 132.0, 1, true);
                worst = std::max (worst, allocs.load());
                fine = fine && rec::finiteAudio (out);
            }
        check (worst == 0 && fine, "scratch: no allocation on the audio thread (every shape and length, every engine)", fmt ("%ld allocations", worst));

        auto d = deck (machine::Kind::black);
        const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
        d->beat0 = nan;
        rec::Take t;
        record::Settings s = scr::pick (99, nan);
        s.curve = inf;
        s.cutIn = nan;
        t.set (0, s);
        Event e = scr::hit (2, std::numeric_limits<float>::quiet_NaN());
        t.event (100, e);
        t.set (5000, scr::pick (-7, inf));
        t.set (9000, scr::pick (3, -2.0));
        t.event (12000, scr::hit (3, std::numeric_limits<float>::infinity()));
        PadParams odd;
        odd.scratch = 1234;
        odd.gain = nan;
        d->engine.setPadParams (4, odd);
        t.event (20000, scr::hit (4));
        const Audio out = d->run (t, 30000, 512, inf);
        d->engine.setBeat (inf, true);
        const Audio more = d->run (t, 4000, 512, nan);
        check (rec::finiteAudio (out) && rec::finiteAudio (more), "scratch: NaN and Inf (length, pick, tempo, velocity, the DAW's beat, a pad's shape) stay out");
    }

    // --- CPU: 16 pads scratching (hit in turn, each held until the next takes over), 48 kHz, 512-frame blocks ---------
    {
        std::string row;
        double worst = 0.0;
        for (machine::Kind kind : { machine::Kind::clean, machine::Kind::grey, machine::Kind::black, machine::Kind::purple })
            for (bool stretch : { false, true })
            {
                SampleInfo s = rec::engineInfo (kind, stretch);
                if (kind == machine::Kind::black)
                    s.machine.filter = machine::Filter::moving;
                rec::Deck d (tone, sr, rs, re, s, false);
                for (int k = 0; k < 16; ++k)
                    d.engine.setRegion (k, rs + k * 6000, rs + (k + 1) * 6000);
                d.beat0 = 0.0;
                rec::Take warm;
                warm.set (0, rec::playing (false));
                d.run (warm, 4096, 512, stretch ? 132.0 : 0.0);
                d.engine.waitUntilBaked (60.0);
                d.run (warm, 1024, 512, stretch ? 132.0 : 0.0);
                rec::Take t;
                for (int k = 0; k < 160; ++k)
                {
                    t.set (k * 3000, scr::pick (k % scratch::numShapes, 0.5));
                    t.event (k * 3000, scr::hit (k % 16, 1.0f));
                    t.event (k * 3000 + 2999, scr::hit (k % 16, 0.0f, false));
                }
                double seconds = 0.0;
                d.run (t, (int64_t) (10 * sr), 512, stretch ? 132.0 : 120.0, 1, false, nullptr, &seconds);
                const double pct = 100.0 * seconds / 10.0;
                worst = std::max (worst, pct);
                row += fmt ("%s%s %s %.2f", row.empty() ? "" : ", ", rec::kindName (kind), stretch ? "keep" : "repitch", pct);
            }
        check (true, "cpu 16 pads scratching", row + " %");
        check (worst < 5.0, "cpu scratching under 5 % of a core", fmt ("%.2f %%", worst));
    }
}

// --- the safety limiter (0.6.1): protect · machine · off -------------------------------------------------------------

namespace lim
{
struct Stereo
{
    std::vector<float> l, r;
};

// hot test signals: noise at +20 dB, sines from 40 Hz to 12 kHz at +12 dB, impulses of 100, a quiet bed with spikes
Stereo hotNoise (int n, float gain, uint32_t seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> d (-1.0f, 1.0f);
    Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    for (int i = 0; i < n; ++i)
    {
        s.l[(size_t) i] = gain * d (rng);
        s.r[(size_t) i] = gain * d (rng);
    }
    return s;
}

Stereo sine (int n, double hz, float amp, double sr, double phaseR = 0.3)
{
    Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    for (int i = 0; i < n; ++i)
    {
        const double t = 2.0 * std::numbers::pi * hz * (double) i / sr;
        s.l[(size_t) i] = amp * (float) std::sin (t);
        s.r[(size_t) i] = amp * (float) std::sin (t + phaseR);
    }
    return s;
}

Stereo impulses (int n)
{
    Stereo s { std::vector<float> ((size_t) n, 0.0f), std::vector<float> ((size_t) n, 0.0f) };
    for (int i = 100; i < n; i += 997)
    {
        s.l[(size_t) i] = 100.0f;
        s.r[(size_t) i] = -100.0f;
        if (i + 1 < n)
            s.l[(size_t) i + 1] = -3.0f;
    }
    return s;
}

// through a fresh limiter in blocks of `block` (0 = varying sizes), post per frame (empty = 1)
Stereo run (fx::LimitMode mode, const Stereo& in, int block, double sr = 48000.0, const std::vector<float>& post = {})
{
    fx::Limiter lim;
    lim.prepare (sr);
    lim.setMode (mode);
    Stereo out = in;
    const int n = (int) in.l.size();
    std::mt19937 rng (7);
    for (int at = 0; at < n;)
    {
        const int b = std::min (n - at, block > 0 ? block : 1 + (int) (rng() % 700));
        lim.process (out.l.data() + at, out.r.data() + at, b, post.empty() ? nullptr : post.data() + at);
        at += b;
    }
    return out;
}

float peakOf (const Stereo& s, int from = 0)
{
    float p = 0.0f;
    for (size_t i = (size_t) from; i < s.l.size(); ++i)
        p = std::max ({ p, std::abs (s.l[i]), std::abs (s.r[i]) });
    return p;
}

bool same (const Stereo& a, const Stereo& b, int from = 0)
{
    if (a.l.size() != b.l.size())
        return false;
    const size_t bytes = sizeof (float) * (a.l.size() - (size_t) from);
    return std::memcmp (a.l.data() + from, b.l.data() + from, bytes) == 0 && std::memcmp (a.r.data() + from, b.r.data() + from, bytes) == 0;
}

bool finite (const Stereo& s)
{
    for (size_t i = 0; i < s.l.size(); ++i)
        if (! std::isfinite (s.l[i]) || ! std::isfinite (s.r[i]))
            return false;
    return true;
}

Stereo join (const Stereo& a, const Stereo& b)
{
    Stereo s = a;
    s.l.insert (s.l.end(), b.l.begin(), b.l.end());
    s.r.insert (s.r.end(), b.r.begin(), b.r.end());
    return s;
}
} // namespace lim

void limiterChecks()
{
    using lim::Stereo;
    constexpr double sr = 48000.0;
    const float c = fx::Limiter::ceiling();
    const int n = 48000;
    const char* names[] { "protect", "machine" };
    {
        // the ceiling: nothing over -0.3 dBFS, on hot noise, sines, impulses, at volume 0 dB and +12 dB
        std::vector<Stereo> hot { lim::hotNoise (n, 10.0f, 1), lim::impulses (n) };
        for (double hz : { 40.0, 440.0, 3000.0, 12000.0 })
            hot.push_back (lim::sine (n, hz, 4.0f, sr));
        std::vector<float> plus12 ((size_t) n, std::pow (10.0f, 12.0f / 20.0f));
        for (int m = 0; m < 2; ++m)
        {
            float worst0 = 0.0f, worst12 = 0.0f;
            for (const auto& s : hot)
            {
                worst0 = std::max (worst0, lim::peakOf (lim::run ((fx::LimitMode) m, s, 512)));
                const auto o = lim::run ((fx::LimitMode) m, s, 64, sr, plus12);
                worst12 = std::max (worst12, lim::peakOf (o) * plus12[0]);
            }
            check (worst0 <= c && worst12 <= c * 1.000001f, fmt ("limiter %s: never over -0.3 dBFS", names[m]),
                   fmt ("hot noise, sines, impulses: %.2f dBFS, at +12 dB after the volume %.2f dBFS", 20.0 * std::log10 (worst0),
                        20.0 * std::log10 (worst12)));
        }
    }
    {
        // NaN and Inf in: silence for those frames, finite and under the ceiling, and it goes on normally after
        auto s = lim::sine (4800, 220.0, 2.0f, sr);
        for (int i = 300; i < 4800; i += 211)
        {
            s.l[(size_t) i] = std::numeric_limits<float>::quiet_NaN();
            s.r[(size_t) i + 1] = std::numeric_limits<float>::infinity();
            s.l[(size_t) i + 2] = -std::numeric_limits<float>::infinity();
        }
        const auto quiet = lim::sine (48000, 220.0, 0.25f, sr);
        const auto in = lim::join (s, quiet);
        for (int m = 0; m < 2; ++m)
        {
            const auto o = lim::run ((fx::LimitMode) m, in, 333);
            const bool after = lim::same (o, in, 4800 + 19200);  // the quiet part again the input 0.4 s on, once the gain is back
            check (lim::finite (o) && lim::peakOf (o) <= c && after, fmt ("limiter %s: NaN and Inf in, finite out", names[m]),
                   fmt ("peak %.4f, quiet tail %s", lim::peakOf (o), after ? "as it went in" : "changed"));
        }
    }
    {
        // transparent under the threshold: protect up to the ceiling, machine under its knee (about -9 dBFS), bit for bit
        const auto under = lim::join (lim::sine (n, 110.0, 0.95f, sr), lim::hotNoise (n, 0.9f, 3));
        const auto low = lim::join (lim::sine (n, 110.0, 0.3f, sr), lim::hotNoise (n, 0.3f, 4));
        check (lim::same (lim::run (fx::LimitMode::protect, under, 512), under), "limiter protect: transparent under the ceiling",
               "a sine at 0.95 and noise at 0.9: the output is the input, bit for bit");
        check (lim::same (lim::run (fx::LimitMode::machine, low, 512), low), "limiter machine: transparent under its knee",
               "a sine and noise at 0.3 (-10.5 dBFS): the output is the input, bit for bit");
        const auto loud = lim::sine (n, 110.0, 3.0f, sr);
        check (lim::same (lim::run (fx::LimitMode::off, loud, 512), loud), "limiter off: the input as it is", "a sine at 3.0 passes unchanged");
    }
    {
        // protect after a peak: back to unity, then the input bit for bit again
        const auto in = lim::join (lim::impulses (4800), lim::sine (n, 300.0, 0.8f, sr));
        const auto o = lim::run (fx::LimitMode::protect, in, 512);
        const bool back = lim::same (o, in, 4800 + 24000);  // half a second after the last spike
        check (back, "limiter protect: recovers to unity after peaks", back ? "the input bit for bit again within 0.5 s" : "still changed");
    }
    {
        // machine: a hot signal is squeezed (and saturated into the ceiling), the gain recovers when it goes quiet
        fx::Limiter L;
        L.prepare (sr);
        L.setMode (fx::LimitMode::machine);
        auto hot = lim::sine (n, 100.0, 1.5f, sr);
        L.process (hot.l.data(), hot.r.data(), n);
        const float squeezed = L.takeLowestGain();
        const float gainHot = L.gainNow();
        auto quiet = lim::sine (n, 100.0, 0.2f, sr);
        const auto quietIn = quiet;
        L.process (quiet.l.data(), quiet.r.data(), n);
        const bool recovered = L.gainNow() == 1.0f && lim::same (quiet, quietIn, n / 2);
        // and it squeezes harder than protect does on the same signal (its knee starts 6 dB under the ceiling)
        fx::Limiter p;
        p.prepare (sr);
        auto hot2 = lim::sine (n, 100.0, 1.5f, sr);
        p.process (hot2.l.data(), hot2.r.data(), n);
        const float protectLowest = p.takeLowestGain();
        float rmsM = 0.0f, rmsP = 0.0f;
        for (int i = n / 2; i < n; ++i)
        {
            rmsM += hot.l[(size_t) i] * hot.l[(size_t) i];
            rmsP += hot2.l[(size_t) i] * hot2.l[(size_t) i];
        }
        check (squeezed < 0.6f && gainHot < 0.8f && recovered && rmsM < rmsP,
               "limiter machine: squeezes a hot signal, recovers when quiet",
               fmt ("lowest gain %.2f (protect %.2f), level %.1f vs protect %.1f dB, back to 1 after it", squeezed, protectLowest,
                    10.0 * std::log10 (rmsM / (n / 2)), 10.0 * std::log10 (rmsP / (n / 2))));
    }
    {
        // any block size gives the same bits, with the limiter working hard and the volume moving (+12 to -60 dB)
        const auto in = lim::join (lim::hotNoise (n, 3.0f, 9), lim::join (lim::sine (n, 60.0, 2.5f, sr), lim::impulses (n)));
        std::vector<float> post (in.l.size());
        for (size_t i = 0; i < post.size(); ++i)
            post[i] = 4.0f * (float) std::abs (std::cos ((double) i / 20000.0));
        for (int m = 0; m < 2; ++m)
        {
            const auto ref = lim::run ((fx::LimitMode) m, in, 4096, sr, post);
            bool all = true;
            for (int b : { 1, 7, 64, 333, 512, 0 })
                all = all && lim::same (lim::run ((fx::LimitMode) m, in, b, sr, post), ref);
            check (all && ! lim::same (ref, in), fmt ("limiter %s: same bits at any block size", names[m]), "blocks 1, 7, 64, 333, 512, 4096, varying");
        }
    }
    {
        // reset: after it the limiter is as new; no allocation while it runs
        auto a = lim::hotNoise (9600, 5.0f, 11);
        const auto in = a;
        for (int m = 0; m < 2; ++m)
        {
            fx::Limiter L;
            L.prepare (sr);
            L.setMode ((fx::LimitMode) m);
            auto first = in;
            countAllocs = true;
            allocs = 0;
            L.process (first.l.data(), first.r.data(), 9600);
            const long during = allocs.load();
            countAllocs = false;
            L.reset();
            auto second = in;
            L.process (second.l.data(), second.r.data(), 9600);
            check (lim::same (first, second) && during == 0, fmt ("limiter %s: reset starts afresh, no allocation", names[m]),
                   fmt ("%ld allocations", during));
        }
    }
}


// (0.6.3) the touch strips and the echo's ms: the repeat strip's steps (1 bar … 1/64, triplets), a new step while held
// keeps the anchor, the filter strip both ways and back to the sound bit for bit, any block size, no allocation
void stripChecks()
{
    using namespace fx;
    std::printf ("\n== the touch strips (0.6.3)\n");
    const double sr = 48000.0, fpb = sr / 2.0;  // 120 BPM
    std::vector<float> L, R;
    rackt::loop (L, R, sr, 6.0);
    auto held = [] (int step, bool triplet = false) {
        Settings s;
        s.repeatHeld = true;
        s.repeatStep = step;
        s.repeatTriplet = triplet;
        return s;
    };
    // each step at once from the press: live for one length, then that length over and over
    {
        bool ok = true;
        std::string bad;
        for (int step = 0; step < numRepeatSteps; ++step)
            for (bool tri : { false, true })
            {
                const int64_t p = 30000, len = (int64_t) std::llround (repeatBeats (step, tri) * fpb), fade = (int64_t) (0.001 * sr);
                if (p + 3 * len >= (int64_t) L.size())
                    continue;
                const auto o = rackt::render (Settings {}, L, R, sr, 512, 0.0, 120.0, {}, { { p, held (step, tri) } });
                bool good = true;
                for (int64_t i = 0; i < p + len && good; ++i)
                    good = o.l[(size_t) i] == L[(size_t) i];
                for (int64_t i = fade; i < len && good; ++i)
                    good = o.l[(size_t) (p + len + i)] == L[(size_t) (p + i)] && o.l[(size_t) (p + 2 * len + i)] == L[(size_t) (p + i)];
                if (! good)
                {
                    ok = false;
                    bad += std::string (" ") + repeatStepName (step, tri);
                }
            }
        check (ok, "repeat strip: 1 bar … 1/64 and the triplets, live once then over and over", ok ? "every step" : "WRONG:" + bad);
    }
    // a new step while held: the same anchor, at once (finer and coarser); let go: the sound again
    {
        const int64_t p = 24000, c1 = p + 30000, c2 = c1 + 30000, off = c2 + 40000;
        const auto o = rackt::render (Settings {}, L, R, sr, 333, 0.0, 120.0, {},
                                      { { p, held (3) }, { c1, held (4) }, { c2, held (2) }, { off, Settings {} } });
        const int64_t fade = (int64_t) (0.001 * sr), xf = (int64_t) (0.006 * sr);
        auto loops = [&] (int64_t from, int64_t to, int64_t len) {
            for (int64_t t = from; t < to; ++t)
            {
                const int64_t phi = (t - p) % len;
                if (phi < fade)
                    continue;
                if (o.l[(size_t) t] != L[(size_t) (p + phi)])
                    return false;
            }
            return true;
        };
        const bool finer = loops (c1 + xf, c2, (int64_t) (fpb / 4)), coarser = loops (c2 + xf, off, (int64_t) fpb);
        bool back = true;
        for (int64_t t = off + xf; t < off + 30000; ++t)
            back = back && o.l[(size_t) t] == L[(size_t) t];
        check (finer && coarser && back && o.allocs == 0, "repeat strip: a new step keeps the press's anchor, let go: live",
               fmt ("1/16 %s, 1/4 %s, live %s, %ld allocations", finer ? "ok" : "WRONG", coarser ? "ok" : "WRONG", back ? "ok" : "WRONG", o.allocs));
    }
    // kicks in on the next beat like a pad
    {
        Settings base;
        base.padKicksIn = 2;
        auto h = held (2);
        h.padKicksIn = 2;
        const auto o = rackt::render (base, L, R, sr, 512, 0.3, 120.0, {}, { { 4800, h } });
        const auto start = (int64_t) std::llround (0.7 * fpb), len = (int64_t) fpb;
        bool ok = true;
        for (int64_t i = 0; i < start + len && ok; ++i)
            ok = o.l[(size_t) i] == L[(size_t) i];
        for (int64_t i = 100; i < len && ok; ++i)
            ok = o.l[(size_t) (start + len + i)] == L[(size_t) (start + i)];
        check (ok, "repeat strip: kicks in on the beat (the fx pads' setting)", fmt ("starts at frame %lld", (long long) start));
    }
    // the filter strip: left darker, right thinner, the centre and let go: the sound bit for bit
    {
        std::vector<float> nl (L.size()), nr (L.size());
        uint32_t seed = 1;
        for (size_t i = 0; i < nl.size(); ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            nl[i] = nr[i] = 0.3f * ((float) (seed >> 8) / 8388608.0f - 1.0f);
        }
        auto filt = [] (float pos) {
            Settings s;
            s.filterHeld = true;
            s.filterPos = pos;
            return s;
        };
        auto highs = [] (const std::vector<float>& x, size_t a, size_t b) {
            double e = 0.0;
            for (size_t i = a + 1; i < b; ++i)
                e += (double) (x[i] - x[i - 1]) * (x[i] - x[i - 1]);
            return e;
        };
        auto lows = [] (const std::vector<float>& x, size_t a, size_t b) {
            double e = 0.0, y = 0.0;
            for (size_t i = a; i < b; ++i)
            {
                y += 0.01 * ((double) x[i] - y);
                e += y * y;
            }
            return e;
        };
        const size_t a = 20000, b = 60000;
        const auto lp = rackt::render (Settings {}, nl, nr, sr, 512, 0.0, 120.0, {}, { { 10000, filt (-1.0f) }, { 70000, Settings {} } });
        const auto hp = rackt::render (Settings {}, nl, nr, sr, 512, 0.0, 120.0, {}, { { 10000, filt (1.0f) }, { 70000, Settings {} } });
        const auto mid = rackt::render (Settings {}, nl, nr, sr, 512, 0.0, 120.0, {}, { { 10000, filt (0.0f) }, { 70000, Settings {} } });
        const bool darker = highs (lp.l, a, b) < 0.05 * highs (nl, a, b), thinner = lows (hp.l, a, b) < 0.1 * lows (nl, a, b);
        bool back = true, centre = true;
        for (size_t i = 70000 + (size_t) (0.03 * sr); i < 120000; ++i)
            back = back && lp.l[i] == nl[i] && hp.l[i] == nl[i];
        for (size_t i = 0; i < 120000; ++i)
            centre = centre && std::abs (mid.l[i] - nl[i]) < 1.0e-6f;
        check (darker && thinner && back && centre && lp.allocs == 0, "filter strip: left low-pass, right high-pass, centre open, let go: the sound",
               fmt ("highs %.3f of the sound, lows %.3f, back %s, centre %s", highs (lp.l, a, b) / highs (nl, a, b), lows (hp.l, a, b) / lows (nl, a, b),
                    back ? "bit for bit" : "WRONG", centre ? "open" : "WRONG"));
    }
    // strips moved at any block size: the same sound
    {
        auto f = [] (float pos) {
            Settings s;
            s.filterHeld = true;
            s.filterPos = pos;
            s.repeatHeld = true;
            s.repeatStep = 4;
            return s;
        };
        auto g = f (0.4f);
        g.repeatStep = 5;
        g.repeatTriplet = true;
        std::vector<rackt::SetAt> sets { { 12345, f (-0.6f) }, { 40000, g }, { 70000, f (0.9f) }, { 100000, Settings {} } };
        std::vector<rackt::Out> outs;
        for (int block : { 32, 77, 512, 2048 })
            outs.push_back (rackt::render (Settings {}, L, R, sr, block, 0.0, 120.0, {}, sets));
        const bool ok = rackt::same (outs[0], outs[1]) && rackt::same (outs[0], outs[2]) && rackt::same (outs[0], outs[3]);
        check (ok, "touch strips: blocks 32 · 77 · 512 · 2048", ok ? "the same, bit for bit" : "DIFFER");
    }
    // the echo in ms: a click comes back after the time set, whatever the tempo
    {
        std::vector<float> cl (L.size(), 0.0f), cr (L.size(), 0.0f);
        cl[1000] = cr[1000] = 1.0f;
        Settings s;
        s.amount[(size_t) Slot::echo] = 1.0f;
        s.lamp[(size_t) Slot::echo] = true;
        s.echoMode = EchoMode::digital;
        s.echoSync = false;
        s.echoMs = 100.0f;
        int64_t firstAt[2] {};
        int k = 0;
        for (double bpm : { 90.0, 140.0 })
        {
            const auto o = rackt::render (s, cl, cr, sr, 512, 0.0, bpm);
            size_t at = 0;
            float peak = 0.0f;
            for (size_t i = 1200; i < 1000 + (size_t) (0.25 * sr); ++i)
                if (std::abs (o.l[i]) + std::abs (o.r[i]) > peak)
                {
                    peak = std::abs (o.l[i]) + std::abs (o.r[i]);
                    at = i;
                }
            firstAt[k++] = (int64_t) at - 1000;
        }
        const int64_t want = (int64_t) (0.1 * sr);
        const bool ok = std::abs (firstAt[0] - want) < 120 && std::abs (firstAt[1] - want) < 120;
        check (ok, "echo in ms: 100 ms at 90 and 140 BPM", fmt ("first repeat after %lld and %lld frames (want %lld)", (long long) firstAt[0],
                                                              (long long) firstAt[1], (long long) want));
    }
}

// (0.7.0 sweep) the fx rack's fixes: the strip's loop at high rates, the master's models, the slots' order, the echo
// under 40 BPM, a reset under a pad
void sweepFxChecks()
{
    using namespace fx;
    std::printf ("\n== fx rack (0.7.0 sweep)\n");
    // the repeat strip's 1 bar at 25 BPM (longer than the buffer: the loop is cut to 8.2 s) at 96 and 192 kHz: its 1 ms
    // fade (96 and 192 frames, more than the 64 frames the buffer had after the loop) wrote and read past the end
    {
        bool ok = true;
        std::string got;
        for (double sr : { 96000.0, 192000.0 })
        {
            std::vector<float> L, R;
            rackt::loop (L, R, sr, 18.0);
            Settings s;
            s.repeatHeld = true;
            s.repeatStep = 0;
            const int64_t p = 1000, len = (int64_t) (8.2 * sr), fade = (int64_t) (0.001 * sr);
            const auto o = rackt::render (Settings {}, L, R, sr, 512, 0.0, 25.0, {}, { { p, s } });
            bool finite = true, loops = true;
            for (size_t i = 0; i < o.l.size(); ++i)
                finite = finite && std::isfinite (o.l[i]) && std::isfinite (o.r[i]);
            // the loop's seam: its end runs on into its start over the fade, from what came in after the loop
            for (int64_t i = 0; i < len && loops; ++i)
            {
                const float w = i < fade ? (float) i / (float) fade : 1.0f;
                const float want = i < fade ? L[(size_t) (p + i)] * w + L[(size_t) (p + len + i)] * (1.0f - w) : L[(size_t) (p + i)];
                loops = std::abs (o.l[(size_t) (p + len + i)] - want) < 1.0e-6f;
            }
            ok = ok && finite && loops;
            got += fmt (" %.0f kHz %s", sr / 1000.0, finite && loops ? "ok" : "WRONG");
        }
        check (ok, "repeat strip: 1 bar at 25 BPM at 96 and 192 kHz stays in its buffer, its seam faded", got);
    }
    // (0.7.0 loudness) the chorus with its range at 0 rang near Nyquist (+23 dB on noise), and at mix 0 gave the dry 6 dB
    // up: white noise at -6.5 dBFS comes out within a few dB, mix 0 exactly dry
    {
        const double rate = 44100.0;
        std::mt19937 g (5);
        std::normal_distribution<float> nd (0.0f, 0.12f);
        std::vector<float> L ((size_t) (4.0 * rate)), R;
        for (auto& x : L)
            x = nd (g);
        R = L;
        auto rmsDb = [] (const std::vector<float>& x, size_t from) {
            double e = 0.0;
            for (size_t i = from; i < x.size(); ++i)
                e += (double) x[i] * x[i];
            return 10.0 * std::log10 (e / (double) (x.size() - from) + 1e-30);
        };
        const double in = rmsDb (L, 44100);
        std::string got;
        bool ok = true;
        for (float range : { 0.0f, 0.05f, 0.5f, 1.0f })
            for (float mix : { 0.0f, 0.8f, 1.0f })
            {
                Settings s;
                s.amount.fill (0.0f);
                s.amount[(size_t) Slot::all] = 1.0f;  // (the rack's own level, as a new flipper has it)
                s.amount[(size_t) Slot::chorus] = 1.0f;
                s.chorusRange = range;
                s.chorusMix = mix;
                const auto o = rackt::render (s, L, R, rate, 512, 0.0, 120.0, {}, {});
                const double gain = rmsDb (o.l, 44100) - in;
                ok = ok && (mix == 0.0f ? std::abs (gain) < 0.05 : gain < 6.0);
                got += fmt (" r%.2f m%.1f %+.1f", range, mix, gain);
            }
        check (ok, "chorus: noise comes out within 6 dB at any range (range 0 rang +23 dB), mix 0 is the dry", "rms dB:" + got);
    }
    // (0.7.0 loudness) the filter's resonance at the top: LP and HP, 12 and 24 dB, clean, peak at most about +12 dB at
    // the cutoff (it was +19 .. +24 dB), no step of more than 6 dB from 0.9 to 1
    {
        const double rate = 48000.0;
        auto peakGain = [&] (FilterType type, bool steep, float reso) {
            double best = -200.0;
            for (int k = 0; k < 48; ++k)
            {
                const double hz = 200.0 * std::pow (20.0, k / 47.0);
                std::vector<float> L ((size_t) (0.25 * rate)), R;
                for (size_t i = 0; i < L.size(); ++i)
                    L[i] = 0.1f * (float) std::sin (2.0 * std::numbers::pi * hz * (double) i / rate);
                R = L;
                Settings s;
                s.amount.fill (0.0f);
                s.amount[(size_t) Slot::all] = 1.0f;
                s.amount[(size_t) Slot::filter] = 0.5f;
                s.filterType = type;
                s.filter24 = steep;
                s.filterReso = reso;
                const auto o = rackt::render (s, L, R, rate, 512, 0.0, 120.0, {}, {});
                float pk = 0.0f;
                for (size_t i = L.size() / 2; i < o.l.size(); ++i)
                    pk = std::max (pk, std::abs (o.l[i]));
                best = std::max (best, 20.0 * std::log10 (pk / 0.1 + 1e-12));
            }
            return best;
        };
        bool ok = true;
        std::string got;
        for (FilterType type : { FilterType::lp, FilterType::hp })
            for (bool steep : { false, true })
            {
                const double g9 = peakGain (type, steep, 0.9f), g1 = peakGain (type, steep, 1.0f);
                ok = ok && g1 < 13.0 && g1 - g9 < 6.0;
                got += fmt (" %s%d %+.1f/%+.1f", type == FilterType::lp ? "lp" : "hp", steep ? 24 : 12, g9, g1);
            }
        check (ok, "filter: the resonance's top peaks at about +12 dB (LP and HP, 12 and 24 dB), no step at the top", "reso 0.9 / 1:" + got);
    }
    // (0.7.0, Q19) the hall's room noise: its tail rings as before, and once its input has been silent past its decay it
    // goes to silence (a steady -70 dB floor before, for as long as the space was on)
    {
        const double rate = 48000.0;
        std::mt19937 g (3);
        std::normal_distribution<float> nd (0.0f, 0.2f);
        std::vector<float> L ((size_t) (32.0 * rate), 0.0f), R;
        for (size_t i = 0; i < (size_t) (0.5 * rate); ++i)
            L[i] = nd (g);
        R = L;
        Settings s;
        s.amount.fill (0.0f);
        s.amount[(size_t) Slot::all] = 1.0f;
        s.amount[(size_t) Slot::space] = 0.6f;
        s.spaceModel = SpaceModel::rock;
        s.spaceDecay = 0.5f;
        const auto o = rackt::render (s, L, R, rate, 512, 0.0, 120.0, {}, {});
        auto rmsDb = [&] (double a, double b) {
            double e = 0.0;
            const auto i0 = (size_t) (a * rate), i1 = (size_t) (b * rate);
            for (size_t i = i0; i < i1; ++i)
                e += (double) o.l[i] * o.l[i];
            return 10.0 * std::log10 (e / (double) (i1 - i0) + 1e-30);
        };
        const double tail = rmsDb (1.0, 2.0), late = rmsDb (27.0, 32.0);
        check (tail > -60.0 && late < -120.0, "space: the hall's tail rings, then its room noise rests once nothing has come in for its decay",
               fmt ("tail 1-2 s %.1f dB, 27-32 s %.1f dB", tail, late));
    }
    // (0.7.0 loudness) a tape echo at full repeats, a bar at 30 BPM, turned off while it rings: its drain gives up after
    // 30 s; turned on again 40 s later with silence in, nothing of the old tail comes back (-26 dBFS before)
    {
        const double rate = 48000.0;
        std::mt19937 g (1);
        std::normal_distribution<float> nd (0.0f, 0.25f);
        std::vector<float> L ((size_t) (45.0 * rate), 0.0f), R;
        for (size_t i = 0; i < (size_t) (2.0 * rate); ++i)
            L[i] = nd (g);
        R = L;
        Settings on;
        on.amount.fill (0.0f);
        on.amount[(size_t) Slot::all] = 1.0f;
        on.amount[(size_t) Slot::echo] = 1.0f;
        on.echoMode = EchoMode::tape;
        on.echoRepeats = 1.0f;
        on.echoTime = 9;
        Settings off = on;
        off.amount[(size_t) Slot::echo] = 0.0f;
        const auto o = rackt::render (on, L, R, rate, 512, 0.0, 30.0, {}, { { (int64_t) (2.5 * rate), off }, { (int64_t) (42.5 * rate), on } });
        float ghost = 0.0f;
        for (size_t i = (size_t) (42.6 * rate); i < o.l.size(); ++i)
            ghost = std::max (ghost, std::abs (o.l[i]));
        check (20.0 * std::log10 (ghost + 1e-12f) < -90.0, "echo: a tape tail frozen by the drain's 30 s does not come back when the echo is on again",
               fmt ("%.1f dBFS", 20.0 * std::log10 (ghost + 1e-12f)));
    }
    const double sr = 48000.0;
    auto sine = [&] (size_t n, double hz, float amp) {
        std::vector<float> x (n);
        for (size_t i = 0; i < n; ++i)
            x[i] = amp * (float) std::sin (2.0 * std::numbers::pi * hz * (double) i / sr);
        return x;
    };
    auto peakOf = [] (const std::vector<float>& x, size_t a, size_t b) {
        float m = 0.0f;
        for (size_t i = a; i < std::min (b, x.size()); ++i)
            m = std::max (m, std::abs (x[i]));
        return m;
    };
    auto stepOf = [] (const std::vector<float>& x, size_t a, size_t b) {
        float m = 0.0f;
        for (size_t i = std::max<size_t> (1, a); i < std::min (b, x.size()); ++i)
            m = std::max (m, std::abs (x[i] - x[i - 1]));
        return m;
    };
    // the master's input and width crossing 0 and 100 % at -24 dB out: the clipper and the widener ease in and out
    // on their own, the master never falls back to the dry sound (+24 dB for 20 ms)
    {
        const std::vector<float> L = sine (96000, 220.0, 0.3f), R = sine (96000, 330.0, 0.3f);
        Settings a;
        a.allOutput = -24.0f;
        a.allWidth = 0.9f;
        Settings wide = a;
        wide.allWidth = 1.2f;
        Settings in = a;
        in.allInput = 0.3f;
        Settings both = wide;
        both.allInput = 0.3f;
        const int64_t m = 48000;
        std::string got;
        bool ok = true;
        auto cross = [&] (const char* name, const Settings& from, const Settings& to) {
            const auto o = rackt::render (from, L, R, sr, 512, 0.0, 120.0, {}, { { m, to } });
            const float before = std::max (peakOf (o.l, 24000, (size_t) m), peakOf (o.r, 24000, (size_t) m));
            const float after = std::max (peakOf (o.l, (size_t) m, (size_t) m + 4800), peakOf (o.r, (size_t) m, (size_t) m + 4800));
            const float settled = std::max (peakOf (o.l, (size_t) m + 24000, (size_t) m + 48000), peakOf (o.r, (size_t) m + 24000, (size_t) m + 48000));
            ok = ok && after < 1.5f * std::max (before, settled);
            got += fmt (" %s: peak %.4f, %.4f over the change, %.4f after;", name, before, after, settled);
        };
        cross ("width 90 -> 120 %", a, wide);
        cross ("input 0 -> 0.3", a, in);
        cross ("both off", both, a);
        check (ok, "all: input and width crossing 0 / 100 % never fade the master to dry", got);
    }
    // the slots dragged into another order while they play: faded out and in (10 ms each), no click
    {
        const std::vector<float> L = sine (96000, 110.0, 0.3f);
        Settings s;
        s.amount[(size_t) Slot::filter] = 0.9f;
        s.filterType = FilterType::lp;
        s.amount[(size_t) Slot::distort] = 1.0f;
        s.distortType = DistortType::fold;
        Settings moved = s;
        moved.order = { 2, 1, 0, 3, 4, 5, 6, 7, 8 };
        const int64_t m = 48000;
        const auto o = rackt::render (s, L, L, sr, 512, 0.0, 120.0, {}, { { m, moved } });
        const float before = stepOf (o.l, (size_t) m - 4800, (size_t) m), at = stepOf (o.l, (size_t) m, (size_t) m + 2400),
                    after = stepOf (o.l, (size_t) m + 2400, (size_t) m + 7200);
        check (at < 1.5f * std::max (before, after), "slots reordered while playing: faded, no click",
               fmt ("largest step before %.4f, over the swap %.4f, after %.4f", before, at, after));
    }
    // the digital echo under 40 BPM: the time halved until it fits (as the tape echo), not the tempo held at 40
    {
        std::vector<float> cl (3 * 48000, 0.0f), cr (3 * 48000, 0.0f);
        cl[1000] = cr[1000] = 1.0f;
        Settings s;
        s.amount[(size_t) Slot::echo] = 1.0f;
        s.echoMode = EchoMode::digital;
        s.echoTime = 3;  // 1/8
        s.echoPingPong = false;
        s.echoRepeats = 0.0f;
        const auto o = rackt::render (s, cl, cr, sr, 512, 0.0, 30.0);
        size_t at = 1200;
        for (size_t i = 1200; i < o.l.size(); ++i)
            if (std::abs (o.l[i]) > std::abs (o.l[at]))
                at = i;
        const double secs = (double) ((int64_t) at - 1000) / sr;
        check (std::abs (secs - 1.0) < 0.003, "echo: 1/8 at 30 BPM comes back after 1.000 s", fmt ("after %.3f s", secs));
    }
    // a reset (the DAW stops) under a stutter or rev pad: back to the sound over the head's crossfade, no step
    {
        std::string got;
        bool ok = true;
        for (Pad p : { Pad::stutter8, Pad::rev })
        {
            Rack r;
            r.prepare (sr, 512);
            r.set (Settings {});
            std::vector<float> out;
            int64_t t = 0;
            double beat = 0.0;
            auto run = [&] (int n) {
                std::vector<float> l ((size_t) n), rr ((size_t) n);
                for (int i = 0; i < n; ++i)
                    l[(size_t) i] = rr[(size_t) i] = 0.5f * (float) (std::sin (2.0 * std::numbers::pi * 220.0 * (double) (t + i) / sr)
                                                                    * (1.0 + 0.5 * std::sin ((double) (t + i) * 0.0007)));
                r.process (l.data(), rr.data(), n, { beat, 120.0 });
                beat += n * 120.0 / 60.0 / sr;
                t += n;
                out.insert (out.end(), l.begin(), l.end());
            };
            run (48000);
            r.padDown (p);
            run (48000 + 77);
            const size_t m = out.size();
            r.reset();
            run (2048);
            const float before = stepOf (out, m - 4800, m), at = stepOf (out, m, m + 600);
            ok = ok && at < 1.5f * before;
            got += fmt (" %s: step %.4f -> %.4f;", padId (p), before, at);
        }
        check (ok, "reset under a stutter or rev pad: crossfaded back to the sound", got);
    }
}

// (0.7.0 sweep) an offline render with the engine switched under a sounding note: the note takes the machine on the
// block it was switched in, however long the baker takes (it switched when the copy happened to come)
void sweepEngineChecks()
{
    std::printf ("\n== engine (0.7.0 sweep)\n");
    const double sr = 48000.0;
    const Audio src = sine (sr, 6.0, 220.0, 0.5);
    auto render = [&] (int sleepMs) {
        Rig rig (src, sr);
        SampleInfo info;
        info.mode = Mode::classic;
        info.loop = false;
        info.machine.kind = machine::Kind::clean;
        rig.engine.setNonRealtime (true);
        rig.engine.setSampleInfo (info);
        rig.engine.setRegion (0, 0, src.frames());
        rig.settle();
        Audio out (2, 0, sr);
        auto add = [&] (const Audio& b) {
            for (size_t c = 0; c < 2; ++c)
                out.data[c].insert (out.data[c].end(), b.data[c].begin(), b.data[c].end());
        };
        add (rig.run ({ { 0, 0, -1 } }, 90 * 512, 512));
        info.machine.kind = machine::Kind::grey;
        rig.engine.setSampleInfo (info);
        add (rig.run ({}, 512, 512));
        if (sleepMs > 0)
            std::this_thread::sleep_for (std::chrono::milliseconds (sleepMs));
        add (rig.run ({}, (int64_t) (3.0 * sr), 512));
        return out;
    };
    const Audio a = render (0), b = render (300);
    const auto d = compare (a, b);
    check (d.maxAbs == 0.0 && d.peak > 0.1, "offline: the engine switched under a note sounds the same however long the copy takes",
           describe (d));
    // (0.7.0 loudness) the drum switch's kept attack meets the stretch with an equal-gain fade: the same sound on both
    // sides stays at its level through the seam (an equal-power fade lifted it 3 dB)
    {
        Audio dry (2, 4800, sr), wet (2, 4800, sr);
        for (int c = 0; c < 2; ++c)
            for (int64_t i = 0; i < 4800; ++i)
                dry.data[(size_t) c][(size_t) i] = wet.data[(size_t) c][(size_t) i] = 0.5f;
        render::keepAttack (dry, wet, 0.012, 0.012);
        float hi = 0.0f;
        for (float x : wet.data[0])
            hi = std::max (hi, x);
        check (20.0 * std::log10 (hi / 0.5) < 0.2, "drums: the kept attack's seam keeps the level (equal gain)", fmt ("%+.2f dB", 20.0 * std::log10 (hi / 0.5)));
    }
}

// (0.7.0 sweep) a tone's level (amplitude) at hz over the whole channel, Hann windowed
double levelAt (const std::vector<float>& x, double sr, double hz)
{
    std::complex<double> acc = 0.0;
    double wsum = 0.0;
    const size_t n = x.size();
    for (size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * (double) i / (double) n);
        acc += w * (double) x[i] * std::polar (1.0, -2.0 * std::numbers::pi * hz * (double) i / sr);
        wsum += w;
    }
    return 2.0 * std::abs (acc) / wsum;
}

// the frequency by zero crossings over [from, to)
double crossingsHz (const float* x, int64_t from, int64_t to, double sr)
{
    int64_t first = -1, last = -1, count = 0;
    for (int64_t i = from + 1; i < to; ++i)
        if ((x[i - 1] < 0.0f) != (x[i] < 0.0f))
        {
            if (first < 0)
                first = i;
            last = i;
            ++count;
        }
    return count > 1 ? 0.5 * (double) (count - 1) * sr / (double) (last - first) : 0.0;
}

// Compare the playing voice to an independent per-frame kernel, including
// a slice shorter than the kernel and an octave crossing a block boundary.
void repitchChecks()
{
    Audio input (2, 759, 48000.0);
    for (int ch = 0; ch < 2; ++ch)
        for (int j = 0; j < 759; ++j)
            input.data[(size_t) ch][(size_t) j] = (float) (0.47 * std::sin (j * (0.17 + ch * 0.31)) + 0.17 * std::cos (j * 1.21));
    for (bool reversed : { false, true })
        for (bool loop : { false, true })
        {
            double worst = 0.0;
            bool finite = true;
            for (int length : { 13, 701 })
                for (double key : { -48.0, -24.0, -12.0, 0.0, 7.0, 12.0, 24.0, 48.0 })
                {
                    Rig rig (input);
                    rig.engine.setDeclick (false);
                    rig.engine.setBaking (false);
                    SampleInfo info;
                    info.mode = Mode::classic;
                    PadParams pad;
                    pad.play = loop ? Play::loop : Play::hold;
                    pad.attack = 0;
                    pad.reverse = reversed;
                    rig.engine.setSampleInfo (info);
                    rig.engine.setRange (0, input.frames());
                    rig.engine.setRegion (0, 29, 29 + length);
                    rig.engine.setPadParams (0, pad);
                    const double rate = resolve (pad, info, 0.0, key, true).ratio;
                    const auto result = rig.run ({ { 0, 0, -1, 1.0f, 60, key, true } }, 1027, 37);
                    Audio ref (2, length, 48000.0);
                    for (size_t ch = 0; ch < 2; ++ch)
                        for (int k = 0; k < length; ++k)
                            ref.data[ch][(size_t) k] = input.data[ch][(size_t) (29 + (reversed ? length - 1 - k : k))];
                    double pos = 0;
                    interp::Taps taps;
                    for (size_t i = 0; i < 1027; ++i, pos += rate)
                    {
                        if (loop)
                            while (pos >= length) pos -= length;
                        const auto frame = (int64_t) pos;
                        interp::sincTaps (pos - (double) frame, rate, taps);
                        for (size_t ch = 0; ch < 2; ++ch)
                        {
                            const auto* x = ref.data[ch].data();
                            const float want = loop ? (float) interp::readWrapped (x, length, frame, taps)
                                                   : pos > length - 1.0 + 1e-9 ? 0.0f : (float) interp::read (x, length, frame, taps);
                            const float got = result.data[ch][i];
                            finite = finite && std::isfinite (got);
                            // Even zero attack keeps the 0.1 ms edge (5 frames at 48 kHz).
                            const float expected = (float) (want * std::min (1.0, (double) i / 5.0));
                            worst = std::max (worst, std::abs ((double) got - expected));
                        }
                    }
                }
            check (finite && worst < 1e-7, fmt ("repitch: stereo %s, %s, 13 and 701 frames, -48..+48 st, against per-frame sinc",
                                                reversed ? "reverse" : "forward", loop ? "loop" : "one pass"), fmt ("max error %.9g", worst));
        }
}

// (0.7.0 sweep) the baker: purple's copy at any rate ratio (E1), the kernel past 8x (E7), an offline render waiting as
// long as a bake takes (E2), the copy cancelled by prepare and a new source (E3, E6), the bakes' memory ceiling (E4),
// a live note repeatable after a reset (E5)
void sweepBakerChecks()
{
    using machine::Kind;
    std::printf ("\n== the baker (0.7.0 sweep)\n");
    using clk = std::chrono::steady_clock;
    auto since = [] (clk::time_point t) { return std::chrono::duration<double> (clk::now() - t).count(); };
    auto cents = [] (double hz, double want) { return 1200.0 * std::log2 (hz / want); };

    // The same immutable source can return via undo while the previous voices are fading.
    for (const auto mode : { Mode::classic, Mode::grain })
    {
        Rig rig (sine (48000, 0.5, 215.0, 0.5));
        auto& e = rig.engine;
        SampleInfo info;
        info.mode = mode;
        info.loop = true;
        PadParams pad;
        pad.play = Play::hold;
        e.setSampleInfo (info);
        const auto a = e.source();
        e.setRange (0, a->audio.frames());
        e.setRegion (0, 0, a->audio.frames());
        e.setPadParams (0, pad);
        const std::vector<Rig::Note> hit { { 0, 0, -1, 1.0f, 60, 0.0, true } };
        const auto before = rig.run (hit, 1024, 128);
        auto other = std::make_shared<Source>();
        other->audio = sine (48000, 0.5, 340.0, 0.25);
        other->id = a->id + 1000000;
        e.setSource (other);
        rig.run ({}, 64, 64);
        e.setSource (a);
        rig.run ({}, 1024, 64);
        const auto again = rig.run (hit, 1024, 128);
        check (e.sourcePlaying() == a.get() && peakFrom (before, 0) > 0.001 && peakFrom (again, 0) > 0.001
               && e.isNoteSounding (60) && e.status (0).playing, "source swap: undo during fade permits a fresh note",
               fmt ("mode %d, before %.5f, after %.5f", (int) mode, peakFrom (before, 0), peakFrom (again, 0)));
        e.clearPlayback();
        check (e.voicesInUse() == 0 && ! e.isNoteSounding (60) && ! e.status (0).playing && e.source() == a,
               "clearPlayback: stop indicators immediately between streams and keep the sample");
        e.setSource (other);
        const auto next = rig.run (hit, 1024, 128);
        check (e.sourcePlaying() == other.get() && peakFrom (next, 0) > 0.001, "source swap: next sample still starts");
        e.prepare (48000, 128);
        check (e.voicesInUse() == 0 && ! e.isNoteSounding (60) && ! e.status (0).playing,
               "source swap: preparing the engine clears a held note before the next callback");
    }

    // E1: purple's copy is made at the store rate whatever the ratio (it was read at most 8x: 96 kHz into muffled's
    // 8 kHz played 440 Hz at 294, 192 kHz at 147, 78 at 48 kHz muffled at 251); tune 0 and a keep-tempo key +1
    {
        struct Case
        {
            double sr;
            machine::Clarity clarity;
            machine::RecordSpeed speed;
            bool stretch;
        };
        const Case cases[] = { { 96000.0, machine::Clarity::muffled, machine::RecordSpeed::normal, false },
                               { 192000.0, machine::Clarity::muffled, machine::RecordSpeed::normal, false },
                               { 192000.0, machine::Clarity::normal, machine::RecordSpeed::normal, false },
                               { 48000.0, machine::Clarity::muffled, machine::RecordSpeed::at78, false },
                               { 44100.0, machine::Clarity::muffled, machine::RecordSpeed::at78, false },
                               { 96000.0, machine::Clarity::muffled, machine::RecordSpeed::normal, true } };
        double worst = 0.0;
        std::string detail;
        for (const auto& c : cases)
        {
            const Audio src = sine (c.sr, 2.0, 440.0, 0.5);
            Rig rig (src, c.sr);
            rig.engine.setHiss (false);
            SampleInfo info;
            info.mode = c.stretch ? Mode::stretch : Mode::classic;
            info.sync = false;
            info.key = c.stretch ? 1.0 : 0.0;
            info.machine.kind = Kind::purple;
            info.machine.clarity = c.clarity;
            info.machine.speed = c.speed;
            rig.engine.setSampleInfo (info);
            rig.engine.setRegion (0, 0, src.frames());
            rig.engine.setPadParams (0, PadParams());
            rig.settle();
            rig.engine.setNonRealtime (true);
            const Audio out = rig.run ({ { 0, 0, -1 } }, src.frames(), 512);
            const double want = 440.0 * std::pow (2.0, info.key / 12.0);
            const double hz = toneHz (out, (int64_t) (0.3 * c.sr), want, c.sr > 100000.0 ? 131072 : 65536);
            worst = std::max (worst, std::abs (cents (hz, want)));
            detail += fmt (" %.0f%s%s %.1f Hz;", c.sr / 1000.0, c.clarity == machine::Clarity::muffled ? "m" : "n",
                           c.speed == machine::RecordSpeed::at78 ? "@78" : (c.stretch ? " kt+1" : ""), hz);
        }
        check (worst < 1.5, "purple: the copy at its pitch at 96 / 192 kHz and 78 rpm (any rate ratio)", fmt ("worst %.2f cents:", worst) + detail);
    }

    // E1: past 8x a loop's copy does not alias: 1 kHz and 5 kHz at 192 kHz into 8010 Hz (5 kHz folds to 3010)
    {
        const double sr = 192000.0, kept = machine::storeRate (Kind::purple, machine::Clarity::muffled);
        Audio src (1, (int64_t) sr, sr);
        for (int64_t i = 0; i < src.frames(); ++i)
            src.data[0][(size_t) i] = (float) (0.4 * std::sin (2.0 * std::numbers::pi * 1000.0 * (double) i / sr)
                                               + 0.4 * std::sin (2.0 * std::numbers::pi * 5000.0 * (double) i / sr));
        const Audio loop = machine::resampleLoop (src, sr, kept), shot = machine::resampleTo (src, sr, kept);
        const double tone = levelAt (loop.data[0], kept, 1000.0);
        const double aliasLoop = 20.0 * std::log10 (levelAt (loop.data[0], kept, kept - 5000.0) / tone);
        const double aliasShot = 20.0 * std::log10 (levelAt (shot.data[0], kept, kept - 5000.0) / levelAt (shot.data[0], kept, 1000.0));
        const int64_t wantLen = (int64_t) std::floor ((double) (src.frames() - 1) / (sr / kept)) + 1;
        check (aliasLoop < -60.0 && aliasShot < -60.0 && std::abs (tone - 0.4) < 0.01 && shot.frames() == wantLen,
               "purple: a copy far below the source's rate keeps its top out (192 kHz into 8 kHz)",
               fmt ("5 kHz folded to 3010 Hz: loop %.1f dB, one-shot %.1f dB; 1 kHz %.3f; %lld frames (want %lld)", aliasLoop,
                    aliasShot, tone, (long long) shot.frames(), (long long) wantLen));
    }

    // E7: interp::resample past 8x (a 768 kHz file into 48 kHz): no fold-back, the ratio's length; the drum switch's
    // kept attack above +36 st at its key (it stayed at +36's)
    {
        const double from = 768000.0, to = 48000.0;
        Audio src (1, (int64_t) (from / 2), from);
        for (int64_t i = 0; i < src.frames(); ++i)
            src.data[0][(size_t) i] = (float) (0.4 * std::sin (2.0 * std::numbers::pi * 1000.0 * (double) i / from)
                                               + 0.4 * std::sin (2.0 * std::numbers::pi * 30000.0 * (double) i / from));
        const Audio out = interp::resample (src, to);
        const double alias = 20.0 * std::log10 (levelAt (out.data[0], to, to - 30000.0) / levelAt (out.data[0], to, 1000.0));
        const int64_t wantLen = (int64_t) std::floor ((double) (src.frames() - 1) / 16.0) + 1;
        const Audio seg = sine (48000.0, 6.0, 100.0, 0.5);
        const Audio att = render::attackAtKey (seg, 40.0, 0.5);
        const double want = 100.0 * std::pow (2.0, 40.0 / 12.0);
        const double hz = crossingsHz (att.data[0].data(), 1000, std::min<int64_t> (att.frames(), 20000), 48000.0);
        check (alias < -60.0 && out.frames() == wantLen && std::abs (cents (hz, want)) < 5.0,
               "resample past 8x: no fold-back, its length; the kept attack at +40 st",
               fmt ("768 -> 48 kHz: 30 kHz folded %.1f dB, %lld frames (want %lld); attack %.1f Hz (want %.1f)", alias,
                    (long long) out.frames(), (long long) wantLen, hz, want));
    }

    // E3: prepare (and the engine going away) does not wait for a long copy (a 5-minute source's purple copy took
    // ~15 s, the engine waited for all of it)
    {
        const double sr = 48000.0;
        const Audio src = sine (sr, 300.0, 220.0, 0.3);
        double prep = 0.0, gone = 0.0;
        for (int pass = 0; pass < 2; ++pass)
        {
            auto rig = std::make_unique<Rig> (src, sr);
            SampleInfo info;
            info.mode = Mode::classic;
            info.machine.kind = Kind::purple;
            info.machine.clarity = machine::Clarity::clear;
            rig->engine.setSampleInfo (info);
            rig->run ({}, 1024, 512);
            std::this_thread::sleep_for (std::chrono::milliseconds (500));
            const auto t = clk::now();
            if (pass == 0)
            {
                rig->engine.prepare (sr, 512);
                prep = since (t);
            }
            else
            {
                rig.reset();
                gone = since (t);
            }
        }
        check (prep < 2.0 && gone < 2.0, "prepare and the engine's end cancel a long copy", fmt ("prepare %.2f s, destroyed %.2f s", prep, gone));
    }

    // E6: a new source cancels the copy being made of the old one (its copy came only after it), and the old source's
    // copy is let go once the engine plays the new one (it was kept until another copy replaced it)
    {
        const double sr = 48000.0;
        const Audio longSrc = sine (sr, 300.0, 220.0, 0.3), shortSrc = sine (sr, 2.0, 330.0, 0.3);
        Rig rig (longSrc, sr);
        SampleInfo info;
        info.mode = Mode::classic;
        info.machine.kind = Kind::purple;
        info.machine.clarity = machine::Clarity::clear;
        rig.engine.setSampleInfo (info);
        rig.run ({}, 1024, 512);
        std::this_thread::sleep_for (std::chrono::milliseconds (300));
        auto next = std::make_shared<Source>();
        next->audio = shortSrc;
        next->id = 9000001;
        rig.engine.setSource (next);
        const auto t = clk::now();
        while (! rig.engine.machineCopyReady() && since (t) < 60.0)
        {
            rig.run ({}, 512, 512);
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        const double took = since (t);
        // the copy of the short source made, then the engine clean and a third source: nothing of the second is kept
        info.machine.kind = Kind::clean;
        rig.engine.setSampleInfo (info);
        auto third = std::make_shared<Source>();
        third->audio = sine (sr, 1.0, 440.0, 0.3);
        third->id = 9000002;
        rig.engine.setSource (third);
        for (int i = 0; i < 20; ++i)
        {
            rig.run ({}, 512, 512);
            std::this_thread::sleep_for (std::chrono::milliseconds (25));
        }
        const int old = rig.engine.oldCopies();
        check (took < 3.0 && old == 0, "a new source cancels the old one's copy, the old copy is let go",
               fmt ("the new source's copy after %.2f s; copies of gone sources kept: %d", took, old));
    }

    // E5: the same offline note (a live stretch past 2x: random phases) rendered twice with a reset between (as two
    // bounces) is the same; two notes in a row still differ (each start its own phases)
    {
        const double sr = 48000.0;
        Audio src (2, (int64_t) (10 * sr), sr);
        for (int64_t i = 0; i < src.frames(); ++i)
            src.data[0][(size_t) i] = src.data[1][(size_t) i] = (float) (0.3 * std::sin ((double) i * 0.013) + 0.2 * std::sin ((double) i * 0.0571));
        Rig rig (src, sr);
        rig.engine.setBaking (false);  // stands for a slice too long to bake
        SampleInfo info;
        info.mode = Mode::stretch;
        info.sync = false;
        info.speed = 0.3;
        rig.engine.setSampleInfo (info);
        rig.engine.setRegion (0, 0, src.frames());
        rig.engine.setPadParams (0, PadParams());
        rig.settle();
        rig.engine.setNonRealtime (true);
        auto bounce = [&] {
            Audio a = rig.run ({ { 0, 0, -1 } }, 200 * 512, 512);
            Event off;
            off.type = Event::Type::allOff;
            std::vector<float> l (512), r (512);
            rig.engine.process (l.data(), r.data(), 512, &off, 1, 0.0);
            rig.run ({}, 20 * 512, 512);
            return a;
        };
        const Audio a = bounce(), b = bounce();
        const auto d = compare (a, b);
        // without the reset: the next note starts from the next live start's phases
        const Audio c = rig.run ({ { 0, 0, -1 } }, 200 * 512, 512);
        const Audio e = rig.run ({ { 0, 0, -1 } }, 200 * 512, 512);
        const auto d2 = compare (c, e);
        rig.engine.prepare (sr, 512);
        rig.engine.setBaking (false);
        rig.settle();
        const Audio f = bounce();
        const auto d3 = compare (a, f);
        check (d.maxAbs == 0.0 && d3.maxAbs == 0.0 && d.peak > 0.1 && d2.maxAbs > 0.01,
               "a live stretch past 2x: two bounces the same (after all off, after prepare)",
               fmt ("after all off %.4f, after prepare %.4f; two notes in a row differ by %.3f", d.maxAbs, d3.maxAbs, d2.maxAbs));
    }

    // E4: the bakes' memory. At 192 kHz a machine's bake is made at the engine's rate before the machine keeps it at
    // its own: 80 s at x0.125 is 640 s of stretched sound, inside the tick limit (5.1 M of muffled purple's ticks, of
    // 23 M) but about 1.2 GB of stretcher input and output: not baked, it plays as a slice too long to bake (live,
    // clean), the same with black; 48 kHz still bakes it. And past the process's ceiling a bake is given up (live),
    // and an offline note does not wait for it
    {
        const double sr = 192000.0;
        Audio src (2, (int64_t) (80.0 * sr), sr);
        for (int64_t i = 0; i < src.frames(); ++i)
            src.data[0][(size_t) i] = src.data[1][(size_t) i] = (float) (0.3 * std::sin ((double) i * 0.011));
        std::string detail;
        bool ok = true;
        for (const Kind kind : { Kind::purple, Kind::black })
        {
            auto render = [&] (bool baking, Engine::PadStatus::Bake& range, Engine::PadStatus::Bake& slice) {
                Rig rig (src, sr);
                rig.engine.setHiss (false);
                rig.engine.setBaking (baking);
                SampleInfo info;
                info.mode = Mode::stretch;
                info.sync = false;
                info.speed = 0.125;
                info.machine.kind = kind;
                info.machine.clarity = machine::Clarity::muffled;
                rig.engine.setSampleInfo (info);
                rig.engine.setRange (0, src.frames());
                rig.engine.setRegion (0, 0, src.frames());
                rig.engine.setPadParams (0, PadParams());
                rig.settle();
                range = rig.engine.status (Engine::rangePad).bake;
                slice = rig.engine.status (0).bake;
                rig.engine.setNonRealtime (true);
                return rig.run ({ { 0, 0, -1 } }, (int64_t) (0.25 * sr), 512);
            };
            Engine::PadStatus::Bake r1, s1, r2, s2;
            const Audio a = render (true, r1, s1), b = render (false, r2, s2);
            const auto d = compare (a, b);
            const bool none = r1 == Engine::PadStatus::Bake::none && s1 == Engine::PadStatus::Bake::none;
            ok = ok && none && d.maxAbs == 0.0 && d.peak > 0.05;
            detail += fmt (" %s: range %d slice %d, against no baking %.4f;", kind == Kind::purple ? "purple" : "black", (int) r1, (int) s1, d.maxAbs);
        }
        {
            // 48 kHz, the same seconds and speed (about 0.3 GB): still baked (its status only: the bake is let go)
            const double lo = 48000.0;
            Audio s48 (2, (int64_t) (80.0 * lo), lo);
            Rig rig (s48, lo);
            SampleInfo info;
            info.mode = Mode::stretch;
            info.sync = false;
            info.speed = 0.125;
            info.machine.kind = Kind::purple;
            info.machine.clarity = machine::Clarity::muffled;
            rig.engine.setSampleInfo (info);
            rig.engine.setRange (0, s48.frames());
            rig.engine.setNonRealtime (true);  // (R3 straight away, which the engine's end cancels at once)
            const auto t = clk::now();
            for (int i = 0; i < 4 || (! rig.engine.machineCopyReady() && since (t) < 30.0); ++i)
            {
                rig.run ({}, 512, 512);
                std::this_thread::sleep_for (std::chrono::milliseconds (25));
            }
            for (int i = 0; i < 8; ++i)
            {
                rig.run ({}, 512, 512);
                std::this_thread::sleep_for (std::chrono::milliseconds (25));
            }
            const auto st = rig.engine.status (Engine::rangePad).bake;
            ok = ok && st != Engine::PadStatus::Bake::none;
            detail += fmt (" 48 kHz range %d", (int) st);
        }
        check (ok, "192 kHz: a bake past bakeByteLimit plays as one too long to bake", detail);

        // the process's ceiling: with it at 1 MB, a 2 s purple slice's bake (about 1.5 MB) is given up; the offline note
        // plays at once and as with baking off; the bytes held come back to where they were
        const int64_t before = Engine::bakeBytesHeld();
        Engine::setTotalBakeLimit (int64_t (1) << 20);
        const double s2 = 48000.0;
        const Audio small = sine (s2, 2.0, 330.0, 0.4);
        auto render = [&] (bool baking, Engine::PadStatus::Bake& slice, double& took) {
            Rig rig (small, s2);
            rig.engine.setHiss (false);
            rig.engine.setBaking (baking);
            SampleInfo info;
            info.mode = Mode::stretch;
            info.sync = false;
            info.speed = 0.8;
            info.machine.kind = Kind::purple;
            rig.engine.setSampleInfo (info);
            rig.engine.setRange (0, 0);
            rig.engine.setRegion (0, 0, small.frames());
            rig.engine.setPadParams (0, PadParams());
            rig.engine.setNonRealtime (true);
            const auto t = clk::now();
            Audio out = rig.run ({ { 0, 0, -1 } }, (int64_t) (1.0 * s2), 512);
            took = since (t);
            rig.settle();
            slice = rig.engine.status (0).bake;
            return out;
        };
        // No second block to acknowledge the refusal. A smaller, changed
        // request must still be baked under the same cap.
        {
            Rig rig (small, s2);
            SampleInfo info;
            info.mode = Mode::stretch;
            info.sync = false;
            info.speed = 0.8;
            info.machine.kind = Kind::purple;
            rig.engine.setSampleInfo (info);
            rig.engine.setRange (0, 0);
            rig.engine.setRegion (0, 0, small.frames());
            rig.engine.setPadParams (0, PadParams());
            rig.engine.setNonRealtime (true);
            rig.run ({}, 512, 512);
            const bool declined = rig.engine.waitUntilBaked (5.0) && rig.engine.status (0).bake == Engine::PadStatus::Bake::none;
            rig.engine.setRegion (0, 0, 4800);
            rig.run ({}, 512, 512);
            const bool retried = rig.engine.waitUntilBaked (5.0) && rig.engine.status (0).bake == Engine::PadStatus::Bake::baked;
            check (declined && retried, "a refused stretch settles without more blocks and a shorter slice can bake",
                   fmt ("settled %d, shorter slice baked %d", (int) declined, (int) retried));
        }
        Engine::PadStatus::Bake sa, sb;
        double ta = 0.0, tb = 0.0;
        const Audio a = render (true, sa, ta), b = render (false, sb, tb);
        Engine::setTotalBakeLimit (Engine::totalBakeByteLimit);
        const auto d = compare (a, b);
        const int64_t after = Engine::bakeBytesHeld();
        check (sa == Engine::PadStatus::Bake::none && d.maxAbs == 0.0 && d.peak > 0.05 && ta < 5.0 && after == before,
               "past the process's bake ceiling: given up, played live, not waited for",
               fmt ("slice %d, against no baking %.4f, offline note %.2f s, bytes held %lld -> %lld", (int) sa, d.maxAbs, ta,
                    (long long) before, (long long) after));
    }

    // E2: an offline note waits for its bake however long it takes (it gave up at 30 s: the bounce played the bridge, not
    // the bake): a 5-minute purple slice in keep tempo (key +2) takes over 30 s to bake here
    if (std::getenv ("FLIPPER_SKIP_SLOW") == nullptr)
    {
        const double sr = 48000.0;
        const Audio src = sine (sr, 300.0, 220.0, 0.3);
        Rig rig (src, sr);
        rig.engine.setNonRealtime (true);
        SampleInfo info;
        info.mode = Mode::stretch;
        info.sync = false;
        info.key = 2.0;
        info.machine.kind = Kind::purple;
        rig.engine.setSampleInfo (info);
        rig.engine.setRange (0, src.frames());
        rig.engine.setRegion (0, 0, src.frames());
        rig.run ({}, 512, 512);
        const auto t = clk::now();
        rig.run ({ { 0, 0, -1 } }, 512, 512);
        const double took = since (t);
        const auto st = rig.engine.status (0).bake;
        check (st == Engine::PadStatus::Bake::baked, "offline: a note waits for a bake that takes over 30 s",
               fmt ("the note's block took %.1f s, its bake %d (2 = baked)", took, (int) st));
    }
}

// (0.7.0, 레네) black's filter's second steps: the machine's outputs 5 and 4 as their circuit says (-3 dB), in order
// between bright and dark through the engine, and what they cost
void blackStepChecks()
{
    std::printf ("\n== black filter steps (0.7.0)\n");
    // the -3 dB point of each fixed output, from the circuit (outputs 3 .. 6: 7.96, 9.64, 11.57, 13.12 kHz)
    {
        const double want[] { 7960.0, 9640.0, 11570.0, 13120.0 };
        bool ok = true;
        std::string detail;
        for (int out = 3; out <= 6; ++out)
        {
            const auto& z = machine::circuit::blackOutput (out);
            const double dc = std::abs (z.response (10.0));
            double lo = 1000.0, hi = 20000.0;
            for (int k = 0; k < 60; ++k)
            {
                const double mid = 0.5 * (lo + hi);
                (std::abs (z.response (mid)) / dc > std::sqrt (0.5) ? lo : hi) = mid;
            }
            const double f = 0.5 * (lo + hi), w = want[out - 3];
            ok = ok && std::abs (f - w) / w < 0.02;
            detail += fmt (" out%d %.0f Hz", out, f);
        }
        check (ok, "black: the fixed outputs' -3 dB points (3: 7.96, 4: 9.64, 5: 11.57, 6: 13.12 kHz)", detail);
    }
    // through the engine: a 9 kHz tone comes out in the outputs' order (none, 6, 5, 4, 3), each step its own output
    {
        const double sr = 48000.0;
        const Audio src = sine (sr, 1.0, 9000.0, 0.4);
        auto through = [&] (machine::Filter f, double* seconds) {
            Rig rig (src, sr);
            SampleInfo info;
            info.mode = Mode::classic;
            info.loop = false;
            info.machine.kind = machine::Kind::black;
            info.machine.filter = f;
            rig.engine.setNonRealtime (true);
            rig.engine.setSampleInfo (info);
            rig.engine.setRegion (0, 0, src.frames());
            rig.settle();
            const auto t0 = std::chrono::steady_clock::now();
            const Audio out = rig.run ({ { 0, 0, -1 } }, (int64_t) (0.8 * sr), 512);
            if (seconds != nullptr)
                *seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            std::vector<float> mid (out.data[0].begin() + (int64_t) (0.2 * sr), out.data[0].begin() + (int64_t) (0.7 * sr));
            return levelAt (mid, sr, 9000.0);
        };
        double tBright = 0.0, tLess = 0.0;
        const double none = through (machine::Filter::none, nullptr), b6 = through (machine::Filter::bright, &tBright),
                     b5 = through (machine::Filter::lessBright, &tLess), d4 = through (machine::Filter::lessDark, nullptr),
                     d3 = through (machine::Filter::dark, nullptr);
        auto db = [none] (double x) { return 20.0 * std::log10 (std::max (1e-12, x / none)); };
        check (none > 0.01 && b5 < b6 && d4 < b5 && d3 < d4,  // (6 rings a little over none at 9 kHz: its passband ripple)
               "black: bright, less bright, less dark and dark in order (a 9 kHz tone, outputs 6, 5, 4, 3)",
               fmt ("6 %.1f, 5 %.1f, 4 %.1f, 3 %.1f dB re none", db (b6), db (b5), db (d4), db (d3)));
        std::printf ("    cpu: 0.8 s of one voice, bright %.2f ms, less bright %.2f ms\n", 1000.0 * tBright, 1000.0 * tLess);
    }
}

void cyanChecks()
{
    std::printf ("\n== cyan (e16: ES5505 / ES5506 16-bit engine)\n");
    constexpr double sr = 48000.0;
    Audio tone (2, 48000, sr);
    for (int i = 0; i < 48000; ++i)
    {
        const double t = (double) i / sr;
        const float x = (float) (0.45 * std::sin (2.0 * std::numbers::pi * 220.0 * t)
                                 + 0.30 * std::sin (2.0 * std::numbers::pi * 1200.0 * t)
                                 + 0.25 * std::sin (2.0 * std::numbers::pi * 8000.0 * t));
        tone.data[0][(size_t) i] = x;
        tone.data[1][(size_t) i] = x * 0.9f;
    }
    auto src = std::make_shared<Source>();
    src->audio = tone;
    src->id = 9001;

    auto runOnce = [&] (machine::Clarity rate, machine::CyanFilter filt, int blockSize, double semis, int* allocsOut = nullptr) {
        Engine e;
        e.prepare (sr, std::max (512, blockSize));
        e.setNonRealtime (true);
        e.setSource (src);
        e.setRange (0, 48000);
        e.setRegion (0, 0, 48000);
        SampleInfo info;
        info.mode = Mode::classic;
        info.key = semis;
        info.machine.kind = machine::Kind::cyan;
        info.machine.clarity = rate;
        info.machine.cyanFilter = filt;
        e.setSampleInfo (info);
        Audio out (2, 24000, sr);
        std::vector<Event> ev { { 0, Event::Type::noteOn, 0, 1.0f, 60 } };
        if (allocsOut != nullptr)
        {
            e.setNonRealtime (false);
            // warm up copy on baker before counting audio-thread allocs
            std::vector<float> wl (512), wr (512);
            for (int w = 0; w < 20; ++w)
            {
                e.process (wl.data(), wr.data(), 512, nullptr, 0, 120.0);
                std::this_thread::sleep_for (std::chrono::milliseconds (2));
            }
            countAllocs = true;
            allocs = 0;
            e.process (out.data[0].data(), out.data[1].data(), 512, ev.data(), 1, 120.0);
            for (int pos = 512; pos < 24000; pos += 512)
            {
                const int m = std::min (512, 24000 - pos);
                e.process (out.data[0].data() + pos, out.data[1].data() + pos, m, nullptr, 0, 120.0);
            }
            countAllocs = false;
            *allocsOut = (int) allocs.load();
            return out;
        }
        int pos = 0;
        bool sent = false;
        while (pos < 24000)
        {
            const int m = std::min (blockSize, 24000 - pos);
            e.process (out.data[0].data() + pos, out.data[1].data() + pos, m, sent ? nullptr : ev.data(), sent ? 0 : 1, 120.0);
            sent = true;
            pos += m;
        }
        return out;
    };

    auto peakOf = [] (const Audio& a) {
        float p = 0.0f;
        for (float v : a.data[0])
            p = std::max (p, std::abs (v));
        return p;
    };

    const auto ref = runOnce (machine::Clarity::normal, machine::CyanFilter::open, 512, -5.0);
    double worstBlk = 0.0;
    for (int bs : { 1, 37, 64, 1024 })
    {
        const auto b = runOnce (machine::Clarity::normal, machine::CyanFilter::open, bs, -5.0);
        for (int i = 0; i < 24000; ++i)
            worstBlk = std::max (worstBlk, (double) std::abs (ref.data[0][(size_t) i] - b.data[0][(size_t) i]));
    }
    check (worstBlk < 1e-6 && peakOf (ref) > 0.2f, "cyan (e16): identical at any block size (1, 37, 64, 512, 1024)",
           fmt ("worst %.2e, peak %.3f", worstBlk, peakOf (ref)));

    // 4-pole digital K1/K2 filter ordering on 8 kHz energy: open > warm > dark
    auto hfEnergy = [] (const Audio& a) {
        double e = 0.0;
        for (int i = 1000; i < 20000; ++i)
        {
            const double d = a.data[0][(size_t) i] - a.data[0][(size_t) (i - 1)];
            e += d * d;
        }
        return e;
    };
    const auto fOpen = runOnce (machine::Clarity::clear, machine::CyanFilter::open, 512, 0.0);
    const auto fWarm = runOnce (machine::Clarity::clear, machine::CyanFilter::warm, 512, 0.0);
    const auto fPunch = runOnce (machine::Clarity::clear, machine::CyanFilter::punch, 512, 0.0);
    const auto fDark = runOnce (machine::Clarity::clear, machine::CyanFilter::dark, 512, 0.0);
    const double eOpen = hfEnergy (fOpen), eWarm = hfEnergy (fWarm), eDark = hfEnergy (fDark);
    check (eOpen > eWarm && eWarm > eDark && peakOf (fPunch) > 0.2f,
           "cyan (e16): 4-pole K1/K2 filter shapes top end (open > warm > dark) and punch plays",
           fmt ("hf open %.1f > warm %.1f > dark %.1f, punch peak %.3f", eOpen, eWarm, eDark, peakOf (fPunch)));

    // 4 Ensoniq sample rates (44.6, 29.8, 22.3, 11.2 kHz) produce distinct HF spectra
    const auto r11 = runOnce (machine::Clarity::lofi, machine::CyanFilter::open, 512, 0.0);
    const double e11 = hfEnergy (r11);
    check (eOpen > e11 * 1.5 && peakOf (r11) > 0.2f, "cyan (e16): 11.2 kHz rate band-limits cleanly below 44.6 kHz",
           fmt ("hf 44.6k %.1f vs 11.2k %.1f", eOpen, e11));

    // Real-time zero-allocation check + measured CPU benchmark
    int gotAllocs = -1;
    const auto t0 = std::chrono::steady_clock::now();
    runOnce (machine::Clarity::normal, machine::CyanFilter::punch, 512, -7.0, &gotAllocs);
    const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
    check (gotAllocs == 0, "cyan (e16): zero allocations on audio thread",
           fmt ("%d allocations, 0.5 s render %.2f ms (%.2f%% of 1 core)", gotAllocs, ms, ms / 5.0));
}

int main (int argc, char** argv)
{
    std::printf ("flipper engine tests (Rubber Band %s)\n", stretch::haveRubberBand() ? "built in" : "not built");
    // FLIPPER_ONLY=machines: just those (while working on them)
    const char* only = std::getenv ("FLIPPER_ONLY");
    const bool all = only == nullptr || *only == 0;
    if (argc > 1 && all)
        pythonChecks (argv[1]);
    const bool diceOnly = only != nullptr && std::string (only) == "dice";
    if (all)
    {
        guessChecks();
        engineChecks();
    }
    const bool repitchOnly = only != nullptr && std::string (only) == "repitch";
    if (all || repitchOnly)
        repitchChecks();
    if (all || diceOnly)
        diceChecks();
    if (all || (only != nullptr && std::string (only) == "midi"))
        chopMidiChecks();
    const bool keyOnly = only != nullptr && std::string (only) == "key";
    const bool speedOnly = only != nullptr && std::string (only) == "speed";
    const bool rackOnly = only != nullptr && std::string (only) == "rack";
    const bool recordOnly = only != nullptr && std::string (only) == "record";
    const bool scratchOnly = only != nullptr && std::string (only) == "scratch";
    if (all || keyOnly)
    {
        keyChecks();
        // the private key set: only where it is (FLIPPER_KEYSET=<folder>); it never goes into the repository
        if (const char* keyset = std::getenv ("FLIPPER_KEYSET"); keyset != nullptr && *keyset != 0)
            keysetChecks (keyset);
    }
    const bool purpleOnly = only != nullptr && std::string (only) == "purple";
    const bool cyanOnly = only != nullptr && std::string (only) == "cyan";
    const bool limiterOnly = only != nullptr && std::string (only) == "limiter";  // (0.6.1)
    if (! repitchOnly && ! diceOnly && ! keyOnly && ! speedOnly && ! rackOnly && ! recordOnly && ! scratchOnly && ! purpleOnly && ! cyanOnly && ! limiterOnly
        && ! (only != nullptr && (std::string (only) == "midi" || std::string (only) == "strips" || std::string (only) == "sweep" || std::string (only) == "baker" || std::string (only) == "blackstep")))
    {
        circuitPartChecks();
        // the circuit references: only where they are (FLIPPER_CIRCUITS=<folder>); they never go into the repository
        if (const char* circuits = std::getenv ("FLIPPER_CIRCUITS"); circuits != nullptr && *circuits != 0)
        {
            circuitChecks (circuits);
            purpleReferences (circuits);
        }
        machineChecks();
        machinePartChecks();
        purpleChecks();
        greyPurpleChecks();
    }
    if (only != nullptr && std::string (only) == "purple")
    {
        purpleChecks();
        if (const char* circuits = std::getenv ("FLIPPER_CIRCUITS"); circuits != nullptr && *circuits != 0)
            purpleReferences (circuits);
    }
    if (all || rackOnly)
        rackChecks();
    if (all || rackOnly || (only != nullptr && std::string (only) == "strips"))
        stripChecks();
    const bool sweepOnly = only != nullptr && std::string (only) == "sweep";  // (0.7.0 sweep)
    if (all || rackOnly || sweepOnly)
        sweepFxChecks();
    if (all || sweepOnly)
        sweepEngineChecks();
    if (all || sweepOnly || (only != nullptr && std::string (only) == "baker"))
        sweepBakerChecks();  // (0.7.0 sweep)
    if (all || sweepOnly || (only != nullptr && std::string (only) == "blackstep"))
        blackStepChecks();  // (0.7.0)
    if (all || recordOnly)
        recordChecks();
    if (all || recordOnly || (only != nullptr && std::string (only) == "scratch"))
        scratchChecks();
    if (all || speedOnly)
    {
        recordSpeedChecks();
        melodyExactChecks();
        melodyPitchChecks();
        if (const char* circuits = std::getenv ("FLIPPER_CIRCUITS"); circuits != nullptr && *circuits != 0)
            recordSpeedReferences (circuits);
    }
    if (all || limiterOnly)
        limiterChecks();
    if (all || cyanOnly)
        cyanChecks();
    std::printf ("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
