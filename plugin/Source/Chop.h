// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The chop: markers on the sample, and the range (the part being chopped). A marker starts a slice; the slice runs
// to the next marker in the range, or to the range's end. Deleting a marker joins its slice to the one before;
// adding one splits a slice (the new slice starts with the settings of the one it split). Slice n (from 0) is the
// n-th kept marker inside the range, at most 64. Positions are frames of the sample as loaded (its own rate).
// Each marker carries its slice's settings (tune, reverse, level, attack, release, its own scratch pattern) and a
// lock: locked markers stay when the sample is chopped again (hits, beats, lazy chop).
// Skip: a skipped marker starts a part that is not a slice (it runs to the next marker of any kind, or the range's
// end). Slices count only the kept markers (in the range, not skipped), so the pads after a skipped part move up;
// the slice before a skipped part ends at its marker. Markers added inside a skipped part are skipped too, and the
// run of skip markers stays one part (it comes back as a whole). The sample itself is never changed.
// Start and end (0.5.0, the drawer's start · end knobs): each marker remembers where the chop placed it (origin); a
// slice's start is its marker, so moving the start moves the marker, and the slice before it (slices touch) ends
// there too. A slice's end is the next marker (its natural end) plus its own end offset: a trim (-) or an extension
// (+) of this slice only, the next slice staying where it is (레네 F7; the settings can link it to the next slice's
// start instead). A new chop puts every marker at its origin and every end offset at 0. No slice gets shorter than
// minLen, and no end goes past the range.
// Message thread only; the audio thread reads a SliceTable.
#pragma once

#include <juce_core/juce_core.h>
#include <flipper/Engine.h>

namespace flipperplug
{
struct SliceSettings
{
    int tune = 0;            // cents, -2400..2400 (the knob: semitones, shift = cents)
    bool reverse = false;
    float level = 0.0f;      // dB, -60..12
    float attack = 0.0f;     // ms, 0..2000 (0 by default, 0.2.6: the engine's shortest edge is 0.1 ms)
    float release = 0.0f;    // ms, 0..5000 (also the fade where a slice runs out)
    // scratch mode (0.5.0 step 7): this pad's own pattern (flipper::scratch::Shape), -1 = the record row's pick
    int scratch = -1;
    // Flipper 2.0: per-slice 1-knob DJ filter (-1.0 LP .. 0.0 open/bypass .. +1.0 HP)
    float filter = 0.0f;
    bool operator== (const SliceSettings&) const = default;
};

struct Marker
{
    int64_t pos = 0;
    bool locked = false;
    bool skip = false;  // starts a skipped part (not a slice)
    SliceSettings s;
    int64_t origin = 0;     // where the chop (or a hand) placed it: the start knob shows pos - origin
    int64_t endOffset = 0;  // its slice's end, from the next marker: - trims the tail, + plays on past it
};

// dice (0.5.0): a roll of the die (the chooser in flipper/Dice.h); like manual, it leaves the chop bar's tab as it was
enum class ChopMethod : uint8_t { hits, beats, tap, manual, dice };

struct Chop
{
    static constexpr int standardSlices = 64, maxSlices = flipper::Engine::numPads;
    int sliceLimit = standardSlices;
    static constexpr int64_t minGap = 32;  // frames between two markers
    static constexpr double minSliceSeconds = 0.005;  // the shortest slice the start and end knobs leave (5 ms)

    std::vector<Marker> markers;  // sorted, at least minGap apart
    int64_t frames = 0;           // the sample's length
    int64_t rangeStart = 0, rangeEnd = 0;  // [start, end) inside [0, frames)
    ChopMethod method = ChopMethod::hits;
    static constexpr std::array<int, 6> splitCounts { 4, 8, 16, 32, standardSlices, maxSlices };
    int splitCount = 16;
    bool splitGrid = false;
    double sensitivity = 0.5;  // hits, 0..1
    int gridPartsWithoutTempo (double interval) const
    {
        return std::min (sliceLimit, std::max (1, (int) (16.0 / interval + 0.5)));
    }
    double beats = 1.0;        // beats per slice: 0.25 (a 1/16 note) .. 4 (a bar)
    uint32_t seed = 0;         // the die's last roll (0 = never rolled): with chaos and the sample it makes the same chop
    double chaos = 0.0;        // the chaos it was rolled with, 0..1
    double sampleRate = 0.0;   // the sample's (for minLen; 0 = unknown: minGap)
    int64_t minLen() const  // the shortest slice the start and end knobs leave, in frames (at least minGap)
    {
        return std::max<int64_t> (minGap, (int64_t) std::llround (minSliceSeconds * sampleRate));
    }

    // slices: the kept markers (inside the range, not skipped), in order (at most maxSlices)
    int sliceCount() const;
    int slicesThrough (int64_t pos) const;
    int markerOfSlice (int slice) const;   // -1 = none
    int sliceOfMarker (int marker) const;  // -1 = outside the range, skipped or past the last slice
    int64_t sliceStart (int slice) const;
    int64_t sliceEnd (int slice) const;    // the next marker in the range (skipped or not), or the range's end
    int64_t sliceStop (int slice) const;   // where it stops playing: sliceEnd plus its end offset (0.5.0)
    int sliceAt (int64_t pos) const;       // the slice that plays this frame (-1 = none, also inside a skipped part)
    int markerNear (int64_t pos, int64_t within) const;  // the nearest marker within `within` frames (-1 = none)

