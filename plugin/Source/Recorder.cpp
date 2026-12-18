// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Recorder.h"

#include <thread>

#include <algorithm>
#include <cmath>

namespace flipperplug
{
bool Recorder::arm (const Setup& s, double sampleRate)
{
    if (state() != State::idle || ! (sampleRate > 0.0) || ! std::isfinite (sampleRate))
        return false;
    // a feed still running on the take before (it read its state before the stop) finishes first: it is a block's
    // work at most, and a feed starting from here on reads "idle" and touches nothing
    while (inFeed.load())
        std::this_thread::yield();
    want = s;
    want.bars = std::clamp (s.bars, 0, 64);
    rate = sampleRate;
    const auto room = (size_t) std::llround (maxSeconds * sampleRate);
    l.assign (room, 0.0f);
    r.assign (room, 0.0f);
    written = 0;
    target = 0;
    stopAsked = false;
    peak = 0.0f;
    full = false;
    hostSeen = false;
    st = (int) State::armed;
    return true;
}

void Recorder::stop()
{
    int armed = (int) State::armed;
    if (st.compare_exchange_strong (armed, (int) State::idle))
        return;
    if (state() == State::recording)
        stopAsked = true;
}

void Recorder::cancel()
{
    stop();
    // a take ended or never started: gone; one still recording ends at the next block and is dropped by take's caller
    int finished = (int) State::finished;
    if (st.compare_exchange_strong (finished, (int) State::idle))
    {
        l.clear();
        r.clear();
        l.shrink_to_fit();
        r.shrink_to_fit();
    }
}

double Recorder::seconds() const { return rate > 0.0 ? (double) written.load() / rate : 0.0; }

bool Recorder::take (juce::AudioBuffer<float>& out, double& outRate)
{
    if (state() != State::finished)
        return false;
    const auto n = (int) std::min<int64_t> (written.load(), (int64_t) l.size());
    out.setSize (2, std::max (0, n));
    if (n > 0)
    {
        out.copyFrom (0, 0, l.data(), n);
        out.copyFrom (1, 0, r.data(), n);
    }
    outRate = rate;
    l.clear();
    r.clear();
    l.shrink_to_fit();
    r.shrink_to_fit();
    st = (int) State::idle;
    return n > 0;
}

void Recorder::feed (Source source, const float* left, const float* right, int n, const Transport& t)
{
    inFeed.store (true);  // (before the state is read: arm waits for this)
    struct Leave
    {
        std::atomic<bool>& f;
        ~Leave() { f.store (false); }
    } leave { inFeed };
    const auto now = state();
    if ((now != State::armed && now != State::recording) || source != want.source || n <= 0 || left == nullptr || right == nullptr)
        return;
    float p = 0.0f;
    for (int i = 0; i < n; ++i)
        p = std::max (p, std::max (std::abs (left[i]), std::abs (right[i])));
    if (std::isfinite (p))
    {
        float cur = peak.load (std::memory_order_relaxed);
        while (p > cur && ! peak.compare_exchange_weak (cur, p, std::memory_order_relaxed))
        {
        }
    }
    int from = 0;
    hostSeen = t.playing;
    if (now == State::armed)
    {
        // where it starts in this block: at once, or on the next bar while the DAW plays
        if (want.nextBar)
        {
            if (! t.playing || ! (t.bpm > 0.0) || ! std::isfinite (t.ppq))
                return;
            const double bar = t.barBeats > 0.0 ? t.barBeats : 4.0;
            const double next = std::ceil (t.ppq / bar - 1.0e-9) * bar;
            const double frames = (next - t.ppq) * 60.0 / t.bpm * rate;
            if (frames >= (double) n)
                return;
            // (0.7.0 outside review) the bar's nearest sample past this block's last: the next block's (it started
            // one sample early here)
            const auto nearest = std::llround (frames);
            if (nearest >= (long long) n)
                return;
            from = (int) std::max (0LL, nearest);
        }
        // (0.7.0 sweep) armed to recording only while still armed: a stop or cancel since the load above made it idle
        // (it was stored over it, and that take recorded on); the take's room and length read only once it is ours
        int armed = (int) State::armed;
        if (! st.compare_exchange_strong (armed, (int) State::recording))
            return;
        const auto room = (int64_t) l.size();
        int64_t len = room;
        if (want.bars > 0)
        {
            const double bpm = t.bpm > 0.0 ? t.bpm : 120.0;
            len = std::min (room, (int64_t) std::llround ((double) want.bars * (t.barBeats > 0.0 ? t.barBeats : 4.0) * 60.0 / bpm * rate));
        }
        target = std::max<int64_t> (1, len);
        written = 0;
    }
    if (stopAsked.exchange (false))
    {
        st = (int) State::finished;
        return;
    }
    const int64_t w = written.load (std::memory_order_relaxed);
    const int64_t take = std::min<int64_t> (n - from, target - w);
    for (int64_t i = 0; i < take; ++i)
    {
        const float a = left[from + i], b = right[from + i];
        l[(size_t) (w + i)] = std::isfinite (a) ? a : 0.0f;
        r[(size_t) (w + i)] = std::isfinite (b) ? b : 0.0f;
    }
    written.store (w + take, std::memory_order_release);
    if (w + take >= target)
    {
        full = target >= (int64_t) l.size();  // (its room, not its bars: the 2 minutes)
        st = (int) State::finished;
    }
}
} // namespace flipperplug
