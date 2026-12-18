// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (0.7.2, #55) every sign in one table, one grammar: a 12 x 12 grid, strokes theme-wide iconStroke (1.75 units, scaled
// with the box: 1.46 px in a 10 px sign), curved joins and round ends, fills only for dots, arrow heads and solid
// blocks. clean, grey and black draw them as vectors; purple draws them on its cells (the 12 x 12 grid in whole
// pixels), header included, except its 7 x 7 header icons (theme::pixelIcon), which stay purple's own drawing.
// Not in the table: the deck's hand (a picture: Deck.cpp), the carets and steppers (theme::listCaret, stepArrow).
// The one exception (레네, after 0.7.2: the thin magnet "자석처럼 안보여서"): the key's magnet in clean, grey and black is
// 0.7.1's heavy horseshoe (Widgets.cpp, paintGlyph); the table's magnet is purple's cells.
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace icons
{
constexpr float grid = 12.0f, stroke = 1.75f;  // the iconStroke: 1.75 at 12

enum class Id : uint8_t
{
    // the header (vectors outside purple)
    undo, redo, ask, gear, sun, moon, bang, folder,
    // the keys' signs
    play, stop, hold, scissors, rechop, normalize, record, magnet, reverse, skip, stereo, stereoOn,
    // the deck's cue keys
    cueSet, cueBack,
    // the fx pads (fxslots::Glyph order) and the 16-pad grid's gate
    fxCut, fxRoll, fxBrake, fxRew, fxHalf, fxRev, fxLowpass, fxHighpass, fxEcho, fxCrush, fxChirp, fxBaby, fxGate,
    // the rack's slots (fxui order: filter, punch, distort, crush, tape, chorus, noise, echo, space, all)
    slotFilter, slotPunch, slotDistort, slotCrush, slotTape, slotChorus, slotNoise, slotEcho, slotSpace, slotAll,
    // (#71) the scratch hint's arrows
    arrowLeft, arrowRight,
    count
};

struct Glyph
{
    juce::Path stroke, fill;  // on the 12 x 12 grid
};

const Glyph& get (Id);
// the sign in the box (its middle, as large as the box's smaller side allows), in the skin's grammar
void draw (juce::Graphics&, Id, juce::Rectangle<float> box, juce::Colour);
// purple's cells: row y, bit x on (the stroked sign covers the cell's middle)
const std::array<uint16_t, 12>& cells (Id);
} // namespace icons
