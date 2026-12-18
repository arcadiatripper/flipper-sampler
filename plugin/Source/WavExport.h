// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#pragma once
#include "DrumKit.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace flipperplug::files
{
// Non-RT only. A new take has a unique name even with several instances finishing in one second.
juce::File saveTake (const juce::File& folder, const juce::String& baseName, const juce::AudioBuffer<float>& take, double sampleRate);

// Each cell is written once. Build the sliced file from the staged PCM, then publish the folder in one operation.
class KitWavExport
{
public:
    KitWavExport (const juce::File& into, const juce::String& name, double sampleRate);
    bool add (int index, const juce::String& name, const float* left, const float* right, int64_t frames,
              const std::atomic<bool>& alive);
    juce::File finish (const std::atomic<bool>& alive, juce::String& error);

private:
    juce::String baseName;
    juce::File destination;
    juce::TemporaryFile stage;
    double rate;
    std::array<juce::File, DrumKit::numCells> paths;
    std::array<int, DrumKit::numCells> lengths {};
    int slot = 0;
};
} // namespace flipperplug::files
