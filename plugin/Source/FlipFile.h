// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// A flip file (.flip): a whole flip in one file, the sample inside, so it opens anywhere (another project, another
// computer, later the standalone app). docs/FLIP_FORMAT.md has the full description.
//
// Layout (numbers little-endian):
//   "FLIP"  uint16 format (1)  uint16 0
//   then sections to the end of the file, each:  char[4] id  uint32 flags  uint64 size  size bytes
// Section flags: bit 0 needed (a reader that does not know the section refuses the file), bit 1 copy (a writer that
// does not know the section keeps it when it saves the flip again; without it the section is dropped).
// Sections of format 1: "INFO" (XML: the flip's name, what made it, the sample's name), "STAT" (XML: the plugin state
// without the sample), "SMPL" (the sample as FLAC). Later versions add sections (a cover picture, effects, more
// samples, a waveform preview) and old readers skip them; the format number changes only if this layout itself does.
#pragma once

#include <juce_core/juce_core.h>
#include <optional>

namespace flipperplug
{
struct FlipFile
{
    static constexpr int format = 1;
    static constexpr uint32_t needed = 1, copy = 2;
    static constexpr const char* extension = ".flip";

    struct Section
    {
        juce::String id;  // 4 ASCII characters
        uint32_t flags = 0;
        juce::MemoryBlock data;
    };
    std::vector<Section> sections;

    const Section* find (const juce::String& id) const;
    void set (const juce::String& id, juce::MemoryBlock data, uint32_t flags = 0);  // replaces a section of that id
    void setText (const juce::String& id, const juce::String& utf8Text, uint32_t flags = 0);
    juce::String text (const juce::String& id) const;  // a section as UTF-8 text ("" = none)

    juce::MemoryBlock toMemory() const;
    bool write (const juce::File&) const;  // through a temporary file, so a failed write leaves the old file

    // reads a flip; an error is an English key for the screen (i18n): "not a flip file", "the flip is damaged",
    // "this flip was made with a newer flipper. update flipper to open it" (a newer format, or a needed section this version does not know)
    static std::optional<FlipFile> read (const void* data, size_t size, const juce::StringArray& knownIds, juce::String& error);
    static std::optional<FlipFile> read (const juce::File&, const juce::StringArray& knownIds, juce::String& error);
};
} // namespace flipperplug
