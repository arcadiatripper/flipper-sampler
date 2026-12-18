// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Widgets.h"
#include "EngineOptions.h"

using theme::Weight;

namespace
{
constexpr int captionHeight = 14, lineHeight = 15, gap = 4, driveGap = 10, driveTextGap = 12;
constexpr int pairGap = 16;  // between the record speed and black's melody pitch
constexpr int underHeight = 12;  // the record speed's "(normal)" under its first item (0.5.1)
juce::Font underFont() { return theme::font (10.0f, Weight::medium); }
constexpr int mostLines = 2;  // a choice's line wraps to two rather than lose words (0.4.1: each choice says its own)
juce::Font captionFont() { return theme::labelFont (theme::text::caption, Weight::medium); }
juce::Font lineFont() { return theme::font (11.0f, Weight::medium); }

// the line broken at spaces to fit the width (a word wider than it keeps a line of its own)
juce::StringArray wrap (const juce::String& s, float width)
{
    juce::StringArray out;
    juce::String line;
    for (const auto& word : juce::StringArray::fromTokens (s, " ", ""))
    {
        const auto candidate = line.isEmpty() ? word : line + " " + word;
        if (line.isNotEmpty() && theme::textWidth (lineFont(), candidate) > width)
        {
            out.add (line);
            line = word;
        }
        else
            line = candidate;
    }
    if (line.isNotEmpty())
        out.add (line);
    return out;
}
} // namespace

MachineOptions::MachineOptions (const char* choiceName, bool melodyToo) : hasChoice (choiceName != nullptr), withMelody (melodyToo)
{
    drive.setName ("drive");
    if (hasChoice)
    {
        choice.setCompact (true);
        choice.setName (choiceName);
        choice.onChange = [this] (int) { repaint(); };
        addAndMakeVisible (choice);
    }
    speed.setCompact (true);
    speed.setName ("record speed");
    addAndMakeVisible (speed);
    if (withMelody)
    {
        melody.setCompact (true);
        melody.setName ("melody pitch");
        addAndMakeVisible (melody);
    }
    addAndMakeVisible (drive);
}

void MachineOptions::bind (juce::RangedAudioParameter* c, juce::RangedAudioParameter* sp, juce::RangedAudioParameter* d,
                           juce::RangedAudioParameter* m)
{
    if (hasChoice)
        choice.bind (c);
    speed.bind (sp);
    if (withMelody && m != nullptr)
        melody.bind (m);
    drive.bind (d);
    drive.fitRange();
}

void MachineOptions::setTexts (const juce::String& choiceCaption, const juce::StringArray& names, const juce::StringArray& what,
                               const juce::String& speedCap, const juce::StringArray& speedNames, const juce::String& driveCaption,
                               const juce::String& driveLine)
{
    caption = choiceCaption;
    if (hasChoice)
        choice.setLabels (names);
    lines = what;
    speedCaption = speedCap;
    speed.setLabels (speedNames);
    drive.setCaption (driveCaption);
    drive.fitRange();
    driveText = driveLine;
    needs = measure();  // (here, not every tick: the texts change with the language and the skin's faces)
    fit();
    repaint();
}

void MachineOptions::setSpeedNotes (const juce::String& under, const juce::String& line)
{
    speedUnder = under;
    speedLine = line;
}

void MachineOptions::setMelodyTexts (const juce::String& cap, const juce::StringArray& names)
{
    if (! withMelody)
        return;
    melodyCaption = cap;
    melody.setLabels (names);
}

void MachineOptions::setLineStep (int step)
{
    if (step == lineStep)
        return;
    lineStep = step;
    repaint();
}

void MachineOptions::setRoom (int width)
{
    if (width == room)
        return;
    room = width;
    fit();
}

float MachineOptions::measure() const
{
    // the choice, and the drive with its words; wider only when a choice's line would need a third line
    float driveW = 0.0f;
    for (auto& l : juce::StringArray::fromLines (driveText))
        driveW = std::max (driveW, theme::textWidth (lineFont(), l));
    float w = (float) drive.getIdealWidth() + (driveW > 0.0f ? (float) driveTextGap + driveW : 0.0f);
    const float speedW = speedShown ? std::max ((float) speed.getIdealWidth(), theme::textWidth (captionFont(), theme::cased (theme::Role::label, speedCaption))) : 0.0f;
    w = std::max ({ w, speedW, theme::textWidth (lineFont(), speedLine) });
    if (withMelody)  // the record speed and the melody pitch side by side
        w = std::max (w, speedW + (float) pairGap
                             + std::max ((float) melody.getIdealWidth(),
                                         theme::textWidth (captionFont(), theme::cased (theme::Role::label, melodyCaption))));
    if (hasChoice)
    {
        w = std::max (w, (float) choice.getIdealWidth());
        auto fits = [this] (float width) {
            for (auto* all : { &lines, &stepLines })
                for (auto& l : *all)
                    if (wrap (l, width).size() > mostLines)
                        return false;
            return true;
        };
        while (! fits (w))
            w += 4.0f;
    }
    return w;
}

