// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Widgets.h"
#include "TouchStrip.h"

#include "Deck.h"
#include "I18n.h"
#include "Theme.h"

namespace
{
using juce::Colour;
using juce::Rectangle;
inline Colour hex (uint32_t rgb) { return Colour (0xff000000u | rgb); }
const Colour cleanInk = hex (0x3b2a24);

juce::Path rounded (Rectangle<float> r, float radius)
{
    juce::Path p;
    p.addPath (theme::faceShape (r, std::min (radius, std::min (r.getWidth(), r.getHeight()) * 0.5f)));  // (0.7.2: purple's cut corners)
    return p;
}

float smooth (float x)
{
    x = juce::jlimit (0.0f, 1.0f, x);
    return x * x * (3.0f - 2.0f * x);
}

constexpr int titleWidth = 58, keySize = 26;
constexpr float lookScale = 1.6f;  // clean: the pond's looks laid out smaller and drawn this much bigger (a bolder bloom)
} // namespace

TouchStrip::TouchStrip (FlipperProcessor& p, Kind k) : proc (p), kind (k)
{
    setOpaque (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setWantsKeyboardFocus (false);
    setMouseClickGrabsKeyboardFocus (false);
    if (kind == Kind::repeat)
    {
        addAndMakeVisible (triplet);
        triplet.setMouseCursor (juce::MouseCursor::PointingHandCursor);
        triplet.setMouseClickGrabsKeyboardFocus (false);
    }
    bindParams();
}

TouchStrip::~TouchStrip()
{
    releasePress();
    vblank.reset();
}

void TouchStrip::bindParams()
{
    auto& s = proc.apvts;
    const bool rep = kind == Kind::repeat;
    holdParam = s.getParameter (rep ? "strip_repeat" : "strip_filter");
    placeParam = s.getParameter (rep ? "strip_repeat_rate" : "strip_filter_pos");
    tripParam = rep ? s.getParameter ("strip_repeat_triplet") : nullptr;
    auto nothing = [] (float) {};
    if (holdParam != nullptr)
        holdAtt = std::make_unique<juce::ParameterAttachment> (*holdParam, nothing);
    if (placeParam != nullptr)
        placeAtt = std::make_unique<juce::ParameterAttachment> (*placeParam, nothing);
    if (tripParam != nullptr)
        tripAtt = std::make_unique<juce::ParameterAttachment> (*tripParam, [this] (float) { triplet.repaint(); repaint(); });
}

void TouchStrip::setTitle (const juce::String& t, const juce::String& s)
{
    if (t != title || s != sub)
    {
        title = t;
        sub = s;
        repaint();
    }
}

void TouchStrip::setLabels (const juce::StringArray& straight, const juce::StringArray& three)
{
    if (straight != words || three != wordsT)
    {
        words = straight;
        wordsT = three;
        repaint();
    }
}

// --- places ------------------------------------------------------------------------------------------------------

juce::Rectangle<float> TouchStrip::barArea() const
{
    const auto b = getLocalBounds().toFloat().withTrimmedBottom (3.0f);  // (the body's drop)
    const float right = kind == Kind::repeat ? b.getRight() - 8.0f - (float) keySize - 6.0f : b.getRight() - 7.0f;
    return { b.getX() + (float) titleWidth, b.getY() + 5.0f, right - b.getX() - (float) titleWidth, b.getHeight() - 10.0f };
}

float TouchStrip::xOfStep (int s) const
{
    const auto bar = barArea();
    const float cell = bar.getWidth() / (float) flipper::fx::numRepeatSteps;
    return bar.getX() + cell * ((float) juce::jlimit (0, flipper::fx::numRepeatSteps - 1, s) + 0.5f);
}

int TouchStrip::stepAt (float x) const
{
    const auto bar = barArea();
    const int n = flipper::fx::numRepeatSteps;
    return juce::jlimit (0, n - 1, (int) std::floor ((x - bar.getX()) / bar.getWidth() * (float) n));
}

float TouchStrip::xOfPos (float pos) const
{
    const auto bar = barArea();
    return bar.getCentreX() + juce::jlimit (-1.0f, 1.0f, pos) * bar.getWidth() * 0.5f;
}

float TouchStrip::posAt (float x) const
{
    const auto bar = barArea();
    const float p = (x - bar.getCentreX()) / (bar.getWidth() * 0.5f);
    // a small rest at the centre (open), so a finger can find it
    const float a = std::abs (p);
    return a < 0.04f ? 0.0f : juce::jlimit (-1.0f, 1.0f, (p < 0.0f ? -1.0f : 1.0f) * (a - 0.04f) / 0.96f);
}

bool TouchStrip::tripletOn() const { return tripParam != nullptr && tripParam->getValue() >= 0.5f; }

void TouchStrip::resized()
{
    if (kind == Kind::repeat)
    {
        const auto b = getLocalBounds().withTrimmedBottom (3);
        triplet.setBounds (b.getRight() - 8 - keySize, b.getCentreY() - keySize / 2, keySize, keySize);
    }
    ink.reset();
    paper.reset();
}

// --- the mouse ---------------------------------------------------------------------------------------------------

void TouchStrip::setFromMouse (float x)
{
    if (placeAtt == nullptr)
        return;
    const float next = kind == Kind::repeat ? (float) stepAt (x) : posAt (x);
    if (std::abs (next - lastSentPlace) < 1.0e-4f)
        return;
    lastSentPlace = next;
    placeAtt->setValueAsPartOfGesture (next);
}

void TouchStrip::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || inGesture || e.mods.isPopupMenu() || holdAtt == nullptr || placeAtt == nullptr)
        return;  // (a right-click: MIDI learn, the editor's)
    const bool latch = proc.getFxLatch();
    ignoreDrag = false;
    if (latch && holdParam->getValue() >= 0.5f)
    {
        // latched and on: this tap lets it go
        holdAtt->setValueAsCompleteGesture (0.0f);
        if (kind == Kind::filter)
            placeAtt->setValueAsCompleteGesture (0.0f);
        ignoreDrag = true;
        show (false, touchX, true);
        return;
    }
    holdAtt->beginGesture();
    placeAtt->beginGesture();
    inGesture = true;
    mouseHolds = true;
    lastSentPlace = -999.0f;
    lastHostWriteMs = juce::Time::getMillisecondCounterHiRes();
    setFromMouse (e.position.x);
    holdAtt->setValueAsPartOfGesture (1.0f);
    const auto bar = barArea();
    show (true, juce::jlimit (0.0f, 1.0f, (e.position.x - bar.getX()) / bar.getWidth()), true);
}

