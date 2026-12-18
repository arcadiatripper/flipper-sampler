// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The record (0.5.0 step 6): the work range as a record on a turntable. The engine (Engine.h) reads the range at the
// platter's speed in the sound mode and engine the pads play in; this file is the turntable itself, without sound:
//   Platter  what turns the record. A motor at 33 1/3 rpm (one turn = 1.8 s of groove, speed 1) that starts and
//            stops over a time (play, stop), a hand that can hold and move the record (the mouse, the host's grab
//            and hand position, MIDI), and a pitch wheel that pushes or pulls it. The hand is relative: it grabs the
//            record where it is and moves it by as much as the hand moves, so the needle never jumps.
//   Fader    how far the record's sound is let through, 0 (closed, the left end) .. 1 (open): a curve from smooth
//            (mixing) to sharp (scratching), a cut-in (where the sound starts), reverse (the "hamster" switch),
//            smoothed under a millisecond so a chop does not click but stays sharp.
// Everything happens frame by frame from inputs given at frames, so a render is the same at any block size, and the
// same inputs give the same sound (a bounce is what was played).
//
// The hand's model: inputs move a target (where the hand puts the record) and the record follows it through a
// critically damped spring at 14 Hz, no faster than handMaxSpeed, 4x (0.5.1: a heavy record. At 40 Hz and 8x a quick
// mouse scrub sounded harsh, 레네 in Logic; no overshoot either way, what the hand does is heard about 11 ms later).
// Each move of the target is spread over the time since the hand's last input (1 to 40 ms), so a controller's
// steps or a mouse's 60 moves a second turn into a smooth motion. Grabbing a turning record stops it within a few
// ms where it is (it does not come back). Let go, the record catches up with the platter in 25 ms at most (a
// slipmat: the platter kept turning under the hand). The motor starts over the start time (at once: full speed on
// the first frame, so a record started with the DAW stays on its grid) and stops like a tape over the stop time
// (the speed falls in a straight line). Below 0.12 of normal speed the sound fades out, gone at 0.02 (a stylus at rest
// makes none): a held record is silent.
//
// MIDI, as the plugin hands it over (a controller's message at its frame):
//   jog     an endless knob: turns, by as much as it says; turning = the hand on it, 120 ms without a message = off
//   touch   an absolute control (touch strip, slider, mod wheel, knob): the hand's place for one source; its first
//           message grabs the record there (no jump), the next ones move it, 120 ms without one lets go
//   wheel   the pitch wheel: -1 .. 1 pushes the speed up (to 2x at the top) or pulls it down (to -1x at the bottom,
//           backwards); its centre is 0
//   hold    a pad or key (or a button): the hand on the record while held
//
// Scratch patterns (0.5.0 step 7, Scratch.h): a pattern's hand drives the platter frame by frame (drive), over the motor
// and the other hands; let go, the record stops where it is and then does what the platter does (a turning platter
// takes it along again within 25 ms).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace flipper::record
{
constexpr double secondsPerTurn = 1.8;    // 33 1/3 rpm: 60 / 33.333
constexpr double handHz = 14.0;           // how closely the record follows the hand (critically damped; 0.5.1, was 40)
constexpr double handMaxSpeed = 4.0;      // the fastest a hand moves it (0.5.1; a pattern's hand goes to maxSpeed)
constexpr double slipPerSecond = 40.0;    // a record let go catches up with the platter at this many x a second
constexpr double pauseSeconds = 0.12;     // an endless knob or a position control that stops sending: let go
constexpr double faderSeconds = 0.0005;   // the fader's smoothing (a chop's edge)
constexpr double quietSpeed = 0.12;       // below this speed the sound fades out
constexpr double restSpeed = 0.02;        // and at this one it is gone (a held record is silent within ms)
constexpr double maxSpeed = 8.0;          // a hand faster than this is held to it
constexpr double sharpWidth = 0.04;       // the sharp curve opens over 4 % of the travel past the cut-in
constexpr double defaultCutIn = 0.02;     // the settings' default: 2 % of the travel from the closed end
constexpr int maxSources = 8;             // position controls and hold buttons told apart

// what a MIDI or screen input does (Engine's Event::Type::record)
enum class Input : uint8_t
{
    jog,        // value: turns (+ = forward)
    touch,      // source (0 .. maxSources - 1), value: the hand's place in turns
    wheel,      // value: -1 .. 1
    hold,       // source, value >= 0.5: held
    drop,       // value: the needle's new place (engine frames of the source; the plugin's needle drop)
    transport,  // value 1: the DAW started, 0: it stopped (the needle's cue, Engine.h)
    release,    // every hand off (a reset)
    cueHere,    // the cue where the needle is now (0.6.0: the deck's "set cue")
    toCue       // the needle back to the cue (0.6.0: "back to the cue"; 5 ms crossfade)
};

// the parameters' side: what the host (or the screen) sets
struct Settings
{
    bool motor = false;           // play: the platter turns
    double startSeconds = 0.0;    // how long the motor takes to reach full speed (0 = at once)
    double stopSeconds = 0.0;     // how long it takes to stop, like a tape (0 = at once: 25 ms)
    bool grab = false;            // the host's (or mouse's) hand on the record
    double hand = 0.0;            // and where it is, in turns (relative: only its moves count)
    double fader = 1.0;           // 0 closed .. 1 open
    double curve = 1.0;           // 0 smooth .. 1 sharp
    double cutIn = defaultCutIn;  // 0 .. 0.5 of the travel
    bool reverse = false;         // open and closed swapped
    // scratch patterns (0.5.0 step 7): the record row's pick (scratch::Shape) and a cycle's length in beats
    int pattern = 0;
    double patternBeats = 1.0;
    // cue mode (0.5.1): while the DAW plays the record is locked to the song from the cue (Engine.h); push: the
    // speed parameter, -1 .. 1 as the pitch wheel (added to it)
    bool sync = false;
    double push = 0.0;
    // the hold (0.6.1, "판 잡기"): while on, the motor is off and the record slows to a stop over brakeStopSeconds; let go,
    // it spins back up over brakeStartSeconds (and a record following the song locks to it again at full speed). The
    // engine's Brake does the same to everything else it plays (the pads)
    bool brake = false;
    double brakeStartSeconds = 0.0, brakeStopSeconds = 0.0;
    bool operator== (const Settings&) const = default;
};

// the fader's level for a position: closed below the cut-in, then over a width that shrinks from the whole travel
// (smooth: a quarter sine, -3 dB at the middle) to 4 % (sharp: almost a switch)
double faderGain (double position, double curve, double cutIn, bool reverse);
inline double faderGain (const Settings& s) { return faderGain (s.fader, s.curve, s.cutIn, s.reverse); }

// the level for a speed: none at rest (up to restSpeed), full from quietSpeed on (a held record makes no sound, a slow
// one fades)
inline double speedGain (double speed)
{
    const double a = std::abs (speed);
    return std::isfinite (a) ? std::clamp ((a - restSpeed) / (quietSpeed - restSpeed), 0.0, 1.0) : 0.0;
}

// A gain that moves to its target in a straight line over a fixed time (the fader's smoothing).
class Ramp
{
public:
    void prepare (double sampleRate, double seconds);
    void reset (double value);
    void set (double target);
    double next()
    {
        if (left > 0)
        {
            value += step;
            if (--left == 0)
                value = target;
        }
        return value;
    }
    double now() const { return value; }
    bool settled() const { return left == 0; }

private:
    double value = 1.0, target = 1.0, step = 0.0;
    int frames = 1, left = 0;
};

class Platter
{
public:
    void prepare (double sampleRate);
    void reset();  // at rest, nothing held, the motor off

    // inputs, at the frame the next step() makes
    void setMotor (bool on, double startSeconds, double stopSeconds);
    void setGrab (bool on, double handTurns);  // the host's grab with the hand's place
    void setHand (double handTurns);           // the host's hand place (moves the record only while grabbed)
    void jog (double turns);
    void touch (int source, double turns);
    void wheel (double amount);
    void setPush (double amount);  // the speed parameter (0.5.1), added to the wheel's
    void settle();                 // let go and at the platter's speed at once (cue mode's return to the song)
    bool pushed() const { return push != 0.0 || pushParam != 0.0; }
    void hold (int source, bool on);
    void releaseAll();

    // one frame on: the record's speed that frame (1 = 33 1/3 rpm, < 0 = backwards)
    double step();
    // one frame on with a pattern's hand on the record: it moves at `speed` (record speeds) this frame (Scratch.h)
    double drive (double speed);
    // the pattern's hand comes off: the record stops where it is, then follows the platter (step)
    void letGo();
    bool driven() const { return driving; }

    double speed() const { return v; }
    double position() const { return p; }  // seconds of groove from where it started (turns * 1.8)
    double turns() const { return p / secondsPerTurn; }
    double motorSpeed() const { return motor; }
    bool motorOn() const { return motorWanted; }
    bool handOn() const;  // a person's hand (not a pattern's: driven)
    // stopped and left alone: step() gives 0 until an input comes
    bool resting() const;
    // (0.6.1) frames until the motor reaches full speed or a hand's pause ends (whichever is first; a large number when
    // nothing is coming): a record following the song locks to it again on that very frame, at any block size
    int framesToSettle() const;

private:
    void take();               // the hand goes on the record: it stops where it is
    void moveBy (double seconds);
    double sr = 48000.0, omega = 0.0, slip = 0.0;
    int pauseFrames = 1;
    // the record
    double p = 0.0, v = 0.0;
    // the motor
    bool motorWanted = false;
    double motor = 0.0, startStep = 1.0, stopStep = 1.0;
    // the pitch wheel's push
    double push = 0.0, pushParam = 0.0;
    double pushNow() const;
    // the hand: its target (goal), the target as it moves there (aim), and its sources
    bool held = false, grabbed = false;
    double goal = 0.0, aim = 0.0, aimStep = 0.0;
    int aimLeft = 0;
    int64_t sinceInput = 1 << 30;
    double handAt = 0.0;  // the host's hand place last seen
    int jogLeft = 0;
    std::array<int, maxSources> touchLeft {};
    std::array<double, maxSources> touchAt {};
    uint32_t holding = 0;
    bool driving = false;  // a pattern's hand (drive)
};
// The hold for what is not the record (0.6.1, "판 잡기"): the pads' sound as if it came off a record a hand holds. Engaged,
// it slows to a stop like a tape over its stop time (at once: 5 ms) and stays silent; let go, it spins back up from where
// it stopped over its start time and then crossfades (5 ms) back to the live sound, so it is back on the song. It keeps the
// last seconds in a ring (prepare allocates it); frame by frame, so any block size gives the same sound. Not engaged it
// passes the sound through untouched.
class Brake
{
public:
    static constexpr double ringSeconds = 8.0;  // a longer hold spins back up from this far back
    void prepare (double sampleRate);           // allocates (not on the audio thread)
    void reset();                               // live, the ring silent
    void set (bool on, double startSeconds, double stopSeconds);  // at the next frame process makes
    void process (float* left, float* right, int n);              // in place
    bool live() const { return state == State::live; }
    double speed() const { return state == State::live ? 1.0 : spd; }

private:
    enum class State : uint8_t { live, braking, rising, joining };
    double read (const std::vector<float>& buf, double at) const;
    double sr = 48000.0, spd = 1.0, downStep = 1.0, upStep = 1.0, r = 0.0;
    int64_t w = 0;  // frames written
    int wi = 0;     // (0.7.4) w % size
    int size = 1, joinLen = 1, joinLeft = 0;
    State state = State::live;
    bool on = false;
    std::vector<float> ringL, ringR;
};
} // namespace flipper::record
