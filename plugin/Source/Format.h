// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// (0.7.2, #52) one way to write numbers on the screen, in one place:
// - a shown negative takes the minus sign U+2212, as wide as "+" (typing takes it and the hyphen alike)
// - the sign goes with the value as written: 0.02 dB is "0.0 dB", not "+0.0"
// - cents are "ct", speeds "×0.750", ranges an unspaced en dash ("C-1–D#0", "1–2000")
// - screen values say s and ms (Korean sentences say 초: the glossary, docs/GLOSSARY.md)
// The host's parameter texts stay ASCII (a DAW's automation lane types and reads them back).
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <optional>

namespace numfmt
{
juce::String minus();                                   // "−"
juce::String signedText (double v, int decimals);       // "+1.5", "−3.0", "0.0"
juce::String signedInt (int v);                         // "+3", "−3", "0"
juce::String dbText (float db);                         // "−3.0 dB"
juce::String msText (float ms);                         // "250 ms", "0.40 ms", "1.50 s"
juce::String trimText (float ms);                       // start and end: "0 ms", "+2.5 ms", "−120 ms", "+1.25 s"
juce::String timeText (double seconds);                 // "5.33 s", "1:02.50"
juce::String bpmText (double v);                        // "90", "92.5", "87.25"
juce::String khzText (double rate);                     // "48 kHz", "44.1 kHz"
juce::String speedText (float v);                       // "×0.750"
juce::String centsText (int cents);                     // "+22 ct", "−22 ct"
juce::String semitonesAndCents (int st, int ct);        // "+24 st +50 ct", "−3 st", "0 st"
juce::String hundredths (float cents);                  // the folded key's: "+3 st", "−2.50 st", "+24.50 st"
juce::String hundredthsShort (float cents);             // its unit-less fold: "+3 st", "−2.50"
juce::String noteName (int note);                       // 60 = C3
juce::String range (const juce::String& from, const juce::String& to);  // "C-1–D#0"

std::optional<float> typedNumber (const juce::String&);  // "−3", "-3", "+2.5 dB" (no digit: nothing)
std::optional<float> typedMs (const juce::String&);      // "250", "250 ms", "1.5 s", "1.5초": milliseconds
std::optional<float> typedPercent (const juce::String&); // "60", "60 %": 0..1
} // namespace numfmt
