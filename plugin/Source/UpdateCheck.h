// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The update notice (0.6.3, for the beta): once a day, on a thread of its own (never the audio thread), flipper reads a
// small flipper-grain-update.json:
//   { "latest": "0.7.0", "url": "https://github.com/arcadiatripper/flipper/releases/latest",
//     "notes": { "ko": "…", "en": "…" }, "important": false }
// When "latest" is newer than this flipper, the header's dot lights (important: a band across the top, once a version);
// a click on it shows the notice: the version, the notes, "get it" (the browser opens the url) and "stop telling me
// about this version" (quiet until a newer one). It is a plain GET that sends nothing of the person's; no internet, a
// missing file or a bad one shows nothing; it never installs anything and never touches the sound.
// The address stays empty until 레네 says the repository is public (feedUrl below): then nothing is read at all. The
// tests and a person trying it point it at a file or a local server with the environment variable FLIPPER_UPDATE_URL
// (file:///…/update.json or http://localhost:…/update.json). The settings' "update notice: on | off" (this computer) turns
// it off. What was read and what was dismissed are this computer's (UserSettings).
#pragma once

#include <atomic>
#include <mutex>

#include <juce_events/juce_events.h>
#include <juce_core/juce_core.h>

namespace flipperplug::update
{
#if defined(FLIPPER_PUBLIC_UPDATES) && FLIPPER_PUBLIC_UPDATES
inline constexpr const char* feedUrl = "https://github.com/arcadiatripper/flipper/releases/latest/download/flipper-grain-update.json";
#else
inline constexpr const char* feedUrl = "";
#endif
inline constexpr const char* envUrl = "FLIPPER_UPDATE_URL";
inline constexpr double checkEverySeconds = 24.0 * 60.0 * 60.0;

struct Notice
{
    juce::String latest, url, notesKo, notesEn;
    bool important = false;
    bool valid() const { return latest.isNotEmpty(); }
};

// the version numbers: "0.6.3" < "0.7.0" < "0.10.0"; anything that is not a version is never newer
int compareVersions (const juce::String& a, const juce::String& b);
bool isNewer (const juce::String& latest, const juce::String& running);
// update.json's text as a notice (an invalid one: latest empty); the url only when it is https (or a test's http(s)
// on this computer)
Notice parse (const juce::String& json);
juce::String address();  // the feed to read: the test variable's, else feedUrl (empty: none)

// One for every flipper in this process: reads the feed at most once a day on its own thread and tells its listeners
// (on the message thread) when a notice came. The editors hold it (juce::SharedResourcePointer)
class Service final : public juce::ChangeBroadcaster, private juce::Thread, private juce::Timer
{
public:
    Service();
    ~Service() override;
    void checkIfDue (bool force = false);  // message thread: starts a read when the last one is a day old (or forced)
    Notice current() const;                // the last notice read (this computer's, kept between sessions)
    // what the screen shows for this flipper: a dot, the band (important, not yet shown for that version), nothing
    enum class Show { nothing, dot, band };
    Show show (const juce::String& running) const;
    void dismiss();      // "stop telling me about this version": quiet until a newer one
    void bandSeen();     // the band was shown for this version (from now on: the dot)
    bool enabled() const;
    void setEnabled (bool);  // the settings' update notice (this computer)
    bool isReading() const { return isThreadRunning(); }
    void waitForTests (int ms) { waitForThreadToExit (ms); }

private:
    void run() override;
    void timerCallback() override;  // (0.7.0 review) the 6 s in all, on the message thread: a read still going is cancelled
    juce::String readAddress;
    std::atomic<bool> givenUp { false };
    std::mutex streamLock;                      // (0.6.4) the read in progress, so closing can cancel it
    juce::WebInputStream* reading = nullptr;
};
} // namespace flipperplug::update
