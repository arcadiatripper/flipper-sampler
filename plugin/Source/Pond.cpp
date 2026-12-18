// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Pond.h"

namespace
{
// Restored to 60 fps (레네, 2026-12-06); paired with SoftwareImageType offscreen buffer in paintDisplay
// so pixel-readback display skins stay light even at 60 Hz.
constexpr int movingHz = 60;
} // namespace
#include "Theme.h"

Pond::Pond()
{
    setOpaque (false);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

Pond::~Pond() = default;

double Pond::now() const { return clock ? clock() : juce::Time::getMillisecondCounterHiRes(); }

void Pond::setClockForTests (std::function<double()> msNow)
{
    clock = std::move (msNow);
    look.reset();  // the looks keep times: start again on the new clock
    repaint();
}

pond::Theme Pond::currentTheme() const
{
    pond::Theme t;
    const auto bg = theme::c (theme::mat.pondBg);
    // The header visualizer window is always a deep dark backlit glass screen across all skins (day & night),
    // so ink clear-water rings, koi depth veils, and strings blend naturally against pondBg.
    t.night = true;
    using D = pond::Theme::Display;
    switch (theme::skin)
    {
        case theme::Skin::clean: t.display = D::clean; break;
        case theme::Skin::grey: t.display = D::lcd; break;
        case theme::Skin::black: t.display = D::led; break;
        case theme::Skin::cyan: t.display = D::vfd; break;
        case theme::Skin::purple: t.display = theme::sfcVariant ? D::sfc : D::spc; break;
    }
    t.paper = theme::paper; t.dot = theme::dot; t.card = theme::card;
    t.ink = theme::c (theme::mat.dispInk);
    t.soft = theme::soft;
    t.well = bg;
    t.pick = theme::pick; t.led = theme::led; t.meter = theme::meter; t.track = theme::track;
    t.play = theme::play; t.shadow = juce::Colour (0xff04060d);
    return t;
}

void Pond::makeLook (float dpr)
{
    lookW = (float) getWidth();
    lookH = (float) getHeight();
    lookDpr = dpr;
    lookNight = theme::night;
    lookSkin = (int) theme::skin;
    lookSfc = theme::sfcVariant;
    look = pond::make ((pond::Style) style, lookW, lookH, dpr, currentTheme());
}

void Pond::setSamples (const float* l, const float* r, int n, double rate)
{
    if (! wantsSamples() || getWidth() < 8) return;
    if (! look) makeLook (1.0f);
    if (look) look->setSamples (l, r, n, rate, now());
    if (! isTimerRunning())
        for (int i = 0; i < n; ++i)
            if (std::abs (l[i]) > 0.0001f || std::abs (r[i]) > 0.0001f)
            {
                schedule (movingHz);
                break;
            }
}

void Pond::setAudioLevel (float left, float right)
{
    if (! animated)
        return;
    const float peak = std::max (left, right);
    if (look != nullptr)
        look->setAudioLevel (left, right);
    if (style == (int) pond::Style::scope && peak > 0.015f)
        schedule (movingHz);
}

void Pond::setStyle (int s)
{
    s = juce::jlimit (0, pond::numStyles - 1, s);
    if (s == style && look != nullptr)
        return;
    style = s;
    look.reset();
    schedule (animated ? movingHz : 0);
    repaint();
}

void Pond::setAnimated (bool on)
{
    if (on == animated)
        return;
    animated = on;
    stillAt = now();
    schedule (on ? movingHz : 0);
    repaint();
}

void Pond::hit (int slice, float x, juce::Colour colour, juce::Colour deep, float brightness, float velocity, bool reversed)
{
    if (! animated)
        return;
    if (look == nullptr)
    {
        if (getWidth() < 8 || getHeight() < 8)
            return;
        makeLook (lookDpr > 0.0f ? lookDpr : std::max (1.0f, juce::Component::getApproximateScaleFactorForComponent (this)));
    }
    pond::Hit h;
    h.slice = slice;
    h.x = juce::jlimit (0.0f, 1.0f, x);
    h.brightness = juce::jlimit (0.0f, 1.0f, brightness);
    h.colour = colour;
    h.deep = deep;
    h.velocity = juce::jlimit (0.0f, 1.0f, velocity);
    h.reversed = reversed;
    h.t = now();
    look->hit (h);
    schedule (movingHz);
}

void Pond::schedule (int framesPerSecond)
{
    if (framesPerSecond <= 0)
    {
        stopTimer();
        hz = 0;
        return;
    }
    if (! isTimerRunning() || hz != framesPerSecond)
    {
        hz = framesPerSecond;
        startTimerHz (framesPerSecond);
    }
}

void Pond::timerCallback()
{
    // hidden (the window minimised, the editor's part of it not shown): nothing to draw, so the timer stops; the
    // next paint, when it shows again, starts it again
    if (! isShowing())
    {
        schedule (0);
        return;
    }
    repaint();
}

void Pond::resized()
{
    look.reset();  // the looks lay themselves out for one size
    repaint();
}

void Pond::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || ! e.mouseWasClicked() || ! getLocalBounds().contains (e.getPosition()))
        return;
    setStyle ((style + 1) % pond::numStyles);
    if (onStyleChange)
        onStyleChange (style);
}

