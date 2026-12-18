#!/usr/bin/env python3
# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
#
# THIRD_PARTY_NOTICES.txt: the licences of the code and fonts flipper is built with, gathered from their own files
# in the tree (run it again when one of them changes). Shipped beside the plug-in by the installers.
import pathlib

root = pathlib.Path(__file__).resolve().parent.parent
parts = [
    ("JUCE (AGPLv3 for flipper's binaries)", "third_party/JUCE/LICENSE.md"),
    ("Rubber Band Library (GPL-2.0-or-later)", "third_party/rubberband/COPYING"),
    ("Signalsmith Stretch (MIT)", "third_party/signalsmith-stretch/LICENSE.txt"),
    ("Signalsmith DSP library (MIT)", "third_party/signalsmith-stretch/dsp/LICENSE.txt"),
    ("Airwindows (MIT)", "third_party/airwindows/LICENSE"),
    ("Airwindows Consolidated", "third_party/airwindows/LICENSE-consolidated.md"),
    ("dsp-model (ISC)", "third_party/dsp-model/LICENSE"),
    ("libFLAC (BSD)", "third_party/JUCE/modules/juce_audio_formats/codecs/flac/Flac Licence.txt"),
    ("libogg (BSD)", "third_party/JUCE/modules/juce_audio_formats/codecs/ogg/COPYING"),
    ("libvorbis (BSD)", "third_party/JUCE/modules/juce_audio_formats/codecs/vorbis/COPYING"),
    ("Opus (BSD)", "third_party/JUCE/modules/juce_audio_formats/codecs/opus/opus/COPYING"),
    ("opusfile (BSD)", "third_party/JUCE/modules/juce_audio_formats/codecs/opus/opusfile/COPYING"),
    ("libopusenc (BSD)", "third_party/JUCE/modules/juce_audio_formats/codecs/opus/libopusenc/COPYING"),
]
fonts = sorted((root / "assets/fonts").glob("OFL-*.txt"))
out = ["flipper — third-party notices", "",
       "flipper's own source is under the MIT License (see LICENSE); its binaries combine JUCE and Rubber Band and are",
       "under the AGPL-3.0 (LICENSE-AGPL.txt). It is built with the works below, each under its own licence, reproduced here.", ""]
for title, rel in parts:
    out += ["=" * 100, title, rel, "=" * 100, (root / rel).read_text (encoding="utf-8", errors="replace").rstrip(), ""]
for f in fonts:
    out += ["=" * 100, "Font: " + f.stem.replace ("OFL-", "") + " (SIL Open Font License 1.1)", str (f.relative_to (root)), "=" * 100,
            f.read_text (encoding="utf-8", errors="replace").rstrip(), ""]
(root / "THIRD_PARTY_NOTICES.txt").write_text ("\n".join (out) + "\n", encoding="utf-8")
print ("THIRD_PARTY_NOTICES.txt:", sum (len (x) for x in out), "characters")
