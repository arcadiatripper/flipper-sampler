// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Widgets.h"
#include "AboutCard.h"
#include "I18n.h"
#include "Theme.h"

#if FLIPPER_TRIPPER_ART
 #include "TripperArt.h"
#endif

AboutCard::AboutCard()
{
    setInterceptsMouseClicks (false, false);
#if FLIPPER_TRIPPER_ART
    picture = juce::ImageCache::getFromMemory (TripperArt::tripper_png, TripperArt::tripper_pngSize);
#endif
}

bool AboutCard::hasPicture()
{
#if FLIPPER_TRIPPER_ART
    return true;
#else
    return false;
#endif
}

namespace
{
using theme::Weight;
juce::String madeBy() { return i18n::tr ("made by %s").replace ("%s", juce::String::fromUTF8 ("\xeb\xa0\x88\xeb\x84\xa4 (REN\xc3\x89)")); }
struct Line
{
    juce::String text;
    juce::Font font;
    float height;
};
std::array<Line, 4> lines()
{
    return { { { "flipper " FLIPPER_DISPLAY_VERSION, theme::font (theme::text::base, Weight::bold), 20.0f },
               { madeBy(), theme::font (theme::text::base, Weight::semibold), 18.0f },
               { juce::String::fromUTF8 ("\xc2\xa9 tripper"), theme::font (theme::text::small, Weight::medium), 14.0f },
               { "@arcadiatripper", theme::font (theme::text::small, Weight::medium), 14.0f } } };
}
// (레네, 2026-10-28: "소개카드에서 굳이 뺄필요가잇나") the project's internal name, small after the version, here only
const juce::String projectName = juce::String::fromUTF8 (" \xc2\xb7 affogato");
juce::Font projectNameFont() { return theme::font (theme::text::small, Weight::medium); }
constexpr float logoHeight = 28.0f;  // (the coordinator: 24–28 px or more; under ~20 it reads as a grid)
} // namespace

namespace tripperlogo
{
namespace
{
// the letters' rows, top to bottom ('#' lit): t r i p p e r
const char* const t[rows] { ".#...", ".#...", "####.", ".#...", ".#...", ".#..#", "..##.", ".....", "....." };
const char* const r[rows] { ".....", ".....", "#.##.", "##..#", "#....", "#....", "#....", ".....", "....." };
const char* const i[rows] { "..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###.", ".....", "....." };
const char* const p[rows] { ".....", ".....", "####.", "#...#", "#...#", "#...#", "####.", "#....", "#...." };
const char* const e[rows] { ".....", ".....", ".###.", "#...#", "#####", "#....", ".###.", ".....", "....." };
const char* const* const word[] { t, r, i, p, p, e, r };
} // namespace

bool isLetter (int column) { return column >= 0 && column < columns && column % 6 != 5; }

bool isLit (int column, int row)
{
    return isLetter (column) && row >= 0 && row < rows && word[column / 6][row][column % 6] == '#';
}

juce::Point<float> dotCentre (juce::Rectangle<float> box, int column, int row)
{
    const float unit = box.getHeight() / (float) (rows * 10);
    return { box.getX() + ((float) column * 10.0f + 5.0f) * unit, box.getY() + ((float) row * 10.0f + 5.0f) * unit };
}

void draw (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour ink)
{
    const float radius = 3.8f * box.getHeight() / (float) (rows * 10);
    juce::Path lit, unlit;
    for (int c = 0; c < columns; ++c)
        if (isLetter (c))
            for (int row = 0; row < rows; ++row)
            {
                const auto at = dotCentre (box, c, row);
                (isLit (c, row) ? lit : unlit).addEllipse (at.x - radius, at.y - radius, radius * 2.0f, radius * 2.0f);
            }
    g.setColour (ink.withMultipliedAlpha (unlitAlpha));
    g.fillPath (unlit);
    g.setColour (ink);
    g.fillPath (lit);
}
} // namespace tripperlogo

