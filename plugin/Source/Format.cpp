// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Format.h"

#include <cmath>

namespace numfmt
{
juce::String minus() { return juce::String::fromUTF8 ("\xe2\x88\x92"); }

juce::String signedText (double v, int decimals)
{
    decimals = std::max (0, decimals);
    const double scale = std::pow (10.0, decimals);
    const auto steps = std::llround (v * scale);
    const auto t = decimals == 0 ? juce::String ((juce::int64) steps) : juce::String ((double) steps / scale, decimals);
    return steps > 0 ? "+" + t : (steps < 0 ? minus() + t.substring (1) : t);
}

juce::String signedInt (int v) { return v > 0 ? "+" + juce::String (v) : (v < 0 ? minus() + juce::String (-v) : juce::String ("0")); }

juce::String dbText (float db) { return signedText ((double) db, 1) + " dB"; }

juce::String msText (float ms)
{
    if (ms >= 1000.0f)
        return juce::String (ms / 1000.0f, 2) + " s";
    if (ms > 0.0f && ms < 0.995f)  // (0.6.1) under a millisecond in hundredths: "0.05 ms", "0.40 ms"
        return juce::String (ms, 2) + " ms";
    const bool whole = std::abs (ms - std::round (ms)) < 0.05f;
    return juce::String (ms, ms < 10.0f && ! whole ? 1 : 0) + " ms";
}

juce::String trimText (float ms)
{
    const float a = std::abs (ms);
    if (a < 0.05f)
        return "0 ms";
    if (a >= 999.5f)
        return signedText ((double) ms / 1000.0, 2) + " s";
    return signedText ((double) ms, a < 9.95f ? 1 : 0) + " ms";
}

juce::String timeText (double seconds)
{
    if (seconds < 60.0)
        return juce::String (seconds, 2) + " s";
    const int m = (int) (seconds / 60.0);
    return juce::String (m) + ":" + juce::String (seconds - 60.0 * m, 2).paddedLeft ('0', 5);
}

juce::String bpmText (double v)
{
    // as many decimals as it has, up to 2: 90, 92.5, 87.25
    auto whole = [] (double x) { return std::abs (x - std::round (x)) < 1.0e-6; };
    if (whole (v))
        return juce::String (juce::roundToInt (v));
    return juce::String (v, whole (v * 10.0) ? 1 : 2);
}

juce::String khzText (double rate)
{
    const double k = rate / 1000.0;
    return juce::String (k, std::abs (k - std::round (k)) < 0.05 ? 0 : 1) + " kHz";
}

juce::String speedText (float v) { return juce::String::fromUTF8 ("\xc3\x97") + juce::String (v, 3); }

juce::String centsText (int cents) { return signedInt (cents) + " ct"; }

juce::String semitonesAndCents (int st, int ct)
{
    const auto semis = signedInt (st) + " st";
    return ct == 0 ? semis : semis + " " + centsText (ct);
}

juce::String hundredths (float cents)
{
    const int ct = juce::roundToInt (cents);
    if (ct % 100 == 0)
        return signedInt (ct / 100) + " st";
    return signedText ((double) ct / 100.0, 2) + " st";
}

juce::String hundredthsShort (float cents)
{
    const int ct = juce::roundToInt (cents);
    return ct % 100 == 0 ? signedInt (ct / 100) + " st" : signedText ((double) ct / 100.0, 2);
}

juce::String noteName (int note) { return juce::MidiMessage::getMidiNoteName (note, true, true, 3); }

juce::String range (const juce::String& from, const juce::String& to) { return from + juce::String::fromUTF8 ("\xe2\x80\x93") + to; }

std::optional<float> typedNumber (const juce::String& typed)
{
    const auto number = typed.replace (minus(), "-").retainCharacters ("0123456789.-+");
    if (! number.containsAnyOf ("0123456789"))
        return std::nullopt;
    return number.getFloatValue();
}

std::optional<float> typedMs (const juce::String& typed)
{
    const auto t = typed.toLowerCase();
    const bool seconds = ! t.contains ("ms") && (t.containsChar ('s') || t.contains (juce::String::fromUTF8 ("\xec\xb4\x88")));
    if (auto v = typedNumber (t))
        return *v * (seconds ? 1000.0f : 1.0f);
    return std::nullopt;
}

std::optional<float> typedPercent (const juce::String& typed)
{
    if (auto v = typedNumber (typed))
        return *v / 100.0f;
    return std::nullopt;
}
} // namespace numfmt
