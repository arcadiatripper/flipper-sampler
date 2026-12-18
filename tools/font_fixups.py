# SPDX-License-Identifier: MIT
"""Last steps of every flipper font build (tools/make_fonts.py, tools/make_skin_fonts.py), 0.7.2 #65.

- Tabular digits: 0-9 all take the widest digit's advance, each outline centred in it (shapes unchanged), and no
  kerning before or after a digit. A value drawn left-aligned ("10.0 st" → "00.0 st") keeps its unit in place.
- Word space: the black and grey label faces had Barlow's 0.20 em space, which with the small, tracked ui sizes read
  as no space ("판잡기"); they get 0.24 em, the space of flipper ui (about a quarter of its Hangul letter).
  flipper grey lcd keeps its one-cell (0.50 em) space: its grid is fixed width.

Run on the built fonts after a change here (it is idempotent):

    python3 tools/font_fixups.py
"""
from __future__ import annotations

import sys
from pathlib import Path

from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "fonts"
DIGITS = "0123456789"
SPACE_EM = 0.24

# file stem prefix → (tabular digits, word space in em or None = keep)
RULES = {
    "flipperui-": (True, None),
    "flipperblack-": (True, SPACE_EM),
    "flippergrey-": (True, SPACE_EM),
    "flippergreylcd-": (False, None),  # already one cell wide
    "flipperpurple-": (True, None),
}


def _pair_lookups(font: TTFont):
    if "GPOS" not in font:
        return
    for lookup in font["GPOS"].table.LookupList.Lookup:
        for st in lookup.SubTable:
            if lookup.LookupType == 9:
                if st.ExtensionLookupType != 2:
                    continue
                st = st.ExtSubTable
            elif lookup.LookupType != 2:
                continue
            yield st


def drop_digit_kerning(font: TTFont, digits: set[str]) -> None:
    for st in _pair_lookups(font):
        cov = st.Coverage.glyphs
        if st.Format == 1:
            keep = [(g, ps) for g, ps in zip(cov, st.PairSet) if g not in digits]
            for _, ps in keep:
                ps.PairValueRecord = [pv for pv in ps.PairValueRecord if pv.SecondGlyph not in digits]
                ps.PairValueCount = len(ps.PairValueRecord)
            st.Coverage.glyphs = [g for g, _ in keep]
            st.PairSet = [ps for _, ps in keep]
            st.PairSetCount = len(st.PairSet)
        else:
            st.Coverage.glyphs = [g for g in cov if g not in digits]
            # class 0 of the second glyph: the "any other glyph" class, no adjustment
            for g in digits:
                st.ClassDef2.classDefs.pop(g, None)
            for rec in st.Class1Record:
                v = rec.Class2Record[0].Value1
                if v is not None and getattr(v, "XAdvance", 0):
                    raise SystemExit("a kerning pair with class 0 as the second glyph: digits would still kern")


def tabular_digits(font: TTFont) -> int:
    cmap, hmtx, glyf = font.getBestCmap(), font["hmtx"], font["glyf"]
    names = [cmap[ord(c)] for c in DIGITS]
    width = max(hmtx[n][0] for n in names)
    for n in names:
        adv, _ = hmtx[n]
        g = glyf[n]
        if g.isComposite():
            raise SystemExit(f"{n}: composite digit")
        if g.numberOfContours:
            g.recalcBounds(glyf)
            dx = round((width - (g.xMax - g.xMin)) / 2) - g.xMin  # centre the outline in the new advance
            g.coordinates.translate((dx, 0))
            g.recalcBounds(glyf)
        hmtx[n] = (width, g.xMin if g.numberOfContours else 0)
    drop_digit_kerning(font, set(names))
    return width


def set_space(font: TTFont, em: float) -> int:
    cmap, hmtx = font.getBestCmap(), font["hmtx"]
    adv = round(em * font["head"].unitsPerEm)
    for cp in (0x20, 0xA0):
        if cp in cmap:
            hmtx[cmap[cp]] = (adv, 0)
    return adv


def apply(font: TTFont, stem: str) -> str:
    for prefix, (tab, space) in RULES.items():
        if stem.startswith(prefix):
            done = []
            if tab:
                done.append(f"digits {tabular_digits(font)}")
            if space is not None:
                done.append(f"space {set_space(font, space)}")
            hhea = font["hhea"]
            hhea.advanceWidthMax = max(m[0] for m in font["hmtx"].metrics.values())
            return ", ".join(done) or "unchanged"
    raise SystemExit(f"{stem}: no fix-up rule")


def main() -> int:
    for path in sorted(OUT.glob("flipper*.ttf")):
        font = TTFont(path)
        what = apply(font, path.stem)
        font.save(path)
        print(f"{path.name}: {what}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
