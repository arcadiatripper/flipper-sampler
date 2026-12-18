// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Settings of the person on this computer, shared by every flipper in every project (the plugin state holds what
// belongs to one track): the one-time hints already shown, the pond's look, the MIDI map new flippers start with.
// FLIPPER_SETTINGS_FOLDER selects the matching product folder below Application Support or AppData.
#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace flipperplug
{
namespace UserSettings
{
bool getBool (const juce::String& key, bool fallback);
void setBool (const juce::String& key, bool value);  // written at once
int getInt (const juce::String& key, int fallback);
void setInt (const juce::String& key, int value);
juce::String getString (const juce::String& key, const juce::String& fallback);
void setString (const juce::String& key, const juce::String& value);
void useFolderForTests (const juce::File&);  // before the first use
uint64_t revision();  // bumped on every write (lets 30 Hz UI polling cache reads lock-free)
} // namespace UserSettings
} // namespace flipperplug