namespace
{
using theme::Skin;
const juce::Colour white (0xffffffff), black (0xff000000);

// the display's corner (black 4, grey 5, purple 8; clean the well's 12)
float cornerOf()
{
    switch (theme::skin)
    {
        case Skin::cyan:
        case Skin::black: return 4.0f;
        case Skin::grey: return 5.0f;
        case Skin::purple: return 8.0f;
        case Skin::clean: break;
    }
    return 12.0f;
}

// (Flipper 2.0 polish) Clean calm glass at rest: no awkward static confetti squares on paper or center line on ink.
void paintRest (juce::Graphics&, juce::Rectangle<float>, int) {}

// the display's frame: black a 1 px black line and a deep shadow from the top; grey and purple a 3 px bezel (grey
// with a shadow from the top)
void frame (juce::Graphics& g, juce::Rectangle<float> r, bool over)
{
    constexpr float rad = 6.0f;
    if (! over)
    {
        g.setColour (theme::c (theme::mat.pondBg));
        theme::fillFace (g, r, rad);
        return;
    }
    theme::insetShadow (g, r, rad, 1.5f, 3.0f, black.withAlpha (0.75f));
    g.setColour (theme::c (theme::mat.keyEdge));
    theme::strokeFace (g, r.reduced (0.5f), rad - 0.5f, 1.0f);
}
} // namespace

