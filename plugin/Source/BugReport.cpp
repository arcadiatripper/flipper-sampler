// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "BugReport.h"
#include "PluginProcessor.h"
#include "Theme.h"

#if __has_include ("flipper_commit.h")
 #include "flipper_commit.h"  // FLIPPER_COMMIT, written by the build (cmake/commit.cmake)
#endif
#ifndef FLIPPER_COMMIT
 #define FLIPPER_COMMIT "unknown"
#endif

namespace flipperplug::report
{
// --- the form (레네's, 2026-10-23; its IDs read from its page): where it posts, its page, its five questions ----------
// (its questions: 무슨 일이 있었나요? · 원래 어떻게 되길 기대했나요? · 다시 해도 똑같은 현상이 생기나요? · 플러그인 정보 (자동) ·
// 이메일 (선택); the third's choices exactly as the form has them: repeatChoice)
const Form& form()
{
    static const Form f {
        "https://docs.google.com/forms/d/e/1FAIpQLSec1xOv1QwUvnAr4YvhG177gI99oP8VtMgoUAodtxlJw6DrEQ/formResponse",
        "https://docs.google.com/forms/d/e/1FAIpQLSec1xOv1QwUvnAr4YvhG177gI99oP8VtMgoUAodtxlJw6DrEQ/viewform",
        { "entry.19515558", "entry.2063800515", "entry.314466843", "entry.1883770094", "entry.1689777247" }
    };
    return f;
}

bool Form::ready() const
{
    if (! (post.startsWith ("https://") || post.startsWith ("http://127.0.0.1") || post.startsWith ("http://localhost")))
        return false;
    for (auto& e : entries)
        if (! e.startsWith ("entry."))
            return false;
    return true;
}

juce::String repeatChoice (Repeat r)
{
    switch (r)
    {
        case Repeat::yes: return juce::String::fromUTF8 ("\xeb\x84\xa4");  // 네
        case Repeat::no: return juce::String::fromUTF8 ("\xec\x95\x84\xeb\x8b\x88\xec\x98\xa4");  // 아니오 (the form's word)
        case Repeat::sometimes: return juce::String::fromUTF8 ("\xea\xb0\x80\xeb\x81\x94");  // 가끔
        case Repeat::notSaid: break;
    }
    return {};
}

namespace
{
bool isSeparator (juce::juce_wchar c) { return c == '/' || c == '\\'; }
bool isBreak (juce::juce_wchar c) { return c == ',' || c == ';' || c == '\n' || c == '\r' || c == '"' || c == '(' || c == ')' || c == '\t'; }
bool isWordChar (juce::juce_wchar c) { return juce::CharacterFunctions::isLetterOrDigit (c) || c == '_' || c == '-'; }

// a path starts here: "/x", "~/", "C:\" after a space, a break or the start (never inside a word or a web address)
int pathStart (const juce::String& t, int i)
{
    const auto prev = i > 0 ? t[i - 1] : (juce::juce_wchar) ' ';
    if (! (juce::CharacterFunctions::isWhitespace (prev) || isBreak (prev) || prev == '\''))
        return 0;
    if (t[i] == '~' && isSeparator (t[i + 1]))
        return 2;
    if (t[i] == '/' && t[i + 1] != '/' && t[i + 1] != 0 && ! juce::CharacterFunctions::isWhitespace (t[i + 1]))
        return 1;
    if (juce::CharacterFunctions::isLetter (t[i]) && t[i + 1] == ':' && isSeparator (t[i + 2]))
        return 3;
    return 0;
}
} // namespace

juce::String scrub (const juce::String& in)
{
    auto t = in;
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName();
    if (home.length() > 1)
        t = t.replace (home, "~");
    // every path: its folders go ("…/"), a file keeps its length and extension; a path runs (spaces and all) to a
    // break (, ; a quote, a bracket, a line's end) or the next path's start
    juce::String out;
    const int n = t.length();
    for (int i = 0; i < n;)
    {
        const int kind = pathStart (t, i);
        if (kind == 0)
        {
            out << juce::String::charToString (t[i]);
            ++i;
            continue;
        }
        int end = i + 1;
        while (end < n && ! isBreak (t[end]) && ! (end > i + 1 && juce::CharacterFunctions::isWhitespace (t[end - 1]) && pathStart (t, end) != 0))
            ++end;
        int lastSep = -1;
        for (int k = end - 1; k >= i; --k)
            if (isSeparator (t[k]))
            {
                lastSep = k;
                break;
            }
        // the file's name: up to its extension (".wav" then a non-letter), else to the first space
        int nameEnd = lastSep + 1, extFrom = -1;
        for (int k = lastSep + 1; k < end; ++k)
            if (t[k] == '.' && k > lastSep + 1)
            {
                int e = k + 1;
                while (e < end && juce::CharacterFunctions::isLetterOrDigit (t[e]))
                    ++e;
                if (e - k - 1 >= 2 && e - k - 1 <= 5 && (e == end || ! isWordChar (t[e])))
                {
                    extFrom = k;
                    nameEnd = e;
                    break;
                }
            }
        if (extFrom < 0)
        {
            nameEnd = lastSep + 1;
            while (nameEnd < end && ! juce::CharacterFunctions::isWhitespace (t[nameEnd]))
                ++nameEnd;
        }
        out << (kind == 2 ? "~/" : "") << juce::String::fromUTF8 ("\xe2\x80\xa6/");
        if (extFrom > 0)
            out << "(" << juce::String (extFrom - lastSep - 1) << " letters)" << t.substring (extFrom, nameEnd);
        else if (nameEnd > lastSep + 1)
            out << juce::String::fromUTF8 ("\xe2\x80\xa6");
        out << t.substring (nameEnd, end);
        i = end;
    }
    // the user's and the computer's names
    for (auto name : { juce::SystemStats::getLogonName(), juce::SystemStats::getFullUserName(), juce::SystemStats::getComputerName() })
        if (name.trim().length() >= 3)
            out = out.replace (name.trim(), "(name)", true);
    return out;
}

namespace
{
juce::String hostVersion()
{
#if JUCE_MAC
    // the host app's own version, from its bundle
    auto f = juce::File::getSpecialLocation (juce::File::hostApplicationPath);
    while (f.exists() && ! f.isRoot() && ! f.getFileName().endsWithIgnoreCase (".app"))
        f = f.getParentDirectory();
    if (f.getFileName().endsWithIgnoreCase (".app"))
        if (auto xml = juce::parseXML (f.getChildFile ("Contents/Info.plist")))
            if (auto* dict = xml->getChildByName ("dict"))
                for (auto* k = dict->getFirstChildElement(); k != nullptr; k = k->getNextElement())
                    if (k->hasTagName ("key") && k->getAllSubText() == "CFBundleShortVersionString")
                        if (auto* v = k->getNextElement())
                            return v->getAllSubText().trim();
#endif
    return {};
}

juce::String architecture()
{
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#else
    return "other";
#endif
}
} // namespace

juce::String technicalInfo (const FlipperProcessor& p)
{
    juce::StringArray l;
    const juce::PluginHostType host;
    const auto format = p.wrapperType == juce::AudioProcessor::wrapperType_AudioUnit ? "AU"
                        : p.wrapperType == juce::AudioProcessor::wrapperType_VST3   ? "VST3"
                        : p.wrapperType == juce::AudioProcessor::wrapperType_Standalone ? "Standalone"
                                                                                         : "other";
    // (0.7.2, #57) the facts tidied: "unknown", not JUCE's "Unknown"; macOS, not "Mac OSX"
    auto hostName = p.isStandalone() ? juce::String ("flipper (standalone)") : juce::String (host.getHostDescription());
    if (hostName == "Unknown")
        hostName = "unknown";
    l.add ("flipper " FLIPPER_DISPLAY_VERSION " (" FLIPPER_COMMIT "), " + juce::String (format));
    l.add ("host: " + hostName + (hostVersion().isNotEmpty() ? " " + hostVersion() : juce::String()));
    l.add ("system: " + juce::SystemStats::getOperatingSystemName().replace ("Mac OSX", "macOS").replace ("Mac OS X", "macOS") + ", " + architecture() + ", " + juce::String (juce::SystemStats::getNumCpus())
           + " cores, " + juce::String (juce::SystemStats::getMemorySizeInMegabytes() / 1024) + " GB");
    l.add ("audio: " + juce::String ((int) p.getSampleRate()) + " Hz, " + juce::String (p.getBlockSize()) + " frames");
    const int engine = juce::jlimit (0, 3, (int) p.engineIndexForReport());
    static const char* engines[] { "clean", "grey", "black", "purple" };
    l.add (juce::String ("screen: ") + (p.getDrumView() ? "drum" : p.getFxView() ? "fx" : "sampler") + ", engine " + engines[engine] + ", skin "
           + theme::skinName (theme::skin) + (theme::night ? " (night)" : " (day)") + ", language " + p.getLanguage());
    int cells = 0;
    for (int c = 0; c < 16; ++c)
        cells += p.cellSample (c) != nullptr ? 1 : 0;
    l.add ("slices " + juce::String (p.sliceCount()) + ", drum cells " + juce::String (cells) + ", sample "
           + (p.sample() != nullptr ? juce::String (p.sample()->seconds(), 1) + " s" : juce::String ("none")));
    l.add (juce::String ("high-quality time stretch: ") + (p.getHighQualityStretch() ? "on" : "off"));
    static const char* channels[] { "stereo", "left", "right", "mid", "side" };
    l.add (juce::String ("channels heard: ") + channels[juce::jlimit (0, 4, (int) p.getChannels())]
           + (p.originalSample() != nullptr ? " (the file: " + juce::String (p.originalSample()->audio.channels()) + " ch)" : juce::String()));
    l.add ("cpu (recent peak of the audio thread's time per block): " + juce::String (juce::roundToInt (p.cpuPeak() * 100.0f)) + " %");
    const auto events = p.eventsLog().lines (50);
    l.add ("");
    l.add ("recent events (" + juce::String (events.size()) + "):");
    l.addArray (events);
    return scrub (l.joinIntoString ("\n"));
}

juce::String compose (const Fields& f)
{
    juce::StringArray l;
    l.add ("what happened:");
    l.add (scrub (f.what.trim()));
    l.add ("");
    l.add ("what you expected:");
    l.add (f.expected.trim().isEmpty() ? juce::String ("-") : scrub (f.expected.trim()));
    l.add ("");
    // (0.7.2, #57: the form's question, word for word)
    l.add ("does it happen again if you do the same thing: " + (f.repeat == Repeat::notSaid ? juce::String ("-") : repeatChoice (f.repeat)));
    l.add ("contact: " + (f.contact.trim().isEmpty() ? juce::String ("-") : f.contact.trim()));
    if (f.withInfo)
    {
        l.add ("");
        l.add ("--- technical info ---");
        l.add (f.info);
    }
    return l.joinIntoString ("\n");
}

namespace
{
std::array<juce::String, 5> valuesOf (const Fields& f)
{
    return { scrub (f.what.trim()), scrub (f.expected.trim()), repeatChoice (f.repeat), f.withInfo ? f.info : juce::String(), f.contact.trim() };
}
} // namespace

juce::URL prefilled (const Form& form, const Fields& f, int maxLength)
{
    if (! form.view.startsWith ("https://") && ! form.view.startsWith ("http://127.0.0.1"))
        return {};
    auto values = valuesOf (f);
    auto build = [&] {
        juce::URL u (form.view);
        u = u.withParameter ("usp", "pp_url");
        for (size_t i = 0; i < values.size(); ++i)
            if (values[i].isNotEmpty() && form.entries[i].isNotEmpty())
                u = u.withParameter (form.entries[i], values[i]);
        return u;
    };
    auto u = build();
    if (u.toString (true).length() > maxLength)
    {
        values[3] = {};  // the technical info goes first (it is on the clipboard)
        u = build();
    }
    while (u.toString (true).length() > maxLength && values[0].length() > 20)
    {
        values[0] = values[0].substring (0, values[0].length() * 3 / 4) + juce::String::fromUTF8 ("\xe2\x80\xa6");
        u = build();
    }
    return u;
}

Result sendNow (const Form& form, const Fields& f, int timeoutMs)
{
    if (! form.ready())
        return { false, "the report form is not set up yet" };
    juce::URL u (form.post);
    const auto values = valuesOf (f);
    for (size_t i = 0; i < values.size(); ++i)
        u = u.withParameter (form.entries[i], values[i]);
    int status = 0;
    juce::StringPairArray headers;
    auto in = u.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                                       .withConnectionTimeoutMs (timeoutMs)
                                       .withNumRedirectsToFollow (0)
                                       .withStatusCode (&status)
                                       .withResponseHeaders (&headers));
    if (in == nullptr)
        return { false, "the report could not reach the form" };
    juce::ignoreUnused (in->readString());
    // (0.7.1, 레네's first send: two rows in the sheet) the answer's words say nothing: Google's own "your response has
    // been recorded" page carries sign-in links (and the word captcha) too, and was taken for a sign-in. Redirects are
    // not followed, so a form that wants a sign-in answers 3xx; a 2xx is the report taken
    if (status >= 200 && status < 300)
        return { true, {} };
    if (status >= 300 && status < 400)
        return { false, headers["Location"].containsIgnoreCase ("accounts.google.com") || headers["location"].containsIgnoreCase ("accounts.google.com")
                            ? "the form asked to sign in" : "the form did not take the report" };
    return { false, "the form did not take the report" };
}

void send (juce::ThreadPool& pool, const Form& form, const Fields& f, std::function<void (Result)> done)
{
    pool.addJob ([form, f, done = std::move (done)] {
        const auto r = sendNow (form, f);
        juce::MessageManager::callAsync ([r, done] {
            if (done)
                done (r);
        });
    });
}
} // namespace flipperplug::report
