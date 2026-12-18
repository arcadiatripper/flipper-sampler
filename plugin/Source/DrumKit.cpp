// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "DrumKit.h"
#include <mutex>

#include <cmath>

namespace flipperplug
{
namespace
{
constexpr int chunk = 1024;  // what each cell's engine renders at a time (its scratch's size)
}

struct DrumKit::Impl
{
    struct One
    {
        flipper::Engine engine;
        std::shared_ptr<const SampleData> sample;  // message thread
        std::atomic<bool> loaded { false };
        std::atomic<bool> ready { false };  // (0.7.0) its engine prepared at this rate (only once it holds a sample)
        std::atomic<int64_t> frames { 0 };  // the source's length at the engine's rate
        std::atomic<int64_t> fileFrames { 0 };  // the sample's own length (start and end count in it)
        Cell want, shown;
        bool fresh = true;  // settings not given to the engine yet
        int64_t regionFrames = -1, regionStart = -1, regionLen = -1, regionFileFrames = -1;
        std::array<flipper::Event, maxEvents> events {};
        int numEvents = 0;
        std::atomic<uint32_t> hits { 0 };
        float panL = 1.0f, panR = 1.0f;  // the pan's gains now
        // (0.7.0 sweep) a move glides over 20 ms, whatever the host's blocks (it took one block before: the sound
        // changed with the block size, and small blocks clicked)
        float panToL = 1.0f, panToR = 1.0f, panStepL = 0.0f, panStepR = 0.0f;
        int panLeft = 0;
        // (0.6.4) the inserts: a rack of the first five slots only (Rack::Build::inserts)
        flipper::fx::Rack inserts;
        flipper::Published<flipper::fx::Settings> detail;  // message thread → audio thread
        flipper::fx::Settings applied;
        bool appliedOnce = false;
        uint32_t appliedSeq = 0;  // (0.7.4) what applied was made from: detail's version and the cell's settings
        Cell appliedFrom;
        int next = 0;  // this block's events taken so far
        int64_t quiet = 0;  // frames its inserts have given silence for silence (past a tail: they rest)
    };
    std::array<std::unique_ptr<One>, numCells> cells;
    mutable std::mutex sampleLock;  // (0.7.0 sweep) the cells' samples (message thread, a host's state thread; never audio)
    std::mutex prepareLock;  // (0.7.0) a cell's engine made by prepare (a host's thread) or load (the message thread), never both at once
    std::atomic<bool> offline { false };  // (0.7.0) a bounce: a cell's engine made later is told
    double rate = 0.0;
    std::vector<float> l, r;
    // (0.6.4) the kit's returns: one echo, one space; what the cells send to them this chunk
    flipper::fx::Rack echoReturn, spaceReturn;
    // (0.7.5) the dedicated return racks are prepared only once a cell holds a sample;
    // the audio thread leaves them alone until then (a cell sends to them only once it is ready, after them)
    std::atomic<bool> returnsReady { false };
    void prepareReturns (double sampleRate)
    {
        echoReturn.prepare (sampleRate, chunk, flipper::fx::Rack::Build::echoReturn);
        spaceReturn.prepare (sampleRate, chunk, flipper::fx::Rack::Build::spaceReturn);
        returnsOnce = false;
        returnsQuiet = 1 << 30;
        returnsReady.store (true, std::memory_order_release);
    }
    flipper::Published<flipper::fx::Settings> returns;
    flipper::fx::Settings returnsApplied;
    bool returnsOnce = false;
    uint32_t returnsSeq = 0;  // (0.7.4) what returnsApplied was made from: the returns' version and the tone order
    bool returnsTone = false;
    int64_t returnsQuiet = 1 << 30;  // frames the returns have been silent with nothing sent (they rest past returnsRest)
    std::vector<float> echoL, echoR, spaceL, spaceR, dryL, dryR;

    // the returns rest after this much silence with nothing sent: past the echo's longest time (6 s), so no repeat
    // waits in its line
    static int64_t returnsRest (double rate) { return (int64_t) (6.1 * rate); }

