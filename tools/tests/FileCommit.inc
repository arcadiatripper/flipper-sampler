// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#if JUCE_MAC || JUCE_LINUX
 #include <csignal>
#endif

static void testFileCommit()
{
    section ("filecommit: a failed write leaves the last good project intact");
    const auto dir = flipTestFolder ("flipper_filecommit");
    const auto writeFile = dir.getChildFile (juce::String::fromUTF8 ("작업 파일 🎹.flip"));
    const auto existing = juce::String ("the last complete project");
    flipperplug::FlipFile project;
    project.set ("SMPL", juce::MemoryBlock (32768, true));
   #if JUCE_MAC || JUCE_LINUX
    // Simulate a short write within this process only. No volume is filled.
    struct rlimit original {};
    const bool prepared = writeFile.replaceWithText (existing) && getrlimit(RLIMIT_FSIZE,&original)==0;
    auto cap=original;
    cap.rlim_cur=1024;
    const auto previous = std::signal (SIGXFSZ,SIG_IGN);
    const bool limited=prepared && previous!=SIG_ERR && setrlimit (RLIMIT_FSIZE,&cap)==0;
    bool refused = false;
    if (limited) {
        refused = ! project.write (writeFile);
        if (setrlimit(RLIMIT_FSIZE,&original)!=0) std::abort();
    }
    if(previous!=SIG_ERR) std::signal(SIGXFSZ,previous);
    check (limited && refused && writeFile.loadFileAsString()==existing, "integrity: short write preserves old bytes and returns failure",
           juce::String((int)writeFile.getSize())+" bytes after failure");
   #endif
    check (project.write (writeFile) && writeFile.getSize() == 32792, "filecommit: complete retry in a Unicode folder");
    const auto blocked = dir.getChildFile ("directory.flip");
    check (blocked.createDirectory() && ! project.write (blocked) && blocked.isDirectory(),
           "filecommit: never replace a directory");
    const auto bytes = project.toMemory();
    juce::MemoryBlock got;
    check (writeFile.loadFileAsData (got) && bytes == got && dir.getNumberOfChildFiles (juce::File::findFiles) == 1,
           "filecommit: byte-identical retry with no staging files left");
    // A complete file and the memory representation must remain interchangeable.
    project.setText ("INFO", juce::String::fromUTF8 ("리듬 🎹"));
    project.set ("KIT ", juce::MemoryBlock (1024 * 1024 + 31, true), flipperplug::FlipFile::copy);
    project.set ("EMPT", {});
    project.setText ("MORE", "retain me", flipperplug::FlipFile::copy);
    const auto block = project.toMemory();
    const juce::StringArray known { "INFO", "SMPL", "KIT " };
    juce::String error;
    const bool written = project.write (writeFile);
    const auto fileCopy = flipperplug::FlipFile::read (writeFile, known, error);
    const auto memoryCopy = flipperplug::FlipFile::read (block.getData(), block.getSize(), known, error);
    check (written && fileCopy && memoryCopy && fileCopy->toMemory() == block && memoryCopy->toMemory() == block
           && fileCopy->text ("MORE") == "retain me" && fileCopy->find ("EMPT") != nullptr && fileCopy->find ("EMPT")->data.isEmpty(),
           "filecommit: multi-chunk, empty and unknown sections keep the same on-disk bytes", error);
    bool rejected = true;
    for (auto cut : { (size_t) 7, (size_t) 19, (size_t) 32790, (size_t) 32799, block.getSize() - 1 })
    {
        const bool cutFile = writeFile.replaceWithData (block.getData(), cut);
        const auto fromDisk = flipperplug::FlipFile::read (writeFile, known, error);
        const auto fromMemory = flipperplug::FlipFile::read (block.getData(), cut, known, error);
        rejected = rejected && cutFile && ! fromDisk && ! fromMemory && error.isNotEmpty();
    }
    check (rejected, "filecommit: disk and memory both reject partial headers, audio and final payloads");
    dir.deleteRecursively();
}
