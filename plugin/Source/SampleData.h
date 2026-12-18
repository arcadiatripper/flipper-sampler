// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The loaded sample: decoded once, kept as it was (the original is never changed), stored in the plugin state
// as FLAC, and analysed for the UI and the first guesses (hits, tempo, loop or one-shot, drums).
// Everything here runs off the audio thread; a SampleData is immutable once shared.
#pragma once

#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>
#include <flipper/Engine.h>
#include <flipper/Slicer.h>
#include <flipper/Tempo.h>

namespace flipperplug
{
struct Chop;

// min / max per bucket of frames, both channels merged, for drawing the waveform at any zoom
struct Peaks
{
    static constexpr int bucket = 64;
    static constexpr int bucket1 = 512;
    static constexpr int bucket2 = 4096;
    std::vector<float> lo, hi;
    std::vector<float> lo1, hi1;
    std::vector<float> lo2, hi2;
    void build (const flipper::Audio&);
    // min / max over frames [a, b)
    std::pair<float, float> range (int64_t a, int64_t b, const flipper::Audio&) const;
};

struct SampleData
{
    static constexpr double maxSeconds = 600.0;  // longer files are refused (memory, bake times)

    juce::String name;           // file name with its extension
    juce::String path;           // where it was loaded from (shown; the state keeps the audio itself)
    flipper::Audio audio;        // as stored in the state (file rate, 1 or 2 channels)
    juce::MemoryBlock flac;      // audio, lossless (24-bit FLAC; float sources are rounded to 24 bits once, at load)
    std::vector<flipper::slicer::Hit> hits;  // transients, file frames
    std::vector<flipper::tempo::Candidate> tempos;  // loop length candidates, best first
    double nameBpm = 0.0;        // a tempo written in the file name
    bool loopGuess = true, drumsGuess = false;
    Peaks peaks;
    uint64_t id = 0;
    // (0.7.0 loudness) a float file louder than 0 dBFS is stored brought down to peak at 1.0 (24-bit FLAC clipped it):
    // the gain that gives its level back, for the sample's gain or the cell's normalize to carry (not stored)
    float carriedDb = 0.0f;

    double seconds() const { return audio.sampleRate > 0 ? (double) audio.frames() / audio.sampleRate : 0.0; }
    double firstBpmGuess() const;  // the name's tempo, else the best loop candidate (0 for a one-shot)
};

struct LoadResult
{
    std::shared_ptr<const SampleData> sample;
    juce::String error;  // English key for i18n::tr, empty when it worked
};

// Decodes any format JUCE reads (WAV, AIFF, FLAC, Ogg, MP3, plus Core Audio types on the Mac)
using LoadCancelled = std::function<bool()>;
LoadResult loadFile (const juce::File&, const LoadCancelled& cancelled = {});
// From the plugin state (FLAC bytes); name and path are only for display
LoadResult loadFlac (const juce::MemoryBlock& flac, const juce::String& name, const juce::String& path);
// Generated audio (tests): encoded and analysed as a loaded file would be
LoadResult loadAudio (flipper::Audio audio, const juce::String& name, const juce::String& path, const LoadCancelled& cancelled = {});

// (0.7.1, 레네) which of a stereo sample is heard: as it is, its left or its right alone, its middle (L + R) / 2 or its
// side (L - R) / 2; each but stereo is one channel (played the same on both sides), never louder than the sample
enum class Channels { stereo, left, right, mid, side };
constexpr int numChannelModes = 5;
// the sample as heard in that mode: a mono copy with its own hits, peaks and id (the name, the guesses and the gain
// carried over; no FLAC: the project keeps the sample itself). nullptr: the sample itself (stereo, or a mono sample)
std::shared_ptr<const SampleData> heardAs (const SampleData&, Channels);

// the sample at the engine's rate, with its hits, ready for Engine::setSource
std::shared_ptr<const flipper::Source> makeSource (const SampleData&, double engineRate);

// How bright each slice sounds, 0..1, one per slice in order (the pad colours): the "RMS frequency" of the mono mix
// over at most the slice's first 0.5 s, f = fs / 2pi * sqrt (E[(x[n] - x[n-1])^2] / E[x^2]), mapped from 150 Hz .. 6 kHz
// (log) to 0..1; a silent slice (below -60 dB RMS, a noise floor) is 0.5, easing into its colour up to -50 dB.
// Message thread: a few ms for 64 long slices.
std::vector<float> sliceBrightness (const SampleData&, const Chop&);
} // namespace flipperplug
