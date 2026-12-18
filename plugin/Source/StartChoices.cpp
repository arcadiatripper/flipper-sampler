// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "StartChoices.h"

#include "I18n.h"
#include "Theme.h"

using i18n::tr;
using theme::Weight;

namespace
{
const juce::StringArray audioExtensions { "wav", "wave", "aif", "aiff", "flac", "mp3", "ogg", "m4a", "caf", "opus" };
bool isAudio (const juce::String& f)
{
    return audioExtensions.contains (juce::File (f).getFileExtension().trimCharactersAtStart (".").toLowerCase());
}
} // namespace

StartChoices::StartChoices()
{
    setOpaque (true);
    setMouseClickGrabsKeyboardFocus (false);
    setRepaintsOnMouseActivity (false);
}

void StartChoices::setKitChoice (bool on)
{
    if (kit != on)
    {
        kit = on;
        repaint();
    }
}

void StartChoices::setStatus (const juce::String& text, bool isError)
{
    if (text == status && isError == statusError)
        return;
    status = text;
    statusError = isError;
    repaint (choiceBounds (0).expanded (2.0f, 6.0f).toNearestInt());
}

void StartChoices::relabel()
{
    sampleTitle = tr ("chop", "mode");
    sampleLine = tr ("drop a sample to chop") + "\n" + tr ("or click to pick a file");
    kitTitle = tr ("drum", "mode");
    kitLine = juce::String::fromUTF8 (i18n::korean() ? "원샷을 끌어다 놓거나\n눌러서 드럼 킷 만들기"
                                                  : "Drop one-shots here\nor click to build a kit");
    repaint();
}

juce::Rectangle<float> StartChoices::choiceBounds (int which) const
{
    // the cards side by side in the middle: each up to 300 x 190, 24 px apart (one card: 360 wide, centred)
    const auto area = getLocalBounds().toFloat().reduced (24.0f);
    const float h = std::min (190.0f, area.getHeight());
    if (! kit)
    {
        const float w = std::min (360.0f, area.getWidth());
        return which == 0 ? juce::Rectangle<float> (area.getCentreX() - w / 2.0f, area.getCentreY() - h / 2.0f, w, h) : juce::Rectangle<float>();
    }
    const float w = std::min (300.0f, (area.getWidth() - 24.0f) / 2.0f);
    const float x0 = area.getCentreX() - w - 12.0f, y = area.getCentreY() - h / 2.0f;
    return { which == 0 ? x0 : x0 + w + 24.0f, y, w, h };
}

int StartChoices::choiceAt (juce::Point<float> p) const
{
    for (int i = 0; i < numChoices(); ++i)
        if (choiceBounds (i).contains (p))
            return i;
    return -1;
}

// the card is the skin's waveform box (black: its dark glass, grey: its panel), so the ink reads on it
juce::Colour StartChoices::faceColour()
{
    return theme::skin == theme::Skin::black ? theme::c (theme::mat.waveBg) : (theme::skin == theme::Skin::grey ? theme::c (theme::mat.boxFill) : theme::card);
}

