// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The fx screen's deck (0.6.2, the deck page round 2 and its deck_spec.md): one geometry for every skin, 960 x 338.
// A skin gives only tokens (colours, fonts, a few material kinds); nothing here branches on the skin for a place or a
// size. This file holds the deck's places, the skins' tokens and the painters for the deck's chrome (the background,
// the keys, the switches, the fader panel, the sync card, the footer and the fx pads). The turntable (the 368 x 338
// zone at the left that turns) is recui::Platter (Turntable.cpp), which uses the tokens here.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Fonts.h"
#include "Theme.h"

namespace deck
{
constexpr int width = 960, height = 338;
// the deck's places (deck pixels, from its top-left corner)
// (0.6.3) the middle column: the repeat strip and the filter strip (each 40 tall and its 3 px drop) over the eight pads
// (4 x 2), the fader panel (its cut key at the caption's right), the footer
// (0.7.2) the keys under the turntable and the side column end 20 px higher (at 312): the window's footer (the credit
// at the left, the bug report at the right) runs under the deck as under the sampler; the window stays 639 tall
// (0.7.2, #53) the keys and the side column inside the window's 18 px margins (x 18 .. 942), as every row above
// (0.7.2, 레네: the hold key "palm rest 부분을 침범") the keys under the turntable 2 px higher, to 310: grey's palm rest
// (and black's band, every skin's footer) starts at 615, 4 px under them. (레네: "4x4 부분 칸을 세로로 늘려서") the eight
// pads 20 px taller and the fader panel under them to the same 310: the room the middle column's footer left
inline const juce::Rectangle<int> turntable { 0, 0, 368, 338 }, playKey { 18, 276, 46, 34 }, stopKey { 70, 276, 46, 34 },
    holdKey { 124, 276, 230, 34 }, stripRepeat { 380, 12, 328, 43 }, stripFilter { 380, 62, 328, 43 }, pads { 380, 114, 328, 134 },
    faderPanel { 380, 256, 328, 54 }, cutKey { 442, 260, 50, 18 }, side { 722, 12, 220, 300 };
constexpr int bottom = 310;  // where the deck's controls end (the window's footer row under them)
// the side column (relative to side): the scratch gesture and three captioned switches, then one card: follow the song
// over the cue keys (0.6.3, 레네: the two belong together); "more ▾" at the gesture's caption opens its drawer over the
// three switches
// (레네, after 0.7.2: clean's "곡 따라돌기와 큐놓기, 큐로 돌아가기 이 세개가 점선 박스와 선이 겹쳐서") the three inside the card
// with room: their faces and drops 6 px clear of its edge (clean's dashed line 1 px in), every skin the same
inline const juce::Rectangle<int> cueCard { 0, 197, 220, 103 }, syncCard { 7, 204, 205, 43 }, cueSetKey { 7, 252, 96, 34 },
    cueBackKey { 109, 252, 102, 34 }, moreKey { 144, -2, 76, 16 }, drawer { 0, 0, 220, 300 };  // full right column when open so ‹ back sits cleanly at the top
constexpr int groupTop[4] { 0, 49, 98, 147 };  // (0.7.2: 3 px closer each, for the footer)
constexpr int captionHeight = 12, captionGap = theme::text::captionGap, segHeight = 28;

enum class Kind : uint8_t { clean, black, grey, purple };
Kind kind();  // the skin now (theme::skin)

// the deck's own fonts per role (each skin's merged face: its Latin face with its Hangul face)
using W = flipperfonts::Weight;
juce::Font uiFont (float px, W = W::bold);  // keys, switches, captions, names (the skin's face; Hangul in its Hangul face)
juce::Font numFont (float px, W = W::bold); // numbers: the speed badge, the pad notes (grey: the LCD dots)
juce::Font lcdFont (float px);              // grey's LCD face (the sync card), the others' ui face

// --- the chrome --------------------------------------------------------------------------------------------------
// the deck's background over `deckArea` (where the deck's 960 x 338 lies in g's space): the fill in the deck's phase
// (clean's grain, black's slanted gradient) and its top edge
void paintBackground (juce::Graphics&, juce::Rectangle<float> deckArea);
void paintRules (juce::Graphics&, juce::Rectangle<float> deckArea);  // the two upright rules
// (0.7.2: the deck has no footer of its own: the window's, the sampler's, runs under it)

enum class Icon : uint8_t { none, play, stop, hand, cueSet, cueBack };
struct KeyState
{
    juce::String text;
    Icon icon = Icon::none;
    bool led = false;   // the key has an LED (▶, the hold)
    bool lit = false;   // its LED is on
    bool down = false;  // pressed
    bool hold = false;  // the hold key (its own down style)
    bool cue = false;   // a cue key (the Korean face, smaller)
    bool hover = false; // (0.7.2, #49) under the mouse: its face a step lighter, as every key's
};
void paintKey (juce::Graphics&, juce::Rectangle<float> box, const KeyState&);
int keyIdealWidth (const KeyState&);  // its icon and words with 10 px each side

// a seg's items: they share the width equally (the curve toggle: each as wide as its words + 16)
std::vector<juce::Rectangle<float>> segItems (juce::Rectangle<float> box, const juce::StringArray& labels, bool curve);
int segIdealWidth (const juce::StringArray& labels, bool curve);  // the curve toggle's width
void paintSeg (juce::Graphics&, juce::Rectangle<float> box, const juce::StringArray& labels, int picked, bool curve);
void paintCaption (juce::Graphics&, juce::Rectangle<float> box, const juce::String&);
float captionWidth (const juce::String&);  // (0.7.2, #46) its words' width as paintCaption draws them, after its 4 px indent
void paintSyncCard (juce::Graphics&, juce::Rectangle<float> box, const juce::String& title, const juce::String& line, bool on);
// (0.6.3) the card under follow the song and the cue keys; the gesture drawer's panel; a small pill key (cut, more ▾,
// MIDI learn): lit = held or open, family = its colour (fxslots::Family; -1 none)
void paintCueCard (juce::Graphics&, juce::Rectangle<float> box);
void paintDrawer (juce::Graphics&, juce::Rectangle<float> box);
void paintPill (juce::Graphics&, juce::Rectangle<float> box, const juce::String& text, bool lit, int family, int caret = 0, bool hover = false, bool vinylIcon = false);
// the fader panel: its caption, the ticks, the slot and the cap (value 0..1 along the slot)
void paintFaderPanel (juce::Graphics&, juce::Rectangle<float> panel, const juce::String& caption, float value);
juce::Rectangle<float> faderSlot (juce::Rectangle<float> panel);
// (레네, after 0.7.2: grey's "페이더 컷과 커브 부드럽게 날카롭게가 세로정렬이 안되어있네") the panel's top row: the caption, the
// cut key, the curve's caption and its switch, their letters on this line (from the panel's top; in grey and black the
// cut key a pixel lower, layoutDeck: its words sit high in its face there, over its 2 px drop)
constexpr float faderRowMiddle = 13.0f;
juce::Rectangle<float> faderCaptionBox (juce::Rectangle<float> panel);
juce::Rectangle<float> faderCap (juce::Rectangle<float> panel, float value);

// the fx pads (FxSlots.h places; family: fxslots::Family)
juce::Colour familyHue (int family);
// returns how far the name had to shrink to fit (1: not at all)
float paintFxPad (juce::Graphics&, juce::Rectangle<float> pad, int slot, bool hit, const juce::String& name, const juce::String& note,
                  bool hover = false);  // (0.7.2, #49) hover: under the mouse, a step lighter
// (0.7.2, #25) a deck face's or word's colour by night (its day colour by day): the skin's sampler palette's turn
juce::Colour atNight (juce::Colour day);
const juce::Path& padGlyph (int glyph);  // fxslots::Glyph in a 12 x 12 box, stroked (0.7.2, #55: Icons.h's)
const juce::Path& keyIcon (Icon);        // the keys' icons (0.7.2, #55: Icons.h's 12 x 12 grid; the hand: -40..40 square)

// --- the turntable's tokens ----------------------------------------------------------------------------------------
enum class Shadow : uint8_t { hard, soft, pixel };
enum class Sheen : uint8_t { lines, soft, step };
enum class Arm : uint8_t { sticker, chrome, satin, plastic };
enum class Edge : uint8_t { ink, shade, bevel };
enum class Mat : uint8_t { print, felt, ribs, pixel };
enum class Badge : uint8_t { tag, led, lcd, crt };

struct Look
{
    Kind kind;
    Shadow shadow;
    Sheen sheen;
    bool sheenCore, stepped;  // stepped grooves (purple)
    Arm arm;
    Edge edge;
    bool squareDots, metalRim;
    Mat mat;
    Badge badge;
    juce::Colour ink;
    // the turntable
    juce::Colour wellFill, wellHi, wellLo, rimA, rimB, rimDot, rimLit;
    float rimBand;
    juce::Colour strobe, lampBody, lampRing, matBase, matInk, matMark, matAccent;
    juce::Colour vinylBase, vinylLite;
    float vinylK;
    juce::Colour shellacBase, shellacLite;
    float shellacK, shineGain;
    // labels
    juce::Colour label33, label33b, label45, labelInk, labelInk45, paperBg, paperInk, adapterFill, adapterEdge;
    // the tonearm
    juce::Colour tube, tD, tM, tL, tubeHi, tubeLo, tubeLine, base, baseRing, cw, cwHi, cwRing, shell, shellHi, cart, screw, lift;
    // the badge
    juce::Colour badgeBg, badgeFg, badgeFrame, badgeFrame2, lockOn, lockOff;
};
const Look& look();
bool flat();  // the flat skins (clean, purple): no soft shadow, no gradient shading
} // namespace deck
