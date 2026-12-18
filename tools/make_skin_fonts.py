# SPDX-License-Identifier: MIT
"""Builds the fonts of the engine skins (assets/fonts/flipper{black,grey,greylcd,purple}-*.ttf).

Each file is one merged TrueType font, like "flipper ui" (tools/make_fonts.py): the skin's Latin face first, its
Hangul face for what the Latin face lacks, then "flipper ui" of the same weight for anything still missing (a few
symbols), the way the design page falls back from one font to the next.

    family            weight     Latin (and digits)           Hangul                     used for
    flipper black     medium     Barlow Condensed Medium      Do Hyeon                   black: all text
                      semibold   Barlow Condensed SemiBold    Do Hyeon
                      bold       Barlow Condensed Bold        Do Hyeon
    flipper grey      medium     Barlow Medium                IBM Plex Sans KR Medium    grey: labels, keys
                      semibold   Barlow SemiBold              IBM Plex Sans KR SemiBold
                      bold       Barlow Bold                  IBM Plex Sans KR Bold
    flipper grey lcd  regular    DotGothic16                  Neo둥근모 (NeoDunggeunmo)  grey: values, readouts
    flipper purple    regular    Jersey 15 (drawn 128 %)      Galmuri11                  purple: all text
                      bold       Jersey 15 (drawn 128 %)      Galmuri11 Bold

Outlines are scaled into the first font's units per em, so every face keeps the size it has on the design page.
Jersey 15 is a small pixel face: the page draws it at 128 % (CSS size-adjust); here its units per em are divided by
1.28 instead, which draws it the same, with Galmuri scaled to match.

Subset: ASCII + Latin-1, the symbols the UI uses, the 2,350 common Hangul syllables (KS X 1001) and every Hangul
syllable in plugin/Source. All sources are under the SIL OFL 1.1; the results are Modified Versions, renamed (no
Reserved Font Name is used). See assets/fonts/README.md.

    python3 tools/make_skin_fonts.py <folder with the source fonts>

The folder holds barlow-condensed/, barlow/, do-hyeon/, ibm-plex-sans-kr/, dotgothic16/, neodgm/, jersey15/,
galmuri/ as downloaded (see assets/fonts/README.md for versions). Needs fontTools 4.40 or newer.
"""
from __future__ import annotations

import sys
from pathlib import Path

from fontTools import subset
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from fontTools.ttLib.tables import ttProgram

sys.path.insert(0, str(Path(__file__).resolve().parent))
from make_fonts import SYMBOLS, unicodes, source_hangul  # noqa: E402
import font_fixups  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets" / "fonts"
VERSION = "0.4.0"

LICENSE = ("This Font Software is licensed under the SIL Open Font License, Version 1.1. "
           "This license is available with a FAQ at: https://openfontlicense.org")

# (file stem, family, style, weight class, [(source path, scale to the first font's upm or None = from upm)],
#  upm divisor for the first font (1.28 = draw it 128 %), copyright)
FUI = "@ui"  # assets/fonts/flipperui-<weight>.ttf
BUILDS = [
    ("flipperblack-medium", "flipper black", "Medium", 500,
     ["barlow-condensed/BarlowCondensed-Medium.ttf", "do-hyeon/DoHyeon-Regular.ttf", FUI + "medium"], 1.0),
    ("flipperblack-semibold", "flipper black", "SemiBold", 600,
     ["barlow-condensed/BarlowCondensed-SemiBold.ttf", "do-hyeon/DoHyeon-Regular.ttf", FUI + "semibold"], 1.0),
    ("flipperblack-bold", "flipper black", "Bold", 700,
     ["barlow-condensed/BarlowCondensed-Bold.ttf", "do-hyeon/DoHyeon-Regular.ttf", FUI + "bold"], 1.0),
    ("flippergrey-medium", "flipper grey", "Medium", 500,
     ["barlow/Barlow-Medium.ttf", "ibm-plex-sans-kr/IBMPlexSansKR-Medium.ttf", FUI + "medium"], 1.0),
    ("flippergrey-semibold", "flipper grey", "SemiBold", 600,
     ["barlow/Barlow-SemiBold.ttf", "ibm-plex-sans-kr/IBMPlexSansKR-SemiBold.ttf", FUI + "semibold"], 1.0),
    ("flippergrey-bold", "flipper grey", "Bold", 700,
     ["barlow/Barlow-Bold.ttf", "ibm-plex-sans-kr/IBMPlexSansKR-Bold.ttf", FUI + "bold"], 1.0),
    ("flippergreylcd-regular", "flipper grey lcd", "Regular", 400,
     ["dotgothic16/DotGothic16-Regular.ttf", "neodgm/NeoDunggeunmo.ttf", FUI + "semibold"], 1.0),
    ("flipperpurple-regular", "flipper purple", "Regular", 400,
     ["jersey15/Jersey15-Regular.ttf", "galmuri/Galmuri11.ttf", FUI + "semibold"], 1.28),
    ("flipperpurple-bold", "flipper purple", "Bold", 700,
     ["jersey15/Jersey15-Regular.ttf", "galmuri/Galmuri11-Bold.ttf", FUI + "bold"], 1.28),
]