void StartChoices::paint (juce::Graphics& g)
{
    const int totalH = getParentComponent() != nullptr ? getParentHeight() : getY() + getHeight();
    theme::paintBackground (g, getLocalBounds().withY (-getY()).withHeight (totalH));
    if (kit)
    {
        const auto r = choiceBounds (0);
        g.setColour (theme::soft);
        g.setFont (theme::font (theme::text::small, Weight::medium));
        g.drawFittedText (tr ("Choose one mode per track. Add another Flipper to use both."),
                          getLocalBounds().withY (juce::roundToInt (r.getBottom()) + 19).withHeight (18).reduced (16, 0),
                          juce::Justification::centred, 1, 0.85f);
    }
    const bool dark = theme::isDark();
    const bool glass = theme::skin == theme::Skin::clean;
    constexpr float rad = 14.0f;
    for (int i = 0; i < numChoices(); ++i)
    {
        const auto r = choiceBounds (i);
        const bool hot = i == hover;
        g.setColour (juce::Colours::black.withAlpha (dark ? 0.45f : 0.12f));
        theme::fillFace (g, r.translated (0.0f, 4.0f), rad);

        const auto hi = theme::c (theme::mat.keyHi), lo = theme::c (theme::mat.keyLo);
        g.setGradientFill (juce::ColourGradient (hot ? theme::mix (theme::pick, hi, 0.14f) : hi, r.getX(), r.getY(),
                                                 hot ? theme::mix (theme::pick, lo, 0.10f) : lo, r.getX(), r.getBottom(), false));
        theme::fillFace (g, r, rad);

        // Subtle mystical radial aura inside the card
        {
            juce::Graphics::ScopedSaveState s (g);
            g.reduceClipRegion (theme::faceShape (r.reduced (0.5f), rad - 0.5f));
            const auto glowCol = i == 0 ? theme::pick : theme::meter;
            g.setGradientFill (juce::ColourGradient (glowCol.withAlpha (hot ? (dark ? 0.24f : 0.16f) : (dark ? 0.11f : 0.08f)),
                                                     r.getCentreX(), r.getY() + 46.0f, glowCol.withAlpha (0.0f),
                                                     r.getCentreX() + 130.0f, r.getY() + 140.0f, true));
            g.fillRect (r);
        }

        // Frosted crystal top rim specular sheen
        theme::insetShadow (g, r, rad, 1.0f, 0.0f, juce::Colours::white.withAlpha (dark ? (glass ? 0.22f : 0.10f) : 0.90f));

        // Crisp hairline border + subtle inner dashed drop zone
        g.setColour (hot ? theme::pick.withAlpha (0.85f) : theme::c (theme::mat.keyEdge));
        theme::strokeFace (g, r.reduced (0.5f), rad - 0.5f, hot ? 1.5f : 1.0f);
        juce::Path outline, dashed;
        outline.addPath (theme::faceShape (r.reduced (8.0f), rad - 5.0f));
        const float dash[] { 6.0f, 5.0f };
        juce::PathStrokeType (1.25f).createDashedStroke (dashed, outline, dash, 2);
        g.setColour ((hot ? theme::pick : theme::ink).withAlpha (hot ? 0.65f : 0.20f));
        g.fillPath (dashed);

        const auto centre = r.getCentreX(), y = r.getY() + 51.0f;
        if (i == 0)
        {
            // A four-cut phrase, using the same overview bars as the loaded pads.
            for (int beat = 0; beat < 4; ++beat)
            {
                const float x = centre - 70.0f + 36.0f * (float) beat;
                const auto colour = beat % 2 ? theme::meter : theme::pick;
                g.setColour (colour.withAlpha (0.10f));
                theme::fillFace (g, juce::Rectangle<float> { x, y - 23, 33, 46 }, 3.0f);
                g.setColour (colour.withAlpha (hot ? 1.0f : 0.86f));
                for (int k = 0; k < 10; ++k)
                {
                    const float h = 1.0f + (beat == 1 ? 9.0f : 18.0f) * std::exp (-0.21f * (float) k)
                                      * (0.72f + 0.28f * std::cos ((float) (k * (beat + 2))));
                    g.fillRect (x + 2.0f + 3.0f * (float) k, y - h, 2.0f, 2 * h);
                }
            }
        }
        else
        {
            for (int k = 0; k < 16; ++k)
            {
                const int col = k % 4, row = k / 4;
                const auto colour = row % 2 ? theme::pick : theme::meter;
                const bool lit = (0x1962 & (1 << k)) != 0;
                g.setColour (colour.withAlpha (lit ? (hot ? 1.0f : 0.86f) : 0.17f));
                theme::fillFace (g, juce::Rectangle<float> { centre - 34.5f + 18.0f * (float) col, y - 24.5f + 13.0f * (float) row, 15, 10 }, 2.5f);
            }
        }
        g.setColour (theme::ink);
        g.setFont (theme::font (theme::sheet::titlePx, Weight::bold));
        g.drawFittedText (i == 0 ? sampleTitle : kitTitle, r.withTrimmedTop (84.0f).withHeight (28.0f).reduced (16.0f, 0.0f).toNearestInt(),
                          juce::Justification::centred, 1, 0.8f);
        const bool showStatus = i == 0 && status.isNotEmpty();
        g.setColour (showStatus && statusError ? theme::led : theme::soft);
        g.setFont (theme::font (theme::text::small, showStatus && statusError ? Weight::bold : Weight::medium));
        g.drawFittedText (i == 0 ? (showStatus ? status : sampleLine) : kitLine, r.withTrimmedTop (116.0f).withHeight (42.0f).reduced (18.0f, 0.0f).toNearestInt(),
                          juce::Justification::centredTop, 2, 0.85f);
    }
}

void StartChoices::setHover (int h)
{
    if (h == hover)
        return;
    for (const int i : { hover, h })  // only the cards that change
        if (i >= 0)
            repaint (choiceBounds (i).expanded (2.0f, 6.0f).toNearestInt());
    hover = h;
}

void StartChoices::mouseMove (const juce::MouseEvent& e) { setHover (choiceAt (e.position)); }
void StartChoices::mouseExit (const juce::MouseEvent&) { setHover (-1); }

void StartChoices::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasDraggedSinceMouseDown())
        return;
    const int c = choiceAt (e.position);
    if (c == 0 && onPickSample)
        onPickSample();
    else if (c == 1 && onMakeKit)
        onMakeKit();
}

bool StartChoices::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (isAudio (f) || f.endsWithIgnoreCase (".flip"))
            return true;
    return false;
}

void StartChoices::fileDragMove (const juce::StringArray&, int x, int y) { setHover (choiceAt ({ (float) x, (float) y })); }
void StartChoices::fileDragExit (const juce::StringArray&) { setHover (-1); }

void StartChoices::filesDropped (const juce::StringArray& files, int x, int y)
{
    const int c = choiceAt ({ (float) x, (float) y });
    setHover (-1);
    if (files.size() == 1 && files[0].endsWithIgnoreCase (".flip") && onSampleFiles)
    {
        onSampleFiles (files);
        return;
    }
    if (c == 1)
    {
        juce::StringArray audio;
        for (auto& f : files)
            if (isAudio (f))
                audio.add (f);
        if (! audio.isEmpty() && onKitFiles)
            onKitFiles (audio);
    }
    else if (onSampleFiles)  // the sample card, or anywhere else: as the window takes a file (a .flip opens)
        onSampleFiles (files);
}
