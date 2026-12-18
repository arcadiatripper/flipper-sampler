// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#pragma once
#include <juce_core/juce_core.h>
#include <functional>

namespace flipperplug::files
{
// Non-audio threads only. Stage on the target volume, never append directly to a take or project.
juce::File stagingFile (const juce::File& target);

// Only the no-replace operation is suitable for names chosen automatically. On failure the caller
// still owns the staged item. No cross-volume copy or delete-and-retry after a failed rename.
bool publishNew (const juce::File& staged, const juce::File& target);

// For an explicitly chosen project/preset. Verify the write and flush before replacing the last good file.
bool writeReplacement (const juce::File& target, juce::int64 bytes, const std::function<bool (juce::OutputStream&)>& write);
bool replace (const juce::File& target, const void* data, size_t size);
bool replaceText (const juce::File& target, const juce::String& text);
} // namespace flipperplug::files