void TouchStrip::mouseDrag (const juce::MouseEvent& e)
{
    if (! mouseHolds || ignoreDrag)
        return;
    const auto bar = barArea();
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    if (kind == Kind::repeat || nowMs - lastHostWriteMs >= 12.0)
    {
        lastHostWriteMs = nowMs;
        setFromMouse (e.position.x);
    }
    show (true, juce::jlimit (0.0f, 1.0f, (e.position.x - bar.getX()) / bar.getWidth()), true);
}

void TouchStrip::mouseUp (const juce::MouseEvent& e)
{
    if (! mouseHolds)
        return;
    if (proc.getFxLatch() && kind == Kind::filter)
        setFromMouse (e.position.x);  // exact final latched filter position
    releasePress();
}

void TouchStrip::releasePress()
{
    if (! isShowing())
        vblank.reset();
    if (! mouseHolds)
        return;  // an automated or MIDI hold belongs to the host
    mouseHolds = false;
    if (! proc.getFxLatch())
    {
        // the sound comes back at once; the light fades (the filter goes back to the centre)
        holdAtt->setValueAsPartOfGesture (0.0f);
        if (kind == Kind::filter)
            placeAtt->setValueAsPartOfGesture (0.0f);
        show (false, touchX, true);
    }
    if (inGesture)
    {
        holdAtt->endGesture();
        placeAtt->endGesture();
        inGesture = false;
    }
}

void TouchStrip::TripletKey::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || strip.tripAtt == nullptr)
        return;
    strip.tripAtt->setValueAsCompleteGesture (isOn() ? 0.0f : 1.0f);
    repaint();
    strip.repaint();
}

bool TouchStrip::TripletKey::isOn() const { return strip.tripletOn(); }

// --- what it shows -----------------------------------------------------------------------------------------------

void TouchStrip::sync()
{
    if (mouseHolds)
        return;  // (the mouse shows it itself, at once)
    const auto s = proc.stripsNow();
    if (kind == Kind::repeat)
    {
        const auto bar = barArea();
        const float place = bar.getWidth() > 0.0f ? (xOfStep (s.step) - bar.getX()) / bar.getWidth() : 0.5f;
        show (s.repeat, s.repeat ? place : touchX, false);
    }
    else
    {
        const auto bar = barArea();
        const float place = bar.getWidth() > 0.0f ? (xOfPos (s.pos) - bar.getX()) / bar.getWidth() : 0.5f;
        show (s.filter, s.filter ? place : touchX, false);
    }
}

