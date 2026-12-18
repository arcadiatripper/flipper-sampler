// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "FileCommit.h"
#include <cstdio>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#elif JUCE_MAC
 #include <stdio.h>
#else
 #include <unistd.h>
#endif

namespace flipperplug::files
{
juce::File stagingFile (const juce::File& target)
{
    // Independent of the length of the user's filename, including a long Unicode name.
    return target.getSiblingFile (".flipper-" + juce::Uuid().toString() + ".tmp");
}

bool publishNew (const juce::File& staged, const juce::File& target)
{
    if (target == juce::File() || staged == juce::File() || staged == target || staged.isSymbolicLink())
        return false;
   #if JUCE_WINDOWS
    return MoveFileW (staged.getFullPathName().toWideCharPointer(), target.getFullPathName().toWideCharPointer()) != 0;
   #elif JUCE_MAC
    return ::renamex_np (staged.getFullPathName().toRawUTF8(), target.getFullPathName().toRawUTF8(), RENAME_EXCL) == 0;
   #else
    if (::link (staged.getFullPathName().toRawUTF8(), target.getFullPathName().toRawUTF8()) != 0)
        return false;
    staged.deleteFile();
    return true;
   #endif
}

bool writeReplacement (const juce::File& target, juce::int64 bytes, const std::function<bool (juce::OutputStream&)>& write)
{
    if (target == juce::File() || bytes <= 0 || ! write || target.isDirectory()
        || target.isSymbolicLink() || (target.exists() && ! target.hasWriteAccess()))
        return false;

    juce::TemporaryFile temp (target, stagingFile (target));
    const auto& stage = temp.getFile();
    {
        juce::FileOutputStream out (stage);
        if (! out.openedOk() || out.getPosition() != 0 || ! write (out) || out.getPosition() != bytes)
            return false;
        out.flush();
        if (out.getStatus().failed())
            return false;
    }
    // A buffered, partial write need not set an OS error. Check the closed file as well.
    if (stage.getSize() != bytes)
        return false;
   #if JUCE_WINDOWS
    return MoveFileExW (stage.getFullPathName().toWideCharPointer(), target.getFullPathName().toWideCharPointer(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
   #else
    return std::rename (stage.getFullPathName().toRawUTF8(), target.getFullPathName().toRawUTF8()) == 0;
   #endif
}

bool replace (const juce::File& target, const void* data, size_t size)
{
    return data != nullptr && writeReplacement (target, (juce::int64) size, [=] (juce::OutputStream& out) { return out.write (data, size); });
}

bool replaceText (const juce::File& target, const juce::String& text)
{
    return replace (target, text.toRawUTF8(), text.getNumBytesAsUTF8());
}
} // namespace flipperplug::files
