// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Recording into flipper (0.6.4, 레네): a take from the side-chain input (another track) or from flipper's own output (a
// resample, after the rack), started at once or on the next bar while the DAW plays, until stopped or for 1, 2, 4 or 8
// bars at the DAW's tempo. The take becomes a sample only after it stops (a resample never hears itself). Never in an
// offline render, never from automation (no parameter starts it).
// Threads: arm, stop, cancel and take on the message thread (arm allocates the take's room: maxSeconds at the rate);
// feed on the audio thread (no allocation, no lock: the state is an atomic, the frames written one counter).
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <vector>

namespace flipperplug
{
class Recorder
{
public:
    enum class Source : uint8_t { input, output };
    enum class State : uint8_t { idle, armed, recording, finished };
    struct Setup
    {
        Source source = Source::output;
        bool nextBar = false;  // start on the next bar while the DAW plays (else at once)
        int bars = 0;          // 0: until stopped; else that many bars at the DAW's tempo
    };
    struct Transport
    {
        bool playing = false;
        double ppq = 0.0;       // the DAW's beat at the block's first frame (playing)
        double bpm = 0.0;       // 0: none told
        double barBeats = 4.0;  // a bar in quarter notes (the time signature's)
    };
    static constexpr double maxSeconds = 120.0;

    // message thread
    bool arm (const Setup&, double sampleRate);  // false: already busy or no rate
    void stop();    // recording: it ends at the next block (what is in stays); armed: back to idle
    void cancel();  // whatever it was: nothing kept
    State state() const { return (State) st.load(); }
    Setup setup() const { return want; }
    double seconds() const;
    float takePeak() { return peak.exchange (0.0f); }  // the source's loudest since last asked (the meter)
    // (0.7.0) the last take stopped because its room was full (maxSeconds), not by a stop or its bars
    bool filledUp() const { return full.load(); }
    // (0.7.0) while armed for the next bar: whether the DAW plays (the wait is for its play, then its bar)
    bool hostPlays() const { return hostSeen.load(); }
    // a finished take, moved out (back to idle); false: none
    bool take (juce::AudioBuffer<float>& out, double& rate);

    // audio thread: the source's frames this block (each source given once a block; the other one is ignored)
    void feed (Source, const float* left, const float* right, int frames, const Transport&);

private:
    std::atomic<int> st { (int) State::idle };
    std::atomic<bool> stopAsked { false };
    std::atomic<bool> full { false }, hostSeen { false };
    // (0.7.1) the audio thread inside feed: arm waits for it to leave before it writes the take's setup and room (a
    // feed that read "armed" just before a stop and an arm wrote into the room arm was making: TSan)
    std::atomic<bool> inFeed { false };
    std::atomic<float> peak { 0.0f };
    std::atomic<int64_t> written { 0 };
    Setup want;
    double rate = 0.0;
    int64_t target = 0;  // frames to take (audio thread, set as it starts)
    std::vector<float> l, r;
};
} // namespace flipperplug