void TouchStrip::show (bool heldNow, float place01, bool fromTouch)
{
    const bool pressed = heldNow && ! held;
    const bool moved = heldNow && std::abs (place01 - touchX) > 0.001f;
    const bool changed = heldNow != held || moved;
    const int stepWas = stepShown;
    held = heldNow;
    if (heldNow)
        touchX = place01;
    if (kind == Kind::repeat && heldNow)
    {
        const auto bar = barArea();
        const int s = stepAt (bar.getX() + touchX * bar.getWidth());
        if (s != stepShown && ! pressed && stepShown >= 0)
            spark (touchX, false);  // a new step: a smaller burst
        stepShown = s;
        if (! fromTouch)
            touchX = (xOfStep (s) - bar.getX()) / std::max (1.0f, bar.getWidth());
    }
    if (! heldNow)
        stepShown = -1;
    if (pressed)
        spark (touchX, true);
    else if (moved && kind == Kind::filter && clock - moveSparkAt > 0.12)
    {
        moveSparkAt = clock;
        spark (touchX, false);
    }
    if (pressed || moved || held || light > 0.0f)
        startFrames();
    // (the frames repaint while it moves; a still strip repaints only when what it shows changed)
    if (changed || stepShown != stepWas)
        repaint();
}

void TouchStrip::visibilityChanged()
{
    if (! isVisible())
        releasePress();
}

void TouchStrip::startFrames()
{
    if (vblank != nullptr || ! isShowing())
        return;
    lastFrame = juce::Time::getMillisecondCounterHiRes();
    vblank = std::make_unique<juce::VBlankAttachment> (this, [this] { frame(); });
}

void TouchStrip::frame()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    // Cap to ~30 Hz (matching Platter): avoids 120 Hz ProMotion VBlank burn while keeping smooth touch animations
    if (now - lastFrame < 1000.0 / 32.0)
        return;
    const double dt = juce::jlimit (0.0, 0.1, (now - lastFrame) / 1000.0);
    lastFrame = now;
    step (dt);
    repaint();
}

float TouchStrip::nextRand()
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float) (rng % 100000u) / 100000.0f;
}

void TouchStrip::spark (float x01, bool press)
{
    sparkAt = clock;
    const auto bar = barArea();
    const float x = x01 * bar.getWidth();
    switch (deck::kind())
    {
        case deck::Kind::clean:
        {
            if (ink == nullptr || paper == nullptr || ! juce::exactlyEqual (looksW, bar.getWidth() / lookScale)
                || ! juce::exactlyEqual (looksH, bar.getHeight() / lookScale))
            {
                looksW = bar.getWidth() / lookScale;
                looksH = bar.getHeight() / lookScale;
                if (looksW < 8.0f || looksH < 8.0f)
                    break;
                ink = pond::makeInk (looksW, looksH, 1.0f, pondTheme());
                paper = pond::makePaper (looksW, looksH, 1.0f, pondTheme());
            }
            pond::Hit h;
            h.slice = kind == Kind::repeat ? stepShown : 3;
            h.x = juce::jlimit (0.0f, 1.0f, x01);
            h.brightness = kind == Kind::repeat ? 0.2f + 0.12f * (float) juce::jmax (0, stepShown) : 0.5f;
            h.colour = hue();
            h.deep = hue().darker (0.5f);
            h.velocity = press ? 0.95f : 0.55f;
            h.t = clock * 1000.0;
            ink->hit (h);
            if (press)
                paper->hit (h);
            break;
        }
        case deck::Kind::grey:
            rings[(size_t) ringNext] = { clock, x };
            ringNext = (ringNext + 1) % maxRings;
            break;
        case deck::Kind::purple:
        {
            const int n = press ? 14 : 5;
            for (int i = 0; i < n; ++i)
            {
                auto& s = stars[(size_t) starNext];
                starNext = (starNext + 1) % maxStars;
                const float a = nextRand() * juce::MathConstants<float>::twoPi, sp = (press ? 40.0f : 22.0f) + 60.0f * nextRand();
                s = { x, bar.getHeight() * (0.3f + 0.4f * nextRand()), std::cos (a) * sp, std::sin (a) * sp * 0.45f, 0.45f + 0.35f * nextRand(), 0.0f,
                      (int) (nextRand() * 5.0f) };
            }
            break;
        }
        case deck::Kind::black: break;  // (its ladder follows the light)
    }
}

