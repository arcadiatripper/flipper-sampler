// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Unicode.h"

#if JUCE_MAC || JUCE_IOS
 #include <CoreFoundation/CoreFoundation.h>
#elif JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <winnls.h>
 #pragma comment(lib, "Normaliz.lib")
#endif

namespace flipperplug::unicode
{
namespace
{
// Hangul's composition (Unicode's own arithmetic): the platforms without a normaliser still join Korean, the NFD case
// that matters (a name from a Mac)
juce::String composeHangul (const juce::String& s)
{
    constexpr juce::juce_wchar sBase = 0xAC00, lBase = 0x1100, vBase = 0x1161, tBase = 0x11A7;
    constexpr int lCount = 19, vCount = 21, tCount = 28, nCount = vCount * tCount;
    juce::String out;
    out.preallocateBytes (s.getNumBytesAsUTF8());
    juce::juce_wchar last = 0;
    bool hasLast = false;
    auto flush = [&] {
        if (hasLast)
            out += juce::String::charToString (last);
        hasLast = false;
    };
    for (auto t = s.getCharPointer(); ! t.isEmpty();)
    {
        const juce::juce_wchar c = t.getAndAdvance();
        if (hasLast)
        {
            const int l = (int) last - (int) lBase, v = (int) c - (int) vBase;
            if (l >= 0 && l < lCount && v >= 0 && v < vCount)
            {
                last = sBase + (juce::juce_wchar) ((l * vCount + v) * tCount);
                continue;
            }
            const int si = (int) last - (int) sBase, ti = (int) c - (int) tBase;
            if (si >= 0 && si < lCount * nCount && si % tCount == 0 && ti > 0 && ti < tCount)
            {
                last += (juce::juce_wchar) ti;
                continue;
            }
        }
        flush();
        last = c;
        hasLast = true;
    }
    flush();
    return out;
}

bool plainAscii (const juce::String& s)
{
    for (auto t = s.getCharPointer(); ! t.isEmpty();)
        if (t.getAndAdvance() >= 0x80)
            return false;
    return true;
}
} // namespace

juce::String nfc (const juce::String& s)
{
    if (s.isEmpty() || plainAscii (s))
        return s;
   #if JUCE_MAC || JUCE_IOS
    const auto utf8 = s.toUTF8();
    if (CFStringRef src = CFStringCreateWithBytes (nullptr, (const UInt8*) utf8.getAddress(), (CFIndex) std::strlen (utf8.getAddress()),
                                                   kCFStringEncodingUTF8, false))
    {
        CFMutableStringRef m = CFStringCreateMutableCopy (nullptr, 0, src);
        CFRelease (src);
        if (m != nullptr)
        {
            CFStringNormalize (m, kCFStringNormalizationFormC);
            const CFIndex len = CFStringGetLength (m);
            const CFIndex cap = CFStringGetMaximumSizeForEncoding (len, kCFStringEncodingUTF8) + 1;
            juce::HeapBlock<char> buf ((size_t) cap, true);
            const bool ok = CFStringGetCString (m, buf.get(), cap, kCFStringEncodingUTF8);
            CFRelease (m);
            if (ok)
                return juce::String::fromUTF8 (buf.get());
        }
    }
   #elif JUCE_WINDOWS
    const auto wide = s.toWideCharPointer();
    const int need = NormalizeString (NormalizationC, wide, -1, nullptr, 0);
    if (need > 0)
    {
        juce::HeapBlock<wchar_t> buf ((size_t) need + 1, true);
        if (NormalizeString (NormalizationC, wide, -1, buf.get(), need) > 0)
            return juce::String (buf.get());
    }
   #endif
    return composeHangul (s);
}

namespace
{
bool joinsBefore (juce::juce_wchar c)  // a character that belongs to the one before it
{
    return (c >= 0x0300 && c <= 0x036F) || (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x1DC0 && c <= 0x1DFF) || (c >= 0x20D0 && c <= 0x20FF)
        || (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0020 && c <= 0xE007F)
        || (c >= 0xE0100 && c <= 0xE01EF) || c == 0x200D || (c >= 0x1160 && c <= 0x11FF) || (c >= 0xD7B0 && c <= 0xD7FF);
}
bool regional (juce::juce_wchar c) { return c >= 0x1F1E6 && c <= 0x1F1FF; }
} // namespace

juce::String cutAt (const juce::String& s, int n)
{
    const int len = s.length();
    if (n >= len)
        return s;
    while (n > 0 && (joinsBefore (s[n]) || s[n - 1] == 0x200D))
        --n;
    // a flag is a pair of regional letters: never one alone
    int run = 0;
    for (int k = n - 1; k >= 0 && regional (s[k]); --k)
        ++run;
    if (run % 2 == 1 && regional (s[n]))
        --n;
    return s.substring (0, std::max (0, n));
}

bool sameName (const juce::String& a, const juce::String& b) { return nfc (a).equalsIgnoreCase (nfc (b)); }

juce::String legalFileName (const juce::String& name)
{
    juce::String out;
    const auto composed = nfc (name);  // kept alive: the loop walks its characters
    for (auto t = composed.getCharPointer(); ! t.isEmpty();)
    {
        const juce::juce_wchar c = t.getAndAdvance();
        out += (c < 0x20 || c == 0x7F || juce::String ("\\/:*?\"<>|").containsChar (c)) ? juce::String ("_") : juce::String::charToString (c);
    }
    out = out.trim().trimCharactersAtEnd (". ");
    if (out.length() > 120)  // by characters, never inside one (a long path is still allowed on Windows)
        out = cutAt (out, 120).trimEnd();  // (0.7.0 sweep) never inside an emoji or a flag
    static const juce::StringArray reserved { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                                              "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
    if (reserved.contains (out.upToFirstOccurrenceOf (".", false, false), true))
        out = "_" + out;
    return out.isEmpty() ? juce::String ("untitled") : out;
}
} // namespace flipperplug::unicode