SOURCES = {
    "barlow-condensed": "Barlow Condensed 1.408, Copyright 2017 The Barlow Project Authors (https://github.com/jpt/barlow)",
    "barlow": "Barlow 1.408, Copyright 2017 The Barlow Project Authors (https://github.com/jpt/barlow)",
    "do-hyeon": "Do Hyeon 1.001, Copyright 2018 The Do Hyeon Project Authors",
    "ibm-plex-sans-kr": "IBM Plex Sans KR 1.003, Copyright 2017 IBM Corp. (Reserved Font Name Plex, not used here)",
    "dotgothic16": "DotGothic16 1.100, Copyright 2020 The DotGothic16 Project Authors",
    "neodgm": "NeoDunggeunmo 1.600, original font by Jungtae Kim (public domain), conversion and additions by Dalgona",
    "jersey15": "Jersey 15 1.001, Copyright 2023 The Soft Type Project Authors",
    "galmuri": "Galmuri11 2.40.3, Copyright 2019-2025 Lee Minseo",
}


# 0.7.2 #66: Galmuri11 stood 11 % of an em above Jersey's capitals (its 11 cells from the baseline up, the caps 0-750).
# Drawn 88 % and one of its (scaled) cells below the baseline, its middle sits on the capitals' middle, as clean's
# Hangul does on Fredoka's. Whole cells, so the letters keep their own grid.
HANGUL_FIT = {"galmuri": (0.88, -1)}  # (scale, cells moved up)
GALMURI_CELLS = 12  # Galmuri11: 12 cells per em


def source_path(src: str, folder: Path) -> Path:
    if src.startswith(FUI):
        return OUT / f"flipperui-{src[len(FUI):]}.ttf"
    return folder / src


def has_outline(glyphset, name: str) -> bool:
    pen = BoundsPen(glyphset)
    glyphset[name].draw(pen)
    return pen.bounds is not None


def first_font(path: Path, wanted: set[int]) -> TTFont:
    font = TTFont(path)
    opts = subset.Options()
    opts.layout_features = ["kern"]
    opts.name_IDs = ["*"]
    opts.notdef_outline = True
    opts.glyph_names = True
    opts.hinting = False
    s = subset.Subsetter(opts)
    s.populate(unicodes=wanted & set(font.getBestCmap()))
    s.subset(font)
    # pixel and display faces: drop the TrueType instructions (hinting = False above) so outlines draw as designed
    return font


def add_from(font: TTFont, src_path: Path, wanted: set[int], scale: float, dy: float = 0.0) -> int:
    """Copies the glyphs for the wanted code points the font lacks (scaled); returns how many were added."""
    src = TTFont(src_path)
    scmap, sgs, shmtx = src.getBestCmap(), src.getGlyphSet(), src["hmtx"]
    have = set(font.getBestCmap())
    glyf, hmtx = font["glyf"], font["hmtx"]
    order = font.getGlyphOrder()
    added: dict[str, str] = {}
    count = 0
    for cp in sorted(wanted - have):
        gname = scmap.get(cp)
        if gname is None or (cp > 0x20 and cp != 0xA0 and not has_outline(sgs, gname)):
            continue
        if gname not in added:
            name = f"uni{cp:04X}"
            while name in glyf.glyphs:
                name += "_"
            pen = TTGlyphPen(None)
            rec = DecomposingRecordingPen(sgs)  # components drawn out: they name glyphs of the other font
            sgs[gname].draw(rec)
            rec.replay(TransformPen(pen, (scale, 0, 0, scale, 0, dy)))
            g = pen.glyph()
            g.recalcBounds(glyf)
            glyf.glyphs[name] = g
            order.append(name)
            hmtx.metrics[name] = (round(shmtx[gname][0] * scale), g.xMin if g.numberOfContours else 0)
            added[gname] = name
        for table in font["cmap"].tables:
            if table.isUnicode():
                table.cmap[cp] = added[gname]
        count += 1
    font.setGlyphOrder(order)
    glyf.glyphOrder = order
    return count


