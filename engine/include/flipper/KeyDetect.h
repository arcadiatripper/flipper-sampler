// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Key detection (0.5.0): the key a sample is in and how far its tuning sits from A = 440 Hz. Simple and cheap, no
// training; measured on 158 key-labelled loops of 레네's library, where it beat the alternatives tried (other key
// profiles, harmonic summation, a bass and treble split, frame normalisation, a learned profile):
//   1. the mono mix (at most maxSeconds of it), Hann frames of about 0.37 s (8192 at 22.05 kHz: the nearest power of
//      two at other rates), a quarter frame apart
//   2. in each frame, the local maxima of |X| between peakLow and peakHigh that rise over 1 % of the frame's largest
//      bin, each at the frequency a parabola through the log magnitudes of it and its neighbours puts it
//   3. tuning: the circular mean of every peak's cents from A440 (an angle of cents / 100 turns), weighted by its
//      magnitude: -50 .. +50 cents
//   4. chroma: each peak between chromaLow and chromaHigh, its pitch less the tuning, adds sqrt |X| x cos^2 (pi x its
//      distance from the nearest semitone) to that semitone's pitch class; summed over all frames, normalised
//   5. the key: the Pearson correlation of the chroma with the 24 rotations of the Albrecht-Shanahan profiles, minorBias
//      added to every minor key (the library is about 62 % minor); the best three are the candidates, the confidence
//      is the first one's lead over the second
// One step is ours (not in the measured reference, and never true on its 158 files, the least of them at 8.7): a sound
// with nothing tonal in it (noise, a click) has no key. Its strongest bin between chromaLow and chromaHigh
// stands no higher over the median bin there than minContrast (energy-weighted over the frames): unknown.
// Silence, no peaks or a range too short for anything: unknown, never NaN. Any thread; allocates (not the audio
// thread's); the stop function is asked between frames, and a stopped analysis is unknown.
#pragma once

#include "Audio.h"

#include <array>
#include <functional>
#include <string>

namespace flipper::keydetect
{
constexpr double windowSeconds = 8192.0 / 22050.0;  // about 0.37 s
constexpr double maxSeconds = 90.0;                 // a longer range: its first 90 s
constexpr double peakLow = 40.0, peakHigh = 5000.0;  // the peaks found (the tuning reads them all)
constexpr double chromaLow = 60.0, chromaHigh = 1200.0;  // the peaks the chroma counts: chromaLow <= f < chromaHigh
constexpr double peakFloor = 0.01;   // of the frame's largest bin
constexpr double minorBias = 0.04;
constexpr double minContrast = 4.0;

// Albrecht & Shanahan (2013), "The use of large corpora to train a new type of key-finding algorithm"
constexpr std::array<double, 12> majorProfile { .238, .006, .111, .006, .137, .094, .016, .214, .009, .080, .008, .081 };
constexpr std::array<double, 12> minorProfile { .220, .006, .104, .123, .019, .103, .012, .214, .062, .022, .061, .052 };

struct Candidate
{
    int tonic = -1;  // 0 = C .. 11 = B; -1 = none
    bool minor = false;
    double score = 0.0;  // the correlation (+ minorBias for a minor key)
    bool operator== (const Candidate&) const = default;
};

struct Result
{
    bool known = false;                // false: unknown (silence, nothing tonal, stopped)
    std::array<Candidate, 3> top {};   // the best first
    double tuningCents = 0.0;          // -50 .. +50: where the sample sits against A = 440 Hz
    double confidence = 0.0;           // top[0].score - top[1].score
    std::array<double, 12> chroma {};  // the pitch classes, C first, summing to 1 (all 0 when there were none)
    int frames = 0;                    // frames analysed
    int64_t peaks = 0;                 // peaks found (all of them: the tuning's)
    double contrast = 0.0;             // how far the strongest bins stand over the rest (minContrast)
    int fftSize = 0;
};

// the frame for a sample rate: the power of two nearest windowSeconds (8192 at 22.05 kHz, 16384 at 44.1 and 48 kHz)
int fftSizeFor (double sampleRate);

using Stop = std::function<bool()>;
// mono samples (non-finite ones count as 0, the rest are held to ±1000); at most maxSeconds of them are read
Result detect (const float* mono, int64_t frames, double sampleRate, const Stop& stop = {});
// the mono mix of frames [start, end) of every channel (clamped to the audio), at most its first maxSeconds
Result detect (const Audio&, int64_t start, int64_t end, const Stop& stop = {});

// the 24 scores from a chroma: index tonic (major) and 12 + tonic (minor), minorBias included (NaN: a chroma with no
// spread)
std::array<double, 24> scores (const std::array<double, 12>& chroma);

// The key a sample sounds in when it plays `semitones` higher (the key knob: its semitones and cents), its tuning
// carried along: the key nearest to where the sound lands and the cents from it (-50 .. +50; exactly half way goes
// to the key nearer the recording's). Fm at -22 cents two semitones down: D#m at -22 cents; 20 cents further down:
// Em at +40 cents.
struct Sounding
{
    int tonic = -1;  // -1: no key
    bool minor = false;
    double cents = 0.0;
    int steps = 0;   // semitones from the recorded key (the tonic moved by this, mod 12)
};
Sounding soundsIn (int tonic, bool minor, double tuningCents, double semitones);

// "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" (sharps, as the rest of flipper writes them); a minor
// key adds "m" ("F#m"); none: ""
const char* tonicName (int tonic);
std::string keyName (int tonic, bool minor);
inline std::string keyName (const Candidate& c) { return keyName (c.tonic, c.minor); }
} // namespace flipper::keydetect
