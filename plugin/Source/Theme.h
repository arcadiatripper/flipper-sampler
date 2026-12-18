// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Design tokens in one place: the 버터 palette (day, from the design mock) and its night, the pad colours,
// the fonts. Every colour the UI draws comes from here. The drawing helpers the controls and the editor share
// (sticker, well, dot grid, step circle, soon badge, hatching, pads, tips, pixel icons) are declared at the end
// and live in Widgets.cpp.
//
// Engine skins (0.4.0, the skins page, 레네 2026-10-15): picking the black, grey or purple engine dresses the
// window as that machine. A skin is the same 13 tokens with the machine's colours, the materials the painters draw
// (Extra: keys with an edge and a sheen, screens, bands, rubber pads …) and its fonts. Positions never change, so a
// skin survives layout changes. Every skin has a night. The painters switch on `skin`.
#pragma once

#include <unordered_map>

#include <juce_graphics/juce_graphics.h>
#include <array>
#include <cmath>
#include "Fonts.h"

namespace juce
{
class Component;
}

namespace theme
{
using Weight = flipperfonts::Weight;

struct Palette
{
    const char* name;
    juce::Colour paper;     // window background
    juce::Colour dot;       // dot grid (16 px pitch)
    juce::Colour card;      // keys, fields, waveform box, pads base
    juce::Colour ink;       // text, outlines
    juce::Colour soft;      // captions, secondary text
    juce::Colour well;      // segmented wells, chop bar, drawer, pond
    juce::Colour pick;      // the picked choice
    juce::Colour pickText;  // text on pick (stays dark at night)
    juce::Colour led;       // LED on, panic, playhead (the logo's dot is its own token: mat.logoDot, the brand's red)
    juce::Colour meter;     // knob value arc
    juce::Colour track;     // fields, scroll bar track, S/E strip
    juce::Colour play;      // a pad while it sounds
    juce::Colour shadow;    // hard sticker shadows
};

// (0.7.2, #67) named colours outside the skins' palettes (the palettes' own reds and LEDs are per skin on purpose)
inline const juce::Colour overload (0xffe0412f);   // a level over full scale, in every skin (red is sound: not the LED)
inline const juce::Colour cleanGold (0xffffd23f);  // clean's pick: the deck's labels and its lit pads
inline const juce::Colour plateGold (0xfff5c518);  // the deck's brass 45 adapter (black, grey, purple)
inline const juce::Colour crtGold (0xffffd84a);    // purple's CRT plate text
// the fx slots as the mock draws them (clean): filter blue, punch amber, distort red, crush green, tape teal,
// chorus pink, noise tan, echo indigo, space violet, all the ink; the fx pads' groups use the same hues
inline constexpr uint32_t fxSlot[] { 0xff48b0f5, 0xffffb12a, 0xffff5468, 0xff9acd4a, 0xff2ec4b0,
                                     0xfff47ab5, 0xffc9a27e, 0xff6b7cff, 0xffb07cf0, 0xff3b2a24 };
inline constexpr uint32_t fxGroup[] { fxSlot[2], fxSlot[1], fxSlot[4], 0xff7a80ff };  // red, amber, teal, blue

// Authentic Hardware-Faithful Futuristic Palettes (Flipper 2.0):
// clean (Mystical Tripper Klein-Blue & Opalescent Aurora Crystal),
// black/1200 (SP-1200 Steel Slate Day / Jet Black Anniversary Gold Night),
// grey/m60 (MPC60 Warm Putty & Sage LCD Day / MPC60-3000 Stealth Charcoal & Glowing EL Cyan-Mint LCD Night),
// purple/spc (SNES Console Lavender Day / Hyper-Indigo Neon Violet Night) + optional sfc (Japan 4-Color ABXY!).
// clang-format off
inline const Palette butter { "clean",
    juce::Colour (0xffe6ecf9), juce::Colour (0xffd2dcf2), juce::Colour (0xfff8faff), juce::Colour (0xff111433),
    juce::Colour (0xff464f78), juce::Colour (0xffd4dcf2), juce::Colour (0xff3b52ff), juce::Colour (0xffffffff),
    juce::Colour (0xffff3b4e), juce::Colour (0xff1678d8), juce::Colour (0xffdbe2f5), juce::Colour (0xff19234a),
    juce::Colour (0x240b1433) };

inline const Palette butterNight { "clean night",
    juce::Colour (0xff080a1e), juce::Colour (0xff161c42), juce::Colour (0xff14193c), juce::Colour (0xffeef2ff),
    juce::Colour (0xff8999cc), juce::Colour (0xff050716), juce::Colour (0xff455ff7), juce::Colour (0xffffffff),
    juce::Colour (0xffff3b4e), juce::Colour (0xff38e8ff), juce::Colour (0xff0e1230), juce::Colour (0xff212a5e),
    juce::Colour (0xff03040e) };
// clang-format on

// the names the editor used before 0.2.2
inline const Palette& tripperDay = butter;
inline const Palette& tripperNight = butterNight;

// --- engine skins ---------------------------------------------------------------------------------------------

enum class Skin : uint8_t { clean, black, grey, purple, cyan };
constexpr int skinCount = 5;
inline const char* skinName (Skin s)
{
    static const char* names[] { "clean", "black", "grey", "purple", "cyan" };
    return names[(size_t) s];
}

// a CSS colour with alpha: rgba (r, g, b, a)
constexpr uint32_t rgba (uint32_t r, uint32_t g, uint32_t b, float a)
{
    return ((uint32_t) (a * 255.0f + 0.5f) << 24) | (r << 16) | (g << 8) | b;
}

// What a skin adds to the 13 tokens: the materials its painters draw. Unused ones stay as the clean skin's.
struct Extra
{
    uint32_t keyHi, keyLo, keyEdge, keyInk, keyGloss;   // keys: a gradient top to bottom, an edge, the print, a gloss line
    uint32_t disp, dispInk, bezel, mtrack;              // the sample screen and the pond's screen; a knob's track
    uint32_t logo, logoDot;                             // the logo's letters and its dot
    uint32_t texLight, texDark;                         // the panel's sheen (light from the top, darker to the bottom)
    // black
    uint32_t trim, trimInk, trimSoft, rule, caseC, lens;  // bands, their print, section rules, the case, an LED off
    uint32_t padHi, padLo, padPlayHi, padPlayLo, waveBg, band, pondBg, menuBg, optsBg, badge;
    float glow, glowWide;                               // LED glow (px)
    // grey
    uint32_t padFace, padInk, boxFill, lampOff, skirt, cap, capDot, rubber, rubberLo, rubberInk, rubberLip;
    // purple
    uint32_t keyLav, topC, tileMix, plateC;
};

// clang-format off
// 1200 (SP-1200): Day = 1st-run Steel Slate Blue-Grey + Pale Blue + Bright Coral-Red LED; Night = Anniversary Jet Black + Brass Gold
inline const Palette blackDay { "1200",
    juce::Colour (0xff46505c), juce::Colour (0xff38404b), juce::Colour (0xff54606e), juce::Colour (0xfff6f9fd),
    juce::Colour (0xffd2dce8), juce::Colour (0xff363e48), juce::Colour (0xff93bde6), juce::Colour (0xff101822),
    juce::Colour (0xffff6458), juce::Colour (0xffffab40), juce::Colour (0xff3d4652), juce::Colour (0xff627080),
    juce::Colour (0x360a0e14) };
inline const Palette blackNight { "1200 night",
    juce::Colour (0xff0e1117), juce::Colour (0xff1a1f29), juce::Colour (0xff181d26), juce::Colour (0xfff4efe6),
    juce::Colour (0xff9da5b5), juce::Colour (0xff07090d), juce::Colour (0xffe7bb66), juce::Colour (0xff161209),
    juce::Colour (0xffff3b2f), juce::Colour (0xffffaa3b), juce::Colour (0xff11151c), juce::Colour (0xff262d3a),
    juce::Colour (0xff050609) };
// m60 (MPC60 / MPC3000 LE): Day = Warm Putty + Backlit Sage LCD + Akai Red-Orange; Night = MPC3000 Limited Edition Matte Graphite + Grey Rubber Pads + Steel-Blue LCD + Crimson Red
inline const Palette greyDay { "m60",
    juce::Colour (0xffd6d2c7), juce::Colour (0xffc6c1b5), juce::Colour (0xffe5e1d8), juce::Colour (0xff21201d),
    juce::Colour (0xff4a4842), juce::Colour (0xffc2bdb1), juce::Colour (0xff33322e), juce::Colour (0xfff6f3ec),
    juce::Colour (0xffee4426), juce::Colour (0xff3f6b32), juce::Colour (0xffccc7bc), juce::Colour (0xff2e2d29),
    juce::Colour (0x2614120d) };
inline const Palette greyNight { "m60 night",
    juce::Colour (0xff1c1f23), juce::Colour (0xff2a2e34), juce::Colour (0xff262a30), juce::Colour (0xfff3f5f8),
    juce::Colour (0xffa4aab3), juce::Colour (0xff111316), juce::Colour (0xff7ca9db), juce::Colour (0xff0e141d),
    juce::Colour (0xffe03a2e), juce::Colour (0xff86b6ea), juce::Colour (0xff21252a), juce::Colour (0xff525860),
    juce::Colour (0xff090a0c) };
// spc (SNES SPC700): Day = Console Lavender-Silver + Violet; Night = Hyper-Indigo + Neon Violet & Cyber Cyan
inline const Palette purpleDay { "spc",
    juce::Colour (0xffd9d9e2), juce::Colour (0xffc8c8d4), juce::Colour (0xffe9e9f0), juce::Colour (0xff1f1b32),
    juce::Colour (0xff534d6d), juce::Colour (0xffc5c5d2), juce::Colour (0xff6046d4), juce::Colour (0xffffffff),
    juce::Colour (0xffe83570), juce::Colour (0xff5a42cc), juce::Colour (0xffcfcfdc), juce::Colour (0xff2b2546),
    juce::Colour (0x26120e24) };
inline const Palette purpleNight { "spc night",
    juce::Colour (0xff0d081f), juce::Colour (0xff1e1640), juce::Colour (0xff1a1338), juce::Colour (0xfff3efff),
    juce::Colour (0xff9d92c9), juce::Colour (0xff070414), juce::Colour (0xff7e4bf6), juce::Colour (0xffffffff),
    juce::Colour (0xffff428e), juce::Colour (0xff38d4ff), juce::Colour (0xff140e2d), juce::Colour (0xff281f52),
    juce::Colour (0xff04020c) };
// sfc (Super Famicom JP 4-Color): Cool Console Silver-Grey Day / Dark Console Charcoal Night + Red/Yellow/Green/Blue
inline const Palette sfcDay { "sfc",
    juce::Colour (0xffd7dbe3), juce::Colour (0xffc5cad4), juce::Colour (0xffe9ecf2), juce::Colour (0xff1c202a),
    juce::Colour (0xff50586b), juce::Colour (0xffc3c8d4), juce::Colour (0xff2962ff), juce::Colour (0xffffffff),
    juce::Colour (0xffe63946), juce::Colour (0xff1f8f54), juce::Colour (0xffcdd2dd), juce::Colour (0xff262c3a),
    juce::Colour (0x26101420) };
inline const Palette sfcNight { "sfc night",
    juce::Colour (0xff15181f), juce::Colour (0xff242936), juce::Colour (0xff222630), juce::Colour (0xfff2f4f8),
    juce::Colour (0xff98a0b2), juce::Colour (0xff0b0d12), juce::Colour (0xff2c66ee), juce::Colour (0xffffffff),
    juce::Colour (0xffe63946), juce::Colour (0xff2ec978), juce::Colour (0xff1a1d26), juce::Colour (0xff2f3545),
    juce::Colour (0xff07080c) };
// e16 (Ensoniq ES5505/ES5506): Day = Anodized Studio Graphite-Slate + Luminous Cyan VFD; Night = Midnight Obsidian + Electric Turquoise VFD
inline const Palette cyanDay { "e16",
    juce::Colour (0xff2f3640), juce::Colour (0xff242a33), juce::Colour (0xff3c4552), juce::Colour (0xffeef8ff),
    juce::Colour (0xffa9c2d4), juce::Colour (0xff20262e), juce::Colour (0xff2be6ff), juce::Colour (0xff061922),
    juce::Colour (0xffff4f5e), juce::Colour (0xff3ef2ff), juce::Colour (0xff282f39), juce::Colour (0xff485566),
    juce::Colour (0x38050a10) };
inline const Palette cyanNight { "e16 night",
    juce::Colour (0xff0c1118), juce::Colour (0xff161f2b), juce::Colour (0xff141c26), juce::Colour (0xffeef9ff),
    juce::Colour (0xff7da0b8), juce::Colour (0xff060a0f), juce::Colour (0xff2eeaff), juce::Colour (0xff04141c),
    juce::Colour (0xffff4255), juce::Colour (0xff48f7ff), juce::Colour (0xff0f1620), juce::Colour (0xff1e2a38),
    juce::Colour (0xff04070b) };

//                       keyHi       keyLo       keyEdge     keyInk      keyGloss
//                       disp        dispInk     bezel       mtrack      logo        logoDot     texLight    texDark
inline const Extra cleanDayX { 0xffffffff, 0xffedf1fc, 0xffbcc6e6, 0xff111433, rgba (255, 255, 255, .96f),
    0xff05071a, 0xffdbeaff, 0xff131942, 0xffc0c8e8, 0xff111433, 0xffff3b4e, rgba (255, 255, 255, .58f), rgba (29, 10, 113, .06f),
    0xffdbe2f5, 0xff111433, 0xff464f78, 0xffbcc6e6, 0xffcdd6f0, 0xff28315c,
    0xffffffff, 0xffeff3fd, 0xffffffff, 0xffe4eafb, 0xfff3f6fe, 0xffe3e9f9, 0xff05071a, 0xffffffff, 0xffeaf0fc, 0xffdbe2f5,
    3.5f, 9.0f,  0xffe2e8f9, 0xff111433, 0xfff3f6fe, 0xffbcc6e6, 0xffedf1fc, 0xff1f264f, 0xfff5f8ff, 0xff3b466e, 0xff262e52, 0xffedf1fc, 0xff181e3b,  0xffedf1fc, 0xffe2e8f9, 0xff1c244a, 0xff293464 };
inline const Extra cleanNightX { 0xff1c2352, 0xff13183b, 0xff344487, 0xffeef2ff, rgba (185, 220, 255, .20f),
    0xff05071a, 0xffdbeaff, 0xff030410, 0xff263166, 0xffeef2ff, 0xffff3b4e, rgba (77, 107, 255, .09f), rgba (0, 0, 0, .40f),
    0xff111638, 0xffeef2ff, 0xff8999cc, 0xff2c3a75, 0xff050716, 0xff242e60,
    0xff19204a, 0xff111636, 0xff263168, 0xff19214d, 0xff111636, 0xff0c1029, 0xff05071a, 0xff171e45, 0xff0c112b, 0xff1e2759,
    4.5f, 11.0f,  0xff19204a, 0xffeef2ff, 0xff111636, 0xff263166, 0xff1c2352, 0xff111636, 0xffeef2ff, 0xff20295c, 0xff141a3e, 0xffbcccf5, 0xff0a0e24,  0xff13183b, 0xff0d122e, 0xff171f47, 0xff232d63 };
inline const Extra blackDayX { 0xff5e6a79, 0xff4b5563, 0xff313943, 0xfff6f9fd, rgba (255, 255, 255, .14f),
    0xff0b0e13, 0xfff0e4cb, 0xff1a2028, 0xff323a45, 0xfff6f9fd, 0xffff3b2f, rgba (200, 224, 255, .10f), rgba (0, 0, 0, .20f),
    0xff3d4652, 0xfff6f9fd, 0xffd2dce8, 0xff313943, 0xff353d47, 0xff582c28,
    0xff5d6978, 0xff4c5664, 0xff5d6978, 0xff566270, 0xff4d5866, 0xff414b57, 0xff0b0e13, 0xff525e6c, 0xff404a56, 0xff586473,
    4.0f, 10.0f,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0, 0, 0, 0 };
inline const Extra blackNightX { 0xff222834, 0xff171c25, 0xff303847, 0xfff4efe6, rgba (255, 232, 180, .07f),
    0xff07090c, 0xfff0e4cb, 0xff040507, 0xff2b313d, 0xfff4efe6, 0xffff3b2f, rgba (231, 187, 102, .05f), rgba (0, 0, 0, .38f),
    0xff141820, 0xfff4efe6, 0xff9da5b5, 0xff2b3240, 0xff07090d, 0xff3b221e,
    0xff1d222c, 0xff141820, 0xff29303e, 0xff1e2430, 0xff141820, 0xff0f1218, 0xff07090c, 0xff1a1f29, 0xff10141b, 0xff212734,
    4.5f, 11.0f,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0, 0, 0, 0 };
inline const Extra greyDayX { 0xffece8df, 0xffdcd7cc, 0xffa8a397, 0xff21201d, rgba (255, 255, 250, .82f),
    0xff182619, 0xffb6de86, 0xff2e322c, 0xffb2ada1, 0xff21201d, 0xffee4426, rgba (255, 252, 240, .42f), rgba (30, 26, 18, .08f),
    0xffccc7bc, 0xff21201d, 0xff57554e, 0xffa8a397, 0xffc4bfb3, 0xff364234,
    0xffece8df, 0xffded9ce, 0xfff4f0e8, 0xffe4dfd4, 0xffe0dcd2, 0xffd2cdc2, 0xff182619, 0xffece8df, 0xffdbd6cb, 0xffd1ccc0,
    3.5f, 9.0f,
    0xffd9d4c9, 0xff21201d, 0xffe5e1d8, 0xffa8a397, 0xffe5e1d8, 0xff33322e, 0xfff0ece4, 0xff494742, 0xff35332f, 0xfff0ece4, 0xff242320,
    0, 0, 0, 0 };
inline const Extra greyNightX { 0xff353a40, 0xff282c32, 0xff4c525c, 0xfff3f5f8, rgba (255, 255, 255, .12f),
    0xff152236, 0xff9bc5f2, 0xff0b1019, 0xff343a44, 0xfff3f5f8, 0xffe03a2e, rgba (210, 224, 240, .06f), rgba (0, 0, 0, .40f),
    0xff1c1f23, 0xfff3f5f8, 0xffa4aab3, 0xff3a404a, 0xff0d0f12, 0xff2e1c1a,
    0xff52575d, 0xff43484e, 0xff646a72, 0xff525860, 0xff152236, 0xff16191d, 0xff152236, 0xff24282e, 0xff16191d, 0xff2c3138,
    4.0f, 10.0f,
    0xff4b5056, 0xfff3f5f8, 0xff1d2126, 0xff3a4048, 0xff2e333a, 0xff1f2328, 0xfff3f5f8, 0xff545960, 0xff42474d, 0xfff0f3f7, 0xff111316,
    0, 0, 0, 0 };
inline const Extra purpleDayX { 0xfff0f0f6, 0xffdfdfe8, 0xffadaac2, 0xff1f1b32, rgba (255, 255, 255, .88f),
    0xff100d24, 0xffd9cdff, 0xff241f3d, 0xffb5b2c9, 0xff1f1b32, 0xffe83570, rgba (255, 255, 255, .45f), rgba (45, 32, 95, .07f),
    0xffcfcfdc, 0xff1f1b32, 0xff534d6d, 0xffadaac2, 0xffc6c4d6, 0xff382f57,
    0xfff0f0f6, 0xffe2e2eb, 0xfff8f8fc, 0xffe8e6f2, 0xffe5e4ee, 0xffd8d7e4, 0xff100d24, 0xfff0f0f6, 0xffdfdfe9, 0xffd4d3e2,
    3.5f, 9.0f,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0xffe5e5ee, 0xffd9d9e4, 0xff2c2647, 0xff383159 };
inline const Extra purpleNightX { 0xff231a49, 0xff181135, 0xff392d6b, 0xfff3efff, rgba (175, 145, 255, .11f),
    0xff090619, 0xffd9cdff, 0xff05030e, 0xff33285e, 0xfff3efff, 0xffff428e, rgba (147, 102, 255, .08f), rgba (0, 0, 0, .40f),
    0xff161030, 0xfff3efff, 0xff9d92c9, 0xff342963, 0xff070414, 0xff32255c,
    0xff201742, 0xff161030, 0xff2d215c, 0xff211845, 0xff161030, 0xff100b24, 0xff090619, 0xff1d153d, 0xff110c26, 0xff261c4f,
    4.5f, 11.0f,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0xff1a1338, 0xff120c29, 0xff201845, 0xff2e225e };
inline const Extra sfcDayX { 0xfff3f5f8, 0xffe1e4eb, 0xffaeb5c4, 0xff1c202a, rgba (255, 255, 255, .90f),
    0xff0b0f1a, 0xfff4d966, 0xff222736, 0xffb3bac9, 0xff1c202a, 0xffe63946, rgba (255, 255, 255, .50f), rgba (20, 26, 40, .07f),
    0xffcdd2dd, 0xff1c202a, 0xff50586b, 0xffaeb5c4, 0xffc3c8d4, 0xff2a3245,
    0xfff3f5f8, 0xffe4e7ef, 0xfffafbfd, 0xffe9edf5, 0xffe5e8f0, 0xffd8dce6, 0xff0b0f1a, 0xfff3f5f8, 0xffdfe3ec, 0xffd4d9e4,
    3.5f, 9.0f,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0xffe6e9f0, 0xffdadde6, 0xff252b3b, 0xff323a4f };
inline const Extra sfcNightX { 0xff272b36, 0xff1c2029, 0xff384052, 0xfff2f4f8, rgba (255, 255, 255, .10f),
    0xff0a0d16, 0xfff4d966, 0xff06080e, 0xff323847, 0xfff2f4f8, 0xffe63946, rgba (59, 118, 255, .07f), rgba (0, 0, 0, .40f),
    0xff1a1d26, 0xfff2f4f8, 0xff98a0b2, 0xff343c4d, 0xff0b0d12, 0xff2c3345,
    0xff242934, 0xff191d26, 0xff313847, 0xff252a36, 0xff1a1d26, 0xff13161d, 0xff0a0d16, 0xff202530, 0xff141720, 0xff292f3d,
    4.0f, 10.0f,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0xff222630, 0xff181b23, 0xff252a36, 0xff31384a };
inline const Extra cyanDayX { 0xff495464, 0xff38414e, 0xff212730, 0xffeef8ff, rgba (130, 238, 255, .14f),
    0xff07151c, 0xff5ef4ff, 0xff121922, 0xff262e38, 0xffeef8ff, 0xff2be6ff, rgba (90, 230, 255, .09f), rgba (0, 0, 0, .24f),
    0xff272e38, 0xffeef8ff, 0xffa9c2d4, 0xff1f2630, 0xff1c222b, 0xff183e48,
    0xff465262, 0xff37414e, 0xff526276, 0xff414d5c, 0xff394350, 0xff2e3742, 0xff07151c, 0xff3c4756, 0xff2c3540, 0xff424f60,
    4.5f, 11.0f,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0, 0, 0, 0 };
inline const Extra cyanNightX { 0xff1c2734, 0xff121922, 0xff2a3b4e, 0xffeef9ff, rgba (70, 240, 255, .11f),
    0xff040f15, 0xff62f7ff, 0xff02080c, 0xff1f2d3c, 0xffeef9ff, 0xff2eeaff, rgba (62, 240, 255, .07f), rgba (0, 0, 0, .42f),
    0xff111822, 0xffeef9ff, 0xff7da0b8, 0xff243344, 0xff060a0f, 0xff123844,
    0xff18222e, 0xff101720, 0xff243446, 0xff1a2532, 0xff111822, 0xff0c1118, 0xff040f15, 0xff16202c, 0xff0d141c, 0xff1d2b3b,
    5.0f, 12.0f,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0, 0, 0, 0 };
// clang-format on

// --- colour maths ---------------------------------------------------------------------------------------------

// CSS color-mix (in srgb, a p, b): amountOfA of a, the rest b
inline juce::Colour mix (juce::Colour a, juce::Colour b, float amountOfA) { return b.interpolatedWith (a, amountOfA); }

// OKLCH (L 0..1, C, hue in degrees) → sRGB: the exact OKLab matrices, then each channel clamped to the sRGB gamut
// (what the browser did when it drew the mock)
inline juce::Colour oklch (float lightness, float chroma, float hueDegrees, float alpha = 1.0f)
{
    const double h = (double) hueDegrees * juce::MathConstants<double>::pi / 180.0;
    const double L = lightness, a = chroma * std::cos (h), b = chroma * std::sin (h);
    const double l_ = L + 0.3963377774 * a + 0.2158037573 * b;
    const double m_ = L - 0.1055613458 * a - 0.0638541728 * b;
    const double s_ = L - 0.0894841775 * a - 1.2914855480 * b;
    const double l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    auto encode = [] (double x) {
        x = juce::jlimit (0.0, 1.0, x);
        return (float) (x <= 0.0031308 ? 12.92 * x : 1.055 * std::pow (x, 1.0 / 2.4) - 0.055);
    };
    return juce::Colour::fromFloatRGBA (encode (+4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s),
                                        encode (-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s),
                                        encode (-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s), alpha);
}

// pad (slice) colours: by the slice's brightness (default) or 16 fixed colours, pads 17-32 a deeper tone
enum class PadColours { sound, sixteen };

struct Lch
{
    float l, c, h;
};

// the skin's lightness and chroma for the slice colours (the hue wheel is the same in every skin): clean .84 / .12,
// black .80 / .16 (LED-bright), grey .76 / .09 (printed), purple .72 / .15 (tiles)
inline Lch skinSliceLc (int)
{
    return { 0.78f, 0.15f, 0.0f };
}
inline int sliceSkin = 0;  // set by apply (Skin): which skin's lightness and chroma

inline Lch sliceLch (int slice, float brightness, PadColours mode)
{
    const auto lc = skinSliceLc (sliceSkin);
    if (mode == PadColours::sound)  // low = coral … mid = yellow / green … high = blue / violet
        return { lc.l, lc.c, 20.0f + juce::jlimit (0.0f, 1.0f, brightness) * 290.0f };
    const int i = (slice % 32 + 32) % 32;
    const bool deep = i >= 16;  // a step deeper than before 0.2.5 (레네: 17-32 were hard to tell from 1-16)
    const float dl = lc.l - 0.84f, kc = lc.c / 0.12f;
    return { (deep ? 0.70f : 0.86f) + dl, (deep ? 0.15f : 0.10f) * kc, 15.0f + 22.5f * (float) (i % 16) };
}

inline juce::Colour sliceColour (int slice, float brightness, PadColours mode)
{
    const auto c = sliceLch (slice, brightness, mode);
    return oklch (c.l, c.c, c.h);
}

// the pad colour a step deeper, so it reads on the pond
inline juce::Colour pondColour (int slice, float brightness, PadColours mode)
{
    const auto c = sliceLch (slice, brightness, mode);
    return oklch (c.l - 0.15f, c.c + 0.05f, c.h);
}

// --- active tokens (global: instances in one host share them, like mallang) ----------------------------------

inline juce::Colour paper, dot, card, ink, soft, well, pick, pickText, led, meter, track, play, shadow;
inline bool night = false;
inline bool sfcVariant = false;  // when skin == Skin::purple, use Japan Super Famicom 4-color palette
inline Skin skin = Skin::clean;
inline Extra mat = cleanDayX;    // the skin's materials (colours as 0xAARRGGBB: theme::c (mat.keyHi))
inline uint32_t revision = 1;    // goes up whenever the skin or the night changes (fonts and widths are measured again)
inline juce::Colour c (uint32_t argb) { return juce::Colour (argb); }
inline bool isDark() { return night || paper.getPerceivedBrightness() < 0.5f; }

// older names, kept for code written before 0.2.2 and mapped onto the palette above
inline juce::Colour bg, inkSoft, accent, onAccent, grid, wave, dots, outline;
inline std::array<juce::Colour, 4> slices;

// a pad's face: its colour 30 % over card (45 % for a deep one: pads 17-32 of the 16 colours)
inline juce::Colour padFill (juce::Colour padColour, bool deep = false) { return mix (padColour, card, deep ? 0.45f : 0.30f); }

inline const Palette& paletteOf (Skin s, bool atNight)
{
    switch (s)
    {
        case Skin::black: return atNight ? blackNight : blackDay;
        case Skin::grey: return atNight ? greyNight : greyDay;
        case Skin::purple: return sfcVariant ? (atNight ? sfcNight : sfcDay) : (atNight ? purpleNight : purpleDay);
        case Skin::cyan: return atNight ? cyanNight : cyanDay;
        case Skin::clean: break;
    }
    return atNight ? butterNight : butter;
}

inline const Extra& extraOf (Skin s, bool atNight)
{
    switch (s)
    {
        case Skin::black: return atNight ? blackNightX : blackDayX;
        case Skin::grey: return atNight ? greyNightX : greyDayX;
        case Skin::purple: return sfcVariant ? (atNight ? sfcNightX : sfcDayX) : (atNight ? purpleNightX : purpleDayX);
        case Skin::cyan: return atNight ? cyanNightX : cyanDayX;
        case Skin::clean: break;
    }
    return atNight ? cleanNightX : cleanDayX;
}

// the footer's ink (the credit, the handle, "report a bug", the MIDI range): black's bottom band, grey's palm rest, else
// soft, on both screens (0.7.2: the fx deck turns at night as the window does, #25)
inline juce::Colour footerInk()
{
    if (skin == Skin::grey && ! night) return soft.interpolatedWith (ink, 0.18f);
    return soft;
}

inline void applyTokens (const Palette& p, Skin s, bool atNight)
{
    paper = p.paper; dot = p.dot; card = p.card; ink = p.ink; soft = p.soft; well = p.well; pick = p.pick;
    pickText = p.pickText; led = p.led; meter = p.meter; track = p.track; play = p.play; shadow = p.shadow;
    night = atNight;
    skin = s;
    sliceSkin = (int) s;
    mat = extraOf (s, atNight);
    ++revision;

    // the pre-0.2.2 editor draws its playheads, markers, range tabs and outlines in accent: thin lines that need
    // the led red (pick yellow all but vanishes on card); its choice fills use pick directly
    bg = paper; inkSoft = soft; accent = led; onAccent = pickText; wave = ink; dots = dot; outline = ink;
    grid = mix (ink, card, 0.14f);
    for (size_t i = 0; i < slices.size(); ++i)
        slices[i] = sliceColour ((int) i * 4, 0.0f, PadColours::sixteen);
}

// a skin and the time of day; does nothing when they are already on (the editor calls it before it paints, so two
// plugin windows with different engines each draw in their own skin)
inline void apply (Skin s, bool atNight, bool sfc)
{
    if (s == skin && atNight == night && sfc == sfcVariant && revision > 1)
        return;
    sfcVariant = sfc;
    applyTokens (paletteOf (s, atNight), s, atNight);
}

inline void apply (Skin s, bool atNight)
{
    apply (s, atNight, sfcVariant);
}

// the clean skin's day or night (as before 0.4.0)
inline void apply (const Palette& p) { applyTokens (p, Skin::clean, &p == &butterNight); }

namespace detail
{
inline const bool applied = (apply (butter), true);
}

inline juce::Colour slice (int pad) { return slices[(size_t) ((pad % 4 + 4) % 4)]; }

// --- type -----------------------------------------------------------------------------------------------------

// sizes in CSS px from the mock
namespace text
{
constexpr float base = 13.5f;     // most UI text (semibold)
constexpr float caption = 10.5f;  // captions above controls (medium, soft)
constexpr int captionGap = 3;     // (0.7.2, #46) a caption's line box to its control: the window's rows and the deck alike
constexpr float small = 11.5f;    // small lines: file facts, footer, tips (medium)
constexpr float micro = 9.5f;       // (0.7.2, #47) the smallest words: the piano's note names (were 8.5)
constexpr float blockTitle = 14.0f; // (0.7.2, #47) a block's title, bold: record, fader, fx pads, an fx's detail, a take, a drum
constexpr int sideCaptionGap = 6;  // (0.7.2, #46) a caption left of its control ("chop by", the fader's curve): its words end this far before it
constexpr float knobCaption = caption, knobValue = 14.0f;  // (0.7.2, #46: the captions' one size, was 11)
constexpr float logo = 30.0f;     // bold, letter spacing -0.5 px
} // namespace text

// Text roles, as the skins page sets them per skin:
//   ui      keys, choices, switches, lists, tabs (black and grey: capitals, a little letter spacing)
//   label   captions, row titles, hints (black and grey: capitals, wider spacing)
//   value   numbers and readouts: knob values, fields, steps, the slice band (grey: the LCD dot face)
//   pad     pad numbers
enum class Role { ui, label, value, pad };

// Unified Swiss-industrial studio typography across all 4 engines: Barlow + IBM Plex Sans KR
inline flipperfonts::Family familyFor (Role) { return flipperfonts::Family::grey; }

inline float sizeFor (Role r, float cssPx)
{
    return r == Role::pad ? cssPx * 1.04f : cssPx;
}

inline float trackingFor (Role r)
{
    return r == Role::label ? 0.025f : 0.0f;
}

inline juce::Font font (Role r, float cssPx, Weight w)
{
    auto f = flipperfonts::get (familyFor (r), sizeFor (r, cssPx), w);
    const float t = trackingFor (r);
    return t > 0.0f ? f.withExtraKerningFactor (t) : f;
}
inline juce::Font font (float cssPx, Weight w) { return font (Role::ui, cssPx, w); }
inline juce::Font font (float height, bool bold = false) { return font (Role::ui, height, bold ? Weight::bold : Weight::semibold); }
inline juce::Font labelFont (float cssPx, Weight w) { return font (Role::label, cssPx, w); }
inline juce::Font valueFont (float cssPx, Weight w) { return font (Role::value, cssPx, w); }

// black and grey print their words in capitals (Hangul has none, so it stays as it is). A text marked asWritten keeps
// its case in every skin (a key's name: "Fm" is F minor, "FM" would read as F major); the mark (U+2060, which no
// font draws) goes before it is drawn.
// (0.7.2, #68) "can't use now", one strength everywhere: a part's alpha, a seg's off item, a menu's inactive row, a
// bypassed fx slot and its words, a dimmed field
inline constexpr float dimOff = 0.4f;

// (0.7.2, #68) an empty place's dashed line (an empty pad, a "soon" key's place): the alpha of its ink (grey: black)
// for about 1.6 : 1 on its ground in each skin, day and night (they were 16 to 40 %, 1.26 to 1.8 : 1; test emptyline)
inline float emptyLineAlpha() { return isDark() ? 0.14f : 0.11f; }

inline bool capitals (Role) { return false; }
constexpr juce::juce_wchar asWrittenMark = 0x2060;
inline juce::String asWritten (const juce::String& s) { return juce::String::charToString (asWrittenMark) + s; }
// (0.7.2) capitals word by word: the units (dB, Hz, kHz, ms, st, ct), "fx" and "flipper" keep how they are written
// ("12 dB", not "12 DB"; the lowercase brand's words)
inline juce::String capitalsOf (const juce::String& s)
{
    static const juce::StringArray kept { "dB", "Hz", "kHz", "ms", "st", "ct", "fx", "flipper" };
    juce::String out;
    auto p = s.getCharPointer();
    while (! p.isEmpty())
    {
        if (! juce::CharacterFunctions::isLetter (*p) || *p > 0x7f)
        {
            out << juce::String::charToString (p.getAndAdvance());
            continue;
        }
        juce::String word;
        while (! p.isEmpty() && juce::CharacterFunctions::isLetter (*p) && *p <= 0x7f)
            word << juce::String::charToString (p.getAndAdvance());
        out << (kept.contains (word) ? word : word.toUpperCase());
    }
    return out;
}
inline juce::String cased (Role r, const juce::String& s)
{
    if (s.startsWithChar (asWrittenMark))
        return s.substring (1);
    return capitals (r) ? capitalsOf (s) : s;
}

// the logo: Fredoka bold 30 px, letter spacing -0.5 px (the same in every skin)
inline juce::Font logoFont() { return flipperfonts::get (text::logo, Weight::bold).withExtraKerningFactor (-0.5f / text::logo); }

// width of one line of text (for sizing controls to their labels)
// (0.7.5, 레네: "heavy in Logic") remembered per thread: JUCE 9 shapes the text anew for each width asked, and the pads,
// the deck's words and the chop keys asked dozens of times a frame (on the Mac 40-50 ms of the message thread each
// second while pads played). The same font and text give the same width: the answer is JUCE's, kept. (The fonts are
// held by the entries, so a typeface's address is never another's; 4096 entries, then a fresh start.)
inline float textWidth (const juce::Font& f, const juce::String& s)
{
    struct Entry
    {
        juce::String text;
        juce::Font font;
        float width;
    };
    thread_local std::unordered_multimap<juce::int64, Entry> widths;
    const auto key = s.hashCode64() ^ (juce::int64) std::hash<float>() (f.getHeight());
    for (auto [it, end] = widths.equal_range (key); it != end; ++it)
        if (it->second.text == s && it->second.font == f)
            return it->second.width;
    if (widths.size() >= 4096)
        widths.clear();
    const float w = juce::GlyphArrangement::getStringWidth (f, s);
    widths.emplace (key, Entry { s, f, w });
    return w;
}

// WCAG relative luminance and contrast ratio (1 .. 21)
inline float luminance (juce::Colour c)
{
    auto ch = [] (float v) { return v <= 0.03928f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
    return 0.2126f * ch (c.getFloatRed()) + 0.7152f * ch (c.getFloatGreen()) + 0.0722f * ch (c.getFloatBlue());
}
inline float contrast (juce::Colour a, juce::Colour b)
{
    const float la = luminance (a), lb = luminance (b);
    return (std::max (la, lb) + 0.05f) / (std::min (la, lb) + 0.05f);
}

// Text colour with the higher WCAG contrast on a filled colour: white or the given dark ink.
inline juce::Colour textOn (juce::Colour fill, juce::Colour dark)
{
    return contrast (fill, juce::Colours::white) >= contrast (fill, dark) ? juce::Colours::white : dark;
}

// A help tip's bold words on its bubble (ink): pick (at night a dark mustard, mixed into paper) where that reads at
// 4.5 : 1 or more (clean, black at night, purple at night). Where pick is the bubble's own colour or close to it
// (black by day, grey, purple by day) the skin's other accent (black: its red LED, grey and purple: the knob arc)
// is taken towards black on a light bubble or white on a dark one until it does.
constexpr float tipBoldContrast = 4.5f;
inline juce::Colour tipBold()
{
    const auto bubble = ink;
    const auto first = night ? mix (pick, paper, 0.4f) : pick;
    if (contrast (first, bubble) >= tipBoldContrast)
        return first;
    // (0.7.2, #36) black by day: its words bold in the bubble's own print, not led red (red is for sound and LEDs)
    if (skin == Skin::black && ! night)
        return paper;
    const auto other = meter;
    const auto far = luminance (bubble) > 0.18f ? juce::Colours::black : juce::Colours::white;
    for (int i = 0; i <= 50; ++i)
        if (const auto c = mix (far, other, (float) i / 50.0f); contrast (c, bubble) >= tipBoldContrast)
            return c;
    return far;
}

// a card with a hard shadow (the pre-0.2.2 look, square)
inline void card3d (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour fill, float shadowOffset = 3.0f)
{
    g.setColour (shadow);
    g.fillRect (r.translated (shadowOffset, shadowOffset));
    g.setColour (fill);
    g.fillRect (r);
    g.setColour (outline);
    g.drawRect (r, 1.5f);
}

// --- drawing helpers (Widgets.cpp) ------------------------------------------------------------------------------

// the window: paper with the dot grid (16 px pitch, dot r 1.1 px, the first dot at 8, 8 from the area's corner);
// only the dots inside the clip are drawn
void paintBackground (juce::Graphics&, juce::Rectangle<int> area);
void paintDots (juce::Graphics&, juce::Rectangle<int> area);

// a sticker: fill, ink border, hard shadow down-right in the shadow token. pressed = the face moves by the shadow
// offset and the shadow goes (keys, the waveform box, the dropdown list). The shadow is drawn outside r.
void sticker (juce::Graphics&, juce::Rectangle<float> r, juce::Colour fill, float radius = 11.0f, float border = 2.0f,
              float shadowOffset = 3.0f, bool pressed = false);

// a choice well: well fill (or the given fill), radius, and the inset 1.5 px shadow along the top and left edges
// (ink 18 %)
void drawWell (juce::Graphics&, juce::Rectangle<float> r, float radius = 14.0f, juce::Colour fill = {});

// the numbered step: an ink disc with paper text (26 px / 14 px bold; 22 px / 12.5 px in the chop bar)
void stepCircle (juce::Graphics&, juce::Rectangle<float> disc, const juce::String& text);

// the "soon" badge: 9.5 px semibold soft text on well, radius 6, padding 1 5. Inline in a line of text (the
// detected-key chip, the dropdown list) it is 13.5 px tall; tall = a flex item in a key or a tab, where the mock's
// line height 1.6 makes it 17.2 px
juce::Rectangle<float> soonBadgeBox (const juce::String& text, float x, float centreY, bool tall = false);
void soonBadge (juce::Graphics&, juce::Rectangle<float> box, const juce::String& text);

// a place kept for what comes next: dashed 1.5 px border (ink 28 %), nothing inside
void soonFrame (juce::Graphics&, juce::Rectangle<float> r, float radius = 11.0f);

// 135° hatching (stripes "/" like the mock's repeating-linear-gradient): `on` px coloured, `off` px clear, the
// phase from the area's top-left; clipped to a rounded rect when radius > 0
void hatch (juce::Graphics&, juce::Rectangle<float> r, juce::Colour stripe, float on = 3.0f, float off = 5.0f,
            float radius = 0.0f);

// a pad (sticker look): fill = pad colour 30 % over card, a 5 px strip of the pad colour along the top, 2 px ink
// border (3 when selected), radius 10, 3,3 hard shadow (drawn outside r). sounding = play fill, moved 3,3, no
// shadow. empty = a dashed 2 px border (ink 20 %), no fill. Returns the face (moved when sounding) for the text.
struct PadLook
{
    bool sounding = false, selected = false, empty = false;
    bool deep = false;  // pads 17-32 of the 16 colours: more of the colour in the face (padFill)
    bool lit = false;   // a lazy chop's next pad (taps on the lit pad only): the play colour, standing up
    bool white = false; // purple: a pad flashes white for a moment when it is hit
    bool hover = false; // (0.7.2, #49) under the mouse (a pad that plays something, not sounding): a step lighter
};
juce::Rectangle<float> padSticker (juce::Graphics&, juce::Rectangle<float> r, juce::Colour padColour, PadLook);
// (0.7.2, #49) a face under the mouse a step lighter, as the keys' and the deck keys' (white, 18 % by day, 8 % at night)
void hoverLift (juce::Graphics&, const juce::Path& face);
// a pad's print: its number (soft = the note under it) in the skin's colours; padInset = where the label's box
// starts inside the face (the border, and black's LED strip on top)
juce::Colour padText (const PadLook&, bool softLine);
juce::Rectangle<float> padInner (juce::Rectangle<float> face, const PadLook&);

// a help tip: ink bubble 270 px wide, paper text 11.5 px (line height 1.4, padding 7 10), radius 10, a small arrow
// and a 3,3 shadow (ink 30 %). Markup: <b>words</b> are drawn semibold in tipBold(), <br> or \n breaks the line, the rest
// wraps. The bubble sits above `anchor` (the caption group: 9 px gap, left edge 6 px left of it, or right edge 6 px
// right of it with alignRight); it flips below when it would leave `keepInside` at the top, and shifts sideways to
// stay inside.
struct TipPlacement
{
    juce::Rectangle<float> bubble;
    float arrowX = 0.0f;  // the arrow's centre
    bool below = false;   // the bubble is under the anchor (arrow on top)
};
TipPlacement placeTip (const juce::String& markup, juce::Rectangle<float> anchor, bool alignRight,
                       juce::Rectangle<float> keepInside);
// (0.7.2, #48) what a bubble over its control must not cover (the header's logo, set by the editor): it opens under
// the control instead
inline juce::Rectangle<float> tipAvoid;
// a one-line tip as wide as its words (a value while a control is dragged), its arrow on the anchor's middle
TipPlacement placeShortTip (const juce::String& markup, juce::Rectangle<float> anchor, juce::Rectangle<float> keepInside);
void drawTip (juce::Graphics&, const juce::String& markup, const TipPlacement&);

// 14 × 14 pixel icons on a 2 px grid (the mock's PX table; undo / redo drawn for flipper)
enum class Icon { moon, sun, gear, folder, bang, ask, undo, redo };
void pixelIcon (juce::Graphics&, Icon, juce::Rectangle<float> box, juce::Colour);  // centred, scaled by box / 14

// --- skin materials (Skins.cpp, 0.4.0) --------------------------------------------------------------------------
// How each skin draws a key, a well, a pick, a lamp, a dial, a pad, a popup card and the window. clean is the
// sticker look above; black and grey are hard keys with an edge, a gradient top to bottom, a gloss line and a 2 px
// drop; purple is a lavender pill. The skins page (mock.css) is the reference for every number here.

// CSS box-shadow: inset 0 dy blur colour, inside a rounded rect (the blur in three steps)
void insetShadow (juce::Graphics&, juce::Rectangle<float> r, float radius, float dy, float blur, juce::Colour);

// a key's face: keys, dropdowns and switches. Returns the face (moved when pressed: clean 3,3; the skins 0,2).
struct KeyLook
{
    bool on = false, hover = false, pressed = false;
    bool switchPill = false;    // a switch: clean a pill with no shadow, black and grey a key with no drop
    float radius = 11.0f;       // clean's radius
    float shadowOffset = 3.0f;  // clean's shadow
};
juce::Rectangle<float> keyFace (juce::Graphics&, juce::Rectangle<float> r, const KeyLook&);
juce::Colour keyInk (bool on);  // the print on a key (on = picked)
// a key's second print (a small line over its value, 0.5.0): clean soft; the skins their print taken into the key's
// face as far as it still reads at 4.5 : 1 on all of it
juce::Colour keySoft();

// a switch's lamp at the left of its key: clean an LED (a ring when off), black a lens that glows, grey a square
// lamp, purple a pixel. Returns where the switch's words start.
float lamp (juce::Graphics&, juce::Rectangle<float> key, bool on);

// the skin's radius for a well that is `cleanRadius` in clean (purple: a pill)
float wellRadius (float cleanRadius, float height);
// the picked item in a well (a seg's choice), drawn under its text
void pickedItem (juce::Graphics&, juce::Rectangle<float> item);
// (0.7.2, #19) a face's shape: a rounded rectangle, in purple the corners cut at 45 degrees on whole pixels (its
// knobs' octagon; a pill or a round key became an octagon too) so the skin is pixels everywhere. Every rounded fill
// and stroke goes through these
juce::Path faceShape (juce::Rectangle<float> r, float radius);
void fillFace (juce::Graphics&, juce::Rectangle<float> r, float radius);
void strokeFace (juce::Graphics&, juce::Rectangle<float> r, float radius, float thickness);
inline void fillFace (juce::Graphics& g, juce::Rectangle<int> r, float radius) { fillFace (g, r.toFloat(), radius); }
inline void strokeFace (juce::Graphics& g, juce::Rectangle<int> r, float radius, float thickness) { strokeFace (g, r.toFloat(), radius, thickness); }

// (0.7.2, #19) a glyph on whole pixels (purple: its vector signs were smooth beside its pixel keys and pads). draw paints
// the glyph in the area's coordinates; each 1 px cell it covers 45 % or more is filled, in the colour drawn there
void pixelGlyph (juce::Graphics&, juce::Rectangle<int> area, const std::function<void (juce::Graphics&)>& draw);

// (0.7.2, #33) the two marks of a list and a stepper, the same everywhere: a list's caret, a 10 x 5 filled triangle
// (up: the list is open, "close ▴"), and a stepper's ‹ ›, a chevron 8 px tall in a 1.75 px line (purple: on pixels)
void listCaret (juce::Graphics&, juce::Point<float> centre, juce::Colour, bool up = false);
// (0.7.2, #31 #36) marks inside a text: a key's name (Shift, Alt, Cmd, Ctrl) drawn as a keycap, and a colour word that
// stands alone in bold (the fx pads' families: "teal", 청록) with its colour's dot before it. appendMarked adds the
// text and notes where they are (a keycap's word its own run, a hair smaller, padded with no-break spaces so it never
// leaves them on a line of its own; a dot's two no-break spaces glued to its word); drawMarks draws them under a
// layout of it, at the layout's origin (the keycaps first, then the text over them)
struct InlineMarks
{
    std::vector<juce::Range<int>> keys;                                 // the key words
    std::vector<std::pair<juce::Range<int>, juce::Colour>> dots;        // the colour words and their colour
};
void appendMarked (juce::AttributedString&, const juce::String& text, const juce::Font&, juce::Colour, InlineMarks&, bool bold = false);
void drawMarks (juce::Graphics&, const juce::TextLayout&, juce::Point<float> origin, const InlineMarks&, juce::Colour ink);

// (0.7.2, #36) a warning that has nothing to do with sound (a setting that clashes, a MIDI note taken twice): an ink
// disc with a paper "!" (red is for sound and LEDs; it was a red dot in every skin)
void warnMark (juce::Graphics&, juce::Rectangle<float> box);
// (0.7.2, #34) a key sign's line (the 10 px signs: scissors, stereo, skip, re-chop, reverse, normalize; the magnet keeps
// its heavy horseshoe, 레네's 0.7.1 call)
constexpr float glyphStroke = 1.6f;
void stepArrow (juce::Graphics&, juce::Point<float> centre, bool next, juce::Colour);

// a field: a value to type (track fill, the skin's inset). maxRadius caps the corner (0.7.2: purple's pill on a
// box of several lines would be a big capsule)
void fieldWell (juce::Graphics&, juce::Rectangle<float> r, juce::Colour fill, float maxRadius = 1.0e6f);
// the corner fieldWell gives r (capped as it): the focus ring inside it follows the same corner
float fieldRadius (juce::Rectangle<float> r, float maxRadius = 1.0e6f);

// (0.7.2, #32) the floating windows' one frame (the settings, the bug report, the crash question): the card's corner and
// padding, the title line (18 px bold, as tall as a key, the close key at its right) and the screen behind dimmed
namespace sheet
{
constexpr int pad = 24, titleHeight = 34;
constexpr float radius = 16.0f, titlePx = 18.0f;
}
inline float scrimAlpha() { return isDark() ? 0.45f : 0.22f; }

// (0.7.2, #64) the horizontal spacing steps the window uses: a hairline, tight, a group's, a row's (tight rows), a
// field's, between clusters, a window's padding
namespace space
{
constexpr int hair = 1, tight = 2, group = 6, row = 8, field = 10, cluster = 16, window = 24;
}

// Unified studio corner radius scale across all engines: outer 8, control 6, pad 6, inner 4
inline float outerRadius (float) { return 8.0f; }
inline float controlRadius (float) { return 6.0f; }
inline float padRadius() { return 6.0f; }
inline float innerRadius (float) { return 4.0f; }

// Signature engine indicator dots: clean klein-blue, m60 emerald green, 1200 SP red, spc neon violet (or SFC red), e16+ VFD cyan
inline juce::Colour engineDot (int engine)
{
    if (engine == 3 && sfcVariant)
        return juce::Colour (0xffe63946);
    static const uint32_t c[] { 0xff4d6bff, 0xff36c97a, 0xffff3b2f, 0xff8658ff, 0xff28e4ff };  // clean, m60, 1200, spc, e16+
    return juce::Colour (c[(size_t) juce::jlimit (0, 4, engine)]);
}

// a popup card (the dropdown list, the menus, the settings window); r excludes the shadow
void menuCard (juce::Graphics&, juce::Rectangle<float> r, float cleanRadius, float border, float shadowOffset);
float menuRowRadius();
juce::Colour menuFill();  // the card's fill (black: its own dark grey)

// a knob's dial in its box (38 or 30 px): clean the arc and the disc, black an LED ring around a dark knurled knob,
// grey a skirt and cap with an orange arc, purple an octagon with square blocks on whole pixels
void dial (juce::Graphics&, juce::Rectangle<float> box, float normalised, bool bipolar, bool bound);

// a die (the chop bar's dice key, 0.5.0) in its box, showing 1..6 pips: clean a sticker die (card, ink border and
// pips), black an LED die (a dark lens, LED pips that glow), grey an LCD die (the screen's green, square dots),
// purple a pixel die (notched corners, square pips in the pick colour). Rolling: clean's spins by `angle` (radians)
// and hops by `hop` px; the others shake by `hop` px sideways (their faces flicker, as `pips` changes)
struct DieLook
{
    int pips = 1;
    float angle = 0.0f, hop = 0.0f;
    bool rolling = false;
};
void die (juce::Graphics&, juce::Rectangle<float> box, const DieLook&);

// a MIDI clip (the play row's chop to MIDI key, 0.5.0) in its box (clipSize: wider than tall, as a DAW draws a clip, so
// it never reads as the die): a title band along the top and three notes climbing left to right, as the chop's slices
// lie in a piano roll (slice n one note above slice n - 1), on whole pixels. clean a sticker clip (card, ink border,
// band and notes), black a dark lens with a dim lit band and LED notes, grey a bit of the LCD with an ink band and
// square notes, purple a pixel clip (notched corners, an ink band, notes in the pick colour)
inline constexpr float clipWidth = 20.0f, clipHeight = 14.0f;
void clip (juce::Graphics&, juce::Rectangle<float> box);

// the header's volume meter (0.6.1, LevelMeter.h): a track with two bars (left over right), their peak-hold ticks, the
// limiter's mark from the right end, a 0 dB tick, the handle and the clip LED. Places are 0..1 along the track (< 0:
// nothing). clean an inked slot on paper with ink bars, black an LED bar (segments) on a dark lens, grey LCD segments,
// purple pixel blocks in a notched frame
struct MeterLook
{
    std::array<float, 2> level { -1.0f, -1.0f }, hold { -1.0f, -1.0f };
    float zero = 0.0f;       // where 0 dB is
    float hot = 0.0f;        // where the bars turn to the LED colour (black: -6 dB)
    float handle = 0.0f;     // the volume
    float reduction = 0.0f;  // the limiter's mark: 0..1 of its longest
    bool clip = false, bound = true;
};
void levelMeter (juce::Graphics&, juce::Rectangle<float> track, juce::Rectangle<float> led, const MeterLook&);

// the background of the whole window (paper and the skin's sheen; black's case frame)
void paintWindow (juce::Graphics&, juce::Rectangle<int> area);

// Black prints the header on a band of its own (light grey by day, gold at night): a control there is marked
// with the property "band" and draws its words in the band's inks.
bool onBand (const juce::Component&);
juce::Colour bandInk (const juce::Component&, juce::Colour otherwise);   // ink on the band
juce::Colour bandSoft (const juce::Component&, juce::Colour otherwise);  // soft on the band

// --- the fx screen's deck (0.6.1) --------------------------------------------------------------------------------
// One deck for every skin (레네's pick, 2026-10-17): a dark machine whose plate, mat and fittings are the same shapes in
// every skin; a skin changes only these tokens (its accent, the label, the mat's colour), the fonts it already has and
// the materials its keys use. The deck's code reads them here, never a colour of its own.
struct DeckLook
{
    juce::Colour plate;         // the deck's dark plate
    juce::Colour mat, matRing;  // the platter's mat (round a smaller record) and its rim
    juce::Colour adapter;       // a 7-inch single's 45 adapter
    juce::Colour shellacLabel;  // a 78's plain paper label
    juce::Colour credit;        // the credit line on the plate
};
inline DeckLook deckLook()
{
    DeckLook d { juce::Colour (0xff151820), juce::Colour (0xff181b22), juce::Colour (0xff323744), juce::Colour (0xfff0b93a),
                 juce::Colour (0xffeee2c4), juce::Colours::white.withAlpha (0.55f) };
    switch (skin)
    {
        case Skin::black: d.plate = juce::Colour (0xff111317); d.adapter = juce::Colour (0xffe7bb66); break;
        case Skin::grey: d.plate = juce::Colour (0xff161b18); d.adapter = juce::Colour (0xffe5833e); break;
        case Skin::purple: d.plate = juce::Colour (0xff151424); d.adapter = juce::Colour (0xff8470f6); break;
        case Skin::cyan: d.plate = juce::Colour (0xff0b131b); d.adapter = juce::Colour (0xff2be6ff); break;
        case Skin::clean: break;
    }
    return d;
}
} // namespace theme
