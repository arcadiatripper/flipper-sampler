# SPDX-License-Identifier: MIT
"""Builds the bundled UI fonts "flipper ui" (assets/fonts/flipperui-{medium,semibold,bold}.ttf).

Each weight is one merged TrueType font:
  - Latin, digits, punctuation and the symbols it has: Fredoka (variable, instanced at the weight, wdth 100)
  - Hangul and the symbols Fredoka lacks (♪, arrows, ★ …): NanumSquareRound (CFF, converted to quadratic
    TrueType outlines with cu2qu)

    medium   = Fredoka 400 + NanumSquareRound R   (small text, hints, captions)
    semibold = Fredoka 600 + NanumSquareRound B   (most UI text)
    bold     = Fredoka 700 + NanumSquareRound EB  (logo, pad numbers, values)

(0.7.2, #54) Fredoka's strokes are about 1.5 times Nanum's at the same number: medium's Latin went to 400 (it was
500 beside Nanum R) and bold's Hangul to EB (it was B, as semibold's: the two read one weight in Korean). R, B and
EB have the same advances, so no line moves.

Both fonts are 1000 units per em, so the Hangul keeps its size and baseline as in a browser that falls back from
Fredoka to NanumSquareRound (the design mock). Vertical metrics are Fredoka's; the script checks that no kept
glyph reaches past them (no clipping).

Subset: ASCII + Latin-1, the symbols the UI uses, the 2,350 common Hangul syllables (KS X 1001) plus every Hangul
syllable that appears in plugin/Source.

The result is a Modified Version of both fonts under the SIL OFL 1.1, renamed "flipper ui" (neither Reserved Font
Name is used). See assets/fonts/README.md.

    python3 tools/make_fonts.py <Fredoka.ttf> <folder with NanumSquareRoundOTF{R,B}.otf>

Needs fontTools (4.40 or newer).
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

from fontTools import subset
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import font_fixups  # noqa: E402
from fontTools.varLib import instancer

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "fonts"
VERSION = "0.2.2"

# weight name, Fredoka wght, NanumSquareRound file suffix
WEIGHTS = (("medium", 400, "R"), ("semibold", 600, "B"), ("bold", 700, "EB"))

# symbols the UI draws as text (the ones neither font has, such as undo / redo arrows, are drawn as pixel icons)
SYMBOLS = {0x2010, 0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x2212, 0x00B7, 0x00D7,
           0x2039, 0x203A, 0x2190, 0x2191, 0x2192, 0x2193, 0x2194, 0x25B2, 0x25B6, 0x25BC, 0x25C0, 0x25A0,
           0x2605, 0x2606, 0x266A}

COPYRIGHT = ("Copyright 2016 The Fredoka Project Authors (https://github.com/hafontia/Fredoka-One). "
             "Copyright (c) 2017 NAVER Corporation. Font designed by Sandoll Communications Inc.")
LICENSE = ("This Font Software is licensed under the SIL Open Font License, Version 1.1. "
           "This license is available with a FAQ at: https://openfontlicense.org")
DESCRIPTION = ("Modified Version of Fredoka and NanumSquareRound, renamed: merged (Latin from Fredoka, Hangul from "
               "NanumSquareRound), subset and instanced for flipper by tripper.")


def ksx1001_hangul() -> set[int]:
    out = set()
    for cp in range(0xAC00, 0xD7A4):
        try:
            if len(chr(cp).encode("euc-kr")) == 2:  # 8-byte make-up sequences = not one of the 2,350
                out.add(cp)
        except UnicodeEncodeError:
            pass
    return out


def source_hangul() -> set[int]:
    chars = set()
    for p in list((ROOT / "plugin" / "Source").glob("*.cpp")) + list((ROOT / "plugin" / "Source").glob("*.h")):
        chars |= {ord(c) for c in re.findall(r"[가-힣ㄱ-ㆎ]", p.read_text(encoding="utf-8"))}
    return chars


def unicodes() -> set[int]:
    return set(range(0x20, 0x7F)) | set(range(0xA0, 0x100)) | SYMBOLS | ksx1001_hangul() | source_hangul()


def fredoka_instance(src: Path, wght: int, wanted: set[int]) -> TTFont:
    font = instancer.instantiateVariableFont(TTFont(src), {"wght": wght, "wdth": 100})
    opts = subset.Options()
    opts.layout_features = ["kern"]
    opts.name_IDs = ["*"]
    opts.notdef_outline = True
    opts.glyph_names = True
    s = subset.Subsetter(opts)
    s.populate(unicodes=wanted & set(font.getBestCmap()))
    s.subset(font)
    return font


def has_outline(glyphset, name: str) -> bool:
    pen = BoundsPen(glyphset)
    glyphset[name].draw(pen)
    return pen.bounds is not None


def add_nanum(font: TTFont, nanum_path: Path, wanted: set[int]) -> list[int]:
    """Copies the Nanum glyphs for the wanted code points Fredoka lacks; returns the ones neither font has."""
    nanum = TTFont(nanum_path)
    ncmap, ngs, nhmtx = nanum.getBestCmap(), nanum.getGlyphSet(), nanum["hmtx"]
    have = set(font.getBestCmap())
    glyf, hmtx = font["glyf"], font["hmtx"]
    order = font.getGlyphOrder()
    missing, added = [], {}
    for cp in sorted(wanted - have):
        src = ncmap.get(cp)
        # NanumSquareRound maps every syllable but only draws the common ones: a blank one is not "there"
        if src is None or not has_outline(ngs, src):
            missing.append(cp)
            continue
        if src not in added:
            name = f"uni{cp:04X}"
            pen = TTGlyphPen(None)
            # CFF contours run the other way round; max_err 1 unit = 1/1000 em, far below a pixel at UI sizes
            ngs[src].draw(Cu2QuPen(pen, max_err=1.0, reverse_direction=True))
            g = pen.glyph()
            g.recalcBounds(glyf)
            glyf.glyphs[name] = g
            order.append(name)
            hmtx.metrics[name] = (nhmtx[src][0], g.xMin if g.numberOfContours else 0)
            added[src] = name
        for table in font["cmap"].tables:
            if table.isUnicode():
                table.cmap[cp] = added[src]
    font.setGlyphOrder(order)
    glyf.glyphOrder = order
    return missing


def rename(font: TTFont, weight: str, wght: int) -> None:
    style = {"medium": "Medium", "semibold": "SemiBold", "bold": "Bold"}[weight]
    family = "flipper ui"
    ribbi = weight == "bold"
    names = {
        0: COPYRIGHT,
        1: family if ribbi else f"{family} {style}",
        2: "Bold" if ribbi else "Regular",
        3: f"{VERSION};tripper;flipperui-{weight}",
        4: f"{family} {style}",
        5: f"Version {VERSION}; Fredoka 2.001, NanumSquareRound 1.000",
        6: f"flipperui-{weight}",
        10: DESCRIPTION,
        13: LICENSE,
        14: "https://openfontlicense.org",
        16: family,
        17: style,
    }
    table = font["name"]
    table.names = []
    for nid, text in names.items():
        table.setName(text, nid, 3, 1, 0x409)
    os2, head = font["OS/2"], font["head"]
    os2.usWeightClass = wght
    os2.fsSelection = (os2.fsSelection & ~0b1100001) | (0b100000 if ribbi else 0b1000000)  # BOLD or REGULAR
    head.macStyle = 1 if ribbi else 0
    os2.achVendID = "NONE"
    os2.recalcUnicodeRanges(font)
    if hasattr(os2, "recalcCodePageRanges"):
        os2.recalcCodePageRanges(font)


def check_metrics(font: TTFont) -> tuple[int, int]:
    """Fredoka's vertical metrics stay; returns the lowest and highest point of any glyph (must fit inside)."""
    glyf = font["glyf"]
    lo, hi = 0, 0
    for name in font.getGlyphOrder():
        g = glyf[name]
        if g.numberOfContours:
            g.recalcBounds(glyf)
            lo, hi = min(lo, g.yMin), max(hi, g.yMax)
    os2, hhea = font["OS/2"], font["hhea"]
    if hi > os2.usWinAscent or -lo > os2.usWinDescent:
        raise SystemExit(f"a glyph reaches {lo}..{hi}, past the win metrics {os2.usWinDescent}/{os2.usWinAscent}")
    assert hhea.ascent == os2.sTypoAscender and hhea.descent == os2.sTypoDescender
    return lo, hi


