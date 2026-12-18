// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Icons.h"
#include "Theme.h"

#include <cmath>

namespace icons
{
namespace
{
constexpr float pi = juce::MathConstants<float>::pi;

juce::Path svg (const char* d) { return juce::Drawable::parseSVGPath (d); }

juce::Path dot (float x, float y, float r)
{
    juce::Path p;
    p.addEllipse (x - r, y - r, 2.0f * r, 2.0f * r);
    return p;
}

// two short strokes back from a tip, ±40° (the rack's arrow heads)
void arrowHead (juce::Path& p, juce::Point<float> tip, float angle, float size)
{
    for (float side : { -1.0f, 1.0f })
    {
        const float a = angle + pi + side * 0.7f;
        p.startNewSubPath (tip);
        p.lineTo (tip.x + size * std::cos (a), tip.y + size * std::sin (a));
    }
}

// a crescent: the outer disc less the inner one, thick at its back (the old one, a stroked arc, read as a "C")
juce::Path crescent()
{
    const juce::Point<float> c1 (6.0f, 6.0f), c2 (8.5f, 4.1f);
    const float r1 = 4.7f, r2 = 3.9f;
    juce::Path p;
    bool first = true;
    juce::Point<float> last;
    const float toInner = std::atan2 (c2.y - c1.y, c2.x - c1.x);
    for (int i = 1; i < 360; ++i)  // the outer circle away from the inner one
    {
        const float a = toInner + (float) i * pi / 180.0f;
        const juce::Point<float> q (c1.x + r1 * std::cos (a), c1.y + r1 * std::sin (a));
        if (q.getDistanceFrom (c2) <= r2)
            continue;
        if (first)
            p.startNewSubPath (q), first = false;
        else
            p.lineTo (q);
        last = q;
    }
    std::vector<juce::Point<float>> in;
    const float toOuter = std::atan2 (c1.y - c2.y, c1.x - c2.x);
    for (int i = -179; i < 180; ++i)  // the inner circle's part inside the outer one, back to the start
    {
        const float a = toOuter + (float) i * pi / 180.0f;
        const juce::Point<float> q (c2.x + r2 * std::cos (a), c2.y + r2 * std::sin (a));
        if (q.getDistanceFrom (c1) < r1)
            in.push_back (q);
    }
    if (! in.empty() && in.front().getDistanceFrom (last) > in.back().getDistanceFrom (last))
        std::reverse (in.begin(), in.end());
    for (auto q : in)
        p.lineTo (q);
    p.closeSubPath();
    return p;
}

// the rack's 10-unit drawings on the 12 grid (scaled 1.2, as they were drawn at 1.5 of 10: the stroke's 1.8 of 12)
juce::Path tenToTwelve (juce::Path p)
{
    p.applyTransform (juce::AffineTransform::scale (1.2f));
    return p;
}

Glyph make (Id id)
{
    Glyph g;
    auto& s = g.stroke;
    auto& f = g.fill;
    switch (id)
    {
        // --- the header ------------------------------------------------------------------------------------------
        case Id::undo: s = svg ("M4.4 2.2L1.6 5l2.8 2.8M2 5h5.8a3.1 3.1 0 0 1 0 6.2H6"); break;  // ↶ back, curling down
        case Id::redo: s = svg ("M7.6 2.2L10.4 5 7.6 7.8M10 5H4.2a3.1 3.1 0 0 0 0 6.2H6"); break;
        case Id::ask:
            s = svg ("M3.9 4.3a2.2 2.2 0 1 1 3.4 1.8c-.9.6-1.3 1.1-1.3 2.1");
            f = dot (6.0f, 10.4f, 1.05f);
            break;
        case Id::bang:
            s = svg ("M6 1.8v5.8");
            f = dot (6.0f, 10.4f, 1.05f);
            break;
        case Id::folder: s = svg ("M1.5 3.2h3.4l1.2 1.4h4.4v5.6h-9z"); break;
        case Id::gear:
        {
            // (레네, after 0.7.2: the ring and six round teeth "유대인 상징처럼 보임", a six-pointed star at 14 px) a solid
            // wheel of eight square teeth round a hole (the sun is a solid middle with rays)
            constexpr float body = 4.0f, tip = 5.6f, hole = 2.1f;
            auto at = [] (float r, float a) { return juce::Point<float> (6.0f + r * std::sin (a), 6.0f - r * std::cos (a)); };
            for (int k = 0; k < 8; ++k)
            {
                const float a = (float) k * pi / 4.0f;
                const auto p0 = at (body, a - 0.36f);
                if (k == 0)
                    f.startNewSubPath (p0);
                else
                    f.lineTo (p0);
                f.lineTo (at (tip, a - 0.25f));
                f.lineTo (at (tip, a + 0.25f));
                f.lineTo (at (body, a + 0.36f));
            }
            f.closeSubPath();
            f.addCentredArc (6.0f, 6.0f, hole, hole, 0.0f, 0.0f, -2.0f * pi, true);  // (the hole wound against the wheel:
            f.closeSubPath();                                                      // a hole under either fill rule)
            break;
        }
        case Id::sun:
            f = dot (6.0f, 6.0f, 2.3f);
            for (int k = 0; k < 8; ++k)
            {
                const float a = (float) k * pi / 4.0f;
                s.startNewSubPath (6.0f + 4.1f * std::sin (a), 6.0f - 4.1f * std::cos (a));
                s.lineTo (6.0f + 5.2f * std::sin (a), 6.0f - 5.2f * std::cos (a));
            }
            break;
        case Id::moon: f = crescent(); break;

        // --- the keys --------------------------------------------------------------------------------------------
        case Id::play: f.addTriangle (2.0f, 1.0f, 2.0f, 11.0f, 11.0f, 6.0f); break;
        case Id::stop: f.addRoundedRectangle (1.8f, 1.8f, 8.4f, 8.4f, 1.2f); break;
        case Id::hold:
            f.addRoundedRectangle (2.4f, 1.6f, 2.6f, 8.8f, 0.6f);
            f.addRoundedRectangle (7.0f, 1.6f, 2.6f, 8.8f, 0.6f);
            break;
        case Id::scissors:  // two rings and two blades crossing (truncate)
            s.addEllipse (1.0f, 7.2f, 3.8f, 3.8f);
            s.addEllipse (7.2f, 7.2f, 3.8f, 3.8f);
            s.startNewSubPath (4.4f, 7.6f);
            s.lineTo (10.2f, 1.4f);
            s.startNewSubPath (7.6f, 7.6f);
            s.lineTo (1.8f, 1.4f);
            break;
        case Id::rechop:  // ↻ a round arrow, its head a filled one at the gap: chop again
        {
            const juce::Point<float> c (6.0f, 6.4f);
            const float r = 4.1f, end = -0.45f;
            s.addCentredArc (c.x, c.y, r, r, 0.0f, 1.0f, 2.0f * pi + end, true);
            const juce::Point<float> e (c.x + r * std::sin (end), c.y - r * std::cos (end)), d (std::cos (end), std::sin (end)), n (-d.y, d.x);
            f.addTriangle (e + d * 2.4f, e - d * 0.4f + n * 2.4f, e - d * 0.4f - n * 2.4f);
            break;
        }
        case Id::normalize:  // up to the ceiling and down: the loudest point to the top
            s = svg ("M1.5 1.4h9M6 4.6v4.6M3.6 6L6 3.4 8.4 6M3.6 8.4L6 11l2.4-2.6");
            break;
        case Id::record: f = dot (6.0f, 6.0f, 5.0f); break;
        case Id::magnet:  // (레네: "얇게 맞추기") a horseshoe at the signs' weight, its poles banded across the arms' tips; drawn
                          // in purple only (its cells): the other skins' key draws 0.7.1's heavy one (Icons.h)
            s = svg ("M3.2 1.4v5.2a2.8 2.8 0 0 0 5.6 0V1.4M1.8 3.6h2.8M7.4 3.6h2.8");
            break;
        case Id::reverse:
        case Id::fxRev: s = svg ("M11 4.5H1.8M4.8 1.5L1.8 4.5l3 3M1.5 10h9"); break;  // an arrow back over a line (#20)
        case Id::skip:  // the slice left out: a ring crossed through
            s.addEllipse (1.4f, 1.4f, 9.2f, 9.2f);
            s.startNewSubPath (2.9f, 9.1f);
            s.lineTo (9.1f, 2.9f);
            break;
        case Id::stereo:
        case Id::stereoOn:  // "oo": the left and the right (filled while on)
            s.addEllipse (0.9f, 3.4f, 5.2f, 5.2f);
            s.addEllipse (5.9f, 3.4f, 5.2f, 5.2f);
            if (id == Id::stereoOn)
            {
                f.addPath (dot (3.5f, 6.0f, 1.4f));
                f.addPath (dot (8.5f, 6.0f, 1.4f));
            }
            break;

        // --- the deck's cue keys ---------------------------------------------------------------------------------
        case Id::cueSet: s = svg ("M6 1.5v6M3.2 5l2.8 2.8L8.8 5M2 10.5h8"); break;
        case Id::cueBack: s = svg ("M10.5 10V7a3 3 0 0 0-3-3H2M4.6 1.4L2 4l2.6 2.6"); break;

        // --- the fx pads -----------------------------------------------------------------------------------------
        case Id::fxCut: s = svg ("M1 6h3.2M7.8 6H11M4.2 2.5v7M7.8 2.5v7"); break;
        case Id::fxRoll: s = svg ("M9.6 3.6A4.2 4.2 0 1 0 10.2 7.6M10 1.2v2.8H7.2"); break;
        case Id::fxBrake: s = svg ("M1 2.5c4.5 0 6.5 2.5 10 7.5M1 10h10"); break;
        case Id::fxRew: s = svg ("M6 2.6L1.6 6 6 9.4M10.6 2.6L6.2 6l4.4 3.4"); break;
        case Id::fxHalf: s = svg ("M6 1.6a4.4 4.4 0 1 0 0 8.8a4.4 4.4 0 1 0 0-8.8M6 1.6v8.8"); break;
        case Id::fxLowpass: s = svg ("M1 4h5.5c2.2 0 3 2.2 4.5 6"); break;
        case Id::fxHighpass: s = svg ("M1 10c1.5-3.8 2.3-6 4.5-6H11"); break;
        case Id::fxEcho:  // a dot and two fading repeats
            f.addPath (dot (3.2f, 6.0f, 1.9f));
            f.addPath (dot (7.1f, 6.0f, 1.25f));
            f.addPath (dot (9.9f, 6.0f, 0.8f));
            break;
        case Id::fxCrush: s = svg ("M1 10.5V8.2h3V5.8h3V3.4h3.2V1.5"); break;
        case Id::fxChirp: s = svg ("M1 8.5l2.5-5 2.5 5 2.5-5 2.5 5"); break;
        case Id::fxBaby: s = svg ("M1 6c1.6-4.2 3.4-4.2 5 0s3.4 4.2 5 0"); break;
        case Id::fxGate:  // the fader opened and shut on the grid (the 16 pads' 1/8 and 1/16 cuts)
            s = svg ("M1.2 6h2.2M8.6 6h2.2");
            f.addRoundedRectangle (4.6f, 4.1f, 2.8f, 3.8f, 0.6f);
            break;

        // --- the rack's slots (drawn on 10 units since 0.5.0) ----------------------------------------------------
        case Id::slotFilter:
            s.startNewSubPath (1.5f, 3.2f);
            s.lineTo (5.0f, 3.2f);
            s.quadraticTo (6.9f, 3.2f, 8.5f, 8.2f);
            s = tenToTwelve (s);
            break;
        case Id::slotPunch:
            s.startNewSubPath (1.5f, 5.0f);
            s.lineTo (8.5f, 5.0f);
            s.startNewSubPath (5.0f, 1.2f);
            s.lineTo (5.0f, 3.6f);
            arrowHead (s, { 5.0f, 3.6f }, pi * 0.5f, 1.8f);
            s.startNewSubPath (5.0f, 8.8f);
            s.lineTo (5.0f, 6.4f);
            arrowHead (s, { 5.0f, 6.4f }, -pi * 0.5f, 1.8f);
            s = tenToTwelve (s);
            break;
        case Id::slotDistort:
            s.startNewSubPath (1.2f, 7.8f);
            s.lineTo (2.6f, 2.4f);
            s.lineTo (4.6f, 2.4f);
            s.lineTo (5.4f, 7.8f);
            s.lineTo (7.4f, 7.8f);
            s.lineTo (8.8f, 2.4f);
            s = tenToTwelve (s);
            break;
        case Id::slotCrush:
            s.startNewSubPath (1.5f, 8.2f);
            s.lineTo (1.5f, 6.2f);
            s.lineTo (4.0f, 6.2f);
            s.lineTo (4.0f, 4.0f);
            s.lineTo (6.4f, 4.0f);
            s.lineTo (6.4f, 1.8f);
            s.lineTo (8.6f, 1.8f);
            s = tenToTwelve (s);
            break;
        case Id::slotTape:
            s.addRoundedRectangle (1.2f, 2.2f, 7.6f, 5.6f, 0.8f);
            s.addEllipse (2.7f, 3.5f, 1.8f, 1.8f);
            s.addEllipse (5.5f, 3.5f, 1.8f, 1.8f);
            s.startNewSubPath (3.0f, 7.8f);
            s.lineTo (3.6f, 6.4f);
            s.lineTo (6.4f, 6.4f);
            s.lineTo (7.0f, 7.8f);
            s = tenToTwelve (s);
            break;
        case Id::slotChorus:
            for (float y : { 3.6f, 6.6f })
            {
                s.startNewSubPath (1.2f, y);
                s.cubicTo (2.6f, y - 2.0f, 3.6f, y - 2.0f, 5.0f, y);
                s.cubicTo (6.4f, y + 2.0f, 7.4f, y + 2.0f, 8.8f, y);
            }
            s = tenToTwelve (s);
            break;
        case Id::slotNoise:
        {
            const float dots[][2] { { 2.2f, 2.4f }, { 5.0f, 1.8f }, { 7.8f, 2.8f }, { 3.6f, 4.6f }, { 6.4f, 4.8f },
                                    { 1.8f, 7.0f }, { 4.8f, 7.4f }, { 7.8f, 7.2f } };
            for (auto& d : dots)
                f.addPath (dot (d[0], d[1], 0.85f));
            f = tenToTwelve (f);
            break;
        }
        case Id::slotEcho:
            f.addPath (dot (2.8f, 5.0f, 1.7f));
            f.addPath (dot (5.9f, 5.0f, 1.1f));
            f.addPath (dot (8.2f, 5.0f, 0.7f));
            f = tenToTwelve (f);
            break;
        case Id::slotSpace:
            f.addPath (dot (2.6f, 5.0f, 1.1f));
            s.addCentredArc (3.2f, 5.0f, 2.7f, 2.7f, 0.0f, 0.55f, pi - 0.55f, true);
            s.addCentredArc (3.2f, 5.0f, 5.0f, 5.0f, 0.0f, 0.7f, pi - 0.7f, true);
            s = tenToTwelve (s);
            f = tenToTwelve (f);
            break;
        case Id::slotAll:
            for (auto [x, knob] : { std::pair { 2.6f, 6.4f }, { 5.0f, 3.4f }, { 7.4f, 5.4f } })
            {
                s.startNewSubPath (x, 1.4f);
                s.lineTo (x, 8.6f);
                f.addRoundedRectangle (x - 1.3f, knob - 0.9f, 2.6f, 1.8f, 0.4f);
            }
            s = tenToTwelve (s);
            f = tenToTwelve (f);
            break;

        // --- (#71) the scratch hint's arrows ---------------------------------------------------------------------
        case Id::arrowLeft: s = svg ("M10.5 6H1.8M4.6 3.2L1.8 6l2.8 2.8"); break;
        case Id::arrowRight: s = svg ("M1.5 6h8.7M7.4 3.2L10.2 6 7.4 8.8"); break;
        case Id::count: break;
    }
    return g;
}

const std::array<Glyph, (size_t) Id::count>& table()
{
    static const auto all = [] {
        std::array<Glyph, (size_t) Id::count> a;
        for (size_t i = 0; i < a.size(); ++i)
            a[i] = make ((Id) i);
        return a;
    }();
    return all;
}
} // namespace

const Glyph& get (Id id) { return table()[(size_t) juce::jlimit (0, (int) Id::count - 1, (int) id)]; }

const std::array<uint16_t, 12>& cells (Id id)
{
    static const auto all = [] {
        std::array<std::array<uint16_t, 12>, (size_t) Id::count> a {};
        for (size_t i = 0; i < a.size(); ++i)
        {
            const auto& gl = table()[i];
            juce::Path on;
            juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (on, gl.stroke);
            on.addPath (gl.fill);
            for (int y = 0; y < 12; ++y)
                for (int x = 0; x < 12; ++x)
                    if (on.contains ((float) x + 0.5f, (float) y + 0.5f))
                        a[i][(size_t) y] = (uint16_t) (a[i][(size_t) y] | (1u << x));
        }
        return a;
    }();
    return all[(size_t) juce::jlimit (0, (int) Id::count - 1, (int) id)];
}

void draw (juce::Graphics& g, Id id, juce::Rectangle<float> box, juce::Colour colour)
{
    const float side = std::min (box.getWidth(), box.getHeight());
    g.setColour (colour);
    if (theme::skin == theme::Skin::purple)
    {
        // whole pixels: a 1 px cell up to 23 px, 2 px from 24 (the header's own icons are 2 px cells of 7)
        const float cell = side >= 24.0f ? 2.0f : 1.0f;
        const float x0 = std::round (box.getCentreX() - 6.0f * cell), y0 = std::round (box.getCentreY() - 6.0f * cell);
        const auto& rows = cells (id);
        for (int y = 0; y < 12; ++y)
            for (int x = 0; x < 12; ++x)
                if ((rows[(size_t) y] >> x) & 1u)
                    g.fillRect (x0 + (float) x * cell, y0 + (float) y * cell, cell, cell);
        return;
    }
    const float k = side / grid;
    const auto t = juce::AffineTransform::scale (k).translated (box.getCentreX() - 6.0f * k, box.getCentreY() - 6.0f * k);
    const auto& gl = get (id);
    if (! gl.stroke.isEmpty())
        g.strokePath (gl.stroke, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
    if (! gl.fill.isEmpty())
        g.fillPath (gl.fill, t);
}
} // namespace icons
