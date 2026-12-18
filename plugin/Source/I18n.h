// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// UI language (English / 한국어). English is the key; tr() returns the Korean text when Korean is on.
#pragma once

#include <juce_core/juce_core.h>

namespace i18n
{
bool korean();
void setKorean (bool);
juce::String tr (const juce::String& english);  // unknown keys come back unchanged
// a word Korean says differently in one place (the play row's "play" is 치기, the record's 재생): looked up as
// "context|english" first, then as the word alone
juce::String tr (const juce::String& english, const char* context);
// (0.7.1, 레네) an icon key's tip: its name, then what it does ("magnet: ...", "자석: ...")
juce::String iconTip (const juce::String& name, const juce::String& does);
// tests (0.5.1): every English key asked for in Korean that the table has no Korean for, since the last clear
void clearMisses();
juce::StringArray misses();
// the table's Korean words (the check that they read as Korean)
std::vector<std::pair<juce::String, juce::String>> entriesForTests();
juce::StringArray repeatedKeysForTests();
// (0.7.2) the Korean words for this English in either language (a width kept for both: the wider one)
juce::String koreanOf (const juce::String& english, const char* context = nullptr);  // (0.7.2) English keys the table was given twice (the second wins: a bug)
} // namespace i18n
