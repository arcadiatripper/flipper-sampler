// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Fonts.h"
#include "BinaryData.h"

namespace flipperfonts
{
namespace
{
juce::Typeface::Ptr load (const char* data, int size) { return juce::Typeface::createSystemTypefaceFor (data, (size_t) size); }
} // namespace

juce::Typeface::Ptr typeface (Weight w) { return typeface (Family::ui, w); }

juce::Typeface::Ptr typeface (Family f, Weight w)
{
    using namespace BinaryData;
    // loaded once, on first use (an engine skin's fonts only when that skin is first drawn)
    switch (f)
    {
        case Family::black:
        {
            static const juce::Typeface::Ptr faces[] { load (flipperblackmedium_ttf, flipperblackmedium_ttfSize),
                                                       load (flipperblacksemibold_ttf, flipperblacksemibold_ttfSize),
                                                       load (flipperblackbold_ttf, flipperblackbold_ttfSize) };
            return faces[(size_t) w];
        }
        case Family::grey:
        {
            static const juce::Typeface::Ptr faces[] { load (flippergreymedium_ttf, flippergreymedium_ttfSize),
                                                       load (flippergreysemibold_ttf, flippergreysemibold_ttfSize),
                                                       load (flippergreybold_ttf, flippergreybold_ttfSize) };
            return faces[(size_t) w];
        }
        case Family::greyLcd:
        {
            static const juce::Typeface::Ptr face = load (flippergreylcdregular_ttf, flippergreylcdregular_ttfSize);
            return face;
        }
        case Family::purple:
        {
            // the pixel faces have one text weight: medium and semibold draw regular (the page sets them to 400)
            static const juce::Typeface::Ptr faces[] { load (flipperpurpleregular_ttf, flipperpurpleregular_ttfSize),
                                                       load (flipperpurplebold_ttf, flipperpurplebold_ttfSize) };
            return faces[w == Weight::bold ? 1 : 0];
        }
        case Family::ui:
        default:
            break;
    }
    static const juce::Typeface::Ptr faces[] { load (flipperuimedium_ttf, flipperuimedium_ttfSize),
                                               load (flipperuisemibold_ttf, flipperuisemibold_ttfSize),
                                               load (flipperuibold_ttf, flipperuibold_ttfSize) };
    return faces[(size_t) w];
}

juce::Typeface::Ptr regular() { return typeface (Weight::semibold); }
juce::Typeface::Ptr bold() { return typeface (Weight::bold); }

juce::Font get (Family f, float cssPx, Weight w)
{
    // point height = the em, so 13.5 here is 13.5 px CSS
    return juce::Font (juce::FontOptions().withTypeface (typeface (f, w)).withPointHeight (cssPx));
}

juce::Font get (float cssPx, Weight w) { return get (Family::ui, cssPx, w); }
juce::Font get (float cssPx, bool isBold) { return get (cssPx, isBold ? Weight::bold : Weight::semibold); }
} // namespace flipperfonts
