// tripper_ui — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "tripper_Text.h"

namespace tripper
{
namespace
{
bool hangul (juce::juce_wchar c) { return (c >= 0xac00 && c <= 0xd7a3) || (c >= 0x1100 && c <= 0x11ff) || (c >= 0x3130 && c <= 0x318f); }
bool gap (juce::juce_wchar c) { return c == ' ' || c == '\n' || c == '\t'; }

// the same text and runs with one character changed (the length stays: the runs' ranges hold)
juce::AttributedString withCharacter (const juce::AttributedString& s, int index, juce::juce_wchar c)
{
    auto text = s.getText();
    text = text.substring (0, index) + juce::String::charToString (c) + text.substring (index + 1);
    juce::AttributedString out;
    out.setJustification (s.getJustification());
    out.setWordWrap (s.getWordWrap());
    out.setReadingDirection (s.getReadingDirection());
    out.setLineSpacing (s.getLineSpacing());
    for (int i = 0; i < s.getNumAttributes(); ++i)
    {
        const auto& a = s.getAttribute (i);
        out.append (text.substring (a.range.getStart(), a.range.getEnd()), a.font, a.colour);
    }
    return out;
}
} // namespace

void layoutWholeWords (juce::TextLayout& out, const juce::AttributedString& source, float width)
{
    auto text = source;
    for (int pass = 0; pass < 200; ++pass)
    {
        out.createLayout (text, width);
        const auto s = text.getText();
        int breakAt = -1;
        for (int i = 1; i < out.getNumLines() && breakAt < 0; ++i)
        {
            const int k = out.getLine (i).stringRange.getStart();
            if (k <= 0 || k >= s.length())
                continue;
            const auto before = s[k - 1], first = s[k];
            const bool inWord = ! gap (before) && ! gap (first) && (hangul (before) || hangul (first));
            const bool loneDot = first == 0x00b7 && k + 1 < s.length() && gap (s[k + 1]);  // " · " at a line's start
            if (! inWord && ! loneDot)
                continue;
            // the last space before it on the line above (a dot: before the word ahead of it)
            const auto above = out.getLine (i - 1).stringRange;
            for (int j = (loneDot ? k - 2 : k - 1); j > above.getStart(); --j)
                if (s[j] == ' ')
                {
                    breakAt = j;
                    break;
                }
        }
        if (breakAt < 0)
            return;
        text = withCharacter (text, breakAt, '\n');
    }
}
} // namespace tripper
