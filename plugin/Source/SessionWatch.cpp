// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "SessionWatch.h"
#include "BugReport.h"
#include "PluginProcessor.h"
#include "UserSettings.h"
#include <juce_events/juce_events.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#elif JUCE_MAC || JUCE_LINUX
 #include <cerrno>
 #include <csignal>
 #include <unistd.h>
#endif

namespace flipperplug::session
{
int processId()
{
#if JUCE_WINDOWS
    return static_cast<int> (::GetCurrentProcessId());
#elif JUCE_MAC || JUCE_LINUX
    return (int) getpid();
#else
    return 0;
#endif
}

namespace
{
int ownPid() { return processId(); }

juce::File& testFolder()
{
    static juce::File f;
    return f;
}

struct Watch final : private juce::Timer
{
    std::mutex mu;
    std::vector<FlipperProcessor*> open;
    std::optional<Past> past;
    bool looked = false;
    uint64_t written = ~0ull;
    juce::Time started = juce::Time::getCurrentTime();

    juce::File marker() const { return folder().getChildFile (juce::String (ownPid()) + ".session"); }
    juce::File events() const { return folder().getChildFile (juce::String (ownPid()) + ".events"); }

    void first (FlipperProcessor& p)
    {
        if (! looked)
        {
            looked = true;
            lookBack();
        }
        folder().createDirectory();
        juce::DynamicObject::Ptr o (new juce::DynamicObject());
        o->setProperty ("pid", ownPid());
        o->setProperty ("started", started.toMilliseconds());
        o->setProperty ("version", FLIPPER_VERSION);
        o->setProperty ("host", p.isStandalone() ? juce::String ("flipper (standalone)") : juce::String (juce::PluginHostType().getHostDescription()));
        marker().replaceWithText (juce::JSON::toString (juce::var (o.get()), true));
        written = ~0ull;
        startTimer (2000);
    }