def build(fredoka: Path, nanum_dir: Path, weight: str, wght: int, suffix: str) -> Path:
    wanted = unicodes()
    font = fredoka_instance(fredoka, wght, wanted)
    missing = add_nanum(font, nanum_dir / f"NanumSquareRoundOTF{suffix}.otf", wanted)
    if any(cp in source_hangul() for cp in missing):
        raise SystemExit("a Hangul letter in plugin/Source has no glyph")
    for cp in missing:
        if cp in SYMBOLS:
            print(f"  note: U+{cp:04X} {chr(cp)} is in neither font")
    for tag in ("STAT", "MVAR", "HVAR", "fvar", "gvar", "avar", "cvar"):
        if tag in font:
            del font[tag]
    rename(font, weight, wght)
    font_fixups.apply(font, f"flipperui-{weight}")  # tabular digits, word space (0.7.2 #65)
    lo, hi = check_metrics(font)
    out = OUT / f"flipperui-{weight}.ttf"
    font.save(out)
    print(f"  glyphs {lo}..{hi} inside ascender {font['hhea'].ascent} / descender {font['hhea'].descent}")
    return out


def main() -> int:
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    fredoka, nanum_dir = Path(sys.argv[1]), Path(sys.argv[2])
    total = 0
    for weight, wght, suffix in WEIGHTS:
        out = build(fredoka, nanum_dir, weight, wght, suffix)
        f = TTFont(out)
        cmap = f.getBestCmap()
        size = out.stat().st_size
        total += size
        print(f"{out.name}: {size // 1024} KB, {len(f.getGlyphOrder())} glyphs, "
              f"hangul {sum(1 for c in cmap if 0xAC00 <= c <= 0xD7A3)}, symbols {len(SYMBOLS & set(cmap))}/{len(SYMBOLS)}")
    print(f"total {total // 1024} KB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
