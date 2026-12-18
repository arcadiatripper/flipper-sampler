// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (0.7.1, 레네) A bug report written in the plug-in: its words, the technical facts (shown whole before anything goes),
// sent only when the reporter presses send, to one form (the constants below), else copied and the form opened in the
// browser to paste it, or saved as a file. Nothing goes on its own, and nothing else in flipper calls the network
// but the update check. Never a sample, a path or a name: scrub() takes them out of everything that goes.
#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <array>
#include <functional>

class FlipperProcessor;

namespace flipperplug::report
{
// where reports go: a form's POST address, its page (for the fallback, with the fields filled in) and its five fields
// in order (what happened, what was expected, repeatable, technical info, contact). Empty: not set yet (send falls
// back at once: copy, then the file)
struct Form
{
    juce::String post, view;
    std::array<juce::String, 5> entries;
    bool ready() const;
};
const Form& form();  // the constants block (BugReport.cpp)

// the three answers to "can you make it happen again?", as the form's choices
enum class Repeat { notSaid = -1, yes, no, sometimes };
juce::String repeatChoice (Repeat);  // the form's own words: 네 / 아니오 / 가끔

struct Fields
{
    juce::String what, expected, contact;
    Repeat repeat = Repeat::notSaid;
    bool withInfo = true;
    juce::String info;  // the technical facts, as shown
};

// takes out what is personal: the home folder becomes "~", every other folder "…", a file's name only its length and
// its extension ("…/(23 letters).wav"); the computer's and the user's names wherever they appear
juce::String scrub (const juce::String&);

// the facts about this flipper and its host, scrubbed (message thread)
juce::String technicalInfo (const FlipperProcessor&);

// the whole report as one text (copied, saved, and what the form gets)
juce::String compose (const Fields&);

// the form's page with the fields filled in, no longer than maxLength (the technical info left out first, then the
// words cut); an empty URL when the form is not set
juce::URL prefilled (const Form&, const Fields&, int maxLength = 1900);

struct Result
{
    bool sent = false;
    juce::String why;  // English key when it was not sent
};
// posts the fields (blocking: a worker thread's); sent on a 2xx answer (redirects not followed: a sign-in is a 3xx)
Result sendNow (const Form&, const Fields&, int timeoutMs = 10000);
// sendNow as a job of the pool (the processor's: it waits for it before the plug-in goes); done on the message thread
void send (juce::ThreadPool&, const Form&, const Fields&, std::function<void (Result)> done);
} // namespace flipperplug::report
