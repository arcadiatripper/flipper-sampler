// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Stretch.h"

#include "SignalsmithStretcher.h"

#if FLIPPER_WITH_RUBBERBAND
 #include "rubberband/RubberBandStretcher.h"
#endif

namespace flipper::stretch
{
int64_t outputLength (int64_t n, double speed)
{
    // python-stretch: std::round (inputLength / (float) timeFactor) in float
    return (int64_t) std::round ((float) n / (float) speed);
}

Audio signalsmith (const Audio& in, double speed, double semitones, const std::atomic<bool>* cancel)
{
    Audio x = in;
    sanitize (x);
    const int channels = std::max (1, x.channels());
    if (x.channels() == 0)
        x.resize (1, 0);
    const auto n = (size_t) x.frames();
    SignalsmithStretcher st (0);  // fixed seed: renders repeat exactly
    st.presetDefault (channels, (float) x.sampleRate);
    st.setTransposeSemitones ((float) semitones);
    const float timeFactor = (float) speed;
    const auto inLatency = (size_t) st.inputLatency();
    const auto tail = (size_t) st.outputLatency();
    const auto outLength = (size_t) outputLength ((int64_t) n, speed);

    std::vector<std::vector<float>> input ((size_t) channels, std::vector<float> (n + inLatency, 0.0f));
    std::vector<std::vector<float>> output ((size_t) channels, std::vector<float> (outLength + tail, 0.0f));
    for (int c = 0; c < channels; ++c)
        std::copy (x.data[(size_t) c].begin(), x.data[(size_t) c].end(), input[(size_t) c].begin());

    std::vector<float*> inPtr ((size_t) channels), outPtr ((size_t) channels);
    auto at = [] (std::vector<std::vector<float>>& buffers, std::vector<float*>& ptr, size_t offset) {
        for (size_t c = 0; c < buffers.size(); ++c)
            ptr[c] = buffers[c].data() + offset;
        return ptr.data();
    };
    // (0.7.1) given up like Rubber Band's when its sound is no longer wanted (a new sample, another engine): the long
    // render stopped mid-way, its partial output dropped (the same call as before: the sound unchanged)
    st.setAbortFlag (cancel);
    st.seek (at (input, inPtr, 0), (int) inLatency, timeFactor);
    st.process (at (input, inPtr, inLatency), (int) n, at (output, outPtr, 0), (int) outLength);
    if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
        return {};
    st.flush (at (output, outPtr, outLength), (int) tail);

    Audio result (channels, (int64_t) outLength, x.sampleRate);
    for (int c = 0; c < channels; ++c)
        std::copy (output[(size_t) c].begin() + (long) tail, output[(size_t) c].end(), result.data[(size_t) c].begin());
    return result;
}

bool haveRubberBand()
{
#if FLIPPER_WITH_RUBBERBAND
    return true;
#else
    return false;
#endif
}

Audio rubberband (const Audio& in, double speed, double semitones, const std::atomic<bool>* cancel)
{
#if FLIPPER_WITH_RUBBERBAND
    using RB = RubberBand::RubberBandStretcher;
    Audio x = in;
    sanitize (x);
    const int channels = std::max (1, x.channels());
    if (x.channels() == 0)
        x.resize (1, 0);
    const int64_t n = x.frames();
    const auto opts = RB::OptionProcessOffline | RB::OptionChannelsTogether | RB::OptionThreadingNever | RB::OptionEngineFiner;
    RB st ((size_t) x.sampleRate, (size_t) channels, opts, 1.0 / speed, std::pow (2.0, semitones / 12.0));
    constexpr int64_t block = 4096;
    st.setExpectedInputDuration ((size_t) n);
    st.setMaxProcessSize ((size_t) block);
    std::vector<const float*> ptr ((size_t) channels);
    auto at = [&] (int64_t i) {
        for (int c = 0; c < channels; ++c)
            ptr[(size_t) c] = x.data[(size_t) c].data() + i;
        return ptr.data();
    };
    auto cancelled = [cancel] { return cancel != nullptr && cancel->load (std::memory_order_relaxed); };
    for (int64_t i = 0; i < n; i += block)
    {
        if (cancelled())
            return {};
        st.study (at (i), (size_t) std::min (block, n - i), i + block >= n);
    }
    if (n == 0)
        st.study (at (0), 0, true);

    std::vector<std::vector<float>> out ((size_t) channels);
    const auto expectOut = (size_t) std::max<int64_t> (0, outputLength (n, speed)) + 4096;
    for (int c = 0; c < channels; ++c)
        out[(size_t) c].reserve (expectOut);
    std::vector<std::vector<float>> chunk ((size_t) channels);
    std::vector<float*> outPtr ((size_t) channels);
    auto drain = [&] {
        for (;;)
        {
            const int k = st.available();
            if (k <= 0)
                return;
            for (int c = 0; c < channels; ++c)
            {
                chunk[(size_t) c].resize ((size_t) k);
                outPtr[(size_t) c] = chunk[(size_t) c].data();
            }
            const auto got = st.retrieve (outPtr.data(), (size_t) k);
            for (int c = 0; c < channels; ++c)
                out[(size_t) c].insert (out[(size_t) c].end(), chunk[(size_t) c].begin(), chunk[(size_t) c].begin() + (long) got);
        }
    };
    for (int64_t i = 0; i < n; i += block)
    {
        if (cancelled())
            return {};
        st.process (at (i), (size_t) std::min (block, n - i), i + block >= n);
        drain();
    }
    if (n == 0)
        st.process (at (0), 0, true);
    drain();

    Audio result (channels, 0, x.sampleRate);
    for (int c = 0; c < channels; ++c)
        result.data[(size_t) c] = std::move (out[(size_t) c]);
    return result;
#else
    (void) in, (void) speed, (void) semitones, (void) cancel;
    return {};
#endif
}

Audio render (const Audio& x, double speed, double semitones, Backend backend, const std::atomic<bool>* cancel)
{
    if (backend == Backend::rubberband && haveRubberBand())
        return rubberband (x, speed, semitones, cancel);
    return signalsmith (x, speed, semitones, cancel);
}
} // namespace flipper::stretch