    // an abrupt end before: a marker whose process is gone (the newest one asked about; every such one cleared)
    void lookBack()
    {
        std::optional<Past> newest;
        for (const auto& f : folder().findChildFiles (juce::File::findFiles, false, "*.session"))
        {
            const auto v = juce::JSON::parse (f.loadFileAsString());
            const int pid = (int) v.getProperty ("pid", 0);
            if (pid <= 0 || pid == ownPid() || alive (pid))
                continue;
            Past p;
            p.started = juce::Time ((juce::int64) v.getProperty ("started", 0));
            p.version = v.getProperty ("version", {}).toString();
            p.host = v.getProperty ("host", {}).toString();
            const auto ev = f.withFileExtension (".events");
            p.facts = ev.loadFileAsString().substring (0, 20000);
#if JUCE_MAC
            const auto crash = findCrash (p.started, f.getLastModificationTime() > ev.getLastModificationTime() ? f.getLastModificationTime()
                                                                                                                        : ev.getLastModificationTime(),
                                          juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Logs/DiagnosticReports"));
            if (crash.isNotEmpty())
                p.facts << "\n\n" << crash;
#endif
            if (! newest.has_value() || p.started > newest->started)
                newest = p;
            f.deleteFile();
            ev.deleteFile();
        }
        past = newest;
    }

    void flush()
    {
        std::lock_guard lk (mu);
        if (open.empty())
            return;
        uint64_t sum = 0;
        for (auto* p : open)
            sum += p->eventsLog().count();
        if (sum == written)
            return;
        written = sum;
        // the first flipper's facts (with its last 50 events), then the others' last events
        auto text = report::technicalInfo (*open.front());
        for (size_t i = 1; i < open.size(); ++i)
        {
            text << "\n\n(flipper " << juce::String ((int) i + 1) << " in this process)\n";
            text << open[i]->eventsLog().lines (20).joinIntoString ("\n");
        }
        events().replaceWithText (text);
    }

    void last()
    {
        stopTimer();
        marker().deleteFile();
        events().deleteFile();
    }

    void timerCallback() override { flush(); }
};

Watch& watch()
{
    static Watch w;
    return w;
}
} // namespace

juce::File folder()
{
    if (testFolder() != juce::File())
        return testFolder();
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("FLIPPER_SESSIONS_DIR", {}); dir.isNotEmpty() && juce::File::isAbsolutePath (dir))
        return juce::File (dir);
#if JUCE_MAC
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support/" FLIPPER_SETTINGS_FOLDER "/sessions");
#else
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (FLIPPER_SETTINGS_FOLDER "/sessions");
#endif
}

void setFolderForTests (const juce::File& f) { testFolder() = f; }

bool alive (int pid)
{
    if (pid <= 0)
        return false;
#if JUCE_WINDOWS
    // A host we cannot query may still be running. Only retire a marker
    // for a known missing PID or a process that has actually exited.
    const auto handle = ::OpenProcess (SYNCHRONIZE, FALSE, static_cast<DWORD> (pid));
    if (handle == nullptr)
        return ::GetLastError() != ERROR_INVALID_PARAMETER;
    const auto status = ::WaitForSingleObject (handle, 0);
    ::CloseHandle (handle);
    return status != WAIT_OBJECT_0;
#elif JUCE_MAC || JUCE_LINUX
    return kill ((pid_t) pid, 0) == 0 || errno == EPERM;
#else
    return true;
#endif
}

void opened (FlipperProcessor& p)
{
    auto& w = watch();
    std::lock_guard lk (w.mu);
    w.open.push_back (&p);
    if (w.open.size() == 1)
        w.first (p);
}

void closed (FlipperProcessor& p)
{
    auto& w = watch();
    std::lock_guard lk (w.mu);
    w.open.erase (std::remove (w.open.begin(), w.open.end(), &p), w.open.end());
    if (w.open.empty())
        w.last();  // a clean end: nothing to ask about next time
}

void flushNow() { watch().flush(); }
void lookBackForTests() { watch().lookBack(); }

bool neverAsk() { return UserSettings::getBool ("crashNeverAsk", false); }
void setNeverAsk (bool b) { UserSettings::setBool ("crashNeverAsk", b); }

std::optional<Past> takePrompt()
{
    auto& w = watch();
    std::lock_guard lk (w.mu);
    auto p = w.past;
    w.past.reset();  // (once in this process)
    if (neverAsk())
        return std::nullopt;
    return p;
}

juce::String Past::report() const
{
    juce::String t = "flipper closed unexpectedly in the last session (started " + started.formatted ("%Y-%m-%d %H:%M") + ", flipper " + version
                     + ", host " + host + "). What it last wrote:\n\n";
    return report::scrub (t + (facts.isNotEmpty() ? facts : juce::String ("(nothing)")));
}

juce::String trimCrashReport (const juce::String& ips)
{
    // a header line (JSON), then the report (JSON)
    const auto body = ips.fromFirstOccurrenceOf ("\n", false, false);
    const auto v = juce::JSON::parse (body.isNotEmpty() ? body : ips);
    if (! v.isObject())
        return {};
    const auto* images = v.getProperty ("usedImages", {}).getArray();
    if (images == nullptr)
        return {};
    std::vector<bool> ours ((size_t) images->size(), false);
    bool any = false;
    for (int i = 0; i < images->size(); ++i)
        if (images->getReference (i).getProperty ("name", {}).toString().containsIgnoreCase ("flipper"))
            any = ours[(size_t) i] = true;
    if (! any)
        return {};
    juce::StringArray l;
    const auto ex = v.getProperty ("exception", {});
    l.add ("crash report: " + ex.getProperty ("type", "?").toString() + " (" + ex.getProperty ("signal", "?").toString() + ")");
    if (const auto* threads = v.getProperty ("threads", {}).getArray())
        for (auto& t : *threads)
            if ((bool) t.getProperty ("triggered", false))
            {
                int k = 0, shown = 0;
                if (const auto* frames = t.getProperty ("frames", {}).getArray())
                    for (auto& f : *frames)
                    {
                        const int image = (int) f.getProperty ("imageIndex", -1);
                        if (image >= 0 && image < (int) ours.size() && ours[(size_t) image] && shown < 40)
                        {
                            auto symbol = f.getProperty ("symbol", {}).toString().retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:~<>,&*() []");
                            l.add ("  #" + juce::String (k) + " flipper + 0x" + juce::String::toHexString ((juce::int64) f.getProperty ("imageOffset", 0))
                                   + (symbol.isNotEmpty() ? "  " + symbol.substring (0, 160) + " + " + f.getProperty ("symbolLocation", 0).toString() : juce::String()));
                            ++shown;
                        }
                        ++k;
                    }
                if (shown == 0)
                    l.add ("  (the crashed thread was not in flipper)");
                break;
            }
    return l.joinIntoString ("\n");
}

juce::String findCrash (juce::Time from, juce::Time to, const juce::File& reports)
{
    auto files = reports.findChildFiles (juce::File::findFiles, false, "*.ips");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
    const auto until = to + juce::RelativeTime::hours (1);
    for (const auto& f : files)
    {
        const auto t = f.getLastModificationTime();
        if (t < from || t > until || f.getSize() > (8 << 20))
            continue;
        if (const auto trimmed = trimCrashReport (f.loadFileAsString()); trimmed.isNotEmpty())
            return trimmed;
    }
    return {};
}
} // namespace flipperplug::session
