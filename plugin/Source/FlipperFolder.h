// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (레네, after 0.7.3: "녹음이 저장되는데 경로를 바꿀수있게 … .flip도 마찬가지 … 통일") the flipper folder: one place on
// this computer where flipper keeps what it makes, every instance alike (UserSettings "flipperFolder"; none set: the
// default, Music/flipper, as before). Under it: flips/, kits/, recorded/ and (Windows) dropped/.
//   - a folder chosen that is missing or cannot be written now (an unplugged drive): what is saved goes to the default
//     folder, the setting stays as it was and the settings' row says so; it is never changed silently
//   - choosing another folder moves nothing by itself: the settings ask, and moveContents moves only when told to
//     (never over a file: a name already there keeps both, with a number; a failure stops and says which)
// Message thread (the settings, a save, a recording's start).
#pragma once

#include <juce_core/juce_core.h>

namespace flipperplug::folder
{
juce::File defaultFolder();           // Music/flipper (tests: setDefaultForTests)
juce::File chosen();                  // the setting, or the default when none is set
bool isDefault();                     // nothing chosen (or the default chosen)
void choose (const juce::File&);      // the default (or an empty file): the setting removed
bool usable (const juce::File&);      // a folder that is there and can be written (the default: made when missing)
juce::File inUse();                   // chosen() when usable, else the default
bool fellBack();                      // chosen() is not usable now (what is saved goes to the default)
juce::File sub (const char* name);    // inUse()/name: "flips", "kits", "recorded", "dropped"

constexpr const char* parts[] { "flips", "kits", "recorded", "dropped" };

// the files flipper made in `from` (its parts' folders): what a move would take
int countFiles (const juce::File& from);
struct MoveResult
{
    int moved = 0, renamed = 0;  // renamed: moved under another name (one of that name was there)
    juce::String failed;         // empty: all of them; else the first that could not move (it and the rest stay)
};
// each part's files from `from` into `to`'s same part: a rename on the same volume, else a copy, its size checked,
// then the original deleted. Never over a file
MoveResult moveContents (const juce::File& from, const juce::File& to);

void setDefaultForTests (const juce::File&);  // (tests) the default somewhere of their own (empty: Music/flipper)
} // namespace flipperplug::folder
