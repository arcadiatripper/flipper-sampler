// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (0.7.1, 레네: "the LP froze for about a second when clicked") The message thread's stalls, in the event log (the bug
// report's facts): every hold-up over 50 ms is written "UI stall 840 ms in platter click". The editor's tick beats it
// (30 a second); the places that may take long say where they are (a Scope: its label while it runs, and its own
// time when it ends). A watch thread looks every 10 ms: a beat older than the limit is a stall in progress, and the
// label it sees then is where the stall is. Nothing waits on anything: atomics only, the log is wait-free.
#pragma once

#include <atomic>
#include <functional>
#include <juce_core/juce_core.h>
#include "EventLog.h"

namespace flipperplug
{
class StallWatch final : private juce::Thread
{
public:
    static constexpr double limitMs = 50.0;

    explicit StallWatch (EventLog&);
    ~StallWatch() override;

    // message thread: the editor's tick (a gap since the last over the limit is written)
    void setPaused (bool);  // hidden editors have no beats or stalls to look for
    void beat();

    // message thread: a place that may take long. Its label while it runs (the watch thread reads it), and its own
    // time written when it ends over the limit
    class Scope
    {
    public:
        Scope (StallWatch*, const char* where);
        ~Scope();

    private:
        StallWatch* watch;
        const char* where;
        const char* outer;
        double started;
    };

    // tests: each stall written, as it is written (ms, where)
    std::function<void (double, const juce::String&)> onStall;
    int stallsForTests() const { return stalls.load(); }

private:
    void run() override;
    void write (double ms, const char* where);

    EventLog& log;
    std::atomic<double> lastBeat { 0.0 };
    std::atomic<const char*> current { nullptr };  // the innermost scope running now (message thread's)
    std::atomic<const char*> seen { nullptr };     // what the watch thread saw running during the stall now
    std::atomic<double> writtenUntil { 0.0 };      // a scope wrote the stall up to here (the beat does not again)
    std::atomic<int> stalls { 0 };
};
} // namespace flipperplug