void TouchStrip::step (double dt)
{
    clock += dt;
    // the light: up at once while held, down over fadeSeconds after (eased)
    if (held)
        light = 1.0f;
    else
        light = std::max (0.0f, light - (float) (dt / fadeSeconds));
    const auto bar = barArea();
    bool busy = held || light > 0.0f;
    switch (deck::kind())
    {
        case deck::Kind::black:
        {
            // the LED ladder: each segment's target from the finger outwards (a spread that opens after a press), its
            // afterglow decaying over a quarter second
            const int n = juce::jlimit (1, maxSegs, (int) (bar.getWidth() / 6.0f));
            const float tx = touchX * bar.getWidth();
            const float open = (float) std::min (1.0, (clock - sparkAt) / 0.25);
            const float spread = 8.0f + 50.0f * open;
            const float decay = (float) std::exp (-dt / 0.25);
            const float lit = smooth (light);
            for (int i = 0; i < n; ++i)
            {
                const float cx = ((float) i + 0.5f) * bar.getWidth() / (float) n;
                const float target = lit * std::exp (-std::abs (cx - tx) / spread);
                segLevel[(size_t) i] = std::max (target, segLevel[(size_t) i] * decay);
                busy = busy || segLevel[(size_t) i] > 0.01f;
            }
            break;
        }
        case deck::Kind::grey:
            for (auto& r : rings)
                if (r.t0 >= 0.0 && clock - r.t0 > 1.2)
                    r.t0 = -1.0;
                else if (r.t0 >= 0.0)
                    busy = true;
            // held: a new ring every 0.4 s (the sweep goes on)
            if (held && clock - sparkAt > 0.4)
                spark (touchX, false);
            break;
        case deck::Kind::purple:
            for (auto& s : stars)
                if (s.life > 0.0f)
                {
                    s.age += (float) dt;
                    s.x += s.vx * (float) dt;
                    s.y += s.vy * (float) dt;
                    s.vy += 30.0f * (float) dt;
                    if (s.age >= s.life)
                        s.life = 0.0f;
                    else
                        busy = true;
                }
            if (held && clock - sparkAt > 0.09)
                spark (touchX, false);
            break;
        case deck::Kind::clean:
            if (ink != nullptr)
                busy = true;  // (the ink says itself when it is still: paintEffect)
            if (held && kind == Kind::repeat && clock - sparkAt > 0.5)
                spark (touchX, false);
            break;
    }
    if (! busy)
        vblank.reset();
}

void TouchStrip::pressForTests (float place01)
{
    show (true, juce::jlimit (0.0f, 1.0f, place01), true);
}

void TouchStrip::releaseForTests() { show (false, touchX, true); }

void TouchStrip::advanceForTests (double seconds)
{
    const double frameDt = 1.0 / 60.0;
    for (double t = 0.0; t < seconds; t += frameDt)
        step (frameDt);
}

pond::Theme TouchStrip::pondTheme() const
{
    pond::Theme t;
    t.night = false;
    t.paper = hex (0xfffaf0); t.dot = hex (0xe7d4ae); t.card = hex (0xfffaf0); t.ink = cleanInk; t.soft = hex (0x6f5a4a);
    t.well = hex (0xf6ead2); t.pick = theme::cleanGold; t.led = hex (0xff4b3e); t.meter = hex (0xff4b3e); t.track = hex (0xe2cc98);
    t.play = theme::cleanGold; t.shadow = cleanInk;
    return t;
}

juce::Colour TouchStrip::hue() const
{
    // the repeat strip red (the stutters' family), the filter blue
    return deck::familyHue (kind == Kind::repeat ? 0 : 3);
}

// --- painting ----------------------------------------------------------------------------------------------------

void TouchStrip::paint (juce::Graphics& g)
{
    deck::paintBackground (g, { deckOrigin.x, deckOrigin.y, (float) deck::width, (float) deck::height });
    paintBody (g);
    const auto bar = barArea();
    {
        juce::Graphics::ScopedSaveState keep (g);
        g.reduceClipRegion (rounded (bar, deck::kind() == deck::Kind::purple ? 0.0f : (deck::kind() == deck::Kind::clean ? 8.0f : 5.0f)));
        paintEffect (g, bar);
        paintWords (g, bar);
    }
    // the bar's rim over everything in it
    switch (deck::kind())
    {
        case deck::Kind::clean:
            g.setColour (cleanInk);
            g.strokePath (rounded (bar.reduced (1.0f), 7.0f), juce::PathStrokeType (2.0f));
            break;
        case deck::Kind::black:
            g.setColour (hex (0x050607));
            g.strokePath (rounded (bar.reduced (0.5f), 4.5f), juce::PathStrokeType (1.0f));
            g.setColour (Colour (0x14ffffff));
            g.fillRect (bar.getX() + 5.0f, bar.getBottom(), bar.getWidth() - 10.0f, 1.0f);
            break;
        case deck::Kind::grey:
            g.setColour (hex (0x6b675e));
            g.strokePath (rounded (bar.reduced (0.5f), 4.5f), juce::PathStrokeType (1.0f));
            break;
        case deck::Kind::purple:
            g.setColour (hex (0x14102e));
            g.drawRect (bar, 2.0f);
            break;
    }
}

