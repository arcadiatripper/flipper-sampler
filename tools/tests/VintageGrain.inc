// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
// Shares the plugin harness in selftest.cpp. Run with 'vintagegrain'.
static void selectGrainEngine (FlipperProcessor& p, int model)
{
    setParam (p, "sample_engine", (float) std::min (3, model));
    setParam (p, "engine_e16", model == 4 ? 1.0f : 0.0f);
}

static bool prepareGrainCopy (FlipperProcessor& p)
{
    for (int i = 0; i < 2000; ++i)
    {
        render (p, {}, 128, 128);
        if (p.engineForTests().machineCopyReady()) return true;
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
    return false;
}

static void testVintageGrain()
{
    section ("vintagegrain: recorded slices, clock, handover and recall");
    // Check every tap at both edges independently of any filter ringing in
    // the recording itself. Only the frames outside the slice differ.
    const auto isolated = [] <flipper::machine::Kind K> () {
        using namespace flipper;
        machine::Copy cp;
        cp.kind = K;
        cp.scale = 0.61;
        const auto capture = [&] (bool reverse, bool guard) {
            if constexpr (K == machine::Kind::grey || K == machine::Kind::black)
            {
                cp.kept.rec.rate = 40000.0;
                for (auto& ch : cp.kept.rec.adc) ch.assign (32, 0);
                if (guard) for (auto& ch : cp.kept.rec.adc) ch[5] = ch[12] = 1 << 25;
            }
            else
            {
                cp.kept.audio = Audio (2, 32, 32000);
                if (guard) for (auto& ch : cp.kept.audio.data) ch[5] = ch[12] = 0.75f;
            }
            const auto range = grain::Slice::mapped (cp, 10, 10, reverse);
            auto reader = grain::reader<K> (cp, range, 0.0);
            double l = 0, r = 0;
            for (double at : { 0.0, 0.5, 4.75, 5.0 }) reader (at, 1.0, l, r);
            return std::pair { l, r };
        };
        for (bool reverse : { false, true })
        {
            const auto a = capture (reverse, false);
            const auto b = capture (reverse, true);
            if (a != b || ! std::isfinite (a.first) || ! std::isfinite (a.second)) return false;
        }
        return true;
    };
    using K = flipper::machine::Kind;
    check (isolated.operator()<K::grey>() && isolated.operator()<K::black>() &&
           isolated.operator()<K::purple>() && isolated.operator()<K::cyan>(), "recorded slice taps stay inside both markers in either direction");

    for (int sr : { 44100, 48000, 96000 })
    {
        auto source = makeLoop (48000);
        const std::vector<Note> notes { { 0, 31, sr / 2 } };
        Out clean;
        for (int k = 0; k <= 4; ++k)
        {
            const auto label = juce::String (sr) + " model " + juce::String (k);
            auto p = makeProcessor (sr, 512, false);
            p->loadAudio (source, "grain.wav");
            chopEqual (*p, 8);
            setParam (*p, "sample_mode", 2);
            setParam (*p, "sample_play", 0);
            setParam (*p, "grain_depth", 0.32f);
            setParam (*p, "grain_rate", 1.2f);
            selectGrainEngine (*p, k);
            p->engineForTests().setHiss (false);
            check (prepareGrainCopy (*p), "copy ready " + label);
            juce::MemoryBlock state;
            p->getStateInformation (state);
            allocCount = 0;
            const auto held = render (*p, notes, sr, 128, 1, true);
            check (allocCount == 0 && allFinite (held) && peakOf (held, sr / 3, sr / 2) > 1e-4
                   && peakOf (held, sr * 4 / 5) < 1e-5, "hold, release and zero allocations " + label);
            if (k == 0) clean = held;
            else check (maxDiff (clean, held) > 0.001, "colour without hiss " + label);
            auto q = makeProcessor (sr, 512, true);
            q->setStateInformation (state.getData(), (int) state.getSize());
            q->engineForTests().setHiss (false);
            const auto offline = render (*q, notes, sr, 77);
            check (maxDiff (held, offline) < 1e-5, "offline recall 77 vs real-time 128 " + label,
                   juce::String (maxDiff (held, offline), 8));

            if (k != 0)
            {
                if (k == 2) setParam (*p, "black_filter", 3);
                if (k == 4) setParam (*p, "e16_filter", 3);
                setParam (*p, "engine_drive", 9);
                allocCount = 0;
                const auto coloured = render (*p, notes, sr, 64, 1, true);
                check (allocCount == 0 && allFinite (coloured) && peakOf (coloured) > 1e-4 && maxDiff (held, coloured) > 1e-5,
                       "drive and machine output on a held slice " + label);
            }
            // The clock must stay in source frames, even at a low recording rate.
            setParam (*p, "sample_play", 1);
            setSlice (*p, 0, [] (auto& slice) { slice.reverse = true; });
            const auto trigger = render (*p, { { 0, 0, 16 } }, sr, 64);
            check (allFinite (trigger) && peakOf (trigger, 512, sr / 5) > 1e-4 && peakOf (trigger, sr * 3 / 4) < 1e-5,
                   "reverse trigger stops " + label);
        }

        auto live = makeProcessor (sr, 512, true);
        live->loadAudio (source, "switch.wav");
        setParam (*live, "sample_mode", 2);
        setParam (*live, "sample_play", 0);
        live->engineForTests().setHiss (false);
        const auto changes = render (*live, { { 0, 0, sr } }, sr * 2, 128, 1, false, [&] (int64_t at) {
            if (at % 4096 == 0 && at < 4096 * 6) selectGrainEngine (*live, (int) (at / 4096) % 5);
        });
        check (allFinite (changes) && peakOf (changes, sr * 3 / 4, sr) > 1e-4 && peakOf (changes, sr * 3 / 2) < 1e-5,
               "change every engine on a held note and release " + juce::String (sr));
    }
}
