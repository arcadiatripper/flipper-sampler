// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (0.7.1, 레네: "어도비처럼") After flipper went down with its host, the next time it opens it asks whether to report it.
// No crash catching (no signal or exception handlers: they would fight the host's own): each process that opens a
// flipper leaves a small marker (its pid, when, the version, the host) and its recent events (the bug report's
// facts, written on the message thread every few seconds when they changed, never from the audio thread); the last
// flipper closing takes both away. A marker whose process is gone means that session ended abruptly (a crash, or a
// force quit: the same to us). Several flippers in several hosts at once: each process its own marker.
// macOS: a host's crash report from then (~/Library/Logs/DiagnosticReports, read only) adds the crashed thread's frames
// inside flipper and the exception, nothing else. TODO (Windows build): the same with its crash dumps' folder.
#pragma once

#include <juce_core/juce_core.h>
#include <optional>

class FlipperProcessor;

namespace flipperplug::session
{
// message thread: a flipper made / gone (the first writes the marker and looks for an abrupt end before; the last
// takes the marker and the events away)
void opened (FlipperProcessor&);
void closed (FlipperProcessor&);

// a session before this one that ended abruptly: its facts and events as it last wrote them, and the crash report's
// frames when there is one
struct Past
{
    juce::Time started;
    juce::String version, host, facts;
    juce::String report() const;  // the technical info the bug report shows for it
};
// the past session to ask about, once in this process (taken when asked); none when there is none or "don't ask again"
std::optional<Past> takePrompt();
bool neverAsk();
void setNeverAsk (bool);  // (a setting: this computer's)

void flushNow();  // the events written now (the timer does it every 2 s when they changed)
void lookBackForTests();  // look for an abrupt end again (the first flipper does it once)

// where the markers are (tests: a folder of their own, set before the first flipper)
juce::File folder();
void setFolderForTests (const juce::File&);
bool alive (int pid);  // a process with this pid runs
int processId();       // this process's pid

// (macOS) the crashed thread's frames inside flipper and the exception from a crash report (.ips); empty when the
// report is not one of a process that had flipper loaded. Nothing else of it: no path, no name, no device
juce::String trimCrashReport (const juce::String& ips);
// the newest crash report written between from and to (+ 1 hour) that has flipper in it, trimmed; empty when none
juce::String findCrash (juce::Time from, juce::Time to, const juce::File& reports);
} // namespace flipperplug::session