// (0.7.2, #25) the strip's card and words by night as the deck's (deck::atNight); the bar inside keeps its tint
void TouchStrip::paintBody (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat().withTrimmedBottom (3.0f);
    const auto titleBox = juce::Rectangle<float> (b.getX() + 10.0f, b.getY() + 5.0f, (float) titleWidth - 14.0f, b.getHeight() - 10.0f);
    Colour titleCol = deck::atNight (cleanInk), subCol = deck::atNight (hex (0x6f5a4a));
    switch (deck::kind())
    {
        case deck::Kind::clean:
        {
            const auto s = rounded (b, 10.0f);
            g.setColour (theme::night ? theme::shadow : cleanInk);  // (the hard drop: by night the skin's shadow)
            g.fillPath (s, juce::AffineTransform::translation (0.0f, 3.0f));
            g.setColour (deck::atNight (hex (0xfffaf0)));
            g.fillPath (s);
            {
                juce::Graphics::ScopedSaveState ss (g);
                g.reduceClipRegion (s);
                g.setColour (hue());
                g.fillRect (b.withWidth (6.0f));
            }
            g.setColour (deck::atNight (cleanInk));
            g.strokePath (rounded (b.reduced (1.0f), 9.0f), juce::PathStrokeType (2.0f));
            // the bar: the strip's tint, deeper towards the fast end (repeat) or towards both closed ends (filter)
            const auto bar = barArea();
            if (kind == Kind::repeat)
                g.setGradientFill (juce::ColourGradient (hex (0xffeeea), bar.getX(), 0.0f, hue(), bar.getRight(), 0.0f, false));
            else
            {
                juce::ColourGradient cg (hue(), bar.getX(), 0.0f, hue(), bar.getRight(), 0.0f, false);
                cg.addColour (0.5, hex (0xf4f8ff));
                g.setGradientFill (cg);
            }
            g.fillPath (rounded (bar, 8.0f));
            break;
        }
        case deck::Kind::black:
        {
            const auto s = rounded (b, 5.0f);
            g.setColour (deck::atNight (hex (0x121417)));
            g.fillPath (s, juce::AffineTransform::translation (0.0f, 2.0f));
            g.setGradientFill (juce::ColourGradient (deck::atNight (hex (0x2a2e34)), 0.0f, b.getY(), deck::atNight (hex (0x1f2328)), 0.0f, b.getBottom(), false));
            g.fillPath (s);
            g.setColour (Colour (0x12ffffff));
            g.fillRect (b.getX() + 4.0f, b.getY() + 1.0f, b.getWidth() - 8.0f, 1.0f);
            g.setColour (deck::atNight (hex (0x14171a)));
            g.strokePath (rounded (b.reduced (0.5f), 4.5f), juce::PathStrokeType (1.0f));
            // the colour band at the top, as on the pads
            g.setColour (hue().withAlpha (0.85f));
            theme::fillFace (g, juce::Rectangle<float> (b.getX() + 9.0f, b.getY() + 4.0f, (float) titleWidth - 22.0f, 3.0f), 1.5f);
            g.setColour (deck::atNight (hex (0x0a0b0d)));
            g.fillPath (rounded (barArea(), 5.0f));
            titleCol = deck::atNight (hex (0xf1f3f5));
            subCol = deck::atNight (hex (0x98a1ab));
            break;
        }
        case deck::Kind::grey:
        {
            const auto s = rounded (b, 7.0f);
            juce::DropShadow (Colour (0x2e3c321e), 5, { 0, 3 }).drawForPath (g, s);
            g.setColour (deck::atNight (hex (0x8c8679)));
            g.fillPath (s, juce::AffineTransform::translation (0.0f, 2.0f));
            g.setGradientFill (juce::ColourGradient (deck::atNight (hex (0xd3cec4)), 0.0f, b.getY(), deck::atNight (hex (0xb9b4aa)), 0.0f, b.getBottom(), false));
            g.fillPath (s);
            g.setColour (Colour (0x8cffffff));
            g.fillRect (b.getX() + 5.0f, b.getY() + 0.5f, b.getWidth() - 10.0f, 1.0f);
            {
                juce::Graphics::ScopedSaveState ss (g);
                g.reduceClipRegion (s);
                g.setColour (hue());
                g.fillRect (b.withTop (b.getBottom() - 3.0f).withWidth ((float) titleWidth - 4.0f));
            }
            g.setColour (deck::atNight (hex (0x918b80)));
            g.strokePath (rounded (b.reduced (0.5f), 6.5f), juce::PathStrokeType (1.0f));
            // the LCD window
            g.setColour (deck::atNight (hex (0xb4bd9c)));
            g.fillPath (rounded (barArea(), 5.0f));
            titleCol = deck::atNight (hex (0x2f2e2b));
            subCol = deck::atNight (hex (0x55524b));
            break;
        }
        case deck::Kind::purple:
        {
            g.setColour (hue());
            g.fillRect (b);
            g.setColour (Colour (0x47ffffff));
            g.fillRect (b.getX(), b.getY(), b.getWidth(), 2.0f);
            g.fillRect (b.getX(), b.getY(), 2.0f, b.getHeight());
            g.setColour (Colour (0x47000000));
            g.fillRect (b.getX() + 2.0f, b.getBottom() - 3.0f, b.getWidth() - 2.0f, 3.0f);
            g.fillRect (b.getRight() - 2.0f, b.getY() + 2.0f, 2.0f, b.getHeight() - 2.0f);
            g.setColour (deck::atNight (hex (0x1d1840)));
            g.fillRect (barArea());
            titleCol = deck::atNight (hex (0xffffff));
            subCol = Colour (0xe0ffffff);
            break;
        }
    }
    // the title and its notes
    const auto tf = deck::uiFont (12.5f, deck::W::bold), sf = deck::numFont (9.5f, deck::W::semibold);
    g.setFont (tf);
    g.setColour (titleCol);
    // (0.7.2, #40: no note line: the title in the middle of its box)
    widgets::drawSpied (g, title, sub.isEmpty() ? titleBox : titleBox.withHeight (16.0f).translated (0.0f, 1.0f), juce::Justification::centredLeft);
    g.setFont (sf);
    g.setColour (subCol);
    widgets::drawSpied (g, sub, titleBox.withTop (titleBox.getBottom() - 12.0f), juce::Justification::centredLeft);
}

