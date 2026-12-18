// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
// Included in the Mac selftest translation unit only. Private pasteboard and synthetic files.
juce::StringArray testPromises (const juce::File& base)
{
    juce::StringArray failed;
    juce::Component editor;
    const auto dropped = base.getChildFile ("dropped");
    useDroppedFolderForTests (dropped);
    dropped.createDirectory();
    const juce::ScopeGuard reset { [] { useDroppedFolderForTests ({}); } };
    const auto check = [&] (bool ok, const char* name) { if (! ok) failed.add (name); };
    check (copyOperation (NSDragOperationMove) == NSDragOperationNone
           && copyOperation (NSDragOperationDelete) == NSDragOperationNone, "reject destructive-only drops");
    check (copyOperation (NSDragOperationEvery) == NSDragOperationCopy
           && copyOperation (NSDragOperationGeneric) == NSDragOperationGeneric
           && copyOperation (NSDragOperationLink) == NSDragOperationLink, "preserve copy and reference operations");
    int serial = 0;
    const auto makeDrop = [&] {
        auto p = std::make_shared<Pending>();
        const auto dir = base.getChildFile ("incoming " + juce::String (++serial));
        if (! p->createFolder (dir))
        {
            failed.add ("create private folder");
            p->folder = dir;  // keep fixture writes under the selftest root even on I/O failure
        }
        p->expected = 1;
        p->editor = &editor;
        p->fallback.add (base.getChildFile ("logic.wav").getFullPathName());
        return p;
    };
    const auto wav = [] (const juce::File& f) {
        f.replaceWithData ("RIFFxxxxWAVEabcd", 16);
        return f;
    };
    {
        auto p = makeDrop();
        const auto f = wav (p->folder.getChildFile (juce::String::fromUTF8 ("정상 1.wav")));
        arrived (p, f.getFullPathName(), {});
        const auto newFile = dropped.getChildFile (f.getFileName());
        check (p->delivered && newFile.getSize() == 16 && ! f.exists() && p->files.contains (newFile.getFullPathName()), "ordinary Korean promise kept");
    }
    {
        auto p = makeDrop();
        const auto f = wav (base.getChildFile ("original.wav"));
        arrived (p, f.getFullPathName(), {});
        check (p->delivered && f.getSize() == 16 && ! dropped.getChildFile (f.getFileName()).exists() && p->files == p->fallback,
               "preserve original path reported outside promised folder, use Logic fallback");
    }
    {
        auto p = makeDrop();
        const auto f = wav (base.getChildFile ("original2.wav"));
        waitForLegacy (p, { f.getFullPathName() }, 1, { 16 });
        check (p->delivered && f.getSize() == 16 && ! dropped.getChildFile (f.getFileName()).exists() && p->files == p->fallback, "legacy promise preserves external original");
    }
    {
        auto p = makeDrop();
        const auto f = wav (p->folder.getChildFile ("partial.wav"));
        arrived (p, f.getFullPathName(), "conversion stopped");
        check (p->delivered && ! dropped.getChildFile (f.getFileName()).exists() && p->files == p->fallback, "failed conversion never publishes partial file");
    }
    {
        auto p = makeDrop();
        const auto f = wav (p->folder.getChildFile ("timeout.wav"));
        waitForLegacy (p, { "timeout.wav" }, 301, { 4 });
        check (p->delivered && ! dropped.getChildFile (f.getFileName()).exists() && p->files == p->fallback, "legacy timeout never publishes partial file");
    }
    {
        auto p = makeDrop();
        const auto f = wav (p->folder.getChildFile ("late.wav"));
        p->delivered = true;
        arrived (p, f.getFullPathName(), {});
        check (! dropped.getChildFile (f.getFileName()).exists(), "late callback cannot move files after delivery");
    }
    {
        auto p = makeDrop();
        const auto f = wav (p->folder.getChildFile ("closed.wav"));
        p->editor = nullptr;
        arrived (p, f.getFullPathName(), {});
        check (p->delivered && ! dropped.getChildFile (f.getFileName()).exists(), "closed editor leaves no orphaned import");
    }
    {
        auto p = makeDrop();
        const auto f = wav (base.getChildFile ("held.wav"));
        const auto link = p->folder.getChildFile ("shortcut.wav");
        check (f.createSymbolicLink (link, false), "create fixture symlink");
        arrived (p, link.getFullPathName(), {});
        check (f.getSize() == 16 && ! dropped.getChildFile ("shortcut.wav").exists() && p->files == p->fallback, "symbolic link never becomes the dropped file");
    }
    {
        auto p = makeDrop();
        const auto f = wav (base.getChildFile ("hardlinked.wav"));
        const auto link = p->folder.getChildFile ("duplicate.wav");
        check (::link (f.getFullPathName().toRawUTF8(), link.getFullPathName().toRawUTF8()) == 0, "create fixture hard link");
        arrived (p, link.getFullPathName(), {});
        check (f.getSize() == 16 && ! dropped.getChildFile ("duplicate.wav").exists() && p->files == p->fallback, "hard link never becomes the dropped file");
    }
    {
        auto p = makeDrop();
        const auto held = base.getChildFile ("original-folder");
        check (p->folder.moveFileTo (held) && p->folder.createDirectory(), "replace the private directory");
        const auto f = wav (p->folder.getChildFile ("different.wav"));
        arrived (p, f.getFullPathName(), {});
        check (f.getSize() == 16 && ! dropped.getChildFile ("different.wav").exists() && p->files == p->fallback,
               "preserve a replacement folder and its contents");
    }
    {
        auto p = makeDrop();
        const auto f = wav (p->folder.getChildFile ("repeat.wav"));
        const auto prior = dropped.getChildFile ("repeat.wav");
        prior.replaceWithText ("previous");
        arrived (p, f.getFullPathName(), {});
        check (prior.loadFileAsString() == "previous" && dropped.getChildFile ("repeat (2).wav").getSize() == 16, "name collision keeps the first take");
    }
    {
        auto p = makeDrop();
        const auto f = wav (base.getChildFile ("rel.wav"));
        waitForLegacy (p, { "../rel.wav" }, 1, { 16 });
        check (p->delivered && f.getSize() == 16 && ! dropped.getChildFile ("rel.wav").exists(), "legacy relative escape");
    }
    {
        auto* pb = newPasteboard();
        putString (pb, {}, "/private/music/secret.wav");
        putString (pb, "com.apple.pasteboard.promised-file-content-type", "private-session-1234");
        const auto summary = describe ((NSPasteboard*) pb);
        release (pb);
        check (summary.contains ("com.apple.pasteboard.promised-file-content-type"), "private pasteboard unavailable");
        check (! summary.contains ("secret.wav") && ! summary.contains ("private-session-1234"), "private data in log");
    }
    return failed;
}
