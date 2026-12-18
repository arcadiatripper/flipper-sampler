// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Chop to MIDI (0.5.0): the chop as a standard MIDI file, a clip to drop on a DAW track that plays the slices in their
// order at the moments the loop itself reaches them. Slice n (from 1) is note firstNote + n - 1; skipped parts are not
// slices, so they stay empty. The clip starts at the range's start (beat 0) and lasts the range.
//
// Timing: a DAW counts a clip in beats and plays it at its own tempo T, so each note goes on the beat where the loop,
// played with the sound settings it has now, reaches that slice. A second of the sample plays in 1 / ratio seconds
// (resolve (): the whole sample, no slice's tune or keys note, the ratio's limits ×0.125 to ×8 as the voice has
// them), which is T / (60 ratio) beats at T:
//   keep tempo, follow DAW tempo   ratio = T / the sample's BPM, so a second of the sample is (its BPM / 60) beats
//                                  whatever T is: the clip is in the loop's own beats and stays with it at any tempo
//   keep tempo, speed s            ratio = s: the loop takes 1 / s of its time; counted in beats at T now
//   repitch, key k (and cents)     ratio = 2^(k / 12): time and pitch together; counted in beats at T now
// In the last two the loop lasts the same seconds at any DAW tempo while the clip counts beats: after a tempo change
// the clip no longer meets the loop (drag it out again). No tempo from the host: the loop's own tempo as it plays (its
// BPM × ratio), so the clip is in the loop's beats; a sample without a tempo, 120 BPM.
//
// The file: format 0, 960 ticks a beat; the track's name, the tempo T (a DAW that reads it stays at its tempo: the
// beats were counted at it), 4/4, then one note per slice on channel 1 at velocity 127 (the slice at its own level in
// every velocity curve, as the loop plays), from the slice's start to where it stops playing (its end trim or
// extension included). A slice whose note would be past 127 cannot be played by MIDI and is left out. The track ends
// at the range's end, so a DAW that loops the clip loops the range.
//
// No JUCE. Message thread (allocates).
#pragma once

#include "Pad.h"

#include <cstdint>
#include <string>
#include <vector>

namespace flipper::chopmidi
{
constexpr int ticksPerBeat = 960;
constexpr int velocity = 127;
constexpr double fallbackTempo = 120.0;

// how the sample's time turns into the DAW's beats now
struct Timing
{
    double tempo = fallbackTempo;  // BPM the beats are counted at (the host's): the file's tempo
    double beatsPerSecond = 2.0;   // beats one second of the sample (at its own speed) lasts in the loop as it plays
};
Timing timing (const SampleInfo&, double hostBpm);

struct Slice
{
    int64_t start = 0, stop = 0;  // sample frames: where it starts, where it stops playing
};

struct Clip
{
    std::vector<Slice> slices;  // slice 1, 2, ... in order (the kept ones: skipped parts are not slices)
    int64_t rangeStart = 0, rangeEnd = 0;
    double sampleRate = 48000.0;  // the sample's own
    int firstNote = 60;           // pad 1's note
    bool whiteKeys = false;       // (0.6.1) the pads on the white keys only (C, D, E, F, G, A, B from pad 1's note)
    int skipFrom = -1, skipTo = -1;  // (drum) keys the pads go round (the drum cells' zone while it plays): none by default
    Timing timing;
    std::string name;             // the track's name (UTF-8)
};

struct Note
{
    int note = 60;
    int64_t on = 0, off = 0;  // ticks from the clip's start
};

// (0.6.1) the pads on the white keys only: pad n's note from pad 1's (a white key), and back (-1: a black key or below)
int whiteKeyNote (int firstNote, int pad);
int whiteKeyPad (int firstNote, int note);
// (drum) the same with a run of keys [skipFrom, skipTo) the pads go round (all keys or the white ones); no run (skipFrom
// < 0): firstNote + pad, or whiteKeyNote / whiteKeyPad exactly
int keyOfPad (int firstNote, bool whiteKeys, int skipFrom, int skipTo, int pad);
int padOfKey (int firstNote, bool whiteKeys, int skipFrom, int skipTo, int note);
int64_t ticksAt (const Clip&, int64_t frame);  // where a frame of the sample falls in the clip
std::vector<Note> notes (const Clip&);         // in slice order, each at least a tick long; notes past 127 left out
int64_t length (const Clip&);                  // the range in ticks (at least to the last note's end)
std::vector<uint8_t> write (const Clip&);      // the standard MIDI file
} // namespace flipper::chopmidi
