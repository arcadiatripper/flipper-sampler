// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// What the pond's looks draw with. The looks were designed as small HTML canvas programs (the pond lab: 레네 picked
// paper, strings, koi and ink on 2026-10-15); this file gives them the same few tools in C++, so each look is a
// line-by-line port of its lab file with the same numbers:
//   Ctx      a canvas-like painter over juce::Graphics: paths (move, line, quadratic, bezier, arc, ellipse, rect),
//            fill and stroke, colours and linear / radial gradients, globalAlpha, lineWidth / cap / join,
//            save / restore, translate / rotate / scale / setTransform, drawImage. Like a canvas, a path's points
//            go through the transform when they are added; a stroke is drawn in the transform's space.
//   util     the lab's helpers: mix (rounded like the lab's hex colours), oklch, rand (the same xorshift, so a seed
//            gives the same numbers as in the lab)
//   Theme    the palette a look draws on (the active day or night tokens)
//   Hit      a slice that started: where it sits, how bright it sounds, its pad and pond colours, how hard, reversed
//   Look     one look: hit, draw (false = nothing moves, the pond stops repainting), and how often it wants frames
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <vector>

namespace pond
{
// --- colours and numbers, as the lab has them ---------------------------------------------------------------------
namespace util
{
juce::Colour mix (juce::Colour a, juce::Colour b, float t);  // channel by channel, rounded to whole numbers
juce::Colour oklch (float l, float c, float h);               // the lab's oklch (gamut clipped per channel)
inline juce::Colour rgba (juce::Colour c, float alpha) { return c.withAlpha (juce::jlimit (0.0f, 1.0f, alpha)); }
juce::Colour hex (const char* text);  // "#rrggbb" or "#rgb"

// the lab's util.rand (seed): xorshift32, numbers in [0, 1)
struct Rand
{
    explicit Rand (uint32_t seed) : s (seed != 0 ? seed : 1u) {}
    double operator()()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return (double) (s % 1000000000u) / 1e9;
    }
    uint32_t s;
};
} // namespace util

struct Theme
{
    enum class Display { clean, lcd, led, vfd, spc, sfc };
    Display display = Display::clean;
    bool night = false;
    juce::Colour paper, dot, card, ink, soft, well, pick, led, meter, track, play, shadow;
};

struct Hit
{
    int slice = 0;
    float x = 0.5f;           // where the slice sits in the range, 0..1 (left = start)
    float brightness = 0.5f;  // kick ≈ 0.1, snare ≈ 0.5, hat ≈ 0.9
    juce::Colour colour;      // the pad colour
    juce::Colour deep;        // a step deeper (the pond colour)
    float velocity = 0.9f;    // 0..1
    bool reversed = false;
    double t = 0.0;           // ms
};

// --- the painter --------------------------------------------------------------------------------------------------
struct Gradient
{
    bool radial = false;
    float x0 = 0, y0 = 0, r0 = 0, x1 = 0, y1 = 0, r1 = 0;
    std::vector<std::pair<float, juce::Colour>> stops;
    Gradient& addColorStop (float at, juce::Colour c)
    {
        stops.push_back ({ juce::jlimit (0.0f, 1.0f, at), c });
        return *this;
    }
};

struct Paint
{
    Paint() = default;
    Paint (juce::Colour c) : colour (c) {}
    Paint (const Gradient& g) : gradient (g), isGradient (true) {}
    juce::Colour colour { juce::Colours::black };
    Gradient gradient;
    bool isGradient = false;
};

enum class Cap { butt, round, square };
enum class Join { miter, round, bevel };

class Ctx
{
public:
    explicit Ctx (juce::Graphics&);
    juce::Graphics& graphics() { return g; }

    // state (saved and restored with save / restore, like a canvas)
    Paint fillStyle, strokeStyle;
    float lineWidth = 1.0f;
    float globalAlpha = 1.0f;
    Cap lineCap = Cap::butt;
    Join lineJoin = Join::miter;

    void save();
    void restore();
    void translate (float x, float y);
    void rotate (float radians);
    void scale (float x, float y);
    void setTransform (float a, float b, float c, float d, float e, float f);  // as canvas: x' = a x + c y + e
    void resetTransform() { tf = {}; }
    juce::AffineTransform getTransform() const { return tf; }

    void beginPath();
    void moveTo (float x, float y);
    void lineTo (float x, float y);
    void quadraticCurveTo (float cx, float cy, float x, float y);
    void bezierCurveTo (float c1x, float c1y, float c2x, float c2y, float x, float y);
    void arc (float x, float y, float r, float from, float to, bool anticlockwise = false);
    void ellipse (float x, float y, float rx, float ry, float rotation, float from, float to, bool anticlockwise = false);
    void rect (float x, float y, float w, float h);
    void closePath();

    void fill();
    void stroke();
    void fillRect (float x, float y, float w, float h);  // leaves the current path alone

    static Gradient createLinearGradient (float x0, float y0, float x1, float y1);
    static Gradient createRadialGradient (float x0, float y0, float r0, float x1, float y1, float r1);

    void drawImage (const juce::Image&, float x, float y, float w, float h);

private:
    struct State
    {
        Paint fillStyle, strokeStyle;
        float lineWidth, globalAlpha;
        Cap lineCap;
        Join lineJoin;
        juce::AffineTransform tf;
    };
    void ensureStart (juce::Point<float> devicePoint);
    void setPaint (const Paint&);
    juce::Point<float> map (float x, float y) const { return juce::Point<float> (x, y).transformedBy (tf); }

    juce::Graphics& g;
    juce::AffineTransform tf;
    std::vector<State> stack;
    juce::Path path;  // in device (the Graphics') coordinates
    bool hasCurrent = false, needsMove = false;
    juce::Point<float> subpathStart;
};

// --- a look -------------------------------------------------------------------------------------------------------
class Look
{
public:
    virtual ~Look() = default;
    virtual void setTheme (const Theme&) = 0;
    virtual void hit (const Hit&) = 0;
    virtual void setSamples (const float*, const float*, int, double, double) {}
    virtual void setAudioLevel (float /*left*/, float /*right*/) {}
    virtual bool draw (Ctx&, double t) = 0;  // false: nothing moves until the next hit
    virtual bool isIdle() const { return false; }  // draw says it moves, but slowly: 20 frames a second are enough
};

// the looks, in the order a click on the pond goes through them; w × h is the pond's size, dpr its pixels per point
enum class Style { paper, strings, koi, ink, scope, spectrum };
constexpr int numStyles = 6;
std::unique_ptr<Look> make (Style, float w, float h, float dpr, const Theme&);
const char* styleName (Style);  // "paper", "strings", "koi", "ink", "scope", "spectrum"

std::unique_ptr<Look> makePaper (float w, float h, float dpr, const Theme&);
std::unique_ptr<Look> makeStrings (float w, float h, float dpr, const Theme&);
std::unique_ptr<Look> makeKoi (float w, float h, float dpr, const Theme&);
std::unique_ptr<Look> makeInk (float w, float h, float dpr, const Theme&);
std::unique_ptr<Look> makeScope (float w, float h, float dpr, const Theme&);
} // namespace pond
