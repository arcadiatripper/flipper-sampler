// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Keys mode: one pad played across the keyboard. The base note plays the pad as it is; each note above or below
// is one step. Chromatic: a step is a semitone. With a scale, the steps are the scale's notes counted from the
// pad's own pitch, so consecutive steps walk up the scale (major: 0 2 4 5 7 9 11 12 14 ...).
// Two layouts for a scale: white keys (a piano keyboard: C D E F G A B from a base on C are steps 0..6, black keys
// are silent, like playing every key in C) or every key (pads: each note is the next step). Chromatic uses every key.
#pragma once

#include <array>
#include <cstdint>

namespace flipper::keys
{
enum class Scale : uint8_t
{
    chromatic,
    major,
    minor,
    dorian,
    phrygian,
    mixolydian,
    harmonicMinor,
    majorPentatonic,
    minorPentatonic
};
constexpr int numScales = 9;

struct ScaleDef
{
    const char* name;  // English UI name
    int size;
    std::array<int, 12> steps;
};

inline const ScaleDef& scale (Scale s)
{
    static constexpr std::array<ScaleDef, numScales> defs { {
        { "chromatic", 12, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } },
        { "major", 7, { 0, 2, 4, 5, 7, 9, 11 } },
        { "minor", 7, { 0, 2, 3, 5, 7, 8, 10 } },
        { "dorian", 7, { 0, 2, 3, 5, 7, 9, 10 } },
        { "phrygian", 7, { 0, 1, 3, 5, 7, 8, 10 } },
        { "mixolydian", 7, { 0, 2, 4, 5, 7, 9, 10 } },
        { "harmonic minor", 7, { 0, 2, 3, 5, 7, 8, 11 } },
        { "major pentatonic", 5, { 0, 2, 4, 7, 9 } },
        { "minor pentatonic", 5, { 0, 3, 5, 7, 10 } },
    } };
    const auto i = (size_t) s;
    return defs[i < defs.size() ? i : 0];
}

// (0.7.1) the scale shown k-th in the menus: chromatic, major, minor, harmonic minor, major and minor pentatonic, then
// the church modes; the values (Scale) stay as they are
inline int scaleShownAt (int k)
{
    static constexpr int order[numScales] { 0, 1, 2, 6, 7, 8, 3, 4, 5 };
    return order[k >= 0 && k < numScales ? k : 0];
}

// semitones of the step-th note of the scale from the pad's pitch (step 0 = the pad as it is; negative = below)
inline int semitonesFor (Scale s, int step)
{
    const auto& d = scale (s);
    const int oct = step >= 0 ? step / d.size : -((-step + d.size - 1) / d.size);
    return d.steps[(size_t) (step - oct * d.size)] + 12 * oct;
}

enum class Layout : uint8_t { whiteKeys, everyKey };

constexpr int floorDiv (int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
constexpr bool isWhite (int note)
{
    constexpr bool w[12] { true, false, true, false, true, true, false, true, false, true, false, true };
    return w[note - 12 * floorDiv (note, 12)];
}
// white keys from note 0 up to this note (a black key counts as the white key below it)
constexpr int whiteIndex (int note)
{
    constexpr int i[12] { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
    const int o = floorDiv (note, 12);
    return 7 * o + i[note - 12 * o];
}
constexpr bool usesWhiteKeys (Scale s, Layout l) { return l == Layout::whiteKeys && s != Scale::chromatic; }

// the step a note plays from the base note (false: a black key in the white-key layout)
constexpr bool stepFor (int note, int base, Scale s, Layout l, int& step)
{
    if (! usesWhiteKeys (s, l))
    {
        step = note - base;
        return true;
    }
    if (! isWhite (note))
        return false;
    step = whiteIndex (note) - whiteIndex (base);
    return true;
}

// the note that plays a step (the screen keys send these, so they are the keys to press)
constexpr int noteForStep (int step, int base, Scale s, Layout l)
{
    if (! usesWhiteKeys (s, l))
        return base + step;
    constexpr int n[7] { 0, 2, 4, 5, 7, 9, 11 };
    const int w = whiteIndex (base) + step;
    const int o = floorDiv (w, 7);
    return 12 * o + n[w - 7 * o];
}

constexpr int maxTranspose = 48;  // playable melody notes, in semitones from the root
} // namespace flipper::keys
