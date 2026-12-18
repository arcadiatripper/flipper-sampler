// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Names in any language (0.6.4, 레네: a sampler that mangled Korean file names). macOS hands file names over
// decomposed (NFD: Korean as loose jamo, é as e + accent), Windows and typed text composed (NFC). Every name flipper
// shows, stores (the project, a flip) or compares is NFC, so a project saved on one computer reads the same on the
// other and "샘플" matches "샘플"; a file is still opened by its real path on disk.
#pragma once

#include <juce_core/juce_core.h>

namespace flipperplug::unicode
{
juce::String nfc (const juce::String&);  // composed (NFC); any thread but the audio thread (it allocates)
bool sameName (const juce::String&, const juce::String&);  // equal once composed, ignoring case
// the text's first n characters, moved back so no character is cut apart: an accent, a variation selector, an emoji's
// skin tone or its joiner (👩‍💻), a flag's second half, loose Korean jamo stay with what they belong to
juce::String cutAt (const juce::String&, int n);
juce::String legalFileName (const juce::String&);  // a name a file can carry on macOS and Windows (no \ / : * ? " < > |, no
                                                   // control characters, not a reserved device name, at most 120 characters)
} // namespace flipperplug::unicode