void MachineOptions::fit()
{
    // as wide as the list's rows (or what it needs, if more); each choice's line wraps in that, and the box keeps the
    // tallest one's room, so picking another never moves the drive
    const float w = std::max ((float) room - 2.0f, needs);
    lineRows = 0;
    if (hasChoice)
    {
        for (auto* all : { &lines, &stepLines })
            for (auto& l : *all)
                lineRows = std::max (lineRows, wrap (l, w).size());
        lineRows = std::max (1, lineRows);
    }
    const int choiceH = hasChoice ? captionHeight + gap + choice.getIdealHeight() + gap + lineRows * lineHeight + driveGap : 0;
    const int speedH = ! speedShown ? 0
                                    : captionHeight + gap + speed.getIdealHeight() + (speedUnder.isNotEmpty() ? underHeight : 0)
                                          + (speedLine.isNotEmpty() ? lineHeight : 0) + driveGap;
    setSize ((int) std::ceil (w) + 2, choiceH + speedH + drive.getIdealHeight());
}

void MachineOptions::resized()
{
    int y = 0;
    if (hasChoice)
    {
        captionBox = { 0, y, getWidth(), captionHeight };
        y += captionHeight + gap;
        choice.setBounds (0, y, choice.getIdealWidth(), choice.getIdealHeight());
        y += choice.getIdealHeight() + gap;
        lineBox = { 0, y, getWidth(), lineRows * lineHeight };
        y += lineRows * lineHeight + driveGap;
    }
    // the record speed: a caption over its choice, between the machine's own choice and the drive
    // (black: the melody pitch beside it, from where the wider of the speed's caption and choice ends)
    if (! speedShown)
    {
        speedBox = speedUnderBox = speedLineBox = {};
        drive.setBounds (0, y, drive.getIdealWidth(), drive.getIdealHeight());
        driveBox = { drive.getRight() + driveTextGap, y, std::max (0, getWidth() - drive.getRight() - driveTextGap), drive.getIdealHeight() };
        return;
    }
    const int speedW = std::max (speed.getIdealWidth(),
                                 (int) std::ceil (theme::textWidth (captionFont(), theme::cased (theme::Role::label, speedCaption))));
    speedBox = { 0, y, withMelody ? speedW : getWidth(), captionHeight };
    if (withMelody)
    {
        const int x = speedW + pairGap;
        melodyBox = { x, y, std::max (0, getWidth() - x), captionHeight };
        melody.setBounds (x, y + captionHeight + gap, melody.getIdealWidth(), melody.getIdealHeight());
    }
    y += captionHeight + gap;
    speed.setBounds (0, y, speed.getIdealWidth(), speed.getIdealHeight());
    y += speed.getIdealHeight();
    if (speedUnder.isNotEmpty())
    {
        // under the first item, centred on it
        const auto first = speed.itemArea (0).toNearestInt();
        const int w = (int) std::ceil (theme::textWidth (underFont(), speedUnder)) + 4;
        speedUnderBox = { first.getCentreX() - w / 2, y, w, underHeight };
        y += underHeight;
    }
    if (speedLine.isNotEmpty())
    {
        speedLineBox = { 0, y, getWidth(), lineHeight };
        y += lineHeight;
    }
    y += driveGap;
    drive.setBounds (0, y, drive.getIdealWidth(), drive.getIdealHeight());
    driveBox = { drive.getRight() + driveTextGap, y, std::max (0, getWidth() - drive.getRight() - driveTextGap), drive.getIdealHeight() };
}

void MachineOptions::paint (juce::Graphics& g)
{
    g.setColour (theme::soft);
    if (hasChoice)
    {
        g.setFont (captionFont());
        widgets::drawSpied (g, theme::cased (theme::Role::label, caption), captionBox, juce::Justification::centredLeft);
        g.setFont (lineFont());
        // what the picked one does (two lines when it needs them), or the one line for all of them
        const int i = lines.size() == 1 ? 0 : choice.getSelected();
        if (i >= 0 && i < lines.size())
        {
            const auto shown = wrap (lineOf (i), (float) lineBox.getWidth() - 2.0f);
            for (int k = 0; k < std::min (shown.size(), lineRows); ++k)
                widgets::drawSpied (g, shown[k], lineBox.withHeight (lineHeight).translated (0, k * lineHeight), juce::Justification::centredLeft);
        }
    }
    g.setFont (captionFont());
    if (speedShown)
        widgets::drawSpied (g, theme::cased (theme::Role::label, speedCaption), speedBox, juce::Justification::centredLeft);
    if (withMelody)
        widgets::drawSpied (g, theme::cased (theme::Role::label, melodyCaption), melodyBox, juce::Justification::centredLeft);
    if (speedUnder.isNotEmpty())
    {
        g.setFont (underFont());
        g.drawText (speedUnder, speedUnderBox, juce::Justification::centredTop, false);
    }
    g.setFont (lineFont());
    if (speedLine.isNotEmpty())
        widgets::drawSpied (g, speedLine, speedLineBox, juce::Justification::centredLeft);
    const auto driveLines = juce::StringArray::fromLines (driveText);
    const int n = driveText.isEmpty() ? 0 : driveLines.size();
    for (int k = 0; k < n; ++k)
        g.drawText (driveLines[k], driveBox.withHeight (lineHeight).withY (driveBox.getCentreY() - n * lineHeight / 2 + k * lineHeight),
                    juce::Justification::centredLeft, true);
}
