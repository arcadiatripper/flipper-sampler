// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The drum kit (the drum branch, 2026-10-18): the third mode beside sampler and fx. Sixteen cells, each holding one
// one-shot, played by the drum zone (cell n: zone + n, C6 by default, only while a cell holds a sample; any screen), by channel 10, by the screen's cells, and
// never by a sequencer of ours (the DAW sequences). Each cell plays its sample through a flipper::Engine of its own, so
// every engine (clean, grey, black, purple) and every engine rule holds per cell, and a bounce is the live take.
//   per cell   volume, pan, pitch (semitones), engine, attack, release (parameters a host automates: cell<n>_*), a
//              choke group (none, 1 - 4: a hit lets go of the other cells of its group) and an output (1 - 16)
//   outputs    output 1 is the main stereo output and goes through the effect rack as the sampler does; outputs 2 - 16
//              are stereo buses of their own (Logic's multi-output instrument) with no rack (their fx are the DAW
//              track's). A cell sent to an output the host has not enabled plays on output 1
// Threads: load and prepare on the message thread (they allocate); setCell, the notes and render on the audio thread,
// which never allocates, locks or does I/O there.
#pragma once

#include "SampleData.h"
#include <flipper/Engine.h>
#include <flipper/Published.h>
#include <flipper/Rack.h>
#include <array>
#include <atomic>
#include <memory>

namespace flipperplug
{
class DrumKit
{
public:
    static constexpr int numCells = 16, numOutputs = 16, numChokes = 4;
    static constexpr int firstNote = 60;    // the note a cell's engine is told (its root: C3, unpitched); not a MIDI key
    static constexpr int channelNote = 36;  // C1: cell 1 on the drum channel (10 by default)
    static constexpr int maxEvents = 64;  // a cell's notes in one block
    static constexpr int numInserts = 5;  // (0.6.4) filter, punch, distort, crush, tape: the rack's first five slots

    struct Cell
    {
        float volumeDb = 0.0f;  // -60 .. +12
        float pan = 0.0f;       // -1 .. 1
        float pitch = 0.0f;     // semitones, -24 .. 24
        int engine = 0;         // 0 clean, 1 grey, 2 black, 3 purple (the sampler's engine parameter's order)
        float attackMs = 0.0f, releaseMs = 0.0f;
        int choke = 0;          // 0 none, 1 .. numChokes
        int output = 0;         // 0 .. numOutputs - 1 (output 1 .. 16)
        bool reverse = false;   // (Flipper 2.0) reverse one-shot playback
        // (0.6.4, 레네) what of the sample plays: frames of the sample file, [start, end) (end -1: to its end). The
        // sample stays whole; the fades apply at these edges
        int64_t start = 0, end = -1;
        float normDb = 0.0f;  // (0.6.4) normalize's gain, apart from the volume (dB, -24 .. 24)
        // (0.6.4, 레네) the cell's inserts, the rack's first five slots' big knobs (0 .. 1: off at 0): filter, punch,
        // distort, crush, tape; and its sends (0 .. 1, after the inserts and the pan) to the kit's one echo and one space
        std::array<float, numInserts> fx {};
        float sendEcho = 0.0f, sendSpace = 0.0f;
        bool operator== (const Cell&) const = default;
    };

    DrumKit();
    ~DrumKit();

    // message thread
    void prepare (double sampleRate, int maxBlock, bool effectsAnew = false);  // (effectsAnew: the returns and inserts too)
    void setNonRealtime (bool);
    int bakesDoneForTests() const;  // (every cell's engine's bakes so far)
    // nullptr: empty. made: its source at the kit's rate already (a loader thread made it: 3.6 s for 10 minutes at
    // 44.1 in a 48 kHz host, not on the message thread); one at another rate is made again here
    void load (int cell, std::shared_ptr<const SampleData>, std::shared_ptr<const flipper::Source> made = nullptr);
    std::shared_ptr<const SampleData> sample (int cell) const;
    std::shared_ptr<const flipper::Source> source (int cell) const;  // (0.7.1) what its engine plays (the sample at the kit's rate)
    bool waitUntilReady (double seconds);  // every cell's machine copy made (tests, bounces)

    // (0.6.4) the inserts' and the returns' own settings (the slots' types and knobs; their big knobs come with the
    // cells: Cell::fx). A cell's: the first five slots of `s`; the returns': echo and space of `s`. Message thread
    void setCellFx (int cell, const flipper::fx::Settings&);
    void setReturns (const flipper::fx::Settings&);
    void setEchoToneFirst (bool b) { echoToneFirst = b; }  // (0.7.1) the project's: its echo return's tone
    bool insertsRunning (int cell) const;  // (tests) its rack computes now

    // audio thread
    void setCell (int cell, const Cell&);
    void noteOn (int cell, int offset, float velocity);
    void noteOff (int cell, int offset);
    void allOff (int offset = 0);
    void silenceReturns();  // Panic (!): silence shared echo/space return tails immediately (audio thread, 0 allocs)
    void discardEvents();  // (0.7.0) a block the kit is not rendered in: what was queued goes, never later
    // the block: each cell into output 1 (added into mainL, mainR) or its own (added into outL[k], outR[k] for output
    // k + 1; nullptr: not enabled, output 1 instead). frames any number
    void render (int frames, float* mainL, float* mainR, float* const* outL, float* const* outR, double hostBpm);

    // any thread
    uint32_t hits (int cell) const;  // note-ons so far (the screen's flash)
    bool loaded (int cell) const;
    bool cellsSounding() const;  // voices and inserts only, before the shared returns
    bool sounding() const;  // (audio thread) voices, tails or queued events with no cell loaded

    // (Flipper 2.0) RT-safe per-pad Mute / Solo masks (bit c = cell c)
    void setMuted (int cell, bool on)
    {
        if (cell < 0 || cell >= numCells)
            return;
        const uint16_t bit = (uint16_t) (1u << cell);
        if (on)
            muteMask.fetch_or (bit, std::memory_order_relaxed);
        else
            muteMask.fetch_and ((uint16_t) ~bit, std::memory_order_relaxed);
    }
    void setSolo (int cell, bool on)
    {
        if (cell < 0 || cell >= numCells)
            return;
        const uint16_t bit = (uint16_t) (1u << cell);
        if (on)
            soloMask.fetch_or (bit, std::memory_order_relaxed);
        else
            soloMask.fetch_and ((uint16_t) ~bit, std::memory_order_relaxed);
    }
    bool isMuted (int cell) const { return cell >= 0 && cell < numCells && (muteMask.load (std::memory_order_relaxed) & (1u << cell)) != 0; }
    bool isSolo (int cell) const { return cell >= 0 && cell < numCells && (soloMask.load (std::memory_order_relaxed) & (1u << cell)) != 0; }
    bool isAudible (int cell) const
    {
        if (cell < 0 || cell >= numCells)
            return false;
        const uint16_t s = soloMask.load (std::memory_order_relaxed);
        if (s != 0)
            return (s & (1u << cell)) != 0;
        return (muteMask.load (std::memory_order_relaxed) & (1u << cell)) == 0;
    }
    uint16_t muteBits() const { return muteMask.load (std::memory_order_relaxed); }
    uint16_t soloBits() const { return soloMask.load (std::memory_order_relaxed); }

    std::atomic<bool> echoToneFirst { true };
    std::atomic<uint16_t> muteMask { 0 };
    std::atomic<uint16_t> soloMask { 0 };
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace flipperplug
