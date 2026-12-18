// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Signalsmith Stretch behind a small wall. Its source file is compiled with the same fast floating-point
// options as the python-stretch wheel the listening rounds used, so the plugin's stretch matches those
// renders to float precision (checked by flipper_engine_tests). Inputs must be finite (callers sanitize).
#pragma once

#include <atomic>
#include <memory>

namespace flipper
{
class SignalsmithStretcher
{
public:
    explicit SignalsmithStretcher (long seed = 0);
    ~SignalsmithStretcher();
    void presetDefault (int channels, float sampleRate);  // allocates
    int blockSamples() const;
    int intervalSamples() const;
    int inputLatency() const;
    int outputLatency() const;
    void reset();
    void setAbortFlag (const std::atomic<bool>*);  // (0.7.1) an offline render's process returns early once it reads true
    void reseed (long seed);  // (0.7.0 sweep) the random phases start over from seed (no allocation)
    void setTransposeSemitones (float semitones);
    void seek (float* const* inputs, int inputSamples, double playbackRate);
    void process (float* const* inputs, int inputSamples, float* const* outputs, int outputSamples);
    void flush (float* const* outputs, int outputSamples);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace flipper
