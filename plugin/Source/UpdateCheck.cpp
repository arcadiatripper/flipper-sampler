// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "UpdateCheck.h"
#include "UserSettings.h"

namespace flipperplug::update
{
namespace
{
constexpr int maxBytes = 64 * 1024;  // update.json is a few hundred bytes: anything bigger is not it
constexpr int readSeconds = 6;       // a read is given up after this, in all

// "0.7.0" -> { 0, 7, 0 }; empty: not a version
std::vector<int> partsOf (const juce::String& v)
{
    std::vector<int> out;
    const auto t = v.trim();
    if (t.isEmpty() || ! t.containsOnly ("0123456789.") || t.startsWithChar ('.') || t.endsWithChar ('.') || t.contains (".."))
        return out;
    for (const auto& p : juce::StringArray::fromTokens (t, ".", ""))
    {
        if (p.length() > 6)
            return {};  // (0.7.0 review) a part past an int wrapped ("0.99999999999999999999.0" read as newer): not a version
        out.push_back (p.getIntValue());
    }
    return out;
}

bool localTest (const juce::String& url)
{
    return url.startsWith ("http://localhost") || url.startsWith ("http://127.0.0.1");
}

juce::String key (const char* name) { return juce::String ("update") + name; }
} // namespace

int compareVersions (const juce::String& a, const juce::String& b)
{
    const auto x = partsOf (a), y = partsOf (b);
    for (size_t i = 0; i < std::max (x.size(), y.size()); ++i)
    {
        const int p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q)
            return p < q ? -1 : 1;
    }
    return 0;
}

bool isNewer (const juce::String& latest, const juce::String& running)
{
    return ! partsOf (latest).empty() && ! partsOf (running).empty() && compareVersions (latest, running) > 0;
}

Notice parse (const juce::String& json)
{
    Notice n;
    if (json.length() > maxBytes)
        return n;
    juce::var v;
    if (juce::JSON::parse (json, v).failed() || ! v.isObject())
        return n;
    // (0.7.0 review) "latest" is a string: true read as "1", 9.9 as "9.9" (both "newer")
    const auto latestVar = v.getProperty ("latest", {});
    const auto latest = latestVar.isString() ? latestVar.toString().trim() : juce::String();
    if (partsOf (latest).empty())
        return n;
    n.latest = latest;
    const auto url = v.getProperty ("url", {}).toString().trim();
    if (url.startsWith ("https://") || localTest (url))
        n.url = url;
    const auto notes = v.getProperty ("notes", {});
    n.notesKo = notes.getProperty ("ko", {}).toString().trim().substring (0, 600);
    n.notesEn = notes.getProperty ("en", {}).toString().trim().substring (0, 600);
    n.important = (bool) v.getProperty ("important", false);
    return n;
}

juce::String address()
{
    const auto test = juce::SystemStats::getEnvironmentVariable (envUrl, {}).trim();
    if (test.isNotEmpty())
        return test;
    return juce::String (feedUrl);
}

// --- the service -------------------------------------------------------------------------------------------------

Service::Service() : juce::Thread ("flipper update notice") {}

Service::~Service()
{
    stopTimer();
    signalThreadShouldExit();
    {
        std::lock_guard lk (streamLock);  // (0.6.4) a read waiting on the network returns now
        if (reading != nullptr)
            reading->cancel();
    }
    stopThread (12000);  // it ends on its own (cancelled, or 3 s to connect and 6 s in all), never killed
}

bool Service::enabled() const { return UserSettings::getBool (key ("Notice"), true); }

void Service::setEnabled (bool on)
{
    UserSettings::setBool (key ("Notice"), on);
    if (on)
        checkIfDue();
    sendChangeMessage();
}

void Service::checkIfDue (bool force)
{
    if (! enabled() || isThreadRunning())
        return;
    readAddress = address();
    if (readAddress.isEmpty())
        return;  // (no feed yet: the repository is not public)
    const double now = juce::Time::currentTimeMillis() / 1000.0;
    const double last = UserSettings::getString (key ("CheckedAt"), "0").getDoubleValue();
    if (! force && now - last < checkEverySeconds && now >= last)
        return;
    // (0.7.0 review) whole seconds: juce::String (now, 0) wrote "1.79245e+09" (to 5000 s), often a time ahead of now,
    // which reads as a clock set back: every window opening read the feed again for up to an hour and a half
    UserSettings::setString (key ("CheckedAt"), juce::String ((juce::int64) now));
    givenUp = false;
    startThread (juce::Thread::Priority::low);
    startTimer (readSeconds * 1000 + 250);
}