void TouchStrip::paintEffect (juce::Graphics& g, juce::Rectangle<float> bar)
{
    const float tx = bar.getX() + touchX * bar.getWidth(), cy = bar.getCentreY();
    const float lit = smooth (light);
    switch (deck::kind())
    {
        case deck::Kind::clean:
        {
            // the light under the ink, then the ink, then the paper over it
            if (lit > 0.0f)
            {
                // a warm halo wide along the bar, a bright core under the finger
                juce::ColourGradient halo (Colour (0xffffe7a6).withAlpha (0.85f * lit), tx, cy, Colour (0x00ffd27a), tx + bar.getHeight() * 3.2f, cy, true);
                g.setGradientFill (halo);
                g.fillRect (bar);
                juce::ColourGradient core (Colour (0xffffffff).withAlpha (lit), tx, cy, Colour (0x00fff8e6), tx + bar.getHeight() * 0.9f, cy, true);
                core.addColour (0.5, Colour (0xfffffbee).withAlpha (0.7f * lit));
                g.setGradientFill (core);
                g.fillRect (bar);
            }
            bool moving = false;
            if (ink != nullptr && paper != nullptr)
            {
                juce::Graphics::ScopedSaveState ss (g);
                g.addTransform (juce::AffineTransform::scale (lookScale).translated (bar.getX(), bar.getY()));
                pond::Ctx ctx (g);
                moving = ink->draw (ctx, clock * 1000.0);
                moving = paper->draw (ctx, clock * 1000.0) || moving;
            }
            if (! moving && ink != nullptr && ! held && lit <= 0.0f)
            {
                ink.reset();  // all still: drop the looks (the next press makes them again)
                paper.reset();
            }
            break;
        }
        case deck::Kind::black:
        {
            const int n = juce::jlimit (1, maxSegs, (int) (bar.getWidth() / 6.0f));
            const float w = bar.getWidth() / (float) n;
            const auto off = hex (0x2b100e), on = hex (0xff3b30);
            for (int i = 0; i < n; ++i)
            {
                const float v = segLevel[(size_t) i];
                const juce::Rectangle<float> seg (bar.getX() + (float) i * w + 1.0f, bar.getY() + 5.0f, w - 2.0f, bar.getHeight() - 10.0f);
                g.setColour (off.interpolatedWith (on, std::min (1.0f, v * 1.15f)));
                g.fillRect (seg);
                if (v > 0.35f)
                {
                    g.setColour (on.withAlpha ((v - 0.35f) * 0.45f));
                    g.fillRect (seg.expanded (1.5f, 2.5f));
                    g.setColour (Colour (0xffffd9d4).withAlpha ((v - 0.35f) * 0.8f));
                    g.fillRect (seg.reduced (w * 0.25f, seg.getHeight() * 0.18f));
                }
            }
            if (lit > 0.0f)
            {
                juce::ColourGradient glow (on.withAlpha (0.35f * lit), tx, cy, on.withAlpha (0.0f), tx + 60.0f, cy, true);
                g.setGradientFill (glow);
                g.fillRect (bar);
            }
            break;
        }
        case deck::Kind::grey:
        {
            // the LCD's pixels: faint everywhere, dark where a ring sweeps by or around the finger (inverted)
            constexpr float P = 3.0f;
            const auto dark = hex (0x2b3324);
            g.setColour (dark.withAlpha (0.06f));
            for (float y = bar.getY() + 2.0f; y < bar.getBottom() - 2.0f; y += P)
                for (float x = bar.getX() + 2.0f; x < bar.getRight() - 2.0f; x += P)
                    g.fillRect (x, y, P - 0.6f, P - 0.6f);
            const float core = lit * (10.0f + 6.0f * (float) std::sin (clock * 9.0));
            for (float y = bar.getY() + 2.0f; y < bar.getBottom() - 2.0f; y += P)
                for (float x = bar.getX() + 2.0f; x < bar.getRight() - 2.0f; x += P)
                {
                    const float dx = x - tx, dy = (y - cy) * 2.2f, d = std::sqrt (dx * dx + dy * dy);
                    float v = d < core ? lit : 0.0f;
                    for (const auto& r : rings)
                        if (r.t0 >= 0.0)
                        {
                            const float age = (float) (clock - r.t0), rad = 14.0f + 150.0f * age;
                            const float rx = std::abs ((x - bar.getX()) - r.x);
                            if (std::abs (rx - rad) < 4.0f + 3.0f * age)
                                v = std::max (v, 0.85f * (1.0f - age / 1.2f));
                        }
                    if (v > 0.05f)
                    {
                        g.setColour (dark.withAlpha (std::min (0.9f, v)));
                        g.fillRect (x, y, P - 0.6f, P - 0.6f);
                    }
                }
            if (lit > 0.0f)
            {
                // the orange caret at the finger, top and bottom
                g.setColour (hex (0xff7a2a).withAlpha (lit));
                g.fillRect (tx - 3.0f, bar.getY() + 1.0f, 6.0f, 3.0f);
                g.fillRect (tx - 3.0f, bar.getBottom() - 4.0f, 6.0f, 3.0f);
            }
            break;
        }
        case deck::Kind::purple:
        {
            // the palette shimmer: 4 px columns near the finger cycle through the palette; the stars over them
            constexpr float P = 4.0f;
            static const uint32_t pal[] { 0xffffff, 0xffb8f0, 0xb48cff, 0x6be4ff, 0xff7ad9 };
            if (lit > 0.0f)
                for (float x = bar.getX(); x < bar.getRight(); x += P)
                {
                    const float d = std::abs (x + 2.0f - tx);
                    const float v = lit * std::exp (-d / 46.0f);
                    if (v < 0.04f)
                        continue;
                    const int k = ((int) ((x - bar.getX()) / P) + (int) (clock * 14.0)) % 5;
                    const float h = std::round (v * (bar.getHeight() - 4.0f) / P) * P;
                    g.setColour (hex (pal[(size_t) k]).withAlpha (0.25f + 0.55f * v));
                    g.fillRect (x, cy - h * 0.5f, P, h);
                }
            for (const auto& s : stars)
                if (s.life > 0.0f)
                {
                    const float fade = 1.0f - s.age / s.life;
                    const int k = (s.hueIndex + (int) (s.age * 18.0f)) % 5;
                    const float x = bar.getX() + std::round (s.x / P) * P, y = bar.getY() + std::round (s.y / P) * P;
                    g.setColour (hex (pal[(size_t) k]).withAlpha (fade));
                    g.fillRect (x, y, P, P);
                    if (fade > 0.45f)
                    {
                        g.setColour (hex (pal[(size_t) k]).withAlpha ((fade - 0.45f) * 1.4f));
                        g.fillRect (x - P, y, P, P);
                        g.fillRect (x + P, y, P, P);
                        g.fillRect (x, y - P, P, P);
                        g.fillRect (x, y + P, P, P);
                    }
                }
            // scanlines
            g.setColour (Colour (0x30000000));
            for (float y = bar.getY() + 1.0f; y < bar.getBottom(); y += 2.0f)
                g.fillRect (bar.getX(), y, bar.getWidth(), 1.0f);
            break;
        }
    }
}

