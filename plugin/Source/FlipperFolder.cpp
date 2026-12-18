// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "FlipperFolder.h"
#include "UserSettings.h"

namespace flipperplug::folder
{
namespace
{
juce::File testDefault;
constexpr const char* key = "flipperFolder";
}

void setDefaultForTests (const juce::File& f) { testDefault = f; }

juce::File defaultFolder()
{
    if (testDefault != juce::File())
        return testDefault;
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile (FLIPPER_PRODUCT_NAME);
}

juce::File chosen()
{
    const auto path = UserSettings::getString (key, {});
    return path.isNotEmpty() && juce::File::isAbsolutePath (path) ? juce::File (path) : defaultFolder();
}

bool isDefault() { return chosen() == defaultFolder(); }

void choose (const juce::File& f)
{
    UserSettings::setString (key, f == juce::File() || f == defaultFolder() ? juce::String() : f.getFullPathName());
}

bool usable (const juce::File& f)
{
    if (f == defaultFolder() && ! f.exists())
        return f.createDirectory().wasOk();  // (the default, as ever, made where it belongs)
    return f.isDirectory() && f.hasWriteAccess();
}

juce::File inUse()
{
    const auto c = chosen();
    return usable (c) ? c : defaultFolder();
}

bool fellBack() { return ! isDefault() && ! usable (chosen()); }

juce::File sub (const char* name) { return inUse().getChildFile (name); }

int countFiles (const juce::File& from)
{
    int n = 0;
    for (auto* part : parts)
        if (const auto d = from.getChildFile (part); d.isDirectory())
            n += d.getNumberOfChildFiles (juce::File::findFilesAndDirectories);
    return n;
}

MoveResult moveContents (const juce::File& from, const juce::File& to)
{
    MoveResult r;
    if (from == to)
        return r;
    for (auto* part : parts)
    {
        const auto src = from.getChildFile (part);
        if (! src.isDirectory())
            continue;
        const auto dst = to.getChildFile (part);
        if (! dst.createDirectory().wasOk())
        {
            r.failed = dst.getFullPathName();
            return r;
        }
        for (const auto& f : src.findChildFiles (juce::File::findFilesAndDirectories, false))
        {
            // never over a file: "name (2).ext" and up when the name is taken
            auto target = dst.getChildFile (f.getFileName());
            bool other = false;
            for (int k = 2; target.exists() && k < 10000; ++k)
            {
                target = dst.getChildFile (f.getFileNameWithoutExtension() + " (" + juce::String (k) + ")" + f.getFileExtension());
                other = true;
            }
            if (target.exists())
            {
                r.failed = f.getFullPathName();
                return r;
            }
            // a rename where it can (the same volume); else a copy, checked, then the original deleted
            bool ok = f.moveFileTo (target);
            if (! ok)
            {
                ok = f.isDirectory() ? f.copyDirectoryTo (target) : f.copyFileTo (target);
                if (ok && ! f.isDirectory())
                    ok = target.getSize() == f.getSize();
                if (ok)
                    ok = f.isDirectory() ? f.deleteRecursively() : f.deleteFile();
                else
                    target.isDirectory() ? (void) target.deleteRecursively() : (void) target.deleteFile();  // (the half copy)
            }
            if (! ok)
            {
                r.failed = f.getFullPathName();
                return r;
            }
            ++r.moved;
            r.renamed += other ? 1 : 0;
        }
    }
    return r;
}
} // namespace flipperplug::folder