    // parts: every kept marker in the range starts one, and so does every run of skip markers in a row (one
    // skipped part, however many markers were added inside it); a part runs to the next part or the range's end
    struct Part
    {
        int marker = -1;              // the marker that starts it (a skipped part: the first of its run)
        int64_t start = 0, end = 0;   // sample frames, [start, end)
        bool skip = false;            // a skipped part (not a slice)
        int slice = -1;               // its slice; -1 = skipped, or a kept part past the 64th slice
    };
    std::vector<Part> parts() const;      // in range order
    int markerAt (int64_t pos) const;     // the marker of the part that holds this frame (-1 = outside the range or before its first marker)
    bool skippedAt (int64_t pos) const;   // this frame is inside a skipped part
    int skippedCount() const;             // skipped parts in the range (a run of skip markers is one)
    // the skip markers of the skipped part this marker is in, in order (empty = not a skip marker; a skip marker
    // outside the range: itself)
    std::vector<int> skippedRun (int marker) const;

    // edits (markers stay sorted)
    // the new marker's index (-1 = outside the sample or too close to another); it starts with the settings of the
    // part it splits, and inside a skipped part it is skipped too (the part stays skipped)
    int add (int64_t pos);
    void remove (int marker);
    int move (int marker, int64_t pos);  // stays between its neighbours; returns its index
    // the markers a new chop keeps (locked, and each skipped part's markers and the one that ends it), in order
    std::vector<int64_t> staying() const;
    // a new chop: these positions plus the locked markers and every skipped part (its markers and the one that ends
    // it, so the part stays exactly where it was); positions inside a skipped part in the range are dropped; a
    // position that had a marker keeps its settings. Positions count in the order given (the most wanted first):
    // once the range holds maxSlices slices, the rest in the range are dropped. Every marker starts at its origin,
    // every end offset at 0
    void replaceUnlocked (std::vector<int64_t> positions);
    void setRange (int64_t start, int64_t end);
    void reset (int64_t sampleFrames, double rate = 0.0);   // a new sample: the whole sample, no markers
    void clampEnds();  // every slice's end inside the limits again (after the range or a marker moved)

    // compact text, for the plugin state and undo (version 2: with skip; 3: with each marker's start and end offsets,
    // which 0.4.x reads as version 2 and plays without them)
    juce::String toString() const;
    static Chop fromString (const juce::String&, int64_t sampleFrames, double rate = 0.0);  // reads version 1, 2 and 3
};

// What the audio thread reads: each slice's start, the next marker of any kind and where it stops playing (sample
// frames), its settings, and what the start and end knobs need to move it (the marker before it, the origins).
// Skipped parts are not in it.
struct SliceTable
{
    struct Slice
    {
        int64_t start = 0, next = 0, end = 0;  // end = next + its end offset
        int64_t prev = -1;        // the marker before its own in the range (any kind; -1 = none)
        int64_t origin = 0;       // where its marker was placed
        int64_t nextOrigin = 0;   // the next marker's (the range's end when none)
        int32_t tune = 0;
        uint8_t reverse = 0, nextIsSlice = 0;  // nextIsSlice: the next marker starts the next slice
        int8_t scratch = -1;                   // its own scratch pattern (-1: the record row's pick)
        float level = 0.0f, attack = 0.0f, release = 0.0f, filter = 0.0f;
    };
    int32_t count = 0;
    int64_t frames = 0, rangeStart = 0, rangeEnd = 0, minLen = Chop::minGap;
    double sampleRate = 0.0;
    // the processor's bookkeeping for MIDI moves made on the audio thread (PluginProcessor.cpp, "MIDI")
    uint32_t revision = 0;  // the chop revision it was made from
    uint32_t foreign = 0;   // the last revision that was not MIDI moves written back
    uint32_t midiAck = 0;   // the MIDI moves written back into the chop, up to this one
    std::array<Slice, Chop::maxSlices> slices {};
};

SliceTable makeTable (const Chop&);
// the table's slice starts, end offsets and settings back into the chop (the same slices: a table made from it,
// moved by the trim functions below or set slice by slice)
void applyTable (Chop&, const SliceTable&);

// The start and end knobs' moves on a table (the editor's knobs through the chop, MIDI on the audio thread: the same
// limits). No allocation, any thread.
namespace trim
{
// where slice k's start can go, wanted at `pos` (sample frames): between the marker before it and its own end, no
// slice shorter than minLen, the slice before it (when it ends here) inside the range
int64_t clampStart (const SliceTable&, int k, int64_t pos);
// where slice k can stop, wanted at `end`: at least minLen after its start, at most the range's end
int64_t clampEnd (const SliceTable&, int k, int64_t end);
void moveStart (SliceTable&, int k, int64_t pos);  // clamped; the slice before it (when it ends here) follows
// linked: the next slice's start moves with it (when the next marker starts a slice), otherwise only this end
void moveEnd (SliceTable&, int k, int64_t end, bool linked);
// the nearest zero crossing of the sample (both channels summed) within `window` frames of pos (none: pos)
int64_t zeroCrossing (const float* const* channels, int numChannels, int64_t frames, int64_t pos, int64_t window);
} // namespace trim
} // namespace flipperplug
