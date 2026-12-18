// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (kits) A kit from elsewhere read as flipper's 16 cells: a folder of samples, one WAV of 16 slices, an SFZ. Only
// reading here (which file goes on which cell, with what start, end, volume, pan, pitch and choke); the processor
// decodes the files and puts them in (FlipperProcessor::importKitAsync). Any thread
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <vector>

namespace flipperplug::kitimport
{
static constexpr int numCells = 16;

struct Pad
{
    juce::File file;                 // its sample
    int64_t start = 0, end = -1;     // frames of the file, [start, end) (end -1: to its end)
    float volumeDb = 0.0f, pan = 0.0f, pitch = 0.0f;  // as the kit says (the processor clamps them to the cell's ranges)
    int choke = 0;                   // 0 none, 1 .. 4
    bool reversed = false;           // (0.7.1) the kit plays it backwards: the cell gets the sample reversed (start, end: of the file)
    int cell = -1;                   // its cell (0 .. 15) when the kit says (a folder numbered 1 - 16); -1: the next one
};

struct Read
{
    std::vector<Pad> pads;    // cell 1 first; at most numCells
    juce::StringArray notes;  // what was left out, "name<tab>reason" (FlipperProcessor::cellErrorText), English keys
    juce::String error;       // nothing could be read (an English key); empty when pads holds something
};

// a file or folder this reads as a kit: a folder holding audio files, an .sfz, or a .wav (as 16 slices: only when
// asked to open it as a kit; a dropped .wav goes into a cell as before)
bool isKit (const juce::File&, bool wavAsSlices = false);
Read read (const juce::File&);  // a kit, or one sound (.mxsnd: its sample as the first pad)

// (kits) a Maschine library (an expansion): its folder, or the .nicnt in it; a folder of audio files is a kit instead
bool isLibrary (const juce::File&);
// the library's groups (each a kit to open), by their folder ("Kits" first), then by name; at most 4000
juce::Array<juce::File> kitsIn (const juce::File& library);

// (kits) an MPC expansion (.xpn, a zip): its programs (.xpm, .xtd), by their path in it; one opened: it and the samples
// it names taken out of the zip into cache/<expansion>/ (with their folders; nothing else), then read as a kit
juce::StringArray programsIn (const juce::File& xpn);
Read readExpansionProgram (const juce::File& xpn, const juce::String& entry, const juce::File& cache);

// (exposed for tests) an SFZ note name or number ("c4" = 60, "f#2", "45"); -1 when it is neither
int sfzNote (const juce::String&);
// the order a folder's files go into the cells: by the number they start with, else by name (natural order)
void sortForCells (juce::Array<juce::File>&);
} // namespace flipperplug::kitimport
