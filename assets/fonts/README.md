# Bundled font: flipper ui

One merged font in three weights, used for every piece of UI text (English and Korean):

| file | Latin, digits, symbols | Hangul and the symbols Fredoka lacks | used for |
|---|---|---|---|
| `flipperui-medium.ttf` (about 730 KB) | Fredoka at weight 400 | NanumSquareRound R | captions, hints, small lines |
| `flipperui-semibold.ttf` (about 730 KB) | Fredoka at weight 600 | NanumSquareRound B | most UI text |
| `flipperui-bold.ttf` (about 730 KB) | Fredoka at weight 700 | NanumSquareRound EB | logo, pad numbers, step circles, values |

## Sources

- **Fredoka** 2.001 (variable font, `wght` 300–700, `wdth` 75–125), Copyright 2016 The Fredoka Project Authors
  (https://github.com/hafontia/Fredoka-One). SIL Open Font License 1.1, full text in `OFL-Fredoka.txt`.
- **NanumSquareRound** 1.000 (OTF, CFF outlines: `NanumSquareRoundOTFR.otf`, `…B.otf`, `…EB.otf`; from NAVER's
  hangeul.naver.com archive `nanum-square-round.zip`),
  Copyright (c) 2017 NAVER Corporation. Font designed by Sandoll Communications Inc. SIL Open Font License 1.1
  (the downloaded archive had no licence file, so `OFL-NanumSquareRound.txt` is the standard OFL 1.1 text with
  that copyright line).

## What was modified

These files are a **Modified Version** of both fonts, **renamed "flipper ui"** (PostScript names
`flipperui-medium`, `flipperui-semibold`, `flipperui-bold`), so no Reserved Font Name is used. Built by
`tools/make_fonts.py`:

- Fredoka instanced at one weight (`wdth` 100) into a static font; only the `kern` feature kept.
- NanumSquareRound's CFF outlines converted to quadratic TrueType outlines (cu2qu, max error 1/1000 em) and merged
  in for every code point Fredoka does not have: Hangul and a few symbols (♪, arrows, ★, ■, ▶ …).
  Both fonts are 1000 units per em, so nothing is scaled; Hangul sits on the same baseline as in a browser that
  falls back from Fredoka to NanumSquareRound.
- 0.7.2: digits 0–9 take one width, the widest digit's, each outline centred, with no kerning next to a digit
  (`tools/font_fixups.py`), so a value's unit does not move when its digits change.
- 0.7.2: the weights paired by stroke (Fredoka's are about 1.5 times Nanum's at one number): medium Fredoka 400
  (was 500), bold Nanum EB (was B, as semibold). Fredoka 2.001 from google/fonts `ofl/fredoka`.
- Subset: ASCII + Latin-1, the symbols the UI uses, the 2,350 common Hangul syllables (KS X 1001) plus every
  Hangul syllable in `plugin/Source`.
- Vertical metrics are Fredoka's (ascender 974, descender −236, no line gap). No Hangul glyph reaches past them.
- Names, version, weight class and style bits rewritten for the new family.

Rebuild (needs fontTools 4.40 or newer):

    python3 tools/make_fonts.py <path to Fredoka.ttf> <folder with NanumSquareRoundOTF{R,B}.otf>

## Licence

Both fonts are under the SIL Open Font License 1.1 (full texts in `OFL-Fredoka.txt` and
`OFL-NanumSquareRound.txt`; ship both next to the binaries). The OFL allows bundling the fonts with software,
including software that is sold. The fonts keep their own licence; it does not change the licence of flipper's code.

# Bundled fonts: the engine skins (0.4.0)

When an engine skin is on, its text is drawn in that skin's font. Each file is one merged font, built by
`tools/make_skin_fonts.py` like "flipper ui": the skin's Latin face, its Hangul face for what the Latin face lacks,
then "flipper ui" of the same weight for the few symbols still missing.

| file | Latin, digits | Hangul | used for |
|---|---|---|---|
| `flipperblack-{medium,semibold,bold}.ttf` (about 330 KB each) | Barlow Condensed Medium / SemiBold / Bold | Do Hyeon | black: all text |
| `flippergrey-{medium,semibold,bold}.ttf` (about 415 KB each) | Barlow Medium / SemiBold / Bold | IBM Plex Sans KR Medium / SemiBold / Bold | grey: labels, keys, pads |
| `flippergreylcd-regular.ttf` (about 350 KB) | DotGothic16 | NeoDunggeunmo (Neo둥근모) | grey: values and readouts (LCD dots) |
| `flipperpurple-{regular,bold}.ttf` (about 360 / 315 KB) | Jersey 15, drawn at 128 % | Galmuri11 / Galmuri11 Bold | purple: all text |

## Sources (all SIL Open Font License 1.1)

- **Barlow** and **Barlow Condensed** 1.408, Copyright 2017 The Barlow Project Authors. `OFL-Barlow.txt`.
- **Do Hyeon** 1.001, Copyright 2018 The Do Hyeon Project Authors. `OFL-DoHyeon.txt`.
- **IBM Plex Sans KR** 1.003, Copyright 2017 IBM Corp., Reserved Font Name "Plex" (not used: the result is
  renamed). `OFL-IBMPlexSansKR.txt`.
- **DotGothic16** 1.100, Copyright 2020 The DotGothic16 Project Authors. `OFL-DotGothic16.txt`.
- **NeoDunggeunmo** (Neo둥근모) 1.600: the original font by Jungtae Kim (public domain), converted and extended by
  Dalgona. `OFL-NeoDunggeunmo.txt`. (Taken from a repackaged npm release; check against the official release
  before a public build.)
- **Jersey 15** 1.001, Copyright 2023 The Soft Type Project Authors. `OFL-Jersey15.txt`.
- **Galmuri11** 2.40.3, Copyright 2019–2025 Lee Minseo. `OFL-Galmuri.txt`.

## What was modified

Modified Versions of the fonts above, **renamed** "flipper black", "flipper grey", "flipper grey lcd" and
"flipper purple", so no Reserved Font Name is used:

- merged as in the table; outlines of the second and third font scaled into the first font's units per em
  (NeoDunggeunmo 1024 → 1000, Galmuri 1200 → 1055)
- Jersey 15 drawn 128 % larger (its units per em lowered from 1350 to 1055; the outlines are unchanged), as the
  design page does with CSS size-adjust, because it is a small pixel face
- TrueType instructions and vertical-layout tables dropped, the clip box (win metrics) widened to every glyph;
  line metrics are the first font's
- subset: ASCII + Latin-1, the UI's symbols, the 2,350 common Hangul syllables and every Hangul syllable in
  `plugin/Source`
- names, version, weight class and style bits rewritten
- 0.7.2 (`tools/font_fixups.py`, run by both build scripts): digits 0–9 take one width (the widest digit's, each
  outline centred; no kerning next to a digit) in every face but grey lcd, which is already one cell wide; the black
  and grey word space is 0.24 em (was Barlow's 0.20 em)
- 0.7.2: purple's Galmuri drawn 88 % and one of its cells below the baseline, so its middle sits on Jersey's capitals'
  middle (it stood 11 % of an em higher: "칩을 MIDI로" read MIDI small and sunk)

Rebuild: `python3 tools/make_skin_fonts.py <folder with the downloaded fonts>` (needs fontTools 4.40 or newer).