void TouchStrip::paintWords (juce::Graphics& g, juce::Rectangle<float> bar)
{
    const auto k = deck::kind();
    Colour col = cleanInk, bright = cleanInk;
    switch (k)
    {
        case deck::Kind::clean: col = cleanInk.withAlpha (0.72f); bright = cleanInk; break;
        case deck::Kind::black: col = hex (0x98a1ab); bright = hex (0xffffff); break;
        case deck::Kind::grey: col = hex (0x2b3324).withAlpha (0.75f); bright = hex (0xe9edd9); break;
        case deck::Kind::purple: col = Colour (0xccffffff); bright = hex (0x2a2838); break;
    }
    const auto f = deck::uiFont (10.0f, deck::W::bold);  // (the LCD face has no Hangul: "1마디")
    g.setFont (f);
    if (kind == Kind::repeat)
    {
        const auto& ws = tripletOn() ? wordsT : words;
        const float cell = bar.getWidth() / (float) flipper::fx::numRepeatSteps;
        for (int i = 0; i < ws.size() && i < flipper::fx::numRepeatSteps; ++i)
        {
            const bool here = held && i == stepShown;
            // (grey: the word over a dark finger reads inverted; purple: dark on the lit column)
            g.setColour (here && (k == deck::Kind::grey || k == deck::Kind::purple || k == deck::Kind::black) ? bright : (here ? bright : col));
            const juce::Rectangle<float> box (bar.getX() + (float) i * cell, bar.getY(), cell, bar.getHeight());
            g.drawText (ws[i], box, juce::Justification::centred, false);
            if (i > 0)
            {
                g.setColour (col.withAlpha (0.25f));
                g.fillRect (box.getX(), bar.getY() + 6.0f, 1.0f, bar.getHeight() - 12.0f);
            }
        }
    }
    else if (words.size() >= 3)
    {
        const float third = bar.getWidth() / 3.0f;
        const float p = held ? (touchX - 0.5f) * 2.0f : 0.0f;
        for (int i = 0; i < 3; ++i)
        {
            const bool here = held && ((i == 0 && p < -0.33f) || (i == 1 && std::abs (p) <= 0.33f) || (i == 2 && p > 0.33f));
            g.setColour (here ? bright : col);
            g.drawText (words[i], juce::Rectangle<float> (bar.getX() + (float) i * third + 6.0f, bar.getY(), third - 12.0f, bar.getHeight()),
                        i == 0 ? juce::Justification::centredLeft : (i == 1 ? juce::Justification::centred : juce::Justification::centredRight), false);
        }
        // the centre's notch
        g.setColour (col.withAlpha (0.45f));
        g.fillRect (bar.getCentreX() - 0.5f, bar.getY() + 3.0f, 1.0f, 4.0f);
        g.fillRect (bar.getCentreX() - 0.5f, bar.getBottom() - 7.0f, 1.0f, 4.0f);
    }
}