// The look is drawn at one pixel per point into an image, then each display cell shows how much of the look covers
// it (its strongest pixel and its average, half each): black lights a round LED in its cell (the led colour, a halo
// on the bright ones), grey darkens an LCD dot, purple fills a 4 px block in the look's own colour. A pixel counts as
// far as its colour is from the water's (the well), full from wellDistance on: the ink fades its rings and the koi
// their depth by colour, into the water, and clear water is the well's colour (0.4.1: the displays lit those as
// full ink, then went out in one frame when the ink cleared).
bool Pond::paintDisplay (juce::Graphics& g, juce::Rectangle<float> bounds, double t)
{
    const int w = getWidth(), h = getHeight();
    if (! offscreen.isValid() || offscreen.getWidth() != w || offscreen.getHeight() != h)
        offscreen = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    else
        offscreen.clear (offscreen.getBounds());
    bool moving = false;
    {
        juce::Graphics og (offscreen);
        paintRest (og, offscreen.getBounds().toFloat(), style);
        pond::Ctx ctx (og);
        moving = look->draw (ctx, t);
    }
    const juce::Image::BitmapData px (offscreen, juce::Image::BitmapData::readOnly);
    // (the RMS of the three channels' differences from pondBg, 0..1)
    constexpr float wellDistance = 0.14f;
    constexpr float wellDistSq3 = 3.0f * wellDistance * wellDistance;
    const auto pondBgCol = theme::c (theme::mat.pondBg);
    const auto wellArgb = pondBgCol.getARGB();
    const float wr = pondBgCol.getFloatRed(), wg = pondBgCol.getFloatGreen(), wb = pondBgCol.getFloatBlue();
    // the cover of the cell x0..x0+n, y0..y0+n (0..1) and its colour (unpremultiplied)
    auto cover = [&] (int x0, int y0, int n, juce::Colour* colour) {
        float most = 0.0f, sum = 0.0f, r = 0.0f, gr = 0.0f, b = 0.0f;
        int count = 0;
        const int y1 = std::min (h, y0 + n), x1 = std::min (w, x0 + n);
        for (int y = std::max (0, y0); y < y1; ++y)
            for (int x = std::max (0, x0); x < x1; ++x)
            {
                ++count;
                const auto c = px.getPixelColour (x, y);
                if (c.getAlpha() == 0 || c.getARGB() == wellArgb)
                    continue;
                const float dr = c.getFloatRed() - wr, dg = c.getFloatGreen() - wg, db = c.getFloatBlue() - wb;
                const float d2 = dr * dr + dg * dg + db * db;
                const float scale = d2 >= wellDistSq3 ? 1.0f : std::sqrt (d2 / 3.0f) / wellDistance;
                const float al = c.getFloatAlpha() * scale;
                most = std::max (most, al);
                sum += al;
                if (colour != nullptr)
                {
                    r += c.getFloatRed() * al;
                    gr += c.getFloatGreen() * al;
                    b += c.getFloatBlue() * al;
                }
            }
        if (colour != nullptr && sum > 0.0f)
            *colour = juce::Colour::fromFloatRGBA (r / sum, gr / sum, b / sum, 1.0f);
        return count > 0 ? juce::jlimit (0.0f, 1.0f, 0.5f * most + 0.5f * sum / (float) count) : 0.0f;
    };

    juce::Graphics::ScopedSaveState keep (g);
    g.reduceClipRegion (theme::faceShape (bounds.reduced (1.0f), 5.0f));
    switch (theme::skin)
    {
        case Skin::black:
        {
            constexpr int P = 3;
            const auto lens = theme::c (theme::mat.lens), led = theme::led;
            const float halo = theme::night ? 0.22f : 0.40f;  // LEDs bloom in the dark
            if (blackLensW != w || blackLensH != h)
            {
                blackLensDots.clear();
                for (int y = 3; y < h - 2; y += P)
                    for (int x = 3; x < w - 2; x += P)
                        blackLensDots.addEllipse ((float) x - 1.05f, (float) y - 1.05f, 2.1f, 2.1f);
                blackLensW = w;
                blackLensH = h;
            }
            g.setColour (lens);
            g.fillPath (blackLensDots);
            for (int y = 3; y < h - 2; y += P)
                for (int x = 3; x < w - 2; x += P)
                {
                    const float v = cover (x - 1, y - 1, P, nullptr);
                    if (v <= 0.06f)
                        continue;
                    const juce::Rectangle<float> dot ((float) x - 1.05f, (float) y - 1.05f, 2.1f, 2.1f);
                    g.setColour (led.withAlpha (std::min (1.0f, v * 1.25f)));
                    g.fillEllipse (dot);
                    if (v > halo)
                    {
                        const float r = theme::night ? 2.8f : 2.3f;
                        g.setColour (led.withAlpha ((v - halo) * (theme::night ? 0.55f : 0.45f)));
                        g.fillEllipse ((float) x - r, (float) y - r, 2.0f * r, 2.0f * r);
                    }
                }
            break;
        }
        case Skin::grey:
        case Skin::cyan:
        {
            // Crisp 2px high-resolution EL-backlit LCD / Ensoniq VFD phosphor dot matrix
            constexpr int P = 2;
            const auto print = theme::c (theme::mat.dispInk);
            for (int y = 3; y < h - 3; y += P)
                for (int x = 3; x < w - 3; x += P)
                {
                    const float v = cover (x, y, P, nullptr);
                    if (v < 0.08f)
                        continue;
                    if (theme::skin == Skin::cyan && v > 0.35f)
                    {
                        g.setColour (print.withAlpha ((v - 0.35f) * 0.35f));
                        g.fillRect ((float) x - 0.7f, (float) y - 0.7f, 2.9f, 2.9f);
                    }
                    g.setColour (print.withAlpha (std::min (0.98f, v * 1.18f)));
                    g.fillRect ((float) x, (float) y, 1.55f, 1.55f);
                }
            // Subtle smoked glass sheen
            g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (theme::night ? 0.06f : 0.14f), 0.0f, bounds.getY(),
                                                     juce::Colours::white.withAlpha (0.0f), 0.0f, bounds.getY() + bounds.getHeight() * 0.45f, false));
            g.fillRect (bounds);
            break;
        }
        case Skin::purple:
        {
            // (Flipper 2.0) Crisp full-resolution Trinitron CRT glass (replaces ugly 4x4 mosaic!)
            // Subtle CRT glass ambient tint + full-res look + ultra-fine 2px phosphor scanlines
            const auto crtTint = theme::sfcVariant ? juce::Colour (0xff2b5cff) : juce::Colour (0xff8c5cff);
            g.setGradientFill (juce::ColourGradient (crtTint.withAlpha (0.14f), bounds.getCentreX(), bounds.getY(),
                                                     crtTint.withAlpha (0.0f), bounds.getCentreX(), bounds.getBottom(), false));
            g.fillRect (bounds);
            g.drawImageAt (offscreen, 0, 0);
            // Ultra-fine Trinitron phosphor scanlines (subtle & sleek)
            juce::RectangleList<float> scans;
            for (int y = 1; y < h; y += 2)
                scans.addWithoutMerging ({ 0.0f, (float) y, (float) w, 1.0f });
            g.setColour (black.withAlpha (0.16f));
            g.fillRectList (scans);
            // Subtle curved CRT specular glass highlight along top
            g.setGradientFill (juce::ColourGradient (white.withAlpha (0.10f), 0.0f, bounds.getY(),
                                                     white.withAlpha (0.0f), 0.0f, bounds.getY() + bounds.getHeight() * 0.42f, false));
            g.fillRect (bounds);
            // SFC 4-color ABXY micro-strip tucked along bottom inner bezel edge
            if (theme::sfcVariant)
            {
                const float qw = (bounds.getWidth() - 8.0f) * 0.25f;
                const uint32_t cols[4] { 0xffe63946, 0xfff4c430, 0xff2bae66, 0xff2962ff };
                for (int i = 0; i < 4; ++i)
                {
                    g.setColour (juce::Colour (cols[i]).withAlpha (0.72f));
                    g.fillRect (bounds.getX() + 4.0f + (float) i * qw, bounds.getBottom() - 2.2f, qw + 0.5f, 1.4f);
                }
            }
            break;
        }
        case Skin::clean: break;
    }
    return moving;
}