def rescale_upm(font: TTFont, divisor: float) -> None:
    """Draws the whole font `divisor` times larger by lowering its units per em (outlines untouched)."""
    if divisor == 1.0:
        return
    font["head"].unitsPerEm = round(font["head"].unitsPerEm / divisor)


def rename(font: TTFont, stem: str, family: str, style: str, wclass: int, copyright: str, description: str) -> None:
    ribbi = style in ("Regular", "Bold")
    names = {
        0: copyright,
        1: family if ribbi else f"{family} {style}",
        2: style if ribbi else "Regular",
        3: f"{VERSION};tripper;{stem}",
        4: f"{family} {style}",
        5: f"Version {VERSION}",
        6: stem,
        10: description,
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
    os2.usWeightClass = wclass
    bold = style == "Bold"
    os2.fsSelection = (os2.fsSelection & ~0b1100001) | (0b100000 if bold else 0b1000000)
    head.macStyle = 1 if bold else 0
    os2.achVendID = "NONE"
    os2.recalcUnicodeRanges(font)
    if hasattr(os2, "recalcCodePageRanges"):
        os2.recalcCodePageRanges(font)


def fit_win_metrics(font: TTFont) -> tuple[int, int]:
    """Keeps the first font's line metrics (hhea, typo) and widens the clip box (win) to every glyph."""
    glyf = font["glyf"]
    lo, hi = 0, 0
    for name in font.getGlyphOrder():
        g = glyf[name]
        if g.numberOfContours:
            g.recalcBounds(glyf)
            lo, hi = min(lo, g.yMin), max(hi, g.yMax)
    os2 = font["OS/2"]
    os2.usWinAscent = max(os2.usWinAscent, hi)
    os2.usWinDescent = max(os2.usWinDescent, -lo)
    return lo, hi


def build(stem: str, family: str, style: str, wclass: int, srcs: list[str], divisor: float, folder: Path) -> Path:
    wanted = unicodes()
    paths = [source_path(s, folder) for s in srcs]
    font = first_font(paths[0], wanted)
    for tag in ("vhea", "vmtx", "VORG"):
        if tag in font:
            del font[tag]
    upm0 = font["head"].unitsPerEm
    rescale_upm(font, divisor)
    target = font["head"].unitsPerEm
    counts = []
    for p in paths[1:]:
        upm = TTFont(p, lazy=True)["head"].unitsPerEm
        fit, cells = HANGUL_FIT.get(p.parent.name, (1.0, 0))
        cell = target / GALMURI_CELLS * fit
        counts.append(add_from(font, p, wanted, target / upm * fit, round(cells * cell)))
    for tag in ("STAT", "MVAR", "HVAR", "fvar", "gvar", "avar", "cvar", "fpgm", "prep", "cvt ", "gasp", "hdmx", "LTSH", "VDMX", "vhea", "vmtx", "VORG", "BASE"):
        if tag in font:
            del font[tag]
    for name in font.getGlyphOrder():  # no instructions left anywhere (the fonts were merged unhinted)
        g = font["glyf"][name]
        if hasattr(g, "program"):
            g.program = ttProgram.Program()
            g.program.fromBytecode(b"")
    if "maxp" in font:
        font["maxp"].maxSizeOfInstructions = 0
    folders = [s.split("/")[0] for s in srcs if not s.startswith(FUI)]
    copyright = " ".join(SOURCES[f] + "." for f in folders)
    desc = (f"Modified Version, renamed: {' + '.join(SOURCES[f].split(',')[0] for f in folders)} merged"
            f"{' (drawn at 128 %)' if divisor != 1.0 else ''}, subset for flipper by tripper.")
    rename(font, stem, family, style, wclass, copyright, desc)
    font_fixups.apply(font, stem)  # tabular digits, word space (0.7.2 #65)
    lo, hi = fit_win_metrics(font)
    out = OUT / f"{stem}.ttf"
    font.save(out)
    cmap = TTFont(out).getBestCmap()
    hangul = sum(1 for c in cmap if 0xAC00 <= c <= 0xD7A3)
    lacking = sorted(c for c in source_hangul() if c not in cmap)
    if lacking:
        raise SystemExit(f"{stem}: Hangul in plugin/Source without a glyph: {''.join(map(chr, lacking))}")
    print(f"{out.name}: {out.stat().st_size // 1024} KB, upm {upm0}→{target}, added {counts}, hangul {hangul}, "
          f"symbols {len(SYMBOLS & set(cmap))}/{len(SYMBOLS)}, glyphs {lo}..{hi}")
    return out


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    folder = Path(sys.argv[1])
    total = 0
    for stem, family, style, wclass, srcs, divisor in BUILDS:
        total += build(stem, family, style, wclass, srcs, divisor, folder).stat().st_size
    print(f"total {total // 1024} KB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
