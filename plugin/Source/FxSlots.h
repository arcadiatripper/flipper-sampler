// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The 16 fx pads by place (0.6.2, the deck page's round 2): pad i sits at row i / 4, column i % 4 and plays the note
// C1 + i. The rows go by colour: red cut and the fast repeats, teal the tape, yellow the slow repeats and blue the
// filters, violet echo and crush and green the two scratch gestures. A pad either holds one of the rack's pads
// (flipper::fx::Pad) or plays a scratch gesture on the slice on the platter while it is held (chirp, baby). The rack
// keeps all of its pads (the cut on 1/8 and 1/16 stay in the engine, no pad plays them now), so a project's sound and
// the engine's tests do not change: only which key plays which pad. The processor's note map, the screen's grid and
// the tests read this one table.
#pragma once

#include <cstdint>
#include <flipper/Rack.h>
#include <flipper/Scratch.h>

namespace fxslots
{
enum class Family : uint8_t { red, yel, teal, blue, vio, grn };
enum class Glyph : uint8_t { cut, roll, brake, rew, half, rev, lp, hp, echo, crush, chirp, baby, gate };
// (0.6.3) the notes that drive a touch strip instead of a pad: the repeat strip to a step, the filter strip to a side
enum class Strip : uint8_t { none, repeat, lowpass, highpass };

struct Slot
{
    const char* name;  // in English ("cut", "1/8", … the translation table's "fx pad" words)
    Family family;
    Glyph glyph;
    int rackPad;  // flipper::fx::Pad, or -1: a scratch gesture
    int shape;    // flipper::scratch::Shape when rackPad < 0
    Strip strip = Strip::none;  // (0.6.3) its note drives this strip (the rack's pad no longer plays from it)
    int step = -1;              // the repeat strip's step (flipper::fx::repeatBeats)
};

constexpr int count = 16;
using P = flipper::fx::Pad;
using S = flipper::scratch::Shape;
inline constexpr Slot slots[count] {
    { "cut", Family::red, Glyph::cut, (int) P::cut, -1 },
    { "1/8", Family::red, Glyph::roll, (int) P::stutter8, -1, Strip::repeat, 3 },
    { "1/16", Family::red, Glyph::roll, (int) P::stutter16, -1, Strip::repeat, 4 },
    { "1/32", Family::red, Glyph::roll, (int) P::stutter32, -1, Strip::repeat, 5 },
    { "stop", Family::teal, Glyph::brake, (int) P::stop, -1 },
    { "back", Family::teal, Glyph::rew, (int) P::back, -1 },
    { "half", Family::teal, Glyph::half, (int) P::half, -1 },
    { "rev", Family::teal, Glyph::rev, (int) P::rev, -1 },
    { "1/2", Family::yel, Glyph::roll, (int) P::stutter2, -1, Strip::repeat, 1 },
    { "1/4", Family::yel, Glyph::roll, (int) P::stutter4, -1, Strip::repeat, 2 },
    { "LP", Family::blue, Glyph::lp, (int) P::lowpass, -1, Strip::lowpass },
    { "HP", Family::blue, Glyph::hp, (int) P::highpass, -1, Strip::highpass },
    { "echo", Family::vio, Glyph::echo, (int) P::echo, -1 },
    { "crush", Family::vio, Glyph::crush, (int) P::crush, -1 },
    { "chirp", Family::grn, Glyph::chirp, -1, (int) S::chirp },
    { "gate", Family::red, Glyph::gate, (int) P::cut16, -1 },
};

inline const Slot& at (int i) { return slots[i < 0 ? 0 : (i >= count ? count - 1 : i)]; }

// (after 0.7.3, 레네: "건반은 정렬만 해놔. 기능 빼지말고") each slot's note, as steps over the zone's first (C1): the
// repeats slowest first, then cut and the filters, then the tape, echo, crush and the scratch gestures as before.
// 1/2 C1, 1/4 C#1, 1/8 D1, 1/16 D#1, 1/32 E1, chirp F1, LP F#1, HP G1. The visible deck pads follow in
// screen order: stop G#1, back A1, half A#1, rev B1, echo C2, crush C#2, cut D2, gate D#2.
inline constexpr int noteOffset[count] { 14, 2, 3, 4, 8, 9, 10, 11, 0, 1, 6, 7, 12, 13, 5, 15 };
inline int noteOf (int slot) { return noteOffset[slot < 0 ? 0 : (slot >= count ? count - 1 : slot)]; }
inline int slotOfNote (int offset)  // the slot a step over C1 plays (-1: none)
{
    for (int i = 0; i < count; ++i)
        if (noteOffset[i] == offset)
            return i;
    return -1;
}

// the fx screen's eight pads, left to right and top to bottom: the four tape moves, then echo, crush, cut and gate (1/16)
constexpr int deckCount = 8;
inline constexpr int deckSlots[deckCount] { 4, 5, 6, 7, 12, 13, 0, 15 };
inline bool isScratch (int i) { return i >= 0 && i < count && slots[i].rackPad < 0; }
// the place of a rack pad (-1: no pad plays it)
inline int slotOfRackPad (int pad)
{
    for (int i = 0; i < count; ++i)
        if (slots[i].rackPad == pad)
            return i;
    return -1;
}
// the rack's lit pads (bit n = fx::Pad n) as places (bit i = pad i)
inline uint32_t slotsOfRackBits (uint32_t rack)
{
    uint32_t out = 0;
    for (int i = 0; i < count; ++i)
        if (slots[i].rackPad >= 0 && ((rack >> slots[i].rackPad) & 1u) != 0)
            out |= 1u << i;
    return out;
}
} // namespace fxslots
