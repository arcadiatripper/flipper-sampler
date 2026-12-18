// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// An engine's own controls, shown at the bottom of the engine list (0.3.0: black; then grey and purple; 0.4.1: under
// every item, not under its own). A machine's choice with its caption and a line saying what the picked one does
// (black: its output filter, one for the whole sample, named by what it does, 레네 2026-10-15: not "H / M / L";
// purple: its clarity, the rate the console keeps the sample at; 0.4.1: each choice its own line, wrapped to two
// lines rather than cut), the record speed (담는 속도, 0.5.0: normal | 45 | 78, the trick of sampling a record
// faster and playing it back lower), and the drive into the machine (세기, one for every machine) with a line saying
// what it does. grey has no choice, only the record speed and the drive. black also has its melody pitch (멜로디 음정,
// 0.5.0: exact | machine | machine range) beside the record speed. The list borrows the component while it is open; the
// editor owns it and sets its texts (translated) and size.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Widgets.h"

class MachineOptions : public juce::Component
{
public:
    // choiceName: the choice's component name (nullptr: no choice, the drive alone)
    // withMelody: black's melody pitch beside the record speed
    explicit MachineOptions (const char* choiceName, bool withMelody = false);

    void bind (juce::RangedAudioParameter* choiceParam, juce::RangedAudioParameter* speedParam, juce::RangedAudioParameter* drive,
               juce::RangedAudioParameter* melodyParam = nullptr);
    // the caption over the choice, its names and what each does (one line each, or one for all of them), the record
    // speed's caption and names, the drive's caption and what it does (lines split by "\n")
    void setTexts (const juce::String& choiceCaption, const juce::StringArray& names, const juce::StringArray& lines,
                   const juce::String& speedCaption, const juce::StringArray& speedNames, const juce::String& driveCaption,
                   const juce::String& driveLine);
    // the record speed's notes (0.5.1, set before setTexts): a small word under its first item ("(normal)" under
    // 33 1/3) and one line of what the speed does, under it
    void setSpeedNotes (const juce::String& underFirst, const juce::String& line);
    // black's melody pitch: its caption and names (set before setTexts, which measures)
    void setMelodyTexts (const juce::String& melodyCaption, const juce::StringArray& melodyNames);
    // (0.7.0) black's bright and dark have a second step: its lines (by choice, "" = none; set before setTexts, which
    // measures them too) and the step shown
    void setStepLines (const juce::StringArray& second) { stepLines = second; }
    void setLineStep (int step);
    void fit();  // its size from what it shows now (the list reads it)
    // the width it needs for its words, and the list's room: every machine's options as wide as the list's rows (the
    // widest need among them, when that is more), so their lines wrap in all of it and the list keeps its width
    int getNeededWidth() const { return (int) std::ceil (needs) + 2; }
    void setRoom (int width);

    void paint (juce::Graphics&) override;
    void resized() override;

    widgets::Seg choice;
    widgets::Seg speed;  // the record speed
    widgets::Seg melody; // black's melody pitch (beside the record speed; hidden on the others)
    widgets::Knob drive;
    bool hasMelody() const { return withMelody; }
    // (0.8.0) no record speed row (spc: a console, not a record); the parameter stays as it is
    void hideSpeed() { speedShown = false; speed.setVisible (false); }
    bool showsSpeed() const { return speedShown; }

private:
    const bool hasChoice, withMelody;
    bool speedShown = true;
    juce::Rectangle<int> captionBox, lineBox, speedBox, melodyBox, driveBox;
    juce::String caption, speedCaption, melodyCaption, driveText, speedUnder, speedLine;
    juce::Rectangle<int> speedUnderBox, speedLineBox;
    juce::StringArray lines, stepLines;
    int lineStep = 0;
    const juce::String& lineOf (int i) const { return lineStep > 0 && i < stepLines.size() && stepLines[i].isNotEmpty() ? stepLines[i] : lines[i]; }
    float measure() const;
    int lineRows = 1;  // the choice's line box: the most lines one of them wraps to (fit)
    int room = 0;
    float needs = 0.0f;  // measure(), at setTexts
};

// black: its output filter (none | bright | dark | moving), the record speed with the melody pitch beside it, and the
// drive
class BlackOptions final : public MachineOptions
{
public:
    BlackOptions() : MachineOptions ("black filter", true) {}
    widgets::Seg& filter = choice;
};

// grey: the record speed, the drive and a line saying what it does
class GreyOptions final : public MachineOptions
{
public:
    GreyOptions() : MachineOptions (nullptr) {}
};

// purple: its clarity (clear | normal | muffled: kept at 32, 16 or 8 kHz), a line for each, the record speed and the
// drive
class PurpleOptions final : public MachineOptions
{
public:
    PurpleOptions() : MachineOptions ("purple clarity") { hideSpeed(); }
    widgets::Seg& clarity = choice;
};

// cyan (e16): ES5505/ES5506 sample rate (44.6 | 29.8 | 22.3 | 11.2 kHz), 4-pole digital filter (open | warm | punch | dark),
// record speed (33 1/3 | 45 | 78) and drive (-24 .. +24 dB)
class CyanOptions final : public MachineOptions
{
public:
    CyanOptions() : MachineOptions ("e16 rate", true) {}
    widgets::Seg& rate = choice;
    widgets::Seg& filter = melody;
};