    static flipper::fx::Settings insertSettings (const flipper::fx::Settings& detail, const Cell& c)
    {
        auto s = detail;
        s.on = true;
        s.amount.fill (0.0f);
        s.lamp.fill (true);
        for (int k = 0; k < numInserts; ++k)
            s.amount[(size_t) k] = std::isfinite (c.fx[(size_t) k]) ? juce::jlimit (0.0f, 1.0f, c.fx[(size_t) k]) : 0.0f;
        s.amount[(size_t) flipper::fx::Slot::all] = 1.0f;
        s.filterEnd = false;
        s.allInput = 0.0f;
        s.allWidth = 1.0f;
        s.allTone = 0.0f;
        s.allOutput = 0.0f;
        s.repeatHeld = s.filterHeld = false;
        return s;
    }

    static flipper::fx::Settings returnSettings (const flipper::fx::Settings& detail, flipper::fx::Slot slot)
    {
        auto s = detail;
        s.on = true;
        s.amount.fill (0.0f);
        s.lamp.fill (true);
        s.amount[(size_t) slot] = 1.0f;
        s.amount[(size_t) flipper::fx::Slot::all] = 1.0f;
        s.allInput = 0.0f;
        s.allWidth = 1.0f;
        s.allTone = 0.0f;
        s.allOutput = 0.0f;
        s.repeatHeld = s.filterHeld = false;
        return s;
    }

    Impl()
    {
        for (auto& c : cells)
            c = std::make_unique<One>();
    }

    static void panGains (float pan, float& gl, float& gr)
    {
        // a balance: the centre plays both sides at full level, a side turned away fades to nothing
        const float p = std::isfinite (pan) ? juce::jlimit (-1.0f, 1.0f, pan) : 0.0f;
        gl = p > 0.0f ? 1.0f - p : 1.0f;
        gr = p < 0.0f ? 1.0f + p : 1.0f;
    }