void TouchStrip::TripletKey::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    const bool on = isOn();
    const auto k = deck::kind();
    Colour face, edge, print;
    float rad = 6.0f;
    switch (k)
    {
        case deck::Kind::clean:
            face = on ? strip.hue() : hex (0xfffaf0);
            edge = cleanInk;
            print = cleanInk;
            break;
        case deck::Kind::black:
            face = on ? hex (0x3a2a2a) : hex (0x14171a);
            edge = on ? hex (0xff3b30) : hex (0x3a3f46);
            print = on ? hex (0xff6a5e) : hex (0x98a1ab);
            rad = 4.0f;
            break;
        case deck::Kind::grey:
            face = on ? hex (0x2f2e2b) : hex (0xcfcac0);
            edge = hex (0x6b675e);
            print = on ? hex (0xff8a3d) : hex (0x2f2e2b);
            rad = 5.0f;
            break;
        case deck::Kind::purple:
            face = on ? hex (0xffffff) : hex (0x5646a6);
            edge = hex (0x14102e);
            print = on ? hex (0x2a2838) : hex (0xffffff);
            rad = 0.0f;
            break;
    }
    g.setColour (face);
    theme::fillFace (g, r, rad);
    g.setColour (edge);
    theme::strokeFace (g, r.reduced (0.75f), rad, k == deck::Kind::clean ? 2.0f : 1.5f);
    // a triplet's sign: a bracket over a 3
    g.setColour (print);
    const float cx = r.getCentreX();
    g.fillRect (cx - 7.0f, r.getY() + 6.0f, 14.0f, 1.5f);
    g.fillRect (cx - 7.0f, r.getY() + 6.0f, 1.5f, 3.5f);
    g.fillRect (cx + 5.5f, r.getY() + 6.0f, 1.5f, 3.5f);
    g.setFont (deck::uiFont (12.5f, deck::W::bold));
    g.drawText ("3", r.withTrimmedTop (8.0f), juce::Justification::centred, false);
}