AboutCard::Layout AboutCard::layout() const
{
    Layout l;
    const auto b = getLocalBounds().toFloat().reduced (0.0f, 4.0f);
    l.picture = { b.getX(), b.getY(), b.getHeight(), b.getHeight() };
    auto t = b.withTrimmedLeft (l.picture.getWidth() + 14.0f);
    t.removeFromTop (std::max (0.0f, (t.getHeight() - 66.0f) * 0.5f));
    float wide = 0.0f, high = 0.0f;
    for (auto& line : lines())
    {
        wide = std::max (wide, theme::textWidth (line.font, line.text) + 3.0f);  // (the handle's slant: 0.2 of its half height)
        high += line.height;
    }
    const auto version = lines()[0];
    wide = std::max (wide, theme::textWidth (version.font, version.text) + theme::textWidth (projectNameFont(), projectName) + 3.0f);
    l.words = t.withWidth (wide).withHeight (high);
    // the logo at the card's right, on its middle
    const float w = tripperlogo::widthFor (logoHeight);
    l.logo = { b.getRight() - 4.0f - w, b.getCentreY() - logoHeight * 0.5f, w, logoHeight };
    return l;
}

void AboutCard::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat().reduced (0.0f, 4.0f);
    const auto parts = layout();
    const auto pic = parts.picture;
    if (picture.isValid())
    {
        // (0.7.1, 레네) a square profile picture: in a circle, a thin ring round it
        juce::Path round;
        round.addEllipse (pic.reduced (1.0f));
        {
            juce::Graphics::ScopedSaveState keep (g);
            g.reduceClipRegion (round);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (picture, pic.reduced (1.0f), juce::RectanglePlacement::fillDestination);
        }
        g.setColour (theme::soft.withAlpha (0.5f));
        g.strokePath (round, juce::PathStrokeType (1.0f));
    }
    else
    {
        // the place for tripper's picture: a soft circle, a dashed ring, a little star where the face will be
        g.setColour (theme::well);
        g.fillEllipse (pic.reduced (2.0f));
        juce::Path ring, dashed;
        ring.addEllipse (pic.reduced (2.5f));
        const float dash[] { 4.0f, 3.5f };
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, ring, dash, 2);
        g.setColour (theme::soft.withAlpha (0.6f));
        g.fillPath (dashed);
        g.setFont (theme::font (theme::text::small, Weight::bold));
        g.setColour (theme::soft);
        g.drawText ("tripper", pic.withTrimmedTop (pic.getHeight() * 0.5f - 2.0f), juce::Justification::centredTop, false);
        juce::Path star;
        star.addStar (pic.getCentre().translated (0.0f, -9.0f), 5, 3.0f, 7.0f);
        g.setColour (theme::led);
        g.fillPath (star);
    }
    auto t = b.withTrimmedLeft (pic.getWidth() + 14.0f);
    auto line = [&] (const juce::String& s, const juce::Font& f, juce::Colour c, float h, bool slant = false) {
        const auto box = t.removeFromTop (h);
        juce::Graphics::ScopedSaveState keep (g);
        if (slant)
            g.addTransform (juce::AffineTransform::shear (-0.2f, 0.0f).translated (0.2f * box.getCentreY(), 0.0f));
        g.setFont (f);
        g.setColour (c);
        widgets::drawSpied (g, s, box, juce::Justification::centredLeft);
    };
    t.removeFromTop (std::max (0.0f, (t.getHeight() - 66.0f) * 0.5f));
    const auto ls = lines();
    {
        // the version, then the project's name small in soft on its baseline
        const auto row = t.withHeight (ls[0].height);
        line (ls[0].text, ls[0].font, theme::ink, ls[0].height);
        const float x = row.getX() + theme::textWidth (ls[0].font, ls[0].text);
        const auto small = projectNameFont();
        const float baseline = row.getCentreY() + (ls[0].font.getAscent() - ls[0].font.getDescent()) * 0.5f;
        g.setFont (small);
        g.setColour (theme::soft);
        const juce::Rectangle<float> box (x, baseline - small.getAscent(), theme::textWidth (small, projectName) + 2.0f, small.getHeight());
        widgets::drawSpied (g, projectName, box, juce::Justification::centredLeft);  // (a box its own height: on the version's baseline)
    }
    line (ls[1].text, ls[1].font, theme::ink, ls[1].height);
    line (ls[2].text, ls[2].font, theme::soft, ls[2].height);
    line (ls[3].text, ls[3].font, theme::soft, ls[3].height, true);
    tripperlogo::draw (g, parts.logo, theme::ink);
}
