// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (0.7.1, 레네: the bug report) What happened lately, for a report: a fixed ring of the last events (a load that
// failed, the device's rate and block, the safety net silencing a block). Any thread adds to it without a lock or an
// allocation, the audio thread too; the message thread reads it whole. Nothing personal goes in: English keys and
// numbers, never a file's name or a path.
#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>

namespace flipperplug
{
class EventLog
{
public:
    enum class Kind : uint8_t
    {
        started,     // a flipper was made (a: how many are open in this process)
        prepared,    // the device: a = sample rate, b = block size
        loadFailed,  // a sample did not load (text: the reason's English key)
        kitFailed,   // a kit did not open (text: the reason)
        takeFailed,  // a take could not be kept (text: the reason)
        safetyNet,   // a block held a NaN or an infinity: silenced (a: how often so far)
        note         // anything else (text)
    };
    static constexpr int capacity = 64, textSize = 60;

    EventLog();
    // any thread, no allocation; text is copied (cut at textSize - 1 bytes); nullptr: none
    void add (Kind, double a = 0.0, double b = 0.0, const char* text = nullptr) noexcept;
    // message thread: the last `most` events, oldest first, one line each ("+12.3 s  prepared: 48000 Hz, 512 frames")
    juce::StringArray lines (int most = 50) const;
    uint32_t count() const noexcept { return next.load (std::memory_order_acquire); }

private:
    struct Slot
    {
        std::atomic<uint32_t> seq { 0 };  // 2i + 1 while event i is written, 2i + 2 once it is
        std::atomic<double> ms { 0.0 }, a { 0.0 }, b { 0.0 };
        std::atomic<uint8_t> kind { 0 };
        std::array<std::atomic<char>, textSize> text {};
    };
    std::array<Slot, capacity> slots;
    std::atomic<uint32_t> next { 0 };
    const double startMs;
};
} // namespace flipperplug
