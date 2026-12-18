// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Flipper 2.0 Flagship 6-Macro Studio XY FX Pad (replaces DJ turntable/mouse-scratch).
// Each of the 6 curated studio programs drives 3 to 5 DSP parameters simultaneously along musical curves,
// with neon cursor trails, live dual-axis telemetry, HOLD latch mode, and 100% non-destructive snapshot restore.
#include "RecordRow.h"

#include "Deck.h"
#include "I18n.h"
#include "StallWatch.h"
#include "Theme.h"
#include "UserSettings.h"

namespace recui
{
namespace
{
using juce::Colour;
using juce::Point;
using juce::Rectangle;
using Rec = Platter::Rec;
using W = flipperfonts::Weight;
constexpr double pi = juce::MathConstants<double>::pi, twoPi = juce::MathConstants<double>::twoPi;

constexpr Rec recs[3] { { 117.0f, 113.5f, 57.0f, 42.0f, 0.0f, 111.0f, 60.0f, 1.8f },
                        { 71.75f, 69.0f, 42.5f, 36.5f, 15.6f, 67.0f, 45.0f, 1.3333f },
                        { 102.5f, 100.0f, 46.0f, 35.5f, 0.0f, 98.0f, 49.0f, 0.76923f } };

struct XyProgram
{
    const char* nameEn;
    const char* nameKo;
    const char* xLabelEn;
    const char* xLabelKo;
    const char* yLabelEn;
    const char* yLabelKo;
    uint32_t colourArgb;
};

constexpr int kNumPrograms = 6;
constexpr XyProgram kPrograms[kNumPrograms] {
    { "dub throw", "\xeb\x8d\xa5 \xec\x8a\xa4\xeb\xa1\x9c\xec\x9a\xb0", "LP / HP filter",    "LP / HP \xed\x95\x84\xed\x84\xb0",      "tape echo + space", "\xed\x85\x8c\xec\x9d\xb4\xed\x94\x84 \xec\x97\x90\xec\xbd\x94 + \xec\x8a\xa4\xed\x8e\x98\xec\x9d\xb4\xec\x8a\xa4", 0xff38e8ff },
    { "stutter",   "\xec\x8a\xa4\xed\x84\xb0\xed\x84\xb0",             "1/4 .. 1/64 sync",  "1/4 .. 1/64 \xec\x8b\xb1\xed\x81\xac",  "filter + punch",    "\xed\x95\x84\xed\x84\xb0 + \xed\x8e\x80\xec\xb9\x98", 0xff3ce69c },
    { "lo-fi",     "\xeb\xa1\x9c\xec\x9a\xb0\xed\x8c\x8c\xec\x9d\xb4", "bit + rate crush",  "\xeb\xb9\x84\xed\x8a\xb8 + \xeb\xa0\x88\xec\x9d\xb4\xed\x8a\xb8 \xed\x81\xac\xeb\x9f\xac\xec\x8b\x9c", "tape + dust", "\xed\x85\x8c\xec\x9d\xb4\xed\x94\x84 + \xeb\x8d\x94\xec\x8a\xa4\xed\x8a\xb8", 0xfff5a623 },
    { "shimmer",   "\xec\x8b\x9c\xeb\xa8\xb8",                         "width + chorus",    "\xeb\x84\x88\xeb\xb9\x84 + \xec\xbd\x94\xeb\x9f\xac\xec\x8a\xa4", "galaxy +12 st", "\xea\xb0\xa4\xeb\x9f\xad\xec\x8b\x9c +12 st", 0xffa86bff },
    { "acid",      "\xec\x95\xa0\xec\x8b\x9c\xeb\x93\x9c",             "ladder 24 dB cut",  "\xeb\x9e\x98\xeb\x8d\x94 24 dB \xec\xbb\xb7", "reso + tube", "\xeb\xa0\x88\xec\xa1\xb0 + \xed\x8a\x9c\xeb\xb8\x8c", 0xffff4a9e },
    { "chip dub",  "\xec\xb9\xa9 \xeb\x8d\xa5",                        "filter + crunch",   "\xed\x95\x84\xed\x84\xb0 + \xed\x81\xac\xeb\x9f\xb0\xec\xb9\x98", "chip echo", "\xec\xb9\xa9 \xec\x97\x90\xec\xbd\x94", 0xff4896ff },
};

double wrapPi (double a)
{
    a = std::fmod (a + pi, twoPi);
    return a < 0.0 ? a + pi : a - pi;
}

double easeInOutCubic (double t) { return t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow (-2.0 * t + 2.0, 3.0) * 0.5; }

float smoothstep (float e0, float e1, float x)
{
    const float t = juce::jlimit (0.0f, 1.0f, (x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

Rec lerpRec (const Rec& a, const Rec& b, float t)
{
    auto L = [t] (float x, float y) { return x + (y - x) * t; };
    return { L (a.R, b.R), L (a.g0, b.g0), L (a.g1, b.g1), L (a.lab, b.lab), L (a.hole, b.hole), L (a.r0, b.r0), L (a.r1, b.r1), L (a.turn, b.turn) };
}

float readParam (FlipperProcessor& proc, const char* id, float fallback = 0.0f)
{
    if (const auto* raw = proc.apvts.getRawParameterValue (id))
        return raw->load();
    return fallback;
}

void writeParam (FlipperProcessor& proc, const char* id, float realVal)
{
    if (auto* p = proc.apvts.getParameter (id))
    {
        const float norm = p->convertTo0to1 (realVal);
        // Skip unchanged parameters so discrete toggles/choices never flood the AU host queue during drags
        if (std::abs (p->getValue() - norm) < 1.0e-5f)
            return;
        p->setValueNotifyingHost (norm);
    }
}

float filterPosFromX (float nx) { return FlipperProcessor::xyFilterPosFromX (nx); }
} // namespace

struct Platter::Caches
{
    // Keep one backdrop and one radial gradient per visible XY pad. Text, meters, trails
    // and controls remain live. The images total less than 6 MiB even at 3x scale.
    juce::Image background, glow;
    juce::Rectangle<float> logicalBounds;
    float baseScale = 0.0f;
    theme::Skin skin = theme::Skin::clean;
    bool night = false, sfc = false;
    juce::Colour baseAccent, display, glowHue;

    void paintBase (juce::Graphics& g, Rectangle<float> bounds, Rectangle<float> pad, float scale, Colour accent, Colour oledBg)
    {
        auto paintDirect = [&] (juce::Graphics& bg) {
            deck::paintBackground (bg, bounds);
            juce::Graphics::ScopedSaveState clip (bg);
            bg.reduceClipRegion (theme::faceShape (pad, 8.0f));
            bg.setGradientFill (juce::ColourGradient (oledBg.brighter (0.06f), pad.getX(), pad.getY(),
                                                      oledBg.darker (0.14f), pad.getX(), pad.getBottom(), false));
            bg.fillRect (pad);
        };
        // A single, bounded physical-resolution image. Fall back to vector drawing for larger
        // exports, where caching an arbitrarily large image could defeat the memory budget.
        if (scale > 0.0f && ! bounds.isEmpty() && bounds.getWidth() * scale <= 1152.0f && bounds.getHeight() * scale <= 960.0f)
        {
            if (! background.isValid() || logicalBounds != bounds || ! juce::exactlyEqual (baseScale, scale)
                || skin != theme::skin || night != theme::night || sfc != theme::sfcVariant
                || baseAccent != accent || display != oledBg)
            {
                logicalBounds = bounds;
                baseScale = scale;
                skin = theme::skin;
                night = theme::night;
                sfc = theme::sfcVariant;
                baseAccent = accent;
                display = oledBg;
                background = juce::Image (juce::Image::RGB, (int) std::ceil (bounds.getWidth() * scale),
                                          (int) std::ceil (bounds.getHeight() * scale), true, juce::SoftwareImageType());
                juce::Graphics bg (background);
                bg.addTransform (juce::AffineTransform::scale (scale));
                paintDirect (bg);
            }
            g.setOpacity (1.0f);
            g.drawImageTransformed (background, juce::AffineTransform::scale (1.0f / scale));
        }
        else
        {
            background = {};
            paintDirect (g);
        }
    }

    void paintGlow (juce::Graphics& g, Rectangle<float> pad, float scale, Colour light, float cx, float cy)
    {
        constexpr float radius = 135.0f;
        if (scale >= 1.5f && scale <= 3.0f)
        {
            const int r = (int) std::ceil (radius * scale);
            if (glow.getWidth() != 2 * r || glowHue != light)
            {
                glowHue = light;
                if (glow.getWidth() != 2 * r)
                    glow = juce::Image (juce::Image::ARGB, 2 * r, 2 * r, true, juce::SoftwareImageType());
                else
                    glow.clear (glow.getBounds());
                juce::Graphics grad (glow);
                const float c = (float) r;
                grad.setGradientFill (juce::ColourGradient (light, c, c, light.withAlpha (0.0f), c * 2.0f, c, true));
                grad.fillAll();
            }
            // Align the soft glow to a physical pixel. The actual cursor and automation stay subpixel.
            g.setOpacity (1.0f);
            const float x = (std::round (cx * scale) - (float) r) / scale;
            const float y = (std::round (cy * scale) - (float) r) / scale;
            g.drawImageTransformed (glow, juce::AffineTransform::scale (1.0f / scale).translated (x, y));
        }
        else
        {
            g.setGradientFill (juce::ColourGradient (light, cx, cy, light.withAlpha (0.0f), cx + radius, cy, true));
            const float d = radius + 1.0f;
            g.fillRect (pad.getIntersection ({ std::floor (cx) - d, std::floor (cy) - d, 2 * d + 1.0f, 2 * d + 1.0f }));
        }
    }
};

// === ScrubFeel (kept for settings/tests) ===========================================================================

int ScrubFeel::levelNow() { return juce::jlimit (0, 2, flipperplug::UserSettings::getInt ("scrubFeel", 1)); }
void ScrubFeel::setLevel (int l) { flipperplug::UserSettings::setInt ("scrubFeel", juce::jlimit (0, 2, l)); }

// === Platter (Dedicated 6-Macro Studio XY FX Pad) ==================================================================

Platter::Platter (FlipperProcessor& p) : proc (p), caches (std::make_unique<Caches>())
{
    setOpaque (true);
    setMouseCursor (juce::MouseCursor::CrosshairCursor);
    sizeFromRec = recs[0];
    padMode = PadMode::xyFx;
    // Restore processor-resident XY FX state + live APVTS parameters
    const auto& st = proc.xyFxState();
    xyMacro = juce::jlimit (0, kNumPrograms - 1, (int) std::lround (readParam (proc, "xy_program", (float) st.macro)));
    xyFxHold = st.hold;
    xyX = juce::jlimit (0.0f, 1.0f, readParam (proc, "xy_x", st.x));
    xyY = juce::jlimit (0.0f, 1.0f, 1.0f - readParam (proc, "xy_y", 1.0f - st.y));
    xyFxSaved = readParam (proc, "xy_active", 0.0f) >= 0.5f;
    lastXyInvalidationRev = st.invalidationRev;
}

Platter::~Platter()
{
    vblank.reset();
    releasePress();
}

void Platter::releasePress()
{
    if (! isShowing())
    {
        vblank.reset();
        caches->background = {};
        caches->glow = {};
    }
    releaseAudition();
    const auto& state = proc.xyFxState();
    const bool releaseOwn = localXyPress && ! state.hold && state.invalidationRev == lastXyInvalidationRev;
    xyFxDragging = false;
    localXyPress = false;
    if (releaseOwn)
        releaseXyFx (true);
    else
        endActiveXyGestures();  // never write xy_active=0 when host automation owns active=1!
}

void Platter::setPadMode (PadMode m)
{
    padMode = m;
    repaint();
}

void Platter::setLabel (const juce::String&) {}

void Platter::setLabelColour (juce::Colour c)
{
    if (c == labelColour)
        return;
    labelColour = c;
    repaint();
}

void Platter::flashHint (const juce::String& t)
{
    hintText = t;
    hintUntil = juce::Time::getMillisecondCounterHiRes() + 2000.0;
    startFrames();
    repaint();
}

juce::String Platter::hintShown() const { return juce::Time::getMillisecondCounterHiRes() < hintUntil ? hintText : juce::String(); }

void Platter::setRecordKind (int k)
{
    k = juce::jlimit (0, 2, k);
    if (k == kind)
        return;
    sizeFromRec = recNow();
    sizeFrom = kind;
    kind = k;
    sizeT0 = shown() && started ? clock : -1.0;
}

void Platter::setDeck (bool has, int s, double cue, std::vector<float> g, int mode)
{
    hasSample = has;
    needleMode = mode;
    if (s != slice)
        slice = s;
    cuePos = cue;
    gaps = std::move (g);
}

void Platter::showTurnsForTests (double t)
{
    fixed = true;
    turns = t;
    const double perLp = 1.8 / (double) recs[kind].turn;
    recAng = t * perLp * twoPi;
    started = true;
    repaint();
}

Rec Platter::recNow() const
{
    if (sizeT0 < 0.0)
        return recs[kind];
    const float t = juce::jlimit (0.0f, 1.0f, (float) ((clock - sizeT0) / 0.25));
    return lerpRec (sizeFromRec, recs[kind], (float) easeInOutCubic (t));
}

double Platter::armTarget() const { return 1.64; }
void Platter::startGlide (double) {}
void Platter::visibilityChanged()
{
    if (! isShowing())
        releasePress();
    else
        sync();
}

void Platter::startFrames()
{
    if (vblank != nullptr || ! isShowing())
        return;
    lastTime = juce::Time::getMillisecondCounterHiRes() * 0.001;
    vblank = std::make_unique<juce::VBlankAttachment> (this, [this] { tick(); });
}

void Platter::sync()
{
    const auto& xst = proc.xyFxState();
    bool changed = false;
    if (lastXyInvalidationRev != xst.invalidationRev)
    {
        lastXyInvalidationRev = xst.invalidationRev;
        xyFxHold = xst.hold;
        xyFxDragging = localXyPress = false;
        xyTrail.clear();
        endActiveXyGestures();
        changed = true;
    }
    // Mirror host automation / MIDI CC changes into the live XY FX pad orb & trail
    if (! xyFxDragging)
    {
        const bool hostActive = readParam (proc, "xy_active", 0.0f) >= 0.5f;
        const int hostProg = juce::jlimit (0, kNumPrograms - 1, (int) std::lround (readParam (proc, "xy_program", 0.0f)));
        const float hostX = juce::jlimit (0.0f, 1.0f, readParam (proc, "xy_x", 0.5f));
        const float hostY = juce::jlimit (0.0f, 1.0f, 1.0f - readParam (proc, "xy_y", 0.5f));
        const bool posMoved = std::abs (hostX - xyX) > 1.0e-4f || std::abs (hostY - xyY) > 1.0e-4f;
        if (hostActive != xyFxSaved || hostProg != xyMacro || posMoved)
        {
            xyFxSaved = hostActive;
            if (hostProg != xyMacro)
            {
                xyMacro = hostProg;
                xyTrail.clear();
            }
            xyX = hostX;
            xyY = hostY;
            if (hostActive && posMoved)
            {
                const auto pad = padRect();
                if (pad.getWidth() > 10.0f && pad.getHeight() > 10.0f)
                {
                    xyTrail.emplace_back (pad.getX() + xyX * pad.getWidth(), pad.getY() + xyY * pad.getHeight());
                    if (xyTrail.size() > 16)
                        xyTrail.erase (xyTrail.begin());
                }
            }
            changed = true;
        }
    }
    if (changed)
        repaint();
    const auto st = proc.recordStatus();
    held = st.held;
    hand = st.hand;
    playing = st.playing;
    if (! idle())
        startFrames();
}

void Platter::advanceForTests (double seconds)
{
    for (double t = 0.0; t < seconds; t += 1.0 / 60.0)
        step (1.0 / 60.0);
}

bool Platter::idle() const
{
    // Drag events repaint the trail directly. Only the decay after release needs a clock.
    return hintText.isEmpty() && (xyFxDragging || xyTrail.empty());
}

void Platter::tick()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (vblank != nullptr && lastFrame > 0.0 && now - lastFrame < 1.0 / 64.0)
        return;
    const double dt = lastTime > 0.0 ? juce::jlimit (0.0, 0.05, now - lastTime) : 0.0;
    lastTime = lastFrame = now;
    step (dt);
    if (hintText.isEmpty())
        repaint (padRect().expanded (2.0f).getSmallestIntegerContainer());
    else
        repaint();
    if (hintText.isNotEmpty() && now * 1000.0 >= hintUntil)
    {
        hintText = {};
        repaint();
    }
    if (idle())
        vblank.reset();
}

void Platter::step (double dt)
{
    clock += dt;
    if (! xyFxDragging && ! xyTrail.empty())
    {
        const size_t drop = std::min<size_t> (3, xyTrail.size());
        xyTrail.erase (xyTrail.begin(), xyTrail.begin() + (ptrdiff_t) drop);
    }
    started = true;
}

// --- layout geometry inside the full-height left deck zone (368 x 314) ---------------------------------------------

Rectangle<float> Platter::macroBtnRect (int idx) const
{
    constexpr float x0 = 18.0f, y0 = 10.0f, totalW = 336.0f, gapX = 5.0f, gapY = 4.0f, h = 22.0f;
    const float w = (totalW - 2.0f * gapX) / 3.0f;
    const int col = idx % 3, row = idx / 3;
    return { x0 + (float) col * (w + gapX), y0 + (float) row * (h + gapY), w, h };
}

Rectangle<float> Platter::padRect() const
{
    const float h = std::max (140.0f, (float) getHeight() - 102.0f);
    return { 18.0f, 62.0f, 336.0f, h };
}

Rectangle<float> Platter::modeTabRect (int) const { return {}; }
Rectangle<float> Platter::bottomBtnRect (int) const { return {}; }

Rectangle<float> Platter::holdBtnRect() const
{
    const float y = padRect().getBottom() + 7.0f;
    return { 18.0f, y, 70.0f, 26.0f };
}

Rectangle<float> Platter::resetBtnRect() const
{
    const float y = padRect().getBottom() + 7.0f;
    return { 286.0f, y, 68.0f, 26.0f };
}

bool Platter::canResetXy() const
{
    return xyFxSaved || xyFxHold || std::abs (xyX - 0.5f) > 1.0e-4f || std::abs (xyY - 0.5f) > 1.0e-4f;
}

bool Platter::currentXyDrag()
{
    // Project and preset loads may finish between drag events, before the editor's next refresh.
    if (xyFxDragging && lastXyInvalidationRev != proc.xyFxState().invalidationRev)
        sync();
    return xyFxDragging;
}

Point<float> Platter::centre() const { return padRect().getCentre(); }
Rectangle<float> Platter::recordBounds() const { return padRect(); }

// --- non-destructive multi-parameter XY FX engine ------------------------------------------------------------------

void Platter::applyScratchFader (float) {}
void Platter::releaseScratchFader() {}
void Platter::releaseAudition() { auditionBtn = -1; }

void Platter::saveXyParamOnce (const char* id, bool insideDrag)
{
    const juce::String key (id);
    if (insideDrag && std::find (activeXyGestures.begin(), activeXyGestures.end(), key) == activeXyGestures.end())
    {
        if (auto* p = proc.apvts.getParameter (id))
        {
            p->beginChangeGesture();
            activeXyGestures.push_back (key);
        }
    }
}

void Platter::endActiveXyGestures()
{
    for (int i = (int) activeXyGestures.size() - 1; i >= 0; --i)
        if (auto* p = proc.apvts.getParameter (activeXyGestures[(size_t) i]))
            p->endChangeGesture();
    activeXyGestures.clear();
}

void Platter::applyXyFx (float nx, float ny, bool insideDrag)
{
    nx = juce::jlimit (0.0f, 1.0f, nx);
    ny = juce::jlimit (0.0f, 1.0f, ny);
    xyX = nx;
    xyY = ny;
    xyFxSaved = true;
    auto& xst = proc.xyFxState();
    xst.macro = xyMacro;
    xst.hold = xyFxHold;
    xst.x = xyX;
    xst.y = xyY;

    auto writeXy = [&] (const char* id, float val) {
        saveXyParamOnce (id, insideDrag);
        if (insideDrag)
            writeParam (proc, id, val);
        else if (auto* p = proc.apvts.getParameter (id))
        {
            const float norm = p->convertTo0to1 (val);
            if (std::abs (p->getValue() - norm) >= 1.0e-5f)
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (norm);
                p->endChangeGesture();
            }
        }
    };

    // Write ONLY xy_x, xy_y, and xy_active during pad drags (xy_program gesture is owned solely by clicking the 6 program buttons!)
    writeXy ("xy_x", nx);
    writeXy ("xy_y", 1.0f - ny);  // 0 = bottom (dry), 1 = top (full intensity) for intuitive DAW automation curves
    writeXy ("xy_active", 1.0f);
}

void Platter::releaseXyFx (bool forceReset)
{
    localXyPress = false;
    if (xyFxHold && ! forceReset)
    {
        endActiveXyGestures();
        return;
    }
    if (auto* p = proc.apvts.getParameter ("xy_active"))
    {
        const bool inActive = std::find (activeXyGestures.begin(), activeXyGestures.end(), juce::String ("xy_active")) != activeXyGestures.end();
        if (p->getValue() >= 0.5f)
        {
            if (! inActive)
                p->beginChangeGesture();
            p->setValueNotifyingHost (0.0f);
            if (! inActive)
                p->endChangeGesture();
        }
    }
    endActiveXyGestures();
    proc.xyFxState().savedParams.clear();
    xyFxSaved = false;
}

// --- paint ---------------------------------------------------------------------------------------------------------

void Platter::paint (juce::Graphics& g)
{
    const juce::Graphics::ScopedSaveState state (g);
    const auto bounds = getLocalBounds().toFloat();
    const auto pad = padRect();
    const bool ko = i18n::korean();
    const auto accent = theme::pick;
    const auto oledBg = theme::c (theme::mat.disp);
    const auto oledInk = theme::c (theme::mat.dispInk);
    const auto white = juce::Colours::white;
    const auto black = juce::Colours::black;
    const auto& prog = kPrograms[juce::jlimit (0, kNumPrograms - 1, xyMacro)];
    const auto activeHue = Colour (prog.colourArgb);
    const bool activeDrag = xyFxDragging || xyFxSaved;

    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
    caches->paintBase (g, bounds, pad, scale, accent, oledBg);

    // 1. Top 2x3 Curated Studio Program Selector Grid
    for (int i = 0; i < kNumPrograms; ++i)
    {
        const auto r = macroBtnRect (i);
        const bool sel = xyMacro == i;
        const auto pc = Colour (kPrograms[i].colourArgb);
        if (sel)
        {
            g.setGradientFill (juce::ColourGradient (pc.withAlpha (0.94f), r.getX(), r.getY(), pc.darker (0.14f).withAlpha (0.94f), r.getX(), r.getBottom(), false));
            theme::fillFace (g, r, 5.0f);
        }
        else
        {
            g.setColour (hoverBtn == 20 + i ? white.withAlpha (0.14f) : black.withAlpha (0.34f));
            theme::fillFace (g, r, 5.0f);
        }
        g.setColour (sel ? pc.brighter (0.25f) : pc.withAlpha (0.30f));
        theme::strokeFace (g, r.reduced (0.5f), 4.5f, 1.0f);
        // tiny program color pip
        g.setColour (sel ? Colour (0xff0b0e14) : pc);
        g.fillEllipse (r.getX() + 6.5f, r.getCentreY() - 2.3f, 4.6f, 4.6f);
        g.setFont (deck::uiFont (10.5f, W::semibold));
        g.setColour (sel ? Colour (0xff0b0e14) : white.withAlpha (0.88f));
        const auto lbl = ko ? juce::String::fromUTF8 (kPrograms[i].nameKo) : juce::String (kPrograms[i].nameEn);
        g.drawText (lbl, r.withTrimmedLeft (13.0f).withTrimmedRight (4.0f), juce::Justification::centred, true);
    }

    // 2. Main Luminous OLED XY Pad Canvas
    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (theme::faceShape (pad, 8.0f));

        // Ambient 2D radial energy glow
        const float cx = pad.getX() + xyX * pad.getWidth();
        const float cy = pad.getY() + xyY * pad.getHeight();
        caches->paintGlow (g, pad, scale, activeHue.withAlpha (activeDrag ? 0.34f : 0.14f), cx, cy);

        // Harmonic 6x4 grid + subtle center cross
        g.setColour (white.withAlpha (0.055f));
        for (int i = 1; i < 6; ++i)
            g.fillRect (std::round (pad.getX() + pad.getWidth() * (float) i / 6.0f), pad.getY(), 1.0f, pad.getHeight());
        for (int j = 1; j < 4; ++j)
            g.fillRect (pad.getX(), std::round (pad.getY() + pad.getHeight() * (float) j / 4.0f), pad.getWidth(), 1.0f);
        g.setColour (activeHue.withAlpha (0.14f));
        g.fillRect (std::round (pad.getCentreX()), pad.getY(), 1.0f, pad.getHeight());
        g.fillRect (pad.getX(), std::round (pad.getCentreY()), pad.getWidth(), 1.0f);

        // Left Y-axis & Bottom X-axis slim intensity meters
        const float yLvl = 1.0f - xyY;
        const Rectangle<float> yBar (pad.getX() + 6.0f, pad.getY() + 14.0f, 3.0f, pad.getHeight() - 36.0f);
        g.setColour (white.withAlpha (0.08f));
        g.fillRoundedRectangle (yBar, 1.5f);
        g.setColour (activeHue.withAlpha (activeDrag ? 0.92f : 0.45f));
        g.fillRoundedRectangle (yBar.withTop (yBar.getBottom() - yBar.getHeight() * yLvl), 1.5f);

        // Axis guide headers (crisp LCD foreground token for high legibility across all 4 skins including M60 Night;
        // clean Hangul UI font in KO so small Korean strokes never blur)
        g.setFont (ko ? deck::uiFont (10.0f, W::semibold) : flipperfonts::get (flipperfonts::Family::greyLcd, 10.0f, W::semibold));
        g.setColour (oledInk.withAlpha (0.82f));
        g.drawText (ko ? juce::String::fromUTF8 (prog.yLabelKo) : juce::String (prog.yLabelEn), pad.withHeight (18.0f).reduced (14.0f, 3.0f), juce::Justification::centredLeft, false);
        g.drawText (ko ? juce::String::fromUTF8 (prog.xLabelKo) : juce::String (prog.xLabelEn), pad.withHeight (18.0f).reduced (14.0f, 3.0f), juce::Justification::centredRight, false);

        // Glowing comet cursor trail
        if (xyTrail.size() >= 2)
        {
            for (size_t i = 1; i < xyTrail.size(); ++i)
            {
                const float frac = (float) i / (float) xyTrail.size();
                const auto p0 = xyTrail[i - 1], p1 = xyTrail[i];
                g.setColour (activeHue.withAlpha (frac * 0.55f));
                g.drawLine (p0.x, p0.y, p1.x, p1.y, 1.5f + frac * 3.5f);
            }
        }

        // Crosshair + luminous cursor orb
        if (activeDrag)
        {
            g.setColour (activeHue.withAlpha (0.34f));
            g.fillRect (cx - 0.5f, pad.getY(), 1.0f, pad.getHeight());
            g.fillRect (pad.getX(), cy - 0.5f, pad.getWidth(), 1.0f);
            g.setGradientFill (juce::ColourGradient (activeHue.withAlpha (0.48f), cx, cy, activeHue.withAlpha (0.0f), cx + 32.0f, cy, true));
            g.fillEllipse (cx - 32.0f, cy - 32.0f, 64.0f, 64.0f);
        }
        const float dotR = activeDrag ? 8.0f : 5.5f;
        g.setColour (activeHue.withAlpha (activeDrag ? 0.96f : 0.60f));
        g.fillEllipse (cx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
        g.setColour (white.withAlpha (activeDrag ? 0.98f : 0.72f));
        g.fillEllipse (cx - 2.6f, cy - 2.6f, 5.2f, 5.2f);

        // Live bottom corner telemetry readouts (Tripper Y2K dot-matrix LCD lowercase)
        const Rectangle<float> foot = pad.withTrimmedTop (pad.getHeight() - 20.0f).reduced (10.0f, 2.0f);
        g.setFont (flipperfonts::get (flipperfonts::Family::greyLcd, 10.0f, W::semibold));
        juce::String leftStr, rightStr;
        const int yPct = juce::roundToInt (yLvl * 100.0f);
        const int xPct = juce::roundToInt (xyX * 100.0f);
        if (xyMacro == 1)
        {
            static constexpr const char* steps[5] { "1/4", "1/8", "1/16", "1/32", "1/64" };
            const int si = juce::jlimit (0, 4, (int) std::floor (xyX * 4.99f));
            leftStr = (ko ? juce::String::fromUTF8 ("\xec\x8b\xb1\xed\x81\xac ") : juce::String ("sync ")) + steps[si];
            rightStr = (ko ? juce::String::fromUTF8 ("\xed\x8e\x80\xec\xb9\x98 ") : juce::String ("punch ")) + juce::String (yPct) + "%";
        }
        else if (xyMacro == 0 || xyMacro == 5)
        {
            const float fp = filterPosFromX (xyX);
            leftStr = std::abs (fp) < 0.02f ? (ko ? juce::String::fromUTF8 ("\xed\x95\x84\xed\x84\xb0 \xec\x97\xb4\xeb\xa6\xbc") : juce::String ("filter open"))
                                            : (fp < 0.0f ? ("LP " + juce::String (juce::roundToInt (-fp * 100.0f)) + "%")
                                                         : ("HP " + juce::String (juce::roundToInt (fp * 100.0f)) + "%"));
            rightStr = (xyMacro == 5 ? (ko ? juce::String::fromUTF8 ("\xec\xb9\xa9 \xec\x97\x90\xec\xbd\x94 ") : juce::String ("chip echo "))
                                     : (ko ? juce::String::fromUTF8 ("\xeb\x8d\xa5 \xec\x97\x90\xec\xbd\x94 ") : juce::String ("dub echo ")))
                       + juce::String (yPct) + "%";
        }
        else
        {
            leftStr = "X " + juce::String (xPct) + "%";
            rightStr = "Y " + juce::String (yPct) + "%";
        }
        g.setColour (oledInk.withAlpha (0.86f));
        g.drawText (leftStr, foot, juce::Justification::centredLeft, false);
        g.setColour (activeHue);
        g.drawText (rightStr, foot, juce::Justification::centredRight, false);

        // Subtle glass specular top sheen
        g.setGradientFill (juce::ColourGradient (white.withAlpha (0.07f), 0.0f, pad.getY(), white.withAlpha (0.0f), 0.0f, pad.getY() + 34.0f, false));
        g.fillRect (pad.withHeight (34.0f));
    }

    // Crisp outer OLED rim
    g.setColour (activeDrag ? activeHue.withAlpha (0.88f) : activeHue.withAlpha (0.30f));
    theme::strokeFace (g, pad.reduced (0.5f), 7.5f, 1.0f);

    // 3. Bottom Strip: HOLD (Latch) + Status + RESET
    const auto hr = holdBtnRect();
    if (xyFxHold)
    {
        g.setGradientFill (juce::ColourGradient (accent.brighter (0.08f), hr.getX(), hr.getY(), accent.darker (0.08f), hr.getX(), hr.getBottom(), false));
        theme::fillFace (g, hr, 5.5f);
    }
    else
    {
        g.setColour (hoverBtn == 40 ? white.withAlpha (0.14f) : black.withAlpha (0.34f));
        theme::fillFace (g, hr, 5.5f);
    }
    g.setColour (xyFxHold ? accent : white.withAlpha (0.16f));
    theme::strokeFace (g, hr.reduced (0.5f), 5.0f, 1.0f);
    g.setFont (deck::uiFont (11.0f, W::semibold));
    g.setColour (xyFxHold ? theme::pickText : white.withAlpha (0.86f));
    g.drawText (ko ? juce::String::fromUTF8 ("\xed\x99\x80\xeb\x93\x9c") : "hold", hr, juce::Justification::centred, false);

    const auto rr = resetBtnRect();
    const Rectangle<float> statusBox (hr.getRight() + 8.0f, hr.getY(), rr.getX() - hr.getRight() - 16.0f, hr.getHeight());
    const juce::String status = xyFxHold && xyFxSaved
                                    ? (ko ? juce::String::fromUTF8 ("\xed\x99\x80\xeb\x93\x9c \xec\xa4\x91 \xc2\xb7 \xeb\x93\x9c\xeb\x9e\x98\xea\xb7\xb8\xeb\xa1\x9c \xeb\xaa\xa8\xed\x95\x91") : "latched \xc2\xb7 drag to morph")
                                    : (xyFxSaved && ! xyFxDragging
                                           ? (ko ? juce::String::fromUTF8 ("\xec\x98\xa4\xed\x86\xa0\xeb\xa9\x94\xec\x9d\xb4\xec\x85\x98 \xec\x9e\xac\xec\x83\x9d \xec\xa4\x91") : "automated \xc2\xb7 live")
                                           : (ko ? juce::String::fromUTF8 ("\xeb\x93\x9c\xeb\x9e\x98\xea\xb7\xb8\xed\x95\xb4\xec\x84\x9c XY FX \xec\x97\xb0\xec\xa3\xbc") : "touch & drag to perform"));
    g.setFont (ko ? deck::uiFont (10.0f, W::medium) : flipperfonts::get (flipperfonts::Family::greyLcd, 10.0f, W::medium));
    g.setColour (oledInk.withAlpha (xyFxSaved ? 0.94f : 0.74f));
    g.drawText (status, statusBox, juce::Justification::centred, true);

    g.setColour (canResetXy() && hoverBtn == 41 ? white.withAlpha (0.14f) : black.withAlpha (0.34f));
    theme::fillFace (g, rr, 5.5f);
    g.setColour (white.withAlpha (0.16f));
    theme::strokeFace (g, rr.reduced (0.5f), 5.0f, 1.0f);
    g.setFont (deck::uiFont (11.0f, W::semibold));
    g.setColour (white.withAlpha (canResetXy() ? 0.94f : 0.45f));
    g.drawText (ko ? juce::String::fromUTF8 ("\xeb\xa6\xac\xec\x85\x8b") : "reset", rr, juce::Justification::centred, false);
}

// --- mouse interaction ---------------------------------------------------------------------------------------------

void Platter::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.position;
    int nextHover = -1;
    for (int i = 0; i < kNumPrograms; ++i)
        if (macroBtnRect (i).contains (p))
            nextHover = 20 + i;
    if (holdBtnRect().contains (p))
        nextHover = 40;
    else if (canResetXy() && resetBtnRect().contains (p))
        nextHover = 41;
    setMouseCursor (padRect().contains (p) ? juce::MouseCursor::CrosshairCursor
                                          : nextHover >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    if (nextHover != hoverBtn)
    {
        hoverBtn = nextHover;
        repaint();
    }
}

void Platter::mouseExit (const juce::MouseEvent&)
{
    if (hoverBtn != -1)
    {
        hoverBtn = -1;
        repaint();
    }
}

void Platter::mouseDown (const juce::MouseEvent& e)
{
    const flipperplug::StallWatch::Scope stall (proc.stallWatch, "xyfx click");
    if (e.mods.isPopupMenu())
    {
        if (onLearnMenu)
            onLearnMenu();
        return;
    }
    sync();
    const auto p = e.position;

    for (int i = 0; i < kNumPrograms; ++i)
    {
        if (macroBtnRect (i).contains (p))
        {
            if (xyMacro != i)
            {
                xyMacro = i;
                proc.xyFxState().macro = i;
                xyTrail.clear();
                if (auto* pr = proc.apvts.getParameter ("xy_program"))
                {
                    pr->beginChangeGesture();
                    pr->setValueNotifyingHost (pr->convertTo0to1 ((float) i));
                    pr->endChangeGesture();
                }
                repaint();
            }
            return;
        }
    }
    if (holdBtnRect().contains (p))
    {
        xyFxHold = ! xyFxHold;
        proc.xyFxState().hold = xyFxHold;
        if (! xyFxHold && xyFxSaved)
            releaseXyFx (true);
        repaint();
        return;
    }
    if (resetBtnRect().contains (p))
    {
        if (! canResetXy())
            return;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        hoverBtn = -1;
        xyFxHold = false;
        xyX = 0.5f;
        xyY = 0.5f;
        proc.xyFxState().hold = false;
        proc.xyFxState().x = xyX;
        proc.xyFxState().y = xyY;
        xyTrail.clear();
        releaseXyFx (true);
        for (const char* pid : { "xy_x", "xy_y" })
            if (auto* rp = proc.apvts.getParameter (pid))
            {
                rp->beginChangeGesture();
                rp->setValueNotifyingHost (0.5f);
                rp->endChangeGesture();
            }
        repaint();
        return;
    }
    if (padRect().contains (p))
    {
        const auto pad = padRect();
        xyFxDragging = true;
        localXyPress = true;
        const float nx = juce::jlimit (0.0f, 1.0f, (p.x - pad.getX()) / pad.getWidth());
        const float ny = juce::jlimit (0.0f, 1.0f, (p.y - pad.getY()) / pad.getHeight());
        xyTrail.clear();
        xyTrail.push_back (p);
        lastXyWriteMs = juce::Time::getMillisecondCounterHiRes();
        applyXyFx (nx, ny, true);
        repaint();
    }
}

void Platter::mouseDrag (const juce::MouseEvent& e)
{
    if (! currentXyDrag())
        return;
    const auto pad = padRect();
    const float clampedX = juce::jlimit (pad.getX(), pad.getRight(), e.position.x);
    const float clampedY = juce::jlimit (pad.getY(), pad.getBottom(), e.position.y);
    const float nx = juce::jlimit (0.0f, 1.0f, (clampedX - pad.getX()) / pad.getWidth());
    const float ny = juce::jlimit (0.0f, 1.0f, (clampedY - pad.getY()) / pad.getHeight());
    xyX = nx;
    xyY = ny;
    xyTrail.emplace_back (clampedX, clampedY);
    if (xyTrail.size() > 16)
        xyTrail.erase (xyTrail.begin());
    // Throttle AU host parameter notifications (~85 Hz max) while keeping visuals at full 60+ fps
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    if (nowMs - lastXyWriteMs >= 12.0)
    {
        lastXyWriteMs = nowMs;
        applyXyFx (nx, ny, true);
    }
    repaint (padRect().expanded (2.0f).getSmallestIntegerContainer());
}

void Platter::mouseUp (const juce::MouseEvent&)
{
    if (! currentXyDrag())
        return;
    xyFxDragging = false;
    // The last drag may be inside the 12 ms notification throttle. Commit its final
    // coordinates before ending the gesture, including momentary performances.
    applyXyFx (xyX, xyY, true);
    releaseXyFx (false);
    startFrames();
    repaint();
}
} // namespace recui
