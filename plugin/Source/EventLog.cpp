// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "EventLog.h"

namespace flipperplug
{
EventLog::EventLog() : startMs (juce::Time::getMillisecondCounterHiRes()) {}

void EventLog::add (Kind k, double a, double b, const char* text) noexcept
{
    const uint32_t i = next.fetch_add (1, std::memory_order_acq_rel);
    auto& s = slots[(size_t) (i % (uint32_t) capacity)];
    s.seq.store (2 * i + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    s.ms.store (juce::Time::getMillisecondCounterHiRes() - startMs, std::memory_order_relaxed);
    s.a.store (a, std::memory_order_relaxed);
    s.b.store (b, std::memory_order_relaxed);
    s.kind.store ((uint8_t) k, std::memory_order_relaxed);
    int n = 0;
    if (text != nullptr)
        for (; n < textSize - 1 && text[n] != 0; ++n)
            s.text[(size_t) n].store (text[n], std::memory_order_relaxed);
    s.text[(size_t) n].store (0, std::memory_order_relaxed);
    s.seq.store (2 * i + 2, std::memory_order_release);
}

juce::StringArray EventLog::lines (int most) const
{
    juce::StringArray out;
    const uint32_t n = count();
    const uint32_t from = n > (uint32_t) std::min (most, capacity) ? n - (uint32_t) std::min (most, capacity) : 0;
    for (uint32_t i = from; i < n; ++i)
    {
        const auto& s = slots[(size_t) (i % (uint32_t) capacity)];
        const uint32_t before = s.seq.load (std::memory_order_acquire);
        if (before != 2 * i + 2)
            continue;  // being written, or written over by a later one
        const double ms = s.ms.load (std::memory_order_relaxed), a = s.a.load (std::memory_order_relaxed), b = s.b.load (std::memory_order_relaxed);
        const auto kind = (Kind) s.kind.load (std::memory_order_relaxed);
        char text[textSize] {};
        for (int c = 0; c < textSize - 1; ++c)
            if ((text[c] = s.text[(size_t) c].load (std::memory_order_relaxed)) == 0)
                break;
        std::atomic_thread_fence (std::memory_order_acquire);
        if (s.seq.load (std::memory_order_relaxed) != before)
            continue;
        const juce::String words = juce::String::fromUTF8 (text);
        juce::String what;
        switch (kind)
        {
            case Kind::started: what = "flipper opened (" + juce::String ((int) a) + " in this process)"; break;
            case Kind::prepared: what = "prepared: " + juce::String ((int) a) + " Hz, " + juce::String ((int) b) + " frames"; break;
            case Kind::loadFailed: what = "a sample did not load: " + words; break;
            case Kind::kitFailed: what = "a kit did not open: " + words; break;
            case Kind::takeFailed: what = "a take was not kept: " + words; break;
            case Kind::safetyNet: what = "the safety net silenced a block (NaN or inf; " + juce::String ((int) a) + " so far)"; break;
            case Kind::note: what = words; break;
        }
        out.add ("+" + juce::String (ms / 1000.0, 1) + " s  " + what);
    }
    return out;
}
} // namespace flipperplug
