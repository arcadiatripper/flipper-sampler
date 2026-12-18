// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "StallWatch.h"

namespace flipperplug
{
namespace
{
double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }
} // namespace

StallWatch::StallWatch (EventLog& l) : juce::Thread ("flipper stall watch"), log (l)
{
    lastBeat = nowMs();
    startThread (juce::Thread::Priority::low);
}

StallWatch::~StallWatch() { stopThread (500); }

void StallWatch::setPaused (bool pause)
{
    lastBeat = pause ? 0.0 : nowMs();
    seen = nullptr;
    notify();
}

void StallWatch::beat()
{
    if (lastBeat.load() == 0.0)
        return;
    const double now = nowMs(), before = lastBeat.exchange (now);
    const double gap = now - before;
    // (a scope that ended inside this gap wrote it already, with its own time)
    if (gap > limitMs && writtenUntil.load() < now - limitMs && current.load() == nullptr)  // (a scope running writes it when it ends)
    {
        const char* where = seen.load();
        write (gap, where != nullptr ? where : "the message thread (the host's or the system's)");
    }
    seen = nullptr;
}

void StallWatch::write (double ms, const char* where)
{
    char text[EventLog::textSize] {};
    juce::String s = "UI stall " + juce::String (juce::roundToInt (ms)) + " ms in " + where;
    s.copyToUTF8 (text, sizeof (text));
    log.add (EventLog::Kind::note, ms, 0.0, text);
    ++stalls;
    if (onStall)
        onStall (ms, juce::String (where));
}

void StallWatch::run()
{
    while (! threadShouldExit())
    {
        if (lastBeat.load() == 0.0)
        {
            wait (-1);
            continue;
        }
        wait (10);
        const auto beatTime = lastBeat.load();
        // a beat older than the limit: a stall in progress; what runs now is where it is (the first seen kept)
        if (beatTime != 0.0 && nowMs() - beatTime > limitMs && seen.load() == nullptr)
            if (const char* c = current.load(); c != nullptr)
                seen = c;
    }
}

StallWatch::Scope::Scope (StallWatch* w, const char* label) : watch (w), where (label), outer (nullptr), started (0.0)
{
    if (watch == nullptr)
        return;
    outer = watch->current.exchange (where);
    started = nowMs();
}

StallWatch::Scope::~Scope()
{
    if (watch == nullptr)
        return;
    watch->current = outer;
    const double now = nowMs(), took = now - started;
    if (took > limitMs && outer == nullptr)  // (the outermost writes: one line a stall)
    {
        watch->write (took, where);
        watch->writtenUntil = now;
    }
}
} // namespace flipperplug
