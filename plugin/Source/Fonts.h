// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
// Bundled UI fonts, SIL OFL 1.1, see assets/fonts/README.md:
//   "flipper ui"        Fredoka (Latin) + NanumSquareRound (Hangul) merged per weight: the 버터 (clean) skin, the logo
//   "flipper black"     Barlow Condensed + Do Hyeon: the black skin
//   "flipper grey"      Barlow + IBM Plex Sans KR: the grey skin; "flipper grey lcd" DotGothic16 + Neo둥근모 for its values
//   "flipper purple"    Jersey 15 (drawn 128 %) + Galmuri11: the purple skin
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace flipperfonts
{
// medium = Fredoka 400 + Nanum R (captions, hints), semibold = Fredoka 600 + Nanum B (most text),
// bold = Fredoka 700 + Nanum EB (logo, pad numbers, values) (0.7.2, #54: were 500 + R, 600 + B, 700 + B)
enum class Weight { medium, semibold, bold };

// the font families; a family with fewer weights gives its nearest one
enum class Family { ui, black, grey, greyLcd, purple };

juce::Typeface::Ptr typeface (Weight);  // "flipper ui"
juce::Typeface::Ptr typeface (Family, Weight);
juce::Typeface::Ptr regular();  // semibold: what the old regular / bold pair maps to
juce::Typeface::Ptr bold();

// cssPx = CSS font-size (the em), as in the design mock
juce::Font get (float cssPx, Weight);
juce::Font get (float cssPx, bool bold = false);  // semibold or bold
juce::Font get (Family, float cssPx, Weight);
} // namespace flipperfonts
