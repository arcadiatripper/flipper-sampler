// tripper_ui — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Korean wrapped whole words: JUCE's TextLayout follows the Unicode line breaking rules (UAX #14), which allow a
// break between any two Hangul syllables, so a line could end in the middle of a word ("아 / 무 건반이나"). This lays
// the text out, and where a line starts inside a word that has Hangul in it (or with a lone " · "), turns the last
// space before it into a line break and lays it out again. A word longer than the whole line still breaks inside.
// Measure and draw with the same layout: their line counts agree.
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace tripper
{
void layoutWholeWords (juce::TextLayout& out, const juce::AttributedString& text, float width);
}
