// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The settings window's about card (0.6.3, 레네: no personal name on the front, the name in the settings): the tripper
// character's picture (assets/tripper/tripper.png when it is there; a drawn place for it until then), flipper's version,
// "made by RENÉ", the brand and the account; (after 0.7.3, 레네: "트리퍼 로고 … 플러그인 내에도 메인말고 설정 안에") the tripper dot
// logo at its right, in the settings only (the face keeps its credit words).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

class AboutCard final : public juce::Component
{
public:
    AboutCard();
    static constexpr int height = 84;
    static bool hasPicture();  // the picture was built in
    void paint (juce::Graphics&) override;

    // where the card's parts are (its own coordinates): the picture, the words' measured boxes, the logo
    struct Layout
    {
        juce::Rectangle<float> picture, words, logo;
    };
    Layout layout() const;

private:
    juce::Image picture;
};

// The tripper dot logo (the site's, 410 × 90): "tripper" in 5 × 9 dot letters, a column apart (41 × 9 cells); every
// cell of a letter is a dot, lit in the ink, unlit in the ink at 13 % (its faint grid is the logo's point); none
// between the letters. Drawn from the grid, any height (24 px and up reads as letters)
namespace tripperlogo
{
constexpr int columns = 41, rows = 9;
constexpr float unlitAlpha = 0.13f;
bool isLetter (int column);          // a letter's column (not the gap between two)
bool isLit (int column, int row);    // a letter's lit dot
inline float widthFor (float height) { return height * (float) columns / (float) rows; }
// the logo in `box` (its height sets the size, its left edge the start); dot centres at (c·10 + 5, r·10 + 5), radius 3.8
// of a 10-unit cell
void draw (juce::Graphics&, juce::Rectangle<float> box, juce::Colour ink);
juce::Point<float> dotCentre (juce::Rectangle<float> box, int column, int row);
} // namespace tripperlogo