    void configure (One& c)
    {
        if (! c.fresh && c.want == c.shown)
        {
            const int64_t f = c.frames.load (std::memory_order_relaxed);
            if (f == c.regionFrames && c.fileFrames.load (std::memory_order_relaxed) == c.regionFileFrames)
                return;
        }
        const auto& w = c.want;
        flipper::SampleInfo info;
        info.loop = false;
        info.mode = flipper::Mode::classic;  // a drum plays as it is (repitch): no stretch, no tempo
        info.poly = true;
        info.sync = false;
        info.machine.kind = (flipper::machine::Kind) juce::jlimit (0, 4, w.engine);
        c.engine.setSampleInfo (info);
        flipper::PadParams p;
        p.tune = std::isfinite (w.pitch) ? (double) juce::jlimit (-24.0f, 24.0f, std::round (w.pitch)) : 0.0;
        p.play = flipper::Play::oneShot;
        p.reverse = w.reverse;
        p.attack = (double) juce::jlimit (0.0f, 2000.0f, w.attackMs) / 1000.0;
        p.release = (double) juce::jlimit (0.0f, 5000.0f, w.releaseMs) / 1000.0;
        const float db = std::round (juce::jlimit (-60.0f, 12.0f, std::isfinite (w.volumeDb) ? w.volumeDb : 0.0f) * 10.0f) / 10.0f;
        const float norm = std::isfinite (w.normDb) ? juce::jlimit (-24.0f, 24.0f, w.normDb) : 0.0f;
        p.gain = db <= -59.95f ? 0.0 : std::pow (10.0, (double) (db + norm) / 20.0);
        c.engine.setPadParams (0, p);
        const int64_t f = c.frames.load (std::memory_order_relaxed);
        if (f != c.regionFrames)
        {
            c.engine.setRange (0, f);
            c.regionFrames = f;
        }
        // start and end, from the sample's frames to the engine's
        const int64_t ff = c.fileFrames.load (std::memory_order_relaxed);
        const double k = ff > 0 ? (double) f / (double) ff : 1.0;
        int64_t a = juce::jlimit<int64_t> (0, f, (int64_t) std::llround ((double) std::max<int64_t> (0, w.start) * k));
        int64_t b = w.end < 0 ? f : juce::jlimit<int64_t> (0, f, (int64_t) std::llround ((double) w.end * k));
        if (b - a < 1)
        {
            a = 0;
            b = f;
        }
        c.regionFileFrames = ff;
        if (a != c.regionStart || b - a != c.regionLen)
        {
            c.engine.setRegion (0, a, b);
            c.regionStart = a;
            c.regionLen = b - a;
        }
        c.shown = w;
        c.fresh = false;
    }
};

DrumKit::DrumKit() : impl (std::make_unique<Impl>())
{
    for (auto& c : impl->cells)
        c->detail.write ({});
    impl->returns.write ({});
}
DrumKit::~DrumKit() = default;

void DrumKit::prepare (double sampleRate, int, bool effectsAnew)
{
    auto& m = *impl;
    std::lock_guard prep (m.prepareLock);
    const bool newRate = sampleRate != m.rate;
    m.rate = sampleRate;
    m.l.assign ((size_t) chunk, 0.0f);
    m.r.assign ((size_t) chunk, 0.0f);
    for (auto* v : { &m.echoL, &m.echoR, &m.spaceL, &m.spaceR, &m.dryL, &m.dryR })
        v->assign ((size_t) chunk, 0.0f);
    // (0.7.0 outside review) the returns and the inserts made anew at a new rate, and when the safety net asks
    // (effectsAnew: a NaN in their state stayed there at the same rate, the output silenced block after block)
    if (newRate || effectsAnew)
    {
        bool anyHeld = false;
        {
            std::lock_guard lk (m.sampleLock);
            for (auto& c : m.cells)
                anyHeld = anyHeld || c->sample != nullptr;
        }
        if (anyHeld || m.returnsReady.load (std::memory_order_acquire))
            m.prepareReturns (sampleRate);
    }
    for (auto& c : m.cells)
    {
        // (0.7.5) the inserts only for a cell that holds a sample, as its engine (the audio thread touches them only once
        // the engine is ready): the 15 empty cells' racks took 41 MB in every flipper. An empty cell's come with its
        // sample (load)
        const bool holds = [&] {
            std::lock_guard lk (m.sampleLock);
            return c->sample != nullptr;
        }();
        if ((newRate || effectsAnew) && (holds || c->inserts.prepared()))
        {
            c->inserts.prepare (sampleRate, chunk, flipper::fx::Rack::Build::inserts);
            c->appliedOnce = false;
        }
        if (! newRate && effectsAnew && c->ready.load (std::memory_order_acquire))
            c->engine.clearPlayback();
        if (newRate)
        {
            c->regionStart = c->regionLen = -1;
            // (0.7.0) an engine only for a cell that holds a sample (all 16 prepared took 0.66 GB and 16 threads in
            // every flipper, a kit or none); an empty cell's comes when a sample does (load)
            c->ready.store (false, std::memory_order_release);
            std::shared_ptr<const SampleData> held;
            {
                std::lock_guard lk (m.sampleLock);
                held = c->sample;
            }
            if (held != nullptr)
            {
                c->engine.configureDrumCell();
                c->engine.prepare (sampleRate, chunk);
                c->engine.setVelocityCurve (flipper::VelocityCurve::linear);
                auto src = makeSource (*held, sampleRate);
                c->frames.store (src != nullptr ? src->audio.frames() : 0);
                c->engine.setSource (src);
                c->ready.store (true, std::memory_order_release);
            }
            else
                c->frames.store (0);
            c->fresh = true;
        }
        c->numEvents = 0;
    }
}

int DrumKit::bakesDoneForTests() const
{
    int n = 0;
    for (const auto& c : impl->cells)
        n += c->engine.bakesDone();
    return n;
}

void DrumKit::setNonRealtime (bool offline)
{
    impl->offline = offline;
    for (auto& c : impl->cells)
        c->engine.setNonRealtime (offline);
}

void DrumKit::load (int cell, std::shared_ptr<const SampleData> s, std::shared_ptr<const flipper::Source> made)
{
    if (cell < 0 || cell >= numCells)
        return;
    auto& c = *impl->cells[(size_t) cell];
    {
        std::lock_guard lk (impl->sampleLock);  // (0.7.0 sweep) a host may save the state on another thread
        c.sample = s;
    }
    c.fileFrames.store (c.sample != nullptr ? c.sample->audio.frames() : 0);
    // (0.7.0) its engine made now, the first time it gets a sample at this rate (the audio thread leaves it alone until
    // it is ready; 0.7.1: the rate read under the lock, a host may prepare on another thread)
    std::lock_guard prep (impl->prepareLock);
    if (impl->rate <= 0.0)
    {
        c.loaded.store (c.sample != nullptr);
        return;
    }
    if (made != nullptr && (s == nullptr || ! juce::exactlyEqual (made->audio.sampleRate, impl->rate)))
        made = nullptr;  // (made at a rate the kit no longer runs at)
    auto source = [&] { return made != nullptr ? made : makeSource (*c.sample, impl->rate); };
    if (c.sample != nullptr && ! c.ready.load (std::memory_order_acquire))
    {
        c.engine.configureDrumCell();
        c.engine.prepare (impl->rate, chunk);
        c.engine.setVelocityCurve (flipper::VelocityCurve::linear);
        c.engine.setNonRealtime (impl->offline);
        if (! impl->returnsReady.load (std::memory_order_acquire))  // (0.7.5: the kit's returns with its first sample)
            impl->prepareReturns (impl->rate);
        if (! c.inserts.prepared())  // (0.7.5: made with the engine, the first time the cell holds a sample)
            c.inserts.prepare (impl->rate, chunk, flipper::fx::Rack::Build::inserts);
        c.regionStart = c.regionLen = -1;
        c.appliedOnce = false;
        c.fresh = true;
        auto src = source();
        c.frames.store (src != nullptr ? src->audio.frames() : 0);
        c.engine.setSource (src);
        c.ready.store (true, std::memory_order_release);
        c.loaded.store (true);
        return;
    }
    auto src = c.sample != nullptr ? source() : nullptr;
    c.frames.store (src != nullptr ? src->audio.frames() : 0);
    if (c.ready.load (std::memory_order_acquire))
        c.engine.setSource (src);
    c.loaded.store (c.sample != nullptr);
}

std::shared_ptr<const flipper::Source> DrumKit::source (int cell) const
{
    if (cell < 0 || cell >= numCells)
        return nullptr;
    auto& c = *impl->cells[(size_t) cell];
    return c.ready.load (std::memory_order_acquire) ? c.engine.source() : nullptr;
}

std::shared_ptr<const SampleData> DrumKit::sample (int cell) const
{
    if (cell < 0 || cell >= numCells)
        return nullptr;
    std::lock_guard lk (impl->sampleLock);
    return impl->cells[(size_t) cell]->sample;
}

bool DrumKit::waitUntilReady (double seconds)
{
    bool ok = true;
    for (auto& c : impl->cells)
        if (c->loaded.load() && c->ready.load())
            ok = c->engine.waitUntilBaked (seconds) && ok;
    return ok;
}

void DrumKit::setCellFx (int cell, const flipper::fx::Settings& s)
{
    if (cell >= 0 && cell < numCells)
        impl->cells[(size_t) cell]->detail.write (s);
}

void DrumKit::setReturns (const flipper::fx::Settings& s) { impl->returns.write (s); }

bool DrumKit::insertsRunning (int cell) const
{
    return cell >= 0 && cell < numCells && impl->cells[(size_t) cell]->inserts.prepared() && ! impl->cells[(size_t) cell]->inserts.idle();
}

void DrumKit::setCell (int cell, const Cell& s)
{
    if (cell >= 0 && cell < numCells)
        impl->cells[(size_t) cell]->want = s;
}

void DrumKit::noteOn (int cell, int offset, float velocity)
{
    auto& m = *impl;
    if (cell < 0 || cell >= numCells)
        return;
    auto& c = *m.cells[(size_t) cell];
    // (0.7.0 sweep) an empty cell neither plays nor chokes (a hit queued on it would sound when a sample comes)
    if (! c.loaded.load (std::memory_order_relaxed))
        return;
    // its choke group: the other cells of the group let go at the same frame
    if (const int g = c.want.choke; g > 0)
        for (int k = 0; k < numCells; ++k)
            if (k != cell && m.cells[(size_t) k]->want.choke == g)
            {
                auto& o = *m.cells[(size_t) k];
                if (o.numEvents < maxEvents)
                    o.events[(size_t) o.numEvents++] = { offset, flipper::Event::Type::allOff, 0, 0.0f };
            }
    if (c.numEvents < maxEvents)
    {
        flipper::Event e { offset, flipper::Event::Type::noteOn, 0, juce::jlimit (0.0f, 1.0f, velocity), firstNote + cell };
        c.events[(size_t) c.numEvents++] = e;
        if (c.loaded.load (std::memory_order_relaxed))
            c.hits.fetch_add (1, std::memory_order_release);
    }
}

void DrumKit::noteOff (int cell, int offset)
{
    if (cell < 0 || cell >= numCells)
        return;
    auto& c = *impl->cells[(size_t) cell];
    if (c.numEvents < maxEvents)
        c.events[(size_t) c.numEvents++] = { offset, flipper::Event::Type::noteOff, 0, 0.0f, firstNote + cell };
}

void DrumKit::discardEvents()
{
    for (auto& c : impl->cells)
        c->numEvents = 0;
}

void DrumKit::allOff (int offset)
{
    for (auto& c : impl->cells)
        if (c->numEvents < maxEvents)
            c->events[(size_t) c->numEvents++] = { offset, flipper::Event::Type::allOff, 0, 0.0f };
}

void DrumKit::silenceReturns()
{
    auto& m = *impl;
    if (m.returnsReady.load (std::memory_order_acquire))
    {
        m.echoReturn.silenceTails();
        m.spaceReturn.silenceTails();
        m.returnsQuiet = Impl::returnsRest (m.rate);
    }
}

void DrumKit::render (int frames, float* mainL, float* mainR, float* const* outL, float* const* outR, double hostBpm)
{
    auto& m = *impl;
    if (frames <= 0 || m.rate <= 0.0)
        return;
    const flipper::fx::Transport transport { 0.0, hostBpm > 0.0 && std::isfinite (hostBpm) ? hostBpm : 120.0 };
    // each cell's settings for this block: its engine, its inserts (only when they change), its pan's start
    bool anySend = false;
    for (auto& cp : m.cells)
    {
        auto& c = *cp;
        c.next = 0;
        if (! c.ready.load (std::memory_order_acquire))
            continue;  // (0.7.0: no engine yet, an empty cell)
        m.configure (c);
        // (0.7.4) its inserts' settings made again only when what they are made from changed (they were made and
        // compared for every cell every block: a 3 KB settings each)
        if (const auto seq = c.detail.version(); ! c.appliedOnce || seq != c.appliedSeq || ! (c.want == c.appliedFrom))
        {
            flipper::fx::Settings det;
            if (c.detail.tryRead (det))
            {
                const auto want = Impl::insertSettings (det, c.want);
                if (! c.appliedOnce || ! (want == c.applied))
                {
                    c.inserts.set (want);
                    c.applied = want;
                    c.appliedOnce = true;
                }
                c.appliedSeq = seq;  // (a write between the two: the next block makes them again)
                c.appliedFrom = c.want;
            }
        }
        // (round 2) a cell that sends: one with a sample or still sounding (an empty one with a send kept the returns,
        // and the kit, running for good). (0.7.1: resting them while a loaded cell sends silence would save their CPU,
        // but the tape echo then wakes elsewhere in its wow: its next repeats differ, so they run on)
        anySend = anySend || ((c.loaded.load (std::memory_order_relaxed) || c.engine.voicesInUse() > 0) && (c.want.sendEcho > 0.0f || c.want.sendSpace > 0.0f));
    }
    const auto returnsSeq = m.returns.version();
    const bool returnsTone = echoToneFirst.load (std::memory_order_relaxed);
    const bool returnsReady = m.returnsReady.load (std::memory_order_acquire);
    if (returnsReady && (! m.returnsOnce || returnsSeq != m.returnsSeq || returnsTone != m.returnsTone))
    {
        flipper::fx::Settings r;
        if (m.returns.tryRead (r))
        {
            r.echoToneFirst = returnsTone;
            const auto e = Impl::returnSettings (r, flipper::fx::Slot::echo), sp = Impl::returnSettings (r, flipper::fx::Slot::space);
            if (! m.returnsOnce || ! (r == m.returnsApplied))
            {
                m.echoReturn.set (e);
                m.spaceReturn.set (sp);
                m.returnsApplied = r;
                m.returnsOnce = true;
            }
            m.returnsSeq = returnsSeq;
            m.returnsTone = returnsTone;
        }
    }
    // the returns run while a cell sends and on until their tails have been silent for longer than the echo's longest
    // time (0.7.0 sweep: 0.1 s cut the repeats after their first gap, and kept them for later)
    if (anySend)
        m.returnsQuiet = 0;
    const bool returnsRun = returnsReady && (anySend || m.returnsQuiet < Impl::returnsRest (m.rate));
    int done = 0;
    while (done < frames)
    {
        const int n = std::min (chunk, frames - done);
        if (returnsRun)
            for (auto* v : { &m.echoL, &m.echoR, &m.spaceL, &m.spaceR })
                std::fill (v->begin(), v->begin() + n, 0.0f);
        for (int ci = 0; ci < numCells; ++ci)
        {
            auto& c = *m.cells[(size_t) ci];
            const bool audible = isAudible (ci);
            // (0.7.0 sweep) a cell just cleared still plays its voices' fade out (a cut before, and a blip of the old
            // sample when the next one came)
            // (레네, after 0.7.2: "드럼킷에서 연주를 하면 좀 버벅거리는데") a loaded clean cell with nothing to play rests too: no
            // voice, no event left in this block, its inserts' tails gone (16 loaded cells ran 16 engines and racks on
            // silence every block; the kit's returns keep their own rule above). A machine's cell (grey, black,
            // purple) runs on: its tail and its time (black's hits' envelope) go on after its voices, and a rest
            // begun at a block's edge made a bounce differ with the block size
            const bool idle = ! c.ready.load (std::memory_order_acquire)
                              || (c.next >= c.numEvents && c.engine.voicesInUse() == 0 && (c.want.engine == 0 || ! c.loaded.load (std::memory_order_relaxed))
                                  && (c.quiet >= (int64_t) (0.1 * m.rate) || c.inserts.idle()));  // (its inserts at rest: below; 0.7.4: the count first)
            if (idle)
                continue;
            // where it goes: its output when the host has it, else output 1
            const int o = juce::jlimit (0, numOutputs - 1, c.want.output);
            float* dl = o > 0 && outL != nullptr && outL[o - 1] != nullptr ? outL[o - 1] : mainL;
            float* dr = o > 0 && outR != nullptr && outR[o - 1] != nullptr ? outR[o - 1] : mainR;
            float gl = 1.0f, gr = 1.0f;
            Impl::panGains (c.want.pan, gl, gr);
            if (! audible)
            {
                gl = 0.0f;
                gr = 0.0f;
            }
            // a silent cell takes its pan at once; a sounding one glides to it
            if (done == 0 && c.engine.voicesInUse() == 0)
            {
                c.panL = c.panToL = gl;
                c.panR = c.panToR = gr;
                c.panLeft = 0;
            }
            if (gl != c.panToL || gr != c.panToR)
            {
                const int glide = std::max (1, (int) (0.02 * m.rate));
                c.panToL = gl;
                c.panToR = gr;
                c.panStepL = (gl - c.panL) / (float) glide;
                c.panStepR = (gr - c.panR) / (float) glide;
                c.panLeft = glide;
            }
            // this chunk's events, at their frames in it
            std::array<flipper::Event, maxEvents> ev;
            int count = 0;
            while (c.next < c.numEvents && c.events[(size_t) c.next].offset < done + n)
            {
                ev[(size_t) count] = c.events[(size_t) c.next];
                ev[(size_t) count].offset = juce::jlimit (0, n - 1, ev[(size_t) count].offset - done);
                ++count;
                ++c.next;
            }
            c.engine.process (m.l.data(), m.r.data(), n, ev.data(), count, hostBpm);
            // (0.6.4) its inserts (nothing computed while they are all at 0); silence in and, for 0.1 s, silence out
            // (their tails gone): they rest until the cell sounds again (the same sound, a bounce too)
            float in = 0.0f;
            for (int i = 0; i < n; ++i)
                in = std::max (in, std::max (std::abs (m.l[(size_t) i]), std::abs (m.r[(size_t) i])));
            if (in > 0.0f || c.quiet < (int64_t) (0.1 * m.rate))
            {
                c.inserts.process (m.l.data(), m.r.data(), n, transport);
                float out = 0.0f;
                for (int i = 0; i < n; ++i)
                    out = std::max (out, std::max (std::abs (m.l[(size_t) i]), std::abs (m.r[(size_t) i])));
                c.quiet = in == 0.0f && out < 1.0e-7f ? c.quiet + n : 0;
            }
            const float se = audible ? juce::jlimit (0.0f, 1.0f, std::isfinite (c.want.sendEcho) ? c.want.sendEcho : 0.0f) : 0.0f;
            const float ss = audible ? juce::jlimit (0.0f, 1.0f, std::isfinite (c.want.sendSpace) ? c.want.sendSpace : 0.0f) : 0.0f;
            for (int i = 0; i < n; ++i)
            {
                if (c.panLeft > 0)
                {
                    c.panL += c.panStepL;
                    c.panR += c.panStepR;
                    if (--c.panLeft == 0)
                    {
                        c.panL = c.panToL;
                        c.panR = c.panToR;
                    }
                }
                const float a = c.panL, b = c.panR;
                const float x = std::isfinite (m.l[(size_t) i]) ? m.l[(size_t) i] * a : 0.0f;
                const float y = std::isfinite (m.r[(size_t) i]) ? m.r[(size_t) i] * b : 0.0f;
                dl[done + i] += x;
                dr[done + i] += y;
                if (returnsRun)
                {
                    m.echoL[(size_t) i] += x * se;
                    m.echoR[(size_t) i] += y * se;
                    m.spaceL[(size_t) i] += x * ss;
                    m.spaceR[(size_t) i] += y * ss;
                }
            }
        }
        if (returnsRun)
        {
            // the returns on output 1: the echo's repeats (what it adds to what it was sent) and the space's wet
            std::copy (m.echoL.begin(), m.echoL.begin() + n, m.dryL.begin());
            std::copy (m.echoR.begin(), m.echoR.begin() + n, m.dryR.begin());
            m.echoReturn.process (m.echoL.data(), m.echoR.data(), n, transport);
            m.spaceReturn.process (m.spaceL.data(), m.spaceR.data(), n, transport);
            float wet = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float el = m.echoL[(size_t) i] - m.dryL[(size_t) i], er = m.echoR[(size_t) i] - m.dryR[(size_t) i];
                const float a = (std::isfinite (el) ? el : 0.0f) + (std::isfinite (m.spaceL[(size_t) i]) ? m.spaceL[(size_t) i] : 0.0f);
                const float b = (std::isfinite (er) ? er : 0.0f) + (std::isfinite (m.spaceR[(size_t) i]) ? m.spaceR[(size_t) i] : 0.0f);
                mainL[done + i] += a;
                mainR[done + i] += b;
                wet = std::max (wet, std::max (std::abs (a), std::abs (b)));
            }
            if (! anySend)
                m.returnsQuiet = wet < 1.0e-6f ? m.returnsQuiet + n : 0;
        }
        done += n;
    }
    for (auto& cp : m.cells)
    {
        auto& c = *cp;
        c.numEvents = 0;
    }
}

uint32_t DrumKit::hits (int cell) const
{
    return cell >= 0 && cell < numCells ? impl->cells[(size_t) cell]->hits.load (std::memory_order_acquire) : 0;
}

bool DrumKit::sounding() const
{
    // (0.7.0 sweep) something still to hear with no cell loaded: a fading voice, an insert's or a return's tail
    auto& m = *impl;
    return m.returnsQuiet < Impl::returnsRest (m.rate) || cellsSounding();
}

bool DrumKit::cellsSounding() const
{
    auto& m = *impl;
    for (auto& c : m.cells)
        if (c->ready.load (std::memory_order_acquire) && (c->numEvents > 0 || c->engine.voicesInUse() > 0 || (c->quiet < (int64_t) (0.1 * m.rate) && ! c->inserts.idle())))
            return true;
    return false;
}

bool DrumKit::loaded (int cell) const { return cell >= 0 && cell < numCells && impl->cells[(size_t) cell]->loaded.load(); }
} // namespace flipperplug