// (0.7.0 review) the reader's own deadline is looked at between reads, and a read waits for all it asked for (macOS:
// a body dripping a byte a second kept it going for minutes): at the deadline the message thread cancels it, and what
// came by then is thrown away
void Service::timerCallback()
{
    stopTimer();
    if (! isThreadRunning())
        return;
    givenUp = true;
    std::lock_guard lk (streamLock);
    if (reading != nullptr)
        reading->cancel();
}

void Service::run()
{
    // a plain GET: no headers of ours, nothing sent; any failure leaves the last notice as it was
    juce::String text;
    const juce::URL url (readAddress);
    if (readAddress.startsWith ("file:"))
    {
        const auto f = url.getLocalFile();
        if (f.existsAsFile() && f.getSize() <= maxBytes)
            text = f.loadFileAsString();
    }
    else if (readAddress.startsWith ("https://") || localTest (readAddress))
    {
        // (0.6.4) a stalled or slow server never keeps the thread past the window closing: the destructor cancels the
        // read (a blocked read returns at once), and it is given up after 6 s in all (0.7.0 review: the deadline is also
        // the message thread's timer, which cancels a read that waits on a dripping body)
        juce::WebInputStream stream (url, false);
        stream.withConnectionTimeout (3000).withNumRedirectsToFollow (3);
        {
            std::lock_guard lk (streamLock);
            if (threadShouldExit())
                return;
            reading = &stream;
        }
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) readSeconds * 1000;
        juce::MemoryOutputStream out;
        bool ended = false;
        if (stream.connect (nullptr) && stream.getStatusCode() == 200)
        {
            char piece[256];
            while (! threadShouldExit() && (int) out.getDataSize() <= maxBytes && juce::Time::getMillisecondCounter() < deadline)
            {
                const auto left = stream.getTotalLength() >= 0 ? stream.getTotalLength() - stream.getPosition() : (juce::int64) sizeof (piece);
                const int got = stream.isExhausted() || left <= 0 ? 0 : stream.read (piece, (int) std::min<juce::int64> ((juce::int64) sizeof (piece), left));
                if (got <= 0)
                {
                    ended = ! threadShouldExit() && ! givenUp.load();  // (cancelled at the deadline: not the end)
                    break;
                }
                out.write (piece, (size_t) got);
            }
        }
        {
            std::lock_guard lk (streamLock);
            reading = nullptr;
        }
        if (ended && (int) out.getDataSize() <= maxBytes)
            text = out.toUTF8();
    }
    if (threadShouldExit() || text.isEmpty())
        return;
    const auto n = parse (text);
    if (! n.valid())
        return;
    UserSettings::setString (key ("Latest"), n.latest);
    UserSettings::setString (key ("Url"), n.url);
    UserSettings::setString (key ("NotesKo"), n.notesKo);
    UserSettings::setString (key ("NotesEn"), n.notesEn);
    UserSettings::setBool (key ("Important"), n.important);
    sendChangeMessage();  // (thread-safe: the listeners hear it on the message thread)
}

Notice Service::current() const
{
    Notice n;
    n.latest = UserSettings::getString (key ("Latest"), {});
    n.url = UserSettings::getString (key ("Url"), {});
    n.notesKo = UserSettings::getString (key ("NotesKo"), {});
    n.notesEn = UserSettings::getString (key ("NotesEn"), {});
    n.important = UserSettings::getBool (key ("Important"), false);
    return n;
}

Service::Show Service::show (const juce::String& running) const
{
    if (! enabled())
        return Show::nothing;
    const auto n = current();
    if (! n.valid() || ! isNewer (n.latest, running) || UserSettings::getString (key ("Quiet"), {}) == n.latest)
        return Show::nothing;
    return n.important && UserSettings::getString (key ("BandSeen"), {}) != n.latest ? Show::band : Show::dot;
}

void Service::dismiss()
{
    UserSettings::setString (key ("Quiet"), current().latest);
    sendChangeMessage();
}

void Service::bandSeen()
{
    UserSettings::setString (key ("BandSeen"), current().latest);
    sendChangeMessage();
}
} // namespace flipperplug::update