void Pond::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    // The LCD and LED skins use the same physical cells and glass for every look.
    const bool pixelGrid = theme::skin == Skin::black || theme::skin == Skin::grey
                           || (theme::skin == Skin::cyan && style < (int) pond::Style::scope);
    frame (g, bounds, false);
    if (getWidth() < 8 || getHeight() < 8)
        return;
    const float dpr = pixelGrid ? 1.0f : std::max (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (look == nullptr || ! juce::exactlyEqual (lookW, (float) getWidth()) || ! juce::exactlyEqual (lookH, (float) getHeight())
        || (animated && std::abs (lookDpr - dpr) > 0.01f && ! isTimerRunning() && look->isIdle()))
        makeLook (dpr);
    if (look == nullptr)
        return;
    if (lookNight != theme::night || lookSkin != (int) theme::skin || lookSfc != theme::sfcVariant)
    {
        lookNight = theme::night;
        lookSkin = (int) theme::skin;
        lookSfc = theme::sfcVariant;
        look->setTheme (currentTheme());
    }

    bool moving = false;
    if (pixelGrid)
        moving = paintDisplay (g, bounds, animated ? now() : stillAt);
    else
    {
        juce::Graphics::ScopedSaveState keep (g);
        g.reduceClipRegion (theme::faceShape (bounds.reduced (1.0f), 5.0f));
        if (theme::skin == Skin::purple)
        {
            // Full-resolution Retina Trinitron CRT glass + ambient phosphor tint
            const auto crtTint = theme::sfcVariant ? juce::Colour (0xff2b5cff) : juce::Colour (0xff8c5cff);
            g.setGradientFill (juce::ColourGradient (crtTint.withAlpha (0.14f), bounds.getCentreX(), bounds.getY(),
                                                     crtTint.withAlpha (0.0f), bounds.getCentreX(), bounds.getBottom(), false));
            g.fillRect (bounds);
        }
        paintRest (g, bounds, style);
        pond::Ctx ctx (g);
        moving = look->draw (ctx, animated ? now() : stillAt);
        if (theme::skin == Skin::purple)
        {
            // Ultra-fine 2px Trinitron phosphor scanlines + specular CRT highlight + SFC ABXY micro-strip
            juce::RectangleList<float> scans;
            const float w = bounds.getWidth(), h = bounds.getHeight();
            for (int y = 1; y < (int) h; y += 2)
                scans.addWithoutMerging ({ 0.0f, (float) y, w, 1.0f });
            g.setColour (black.withAlpha (0.16f));
            g.fillRectList (scans);
            g.setGradientFill (juce::ColourGradient (white.withAlpha (0.10f), 0.0f, bounds.getY(),
                                                     white.withAlpha (0.0f), 0.0f, bounds.getY() + h * 0.42f, false));
            g.fillRect (bounds);
            if (theme::sfcVariant)
            {
                const float qw = (w - 8.0f) * 0.25f;
                const uint32_t cols[4] { 0xffe63946, 0xfff4c430, 0xff2bae66, 0xff2962ff };
                for (int i = 0; i < 4; ++i)
                {
                    g.setColour (juce::Colour (cols[i]).withAlpha (0.72f));
                    g.fillRect (bounds.getX() + 4.0f + (float) i * qw, bounds.getBottom() - 2.4f, qw + 0.5f, 1.4f);
                }
            }
        }
        else
        {
            // Subtle frosted glass top sheen on clean visualizer window
            g.setGradientFill (juce::ColourGradient (white.withAlpha (theme::night ? 0.09f : 0.14f), 0.0f, bounds.getY(),
                                                     white.withAlpha (0.0f), 0.0f, bounds.getY() + bounds.getHeight() * 0.42f, false));
            g.fillRect (bounds);
        }
    }
    frame (g, bounds, true);
    if (! animated)
        schedule (0);
    else
        schedule (moving ? (look->isIdle() ? 20 : movingHz) : 0);
}
