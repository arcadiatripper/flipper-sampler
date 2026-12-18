// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "../../plugin/Source/WavExport.h"

static void testWavIntegrity()
{
    section ("wavintegrity: complete takes and kits, even when names collide or writes stop short");
    const auto root = flipTestFolder ("flipper_wav_integrity");
    juce::File replacement;
    auto open = [] (const juce::File& f) {
        juce::WavAudioFormat wav;
        auto in = f.createInputStream();
        return std::unique_ptr<juce::AudioFormatReader> (in ? wav.createReaderFor (in.release(), true) : nullptr);
    };
    {
        juce::AudioBuffer<float> take (2, 4101);
        take.clear();
        take.setSample (0, 4100, -0.75f);
        const auto taken = root.getChildFile ("rec.wav");
        taken.replaceWithText ("previous");
        const auto one = flipperplug::files::saveTake (root, "rec", take, 44100);
        replacement = one;
        take.setSample (1, 4100, 1.75f);
        const auto two = flipperplug::files::saveTake (root, "rec", take, 44100);
        const auto a = open (one), b = open (two);
        juce::AudioBuffer<float> end (2, 1);
        check (taken.loadFileAsString() == "previous" && one != two && a && b && a->bitsPerSample == 24
               && a->sampleRate == 44100 && a->lengthInSamples == 4101 && a->read (&end, 0, 1, 4100, true, true)
               && std::abs (end.getSample (0, 0) + 0.75f) < 2.e-7f && b->usesFloatingPointData && b->bitsPerSample == 32
               && b->read (&end, 0, 1, 4100, true, true) && end.getSample (1, 0) == 1.75f,
               "wavintegrity: same-second takes keep earlier files, 24-bit PCM and hot float peaks");
    }
    const auto into = root.getChildFile (juce::String::fromUTF8 ("리듬 🎹"));
    const auto keep = into.getChildFile ("beat WAV kit/01 kick.wav");
    keep.getParentDirectory().createDirectory();
    keep.replaceWithText ("original kit");
    auto p = makeProcessor (48000, 512, false);
    p->loadCellAudio (0, drumHit (48000, 70, 0.14, 0.08, 38), "kick.wav");
    const auto before = p->cellSample (0);
    p->setCellReverse (0, true);
    p->loadCellAudio (0, {}, "broken.wav");
    check (before && p->cellSample (0) == before && p->isCellReverse (0),
           "wavintegrity: unusable input leaves the previous sample and its reverse setting alone");
    p->loadCellAudio (15, makeSine (44100, 380, 0.08, 1), juce::String::fromUTF8 ("끝/음.wav"));
    struct Result { juce::File folder; juce::String error; int calls = 0; };
    auto write = [&] (const juce::File& target, bool change = false) {
        auto r = std::make_shared<Result>();
        p->exportKitAsync (target, "beat", false, false, [r] (const auto& e, const auto& f) {
            r->folder = f;
            r->error = e;
            ++r->calls;
        });
        if (change)
            p->loadCellAudio (0, drumHit (48000, 150, 0.09, 0.04, 39), "next.wav");
        for (int k = 0; r->calls == 0 && k < 3000; ++k)
            pump (4);
        return *r;
    };
    auto failedCleanly = [&] (const Result& r) {
        return r.calls == 1 && r.error.isNotEmpty() && r.folder == juce::File() && ! p->cellLoadsBusy()
            && keep.loadFileAsString() == "original kit" && into.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 1;
    };
    check (failedCleanly (write (keep)), "wavintegrity: a file cannot be used as the export folder");
   #if JUCE_MAC || JUCE_LINUX
    // Bound this process only and restore the limit before printing anything to a redirected log.
    struct rlimit orig {};
    const bool haveLimit = getrlimit (RLIMIT_FSIZE, &orig) == 0;
    for (auto bytes : { 4096, 60000 })  // a short cell, then complete cells but a short 16-slice file
    {
        auto cap = orig;
        cap.rlim_cur = (rlim_t) bytes;
        const auto prior = std::signal (SIGXFSZ, SIG_IGN);
        const bool limited = haveLimit && prior != SIG_ERR && setrlimit (RLIMIT_FSIZE, &cap) == 0;
        const auto result = limited ? write (into) : Result {};
        if (limited && setrlimit (RLIMIT_FSIZE, &orig) != 0)
            std::abort();
        if (prior != SIG_ERR)
            std::signal (SIGXFSZ, prior);
        check (limited && failedCleanly (result), "wavintegrity: short write leaves no partial kit, original untouched",
               juce::String (bytes) + " bytes, " + result.error);
    }
   #endif
    {
        const auto result = write (into, true);
        const auto& folder = result.folder;
        const auto all = open (folder.getChildFile ("16 slices/beat 16 slices.wav"));
        const auto first = open (folder.getChildFile ("01 kick.wav"));
        const auto last = open (folder.getChildFile (juce::String::fromUTF8 ("16 끝_음.wav")));
        bool matches = result.calls == 1 && result.error.isEmpty() && folder != keep.getParentDirectory() && all && first && last
            && all->bitsPerSample == 24 && last->sampleRate == 48000 && last->lengthInSamples == 3839  // floor ((3528 - 1) * 48000 / 44100) + 1
            && all->lengthInSamples == 16 * first->lengthInSamples && all->metadataValues["NumCuePoints"].getIntValue() == 16;
        if (matches)
        {
            const int slot = (int) first->lengthInSamples;
            juce::AudioBuffer<float> got (2, slot), want (2, slot);
            for (int k = 0; k < 16 && matches; ++k)
            {
                auto* cell = k == 0 ? first.get() : k == 15 ? last.get() : nullptr;
                want.clear();
                matches = (! cell || cell->read (&want, 0, (int) cell->lengthInSamples, 0, true, true))
                    && all->read (&got, 0, slot, slot * k, true, true)
                    && all->metadataValues["Cue" + juce::String (k) + "Offset"].getIntValue() == slot * k;
                for (int ch = 0; ch < 2; ++ch)
                    matches = matches && std::equal (got.getReadPointer (ch), got.getReadPointer (ch) + slot, want.getReadPointer (ch));
            }
        }
        check (matches && ! p->cellLoadsBusy() && keep.loadFileAsString() == "original kit"
               && into.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 2,
               "wavintegrity: retry exports the captured kit, exact PCM at every marker, silent gaps and final padding",
               result.error + " last frames " + juce::String (last ? last->lengthInSamples : 0));
    }
    {
        // Use a low rate so this exercises the minute boundary without generating a large session.
        auto slow = makeProcessor (8000, 512, false);
        slow->loadCellAudio (0, makeSine (8000, 315, 15.125), "slow.wav");
        setParam (*slow, FlipperProcessor::cellParamId (0, "pitch"), -24.0f);
        auto result = std::make_shared<Result>();
        struct Times { double drop = -1, saved = -1; };
        auto times = std::make_shared<Times>();
        const auto start = juce::Time::getMillisecondCounterHiRes();
        slow->exportKitAsync (root, "long", true, false, [result, times, start] (const auto& e, const auto& f) {
            times->saved = juce::Time::getMillisecondCounterHiRes() - start;
            result->error = e;
            result->folder = f;
            ++result->calls;
        });
        // Drop a different sample on the same pad while the original is being rendered.
        slow->loadCellsAsync ({ replacement.getFullPathName() }, 0, {}, [times, start] {
            times->drop = juce::Time::getMillisecondCounterHiRes() - start;
        });
        for (int k = 0; (result->calls == 0 || times->drop < 0) && k < 3000; ++k)
            pump (4);
        const auto loaded = slow->cellSample (0);
        check (loaded && loaded->name == replacement.getFileName() && times->drop >= 0 && times->saved >= 0 && ! slow->cellLoadsBusy(),
               "wavintegrity: a new drop takes the pad while the export keeps its original source",
               "pad " + juce::String (times->drop, 2) + " ms, WAV " + juce::String (times->saved, 2) + " ms");
        const auto longHit = open (result->folder.getChildFile ("01 slow.wav"));
        check (result->calls == 1 && result->error.isEmpty() && longHit && longHit->lengthInSamples > 60 * 8000 + 2000,
               "wavintegrity: a pitched-down hit keeps playing past one minute", result->error
               + " frames " + juce::String (longHit ? longHit->lengthInSamples : 0));
    }
    {
        // A new editor must pick up the in-flight export, including a failed job.
        // The completion is delivered on the message thread, after the first paint.
        const auto prevLanguage = p->getLanguage();
        const bool prevKorean = i18n::korean();
        p->setDrumView (true);
        for (bool korean : { false, true })
        {
            auto saved = std::make_shared<Result>();
            p->exportKitAsync (korean ? keep : root, "status", false, false, [saved] (const auto& e, const auto& f) {
                saved->error = e;
                saved->folder = f;
                ++saved->calls;
            });
            p->setLanguage (korean ? "ko" : "en");
            std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
            auto& drum = ed->view.drumScreenForTests();
            auto ready = [&] (bool busy) {
                drum.sync();
                auto menuOK = [busy] (const juce::PopupMenu& menu) {
                    unsigned found = 0;
                    for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                    {
                        const auto& item = it.getItem();
                        if (item.itemID >= 7 && item.itemID <= 9 && item.isEnabled == ! busy)
                            found |= 1u << (item.itemID - 7);
                        if (item.itemID == 3 && item.isEnabled) found |= 8u;  // save kit still works
                    }
                    return found == 15;
                };
                const auto caption = juce::String::fromUTF8 (korean ? "WAV 킷 내보내는 중…" : "exporting WAV kit…");
                bool seen = false, fits = true;
                const auto beforeSpy = widgets::textSpy;
                widgets::textSpy = [&] (const auto& t, const auto& font, auto box, bool) {
                    if (t == caption)
                    {
                        seen = true;
                        fits = juce::GlyphArrangement::getStringWidth (font, t) <= box.getWidth();
                    }
                };
                const auto shot = ed->createComponentSnapshot (ed->getLocalBounds());
                widgets::textSpy = beforeSpy;
                if (busy)
                    if (const auto* shots = std::getenv ("FLIPPER_WAV_UI_SHOTS"))
                    {
                        juce::FileOutputStream out (juce::File (juce::String::fromUTF8 (shots)).getChildFile (korean ? "wav-ko.png" : "wav-en.png"));
                        if (out.openedOk() && out.getPosition() == 0) juce::PNGImageFormat().writeImageToStream (shot, out);
                    }
                return p->exportingWavKit() == busy && seen == busy && fits && menuOK (drum.kitMenuForTests()) && menuOK (drum.cellMenuForTests (0));
            };
            const bool during = ready (true);
            for (int k = 0; saved->calls == 0 && k < 3000; ++k)
                pump (4);
            const bool after = ready (false);
            check (during && after && saved->calls == 1 && saved->error.isNotEmpty() == korean,
                   "wavintegrity: reopening shows the job and prevents duplicate exports until success or failure",
                   juce::String (korean ? "ko, failure" : "en, success") + ", during " + juce::String ((int) during) + ", after " + juce::String ((int) after));
        }
        p->setLanguage (prevLanguage);
        i18n::setKorean (prevKorean);
    }
    {
        // Closing a session while a kit is queued must not deliver a callback
        // to a dead owner or expose an incomplete directory.
        const auto dir = root.getChildFile ("close");
        dir.createDirectory();
        auto calls = std::make_shared<int> (0);
        {
            auto closing = makeProcessor (48000, 512, false);
            closing->loadCellAudio (0, makeSine (48000, 415, 0.4), "tone.wav");
            closing->exportKitAsync (dir, "close", true, true, [calls] (auto, auto) { ++*calls; });
        }
        pump (30);
        const auto end = dir.getChildFile ("close WAV kit");
        const auto files = dir.getNumberOfChildFiles (juce::File::findFilesAndDirectories);
        check (*calls == 0 && (files == 0 || (files == 1 && open (end.getChildFile ("01 tone.wav"))
                && open (end.getChildFile ("16 slices/close 16 slices.wav")))),
               "wavintegrity: closing during export leaves no partial folder or late notification");
    }
    root.deleteRecursively();
}
