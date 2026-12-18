// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "SignalsmithStretcher.h"

#include "signalsmith-stretch.h"

namespace flipper
{
namespace
{
// (0.7.0 sweep) the stretcher's random phases (time factors over 2) from an engine the wrapper owns and can reseed:
// its own is private, so a live voice's phases ran on from note to note and the same offline note rendered twice
// differed. The stretcher takes it as its RandomEngine and reads it through a pointer handed over at construction;
// the same std::default_random_engine and the same seed as before, so the sequence is unchanged until reseed
thread_local std::default_random_engine* handOver = nullptr;
struct SharedRng
{
    using result_type = std::default_random_engine::result_type;
    static constexpr result_type min() { return std::default_random_engine::min(); }
    static constexpr result_type max() { return std::default_random_engine::max(); }
    explicit SharedRng (long) : e (handOver) {}
    result_type operator()() { return (*e)(); }
    std::default_random_engine* e;
};
} // namespace

struct SignalsmithStretcher::Impl
{
    explicit Impl (long seed) : rng ((std::default_random_engine::result_type) seed), handed ((handOver = &rng, true)), st (seed) {}
    std::default_random_engine rng;
    bool handed;
    signalsmith::stretch::SignalsmithStretch<float, SharedRng> st;
};

namespace
{
struct Offset  // channel pointers, as the stretcher indexes them
{
    float* const* p;
    float* operator[] (int c) const { return p[c]; }
};
} // namespace

SignalsmithStretcher::SignalsmithStretcher (long seed) : impl (std::make_unique<Impl> (seed)) {}
SignalsmithStretcher::~SignalsmithStretcher() = default;
void SignalsmithStretcher::presetDefault (int channels, float sampleRate) { impl->st.presetDefault (channels, sampleRate); }
int SignalsmithStretcher::blockSamples() const { return impl->st.blockSamples(); }
int SignalsmithStretcher::intervalSamples() const { return impl->st.intervalSamples(); }
int SignalsmithStretcher::inputLatency() const { return impl->st.inputLatency(); }
int SignalsmithStretcher::outputLatency() const { return impl->st.outputLatency(); }
void SignalsmithStretcher::reset() { impl->st.reset(); }
void SignalsmithStretcher::setAbortFlag (const std::atomic<bool>* f) { impl->st.setAbortFlag (f); }
void SignalsmithStretcher::reseed (long seed) { impl->rng.seed ((std::default_random_engine::result_type) seed); }
void SignalsmithStretcher::setTransposeSemitones (float s) { impl->st.setTransposeSemitones (s); }
void SignalsmithStretcher::seek (float* const* in, int n, double rate) { impl->st.seek (Offset { in }, n, rate); }
void SignalsmithStretcher::process (float* const* in, int nIn, float* const* out, int nOut)
{
    impl->st.process (Offset { in }, nIn, Offset { out }, nOut);
}
void SignalsmithStretcher::flush (float* const* out, int n) { impl->st.flush (Offset { out }, n); }
} // namespace flipper
