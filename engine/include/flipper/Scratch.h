// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Scratch patterns (스크래치 따라 하기, 0.5.0 step 7): the famous scratches played with one pad. A pattern is a hand
// on the record and a hand on the fader, each moving by a fixed shape over one cycle (1/2 beat, 1 beat, 2 beats or a
// bar at the DAW's tempo), over and over while the pad is held. The record (Record.h, the engine's deck) does the
// rest: the needle goes to the slice the pad plays (its start is the sticker, where every push starts), the record
// is read at the hand's speed in the sound's own mode and engine, and the fader lets it through by the fader
// settings' curve and cut-in.
//   hand   where the hand has the record over the cycle: 0 (the slice's start) .. 1 (as far as the stroke goes), in
//          moves over parts of the cycle (smooth: a cosine, as a hand pushes and slows; even: one speed with short
//          turns); between moves the hand holds the record still. Every shape ends where it started.
//   fader  where it is open over the cycle (spans that may run past either end), or a gate on the DAW's 16ths (the
//          transformer). The hand on the fader takes faderTravelSeconds from closed to open, centred on each edge.
// The stroke (how far a push goes, in seconds of groove) is the slice's own length at speed 1, kept between 0.35 and
// 1.4 cycles, times the shape's reach and the hit: the hardest hit pushes all of it, the softest 30 %; no push is
// faster than maxSpeed. A pattern starts on the DAW's grid (Engine::setBeat): the 16th nearest the hit; a hit just
// before it waits for it, a hit just after it joins in time (the pattern as if it had started on the 16th).
// The shapes are data (shapeDef); a new one goes at the end (projects keep a shape by its number).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace flipper::scratch
{
enum class Shape : uint8_t { baby, forward, chirp, tear, transformer, flare, twoClickFlare, crab };
constexpr int numShapes = 8;
constexpr Shape defaultShape = Shape::baby;

// one cycle (push and pull) in beats: 1/2 beat, 1 beat, 2 beats, a bar (4 beats)
constexpr std::array<double, 4> lengths { 0.5, 1.0, 2.0, 4.0 };
constexpr int numLengths = 4, defaultLength = 1;
inline double lengthBeats (int i) { return lengths[(std::size_t) (i < 0 ? 0 : (i >= numLengths ? numLengths - 1 : i))]; }

constexpr double gridBeats = 0.25;             // patterns start on the DAW's 16ths
constexpr double faderTravelSeconds = 0.003;   // a fader click: closed to open
constexpr double maxSpeed = 7.5;               // the fastest push (record speeds; the platter holds a hand to 8)
constexpr double minStroke = 0.35, maxStroke = 1.4;  // the stroke, in cycles (seconds of groove a cycle's seconds)
constexpr double softest = 0.3;                // the softest hit's share of the stroke

enum class Ease : uint8_t { smooth, even };
struct Move
{
    float from = 0.0f, to = 1.0f;  // the part of the cycle (0 .. 1)
    float x0 = 0.0f, x1 = 0.0f;    // the hand from .. to (0 .. 1 of the stroke)
    Ease ease = Ease::smooth;
};
struct Span
{
    float from = 0.0f, to = 0.0f;  // the fader open from .. to (may be < 0 or > 1: it wraps)
};
struct Def
{
    const char* name = "";  // as on the screen, in English in every language
    std::array<Move, 4> moves {};
    int numMoves = 0;
    std::array<Span, 5> open {};
    int numOpen = 0;
    bool alwaysOpen = false;
    float gateBeats = 0.0f, gateFrom = 0.0f, gateTo = 0.0f;  // > 0: open in each gate from .. to (fractions of it)
    float reach = 1.0f;  // the stroke against the slice's
};

const Def& shapeDef (Shape);
inline const Def& shapeDef (int i) { return shapeDef ((Shape) (i < 0 || i >= numShapes ? 0 : i)); }
inline const char* name (Shape s) { return shapeDef (s).name; }

// the hand's place at u (0 .. 1 through the cycle, wrapped): 0 .. 1 of the stroke
double hand (const Def&, double u);
// the steepest the hand moves: stroke lengths a cycle (for the speed limit)
double steepest (const Def&);
// how far the fader is open at u (0 closed .. 1 open): cycleBeats for the gates, travel: the fader's travel time as a
// share of the cycle
double fader (const Def&, double u, double cycleBeats, double travel);
// the fader's edges over the cycle (opening: up = true), in order, for tests and pictures; returns how many
int edges (const Def&, double cycleBeats, std::array<double, 40>& at, std::array<bool, 40>& up);

// the stroke in seconds of groove: the slice's length at speed 1 (sliceSeconds) kept to minStroke .. maxStroke cycles,
// times the shape's reach and the hit (strength 0 .. 1: softest .. all of it), no faster than maxSpeed
double stroke (const Def&, double sliceSeconds, double cycleSeconds, double strength);

// where a pattern hit at `beat` (the DAW playing) starts: the nearest 16th. At or after the hit: in `wait` beats, from
// the cycle's start; before it (a late hit): now, `into` beats into the cycle
struct Start
{
    double wait = 0.0, into = 0.0;
};
Start startAt (double beat);
} // namespace flipper::scratch
