// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Loop tempo and first guesses about a sample (port of proto/flipper/tempo.py). A loop that was cut on the bar
// holds whole bars, so its length gives a few candidate tempos (1, 2, 4, 8 or 16 bars of 4/4 in 60–200 BPM);
// each is scored by onset strength on its 8th-note grid, times a gentle preference for 75–150 BPM.
// Everything here is a suggestion the user can overwrite.
#pragma once

#include "Audio.h"

#include <string>

namespace flipper::tempo
{
struct Candidate
{
    double bpm = 0.0;
    int bars = 0;
    double score = 0.0;
};

std::vector<Candidate> candidates (int64_t frames, double sr, int beatsPerBar = 4);
// best first; empty when no candidate fits
std::vector<Candidate> estimate (const Audio&, int beatsPerBar = 4);
// same as estimate(), reusing precomputed novelty flux from slicer::novelty
std::vector<Candidate> estimateFrom (int64_t frames, double sr, std::vector<double> flux, int beatsPerBar = 4);

// "93" in "hurrylove_93_D.wav", "90 BPM", "bpm120": a tempo written in the file name (0 = none)
double bpmFromName (const std::string& fileName);
bool guessLoop (int64_t frames, double sr, const std::string& fileName);  // false = one-shot
bool guessDrums (const std::string& path);  // the file name and its two parent folders
} // namespace flipper::tempo
