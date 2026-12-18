// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Key detection in the background (0.5.0): flipper/KeyDetect.h on a thread of its own, never on the audio thread nor
// the message thread. A request names a sample and its work range and when to start (a new sample at once, a range
// being moved 300 ms after its last move); a newer request replaces one waiting and stops one running (the analysis
// asks between frames). The answer is mirrored under a lock the audio thread never takes: the editor copies it on its
// tick (state()), and the serial tells it when there is something new.
#pragma once

#include <flipper/KeyDetect.h>
#include "SampleData.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace flipperplug
{
class KeyAnalyser
{
public:
    enum class Status { none, waiting, analysing, done };  // none: no sample
    struct State
    {
        Status status = Status::none;
        flipper::keydetect::Result result;          // the last answer (kept while the next one is worked out)
        std::weak_ptr<const SampleData> sample;     // the sample and range the answer is for (not kept alive by it)
        int64_t start = 0, end = 0;
        uint32_t serial = 0;                        // goes up with every change
        std::chrono::steady_clock::time_point due;  // waiting: when the next analysis starts
    };

    KeyAnalyser();
    ~KeyAnalyser();

    // the key of [start, end) of this sample, delayMs from now (none: nothing to find)
    void request (std::shared_ptr<const SampleData>, int64_t start, int64_t end, int delayMs);
    State state() const;
    uint32_t serial() const { return serialNow.load(); }
    // tests: wait until nothing waits or runs (false: still busy after ms); how many analyses began, ended and were
    // stopped part way (a newer request came)
    bool waitUntilIdle (int ms) const;
    int analysesStarted() const { return started.load(); }
    int analysesFinished() const { return finished.load(); }
    int analysesStopped() const { return stopped.load(); }

private:
    struct Job
    {
        std::shared_ptr<const SampleData> sample;
        int64_t start = 0, end = 0;
        std::chrono::steady_clock::time_point due;
        uint64_t id = 0;
    };
    void run();
    void changed();  // with the lock held

    mutable std::mutex mutex;
    mutable std::condition_variable wake, idle;
    State st;
    std::optional<Job> pending;
    uint64_t latest = 0;               // the newest request's id
    bool running = false;
    std::atomic<uint64_t> wanted { 0 };  // a running analysis stops when this moves on from its id
    std::atomic<bool> quitting { false };
    std::atomic<uint32_t> serialNow { 0 };
    std::atomic<int> started { 0 }, finished { 0 }, stopped { 0 };
    std::thread worker;
};
} // namespace flipperplug
