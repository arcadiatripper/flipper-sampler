// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "PondCanvas.h"
#include <cmath>
#include <complex>

namespace pond
{
namespace util
{
juce::Colour mix (juce::Colour a, juce::Colour b, float t)
{
    auto ch = [t] (juce::uint8 x, juce::uint8 y) {
        const double v = (double) x + ((double) y - (double) x) * (double) t;
        return (juce::uint8) juce::jlimit (0, 255, (int) std::lround (v));
    };
    return juce::Colour (ch (a.getRed(), b.getRed()), ch (a.getGreen(), b.getGreen()), ch (a.getBlue(), b.getBlue()), a.getAlpha());
}

juce::Colour oklch (float L, float C, float H)
{
    const double hr = (double) H * juce::MathConstants<double>::pi / 180.0, a = C * std::cos (hr), b = C * std::sin (hr);
    const double l_ = L + 0.3963377774 * a + 0.2158037573 * b, m_ = L - 0.1055613458 * a - 0.0638541728 * b,
                 s_ = L - 0.0894841775 * a - 1.2914855480 * b;
    const double l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    double rgb[3] { 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s, -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
                    -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s };
    juce::uint8 out[3];
    for (int i = 0; i < 3; ++i)
    {
        const double c = juce::jlimit (0.0, 1.0, rgb[i]);
        const double v = 255.0 * (c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow (c, 1.0 / 2.4) - 0.055);
        out[i] = (juce::uint8) juce::jlimit (0, 255, (int) std::lround (v));
    }
    return juce::Colour (out[0], out[1], out[2]);
}

juce::Colour hex (const char* text)
{
    juce::String s (text);
    s = s.trimCharactersAtStart ("#");
    if (s.length() == 3)
        s = juce::String::charToString (s[0]) + s[0] + s[1] + s[1] + s[2] + s[2];
    return juce::Colour ((juce::uint32) (0xff000000u | (juce::uint32) s.getHexValue32()));
}
} // namespace util

// --- the painter --------------------------------------------------------------------------------------------------
Ctx::Ctx (juce::Graphics& graphics) : g (graphics) {}

void Ctx::save() { stack.push_back ({ fillStyle, strokeStyle, lineWidth, globalAlpha, lineCap, lineJoin, tf }); }

void Ctx::restore()
{
    if (stack.empty())
        return;
    const auto& s = stack.back();
    fillStyle = s.fillStyle;
    strokeStyle = s.strokeStyle;
    lineWidth = s.lineWidth;
    globalAlpha = s.globalAlpha;
    lineCap = s.lineCap;
    lineJoin = s.lineJoin;
    tf = s.tf;
    stack.pop_back();
}

void Ctx::translate (float x, float y) { tf = juce::AffineTransform::translation (x, y).followedBy (tf); }
void Ctx::rotate (float r) { tf = juce::AffineTransform::rotation (r).followedBy (tf); }
void Ctx::scale (float x, float y) { tf = juce::AffineTransform::scale (x, y).followedBy (tf); }
void Ctx::setTransform (float a, float b, float c, float d, float e, float f) { tf = juce::AffineTransform (a, c, e, b, d, f); }

void Ctx::beginPath()
{
    path.clear();
    hasCurrent = false;
    needsMove = false;
}

void Ctx::ensureStart (juce::Point<float> p)
{
    if (! hasCurrent)
    {
        path.startNewSubPath (p);
        subpathStart = p;
        hasCurrent = true;
        needsMove = false;
    }
    else if (needsMove)
    {
        path.startNewSubPath (subpathStart);
        needsMove = false;
    }
}

void Ctx::moveTo (float x, float y)
{
    const auto p = map (x, y);
    path.startNewSubPath (p);
    subpathStart = p;
    hasCurrent = true;
    needsMove = false;
}

void Ctx::lineTo (float x, float y)
{
    const auto p = map (x, y);
    ensureStart (p);
    path.lineTo (p);
}

void Ctx::quadraticCurveTo (float cx, float cy, float x, float y)
{
    const auto c = map (cx, cy), p = map (x, y);
    ensureStart (c);
    path.quadraticTo (c, p);
}

void Ctx::bezierCurveTo (float c1x, float c1y, float c2x, float c2y, float x, float y)
{
    const auto c1 = map (c1x, c1y), c2 = map (c2x, c2y), p = map (x, y);
    ensureStart (c1);
    path.cubicTo (c1, c2, p);
}

void Ctx::arc (float x, float y, float r, float from, float to, bool anticlockwise)
{
    ellipse (x, y, r, r, 0.0f, from, to, anticlockwise);
}

void Ctx::ellipse (float x, float y, float rx, float ry, float rotation, float from, float to, bool anticlockwise)
{
    // the canvas rules for the sweep: a full turn or more draws the whole ellipse; otherwise the angle is taken
    // modulo a turn in the drawing direction
    constexpr double turn = juce::MathConstants<double>::twoPi;
    double sweep = anticlockwise ? (double) from - (double) to : (double) to - (double) from;
    if (sweep >= turn)
        sweep = turn;
    else
    {
        sweep = std::fmod (sweep, turn);
        if (sweep < 0.0)
            sweep += turn;
    }
    if (anticlockwise)
        sweep = -sweep;
    const double cr = std::cos ((double) rotation), sr = std::sin ((double) rotation);
    auto at = [&] (double a) {
        const double ex = rx * std::cos (a), ey = ry * std::sin (a);
        return map ((float) (x + ex * cr - ey * sr), (float) (y + ex * sr + ey * cr));
    };
    auto slope = [&] (double a) {  // d/da of the point, before the transform
        const double dx = -rx * std::sin (a), dy = ry * std::cos (a);
        return std::pair<double, double> (dx * cr - dy * sr, dx * sr + dy * cr);
    };
    const auto start = at (from);
    if (! hasCurrent)
        moveTo ((float) (x + rx * std::cos ((double) from) * cr - ry * std::sin ((double) from) * sr),
                (float) (y + rx * std::cos ((double) from) * sr + ry * std::sin ((double) from) * cr));
    else
    {
        ensureStart (start);
        path.lineTo (start);
    }
    if (sweep == 0.0)
        return;
    // cubic pieces of at most a quarter turn each
    const int n = std::max (1, (int) std::ceil (std::abs (sweep) / (turn / 4.0) - 1e-9));
    const double step = sweep / n, k = 4.0 / 3.0 * std::tan (step / 4.0);
    double a = from;
    for (int i = 0; i < n; ++i)
    {
        const double b = a + step;
        const auto [d0x, d0y] = slope (a);
        const auto [d1x, d1y] = slope (b);
        const double p0x = x + rx * std::cos (a) * cr - ry * std::sin (a) * sr, p0y = y + rx * std::cos (a) * sr + ry * std::sin (a) * cr;
        const double p1x = x + rx * std::cos (b) * cr - ry * std::sin (b) * sr, p1y = y + rx * std::cos (b) * sr + ry * std::sin (b) * cr;
        path.cubicTo (map ((float) (p0x + k * d0x), (float) (p0y + k * d0y)), map ((float) (p1x - k * d1x), (float) (p1y - k * d1y)),
                      map ((float) p1x, (float) p1y));
        a = b;
    }
}

void Ctx::rect (float x, float y, float w, float h)
{
    moveTo (x, y);
    lineTo (x + w, y);
    lineTo (x + w, y + h);
    lineTo (x, y + h);
    closePath();
}

void Ctx::closePath()
{
    if (! hasCurrent)
        return;
    path.closeSubPath();
    needsMove = true;  // the next segment starts again where this sub-path began
}

void Ctx::setPaint (const Paint& p)
{
    if (! p.isGradient)
    {
        g.setColour (p.colour.withMultipliedAlpha (juce::jlimit (0.0f, 1.0f, globalAlpha)));
        return;
    }
    const auto& gr = p.gradient;
    // the gradient's points are in the space of the transform at the time of drawing, as on a canvas
    const auto c0 = map (gr.x0, gr.y0), c1 = map (gr.x1, gr.y1);
    juce::ColourGradient cg;
    if (! gr.radial)
        cg = juce::ColourGradient (juce::Colours::transparentBlack, c0, juce::Colours::transparentBlack, c1, false);
    else
    {
        // JUCE's radial gradient has one centre and grows from radius 0: an inner radius moves the stops outward
        const auto edge = map (gr.x1 + gr.r1, gr.y1);
        cg = juce::ColourGradient (juce::Colours::transparentBlack, c1, juce::Colours::transparentBlack, edge, true);
    }
    cg.clearColours();
    const float inner = gr.radial && gr.r1 > 0.0f ? juce::jlimit (0.0f, 1.0f, gr.r0 / gr.r1) : 0.0f;
    if (gr.stops.empty())
        cg.addColour (0.0, juce::Colours::transparentBlack);
    for (auto& [at, c] : gr.stops)
        cg.addColour (juce::jlimit (0.0, 1.0, (double) (inner + at * (1.0f - inner))), c);
    if (inner > 0.0f && ! gr.stops.empty())
        cg.addColour (0.0, gr.stops.front().second);
    cg.multiplyOpacity (juce::jlimit (0.0f, 1.0f, globalAlpha));
    g.setGradientFill (cg);
}

void Ctx::fill()
{
    if (path.isEmpty())
        return;
    setPaint (fillStyle);
    path.setUsingNonZeroWinding (true);
    g.fillPath (path);
}

void Ctx::stroke()
{
    if (path.isEmpty() || lineWidth <= 0.0f)
        return;
    setPaint (strokeStyle);
    // stroke in the transform's own space (a scaled canvas draws scaled lines): the outline is made around the path as
    // it was given, then goes through the transform (Graphics::strokePath with a transform moves the points first and
    // keeps the width as it is)
    const auto inverse = tf.inverted();
    auto user = path;
    user.applyTransform (inverse);
    const auto joint = lineJoin == Join::round ? juce::PathStrokeType::curved : lineJoin == Join::bevel ? juce::PathStrokeType::beveled : juce::PathStrokeType::mitered;
    const auto cap = lineCap == Cap::round ? juce::PathStrokeType::rounded : lineCap == Cap::square ? juce::PathStrokeType::square : juce::PathStrokeType::butt;
    juce::Path outline;
    const float accuracy = g.getInternalContext().getPhysicalPixelScaleFactor() * std::max (1.0f, std::sqrt (std::abs (tf.getDeterminant())));
    juce::PathStrokeType (lineWidth, joint, cap).createStrokedPath (outline, user, {}, accuracy);
    outline.applyTransform (tf);
    g.fillPath (outline);
}

void Ctx::fillRect (float x, float y, float w, float h)
{
    juce::Path r;
    r.addRectangle (x, y, w, h);
    r.applyTransform (tf);
    setPaint (fillStyle);
    g.fillPath (r);
}

Gradient Ctx::createLinearGradient (float x0, float y0, float x1, float y1)
{
    Gradient gr;
    gr.x0 = x0; gr.y0 = y0; gr.x1 = x1; gr.y1 = y1;
    return gr;
}

Gradient Ctx::createRadialGradient (float x0, float y0, float r0, float x1, float y1, float r1)
{
    Gradient gr;
    gr.radial = true;
    gr.x0 = x0; gr.y0 = y0; gr.r0 = r0; gr.x1 = x1; gr.y1 = y1; gr.r1 = r1;
    return gr;
}

void Ctx::drawImage (const juce::Image& image, float x, float y, float w, float h)
{
    if (! image.isValid() || w <= 0.0f || h <= 0.0f)
        return;
    juce::Graphics::ScopedSaveState keep (g);
    g.setOpacity (juce::jlimit (0.0f, 1.0f, globalAlpha));
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImageTransformed (image, juce::AffineTransform::scale (w / (float) image.getWidth(), h / (float) image.getHeight())
                                       .translated (x, y)
                                       .followedBy (tf));
}

namespace
{
// Main-out monitor. Audio hands off fixed windows. All analysis and drawing stay on the GUI thread.
class ScopeLook final : public Look
{
public:
    ScopeLook (float width, float height, const Theme& t, bool bands)
        : w (width), h (height), theme (t), spectrum (bands) {}
    void setTheme (const Theme& t) override { theme = t; }
    void hit (const Hit& hit) override { accent = hit.colour; }
    void setSamples (const float* left, const float* right, int n, double rate, double now) override
    {
        if (n != size || rate < 1.0) return;
        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
            peak = std::max ({ peak, std::abs (left[i]), std::abs (right[i]) });
        if (! std::isfinite (peak) || peak < 0.0001f) return;
        const float dt = (float) juce::jlimit (0.0, 1.0, (now - last) * 0.001);
        last = now;
        if (spectrum)
        {
            // Hann window, complex FFT packing L+iR. Sum symmetric-bin power so antiphase stereo stays visible.
            for (int i = 0; i < size; ++i)
            {
                const float a = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) size);
                fft[(size_t) i] = { left[i] * a, right[i] * a };
            }
            for (int i = 1, j = 0; i < size; ++i)
            {
                int bit = size >> 1;
                while (j & bit) { j ^= bit; bit >>= 1; }
                j ^= bit;
                if (i < j) std::swap (fft[(size_t) i], fft[(size_t) j]);
            }
            for (int len = 2; len <= size; len *= 2)
            {
                const auto omega = std::polar (1.0f, -juce::MathConstants<float>::twoPi / (float) len);
                for (int i = 0; i < size; i += len)
                {
                    std::complex<float> z (1.0f, 0.0f);
                    for (int k = i; k < i + len / 2; ++k)
                    {
                        auto& a = fft[(size_t) k];
                        auto& b = fft[(size_t) (k + len / 2)];
                        const auto v = b * z;
                        b = a - v;
                        a += v;
                        z *= omega;
                    }
                }
            }
            const double end = std::min (20000.0, rate * 0.49) * size / rate;
            int lo = 1;
            for (int b = 0; b < bins; ++b)
            {
                const int hi = std::min (size / 2, std::max (lo + 1, (int) std::round (std::pow (end, (b + 1.0) / bins))));
                float power = 0.0f;
                for (int k = lo; k < hi; ++k)
                    power = std::max (power, std::norm (fft[(size_t) k]) + std::norm (fft[(size_t) (size - k)]));
                const float v = juce::jlimit (0.0f, 1.0f, 1.0f + std::log10 (std::max (1.e-10f, 4.0f * power / (size * size))) / 6.4f);
                auto& bar = levels[(size_t) b];
                bar = std::max (v, bar - 2.8f * dt);
                caps[(size_t) b] = std::max (bar, caps[(size_t) b] - dt * 1.4f);
                lo = hi;
            }
        }
        else
        {
            // Lock to a rising zero crossing. Fall back to the transient when it only occupies the tail.
            int at = 0;
            for (int i = 1; i < size / 2; ++i)
                if (left[i - 1] <= 0 && left[i] > 0) { at = i; break; }
            int strongest = 0;
            for (int i = 0; i < n; ++i)
                if (std::max (std::abs (left[i]), std::abs (right[i])) >= peak) { strongest = i; break; }
            if (strongest < at || strongest >= at + size / 2) at = juce::jlimit (0, size / 2, strongest - size / 6);
            const float gain = 0.43f * h / std::max (0.25f, std::sqrt (peak));
            for (int c = 0; c < 2; ++c)
            {
                auto& path = traces[(size_t) c];
                path.clear();
                const float* channel = c ? right : left;
                for (int i = 0; i < 256; ++i)
                {
                    const int p = at + i * 4;
                    float v = channel[p];
                    for (int j = 1; j < 4; ++j)
                        if (std::abs (channel[p + j]) > std::abs (v)) v = channel[p + j];
                    const float y = juce::jlimit (3.0f, h - 3.0f, h * 0.5f - gain * v);
                    samples[(size_t) c][(size_t) i] = y;
                    if (! i) path.startNewSubPath (2.0f, y);
                    else path.lineTo (2.0f + (w - 4.0f) * i / 255.0f, y);
                }
            }
        }
    }
    bool draw (Ctx& ctx, double t) override
    {
        auto& g = ctx.graphics();
        const float a = juce::jlimit (0.0f, 1.0f, 1.0f - (float) (t - last - 70.0) / 250.0f);
        if (theme.display == D::lcd || theme.display == D::led)
        {
            drawMatrixMask (g, a);
            return a > 0;
        }
        if (theme.display != D::clean)
        {
            if (spectrum) drawMeter (g, a);
            else drawTrace (g, a);
            return a > 0;
        }
        const auto phosphor = theme.meter.brighter (0.35f);
        const auto tint = accent.isTransparent() ? phosphor : accent.brighter (0.3f);
        g.setColour (phosphor.withAlpha (0.13f));
        for (int i = 1; i < 8; ++i) g.fillRect (std::round (i * w / 8), 3.0f, 0.75f, h - 6.0f);
        if (spectrum)
        {
            const float step = (w - 8.0f) / bins;
            g.setGradientFill ({ tint, 4.0f, h, phosphor, w - 4.0f, 0.0f, false });
            for (int i = 0; i < bins; ++i)
            {
                const float x = 4 + step * i, bw = std::max (1.0f, step - 1.5f);
                const float height = 1.0f + (h - 8) * levels[(size_t) i] * a;
                g.fillRect (x, h - 4 - height, bw, height);
                g.fillRect (x, h - 5 - (h - 8) * caps[(size_t) i] * std::sqrt (a), bw, 1.0f);
            }
        }
        else
        {
            g.setColour (phosphor.withAlpha (0.5f - a * 0.35f));
            g.fillRect (3.0f, h * 0.5f, w - 6, 0.85f);
            if (a > 0)
                for (int c : {1, 0})
                {
                    const auto colour = c ? tint : phosphor;
                    g.setColour (colour.withAlpha (0.14f * a));
                    g.strokePath (traces[(size_t) c], juce::PathStrokeType (3.5f));
                    g.setColour (colour.withAlpha ((c ? 0.58f : 0.98f) * a));
                    g.strokePath (traces[(size_t) c], juce::PathStrokeType (1.1f, juce::PathStrokeType::curved));
                }
        }
        return a > 0;
    }
private:
    static constexpr int size = 2048, bins = 24;
    std::array<std::array<float, 256>, 2> samples {};
    using D = Theme::Display;
    // Match the sampling grid in Pond::paintDisplay. Supply coverage only, so the
    // existing skin controls the lens, day/night ink, bloom and backlight.
    void drawMatrixMask (juce::Graphics& g, float a) const
    {
        const bool led = theme.display == D::led;
        const int pitch = led ? 3 : 2;
        const int start = led ? 2 : 3;
        const int nx = ((int) w - (led ? 3 : 5)) / pitch;
        const int ny = ((int) h - (led ? 3 : 5)) / pitch;
        if (nx <= 0 || ny <= 0) return;
        if (spectrum)
        {
            const int bands = std::min (nx, bins);
            for (int i = 0; i < bands; ++i)
            {
                const int lo = i * bins / bands, hi = (i + 1) * bins / bands;
                const int left = i * nx / bands, right = (i + 1) * nx / bands;
                const int x = start + pitch * left;
                const int width = pitch * std::max (1, right - left - (nx >= 2 * bins ? 1 : 0));
                const int lit = juce::jlimit (0, ny, juce::roundToInt (ny * a * *std::max_element (levels.begin() + lo, levels.begin() + hi)));
                const int peak = juce::jlimit (0, ny, juce::roundToInt (ny * std::sqrt (a) * *std::max_element (caps.begin() + lo, caps.begin() + hi)));
                if (lit > 0)
                {
                    g.setColour (juce::Colours::white);
                    g.fillRect (x, start + (ny - lit) * pitch, width, lit * pitch);
                }
                if (peak > lit)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.65f));
                    g.fillRect (x, start + (ny - peak) * pitch, width, pitch);
                }
            }
            return;
        }
        g.setColour (juce::Colours::white.withAlpha (0.18f));
        g.fillRect (start, start + ny / 2 * pitch, nx * pitch, pitch);
        if (a <= 0) return;
        for (int c : { 1, 0 })
        {
            g.setColour (juce::Colours::white.withAlpha (a * (c ? 0.48f : 1.0f)));
            int prev = 0;
            for (int i = 0; i < nx; ++i)
            {
                const float y = samples[(size_t) c][(size_t) (255 * i / std::max (1, nx - 1))];
                const int row = juce::jlimit (0, ny - 1, (int) ((y - start) / pitch));
                if (! i) prev = row;
                g.fillRect (start + i * pitch, start + std::min (row, prev) * pitch, pitch, (1 + std::abs (row - prev)) * pitch);
                prev = row;
            }
        }
    }

    juce::Colour glassColour (int band, int row) const
    {
        switch (theme.display)
        {
            case D::lcd: return theme.ink;
            case D::led: return theme.led;
            case D::vfd: return juce::Colour (row > 8 ? 0xffe4ffdc : 0xff52efe5);
            case D::spc: return juce::Colour (row > 5 ? 0xffffa3d7 : row > 2 ? 0xffbc95ff : 0xff8075ff);
            case D::sfc:
            {
                constexpr uint32_t colours[] { 0xffff5564, 0xffffcf49, 0xff51df9c, 0xff559cff };
                return juce::Colour (colours[juce::jlimit (0, 3, band / 6)]);
            }
            case D::clean: return theme.meter;
        }
        return theme.meter;
    }

    void drawMeter (juce::Graphics& g, float a) const
    {
        const auto d = theme.display;
        const bool vfd = d == D::vfd;
        const float step = (w - 8.0f) / bins;
        const int rows = vfd ? 12 : 8;
        const float dy = (h - 8) / (float) rows;
        const auto bg = juce::Colour (vfd ? 0xff031a22 : 0xff150e2c);
        g.setColour (bg);
        g.fillRect (0.0f, 0.0f, w, h);
        for (int i = 0; i < bins; ++i)
        {
            const float x = std::round (4 + i * step);
            const float width = std::max (1.0f, std::round (4 + (i + 1) * step) - x - 2.0f);
            const int lit = juce::roundToInt (levels[(size_t) i] * a * rows);
            const int cap = juce::roundToInt (caps[(size_t) i] * std::sqrt (a) * rows);
            for (int r = 0; r < rows; ++r)
            {
                const float y = h - 4.0f - (r + 0.5f) * dy;
                const bool held = cap > lit && r == cap - 1;
                const bool on = r < lit || held;
                const auto c = glassColour (i, r);
                if (vfd && on)
                {
                    g.setColour (c.withAlpha (0.23f));
                    g.fillRect (x - 0.75f, y - 1.6f, width + 1.5f, 3.2f);
                }
                g.setColour (held ? juce::Colour (0xffecffff) : c.withAlpha (on ? 1.0f : 0.075f));
                const float height = vfd ? 1.45f : dy - 0.6f;
                g.fillRect (x, y - height * 0.5f, width, height);
            }
        }
    }

    void drawTrace (juce::Graphics& g, float a) const
    {
        const auto d = theme.display;
        const bool vfd = d == D::vfd;
        const auto ink = glassColour (0, 0);
        const auto second = d == D::spc ? juce::Colour (0xffff99d8) : d == D::sfc ? glassColour (12, 0)
                            : vfd ? juce::Colour (0xffcaffef) : ink;
        g.setColour (juce::Colour (vfd ? 0xff021920 : 0xff120d29));
        g.fillRect (0.0f, 0.0f, w, h);
        const float dx = vfd ? 1.0f : 2.0f;
        const int n = std::max (2, (int) ((w - 6) / dx));
        for (int x = 0; x < n; ++x)
        {
            g.setColour (ink.withAlpha (0.23f));
            g.fillRect (3 + x * dx, 0.5f * h, 1.0f, (x % 8 == 0 ? 2.5f : 1.0f));
        }
        if (a <= 0) return;
        for (int c : {1, 0})
        {
            auto colour = c ? second : (d == D::sfc ? glassColour (18, 0) : ink);
            if (vfd)
            {
                g.setColour (colour.withAlpha (0.20f * a));
                g.strokePath (traces[(size_t) c], juce::PathStrokeType (3.5f));
                g.setColour (colour.withAlpha ((c ? 0.68f : 1.0f) * a));
                g.strokePath (traces[(size_t) c], juce::PathStrokeType (1.15f));
                continue;
            }
            g.setColour (colour.withAlpha (a * (c ? 0.65f : 1.0f)));
            float prev = 0;
            for (int i = 0; i < n; ++i)
            {
                const float x = 3 + i * dx;
                const float y = dx * std::round (samples[(size_t) c][(size_t) (255 * i / (n - 1))] / dx);
                if (! i) prev = y;
                g.fillRect (x, std::min (y, prev) - 1.0f, 2.0f, std::abs (prev - y) + 2.0f);
                prev = y;
            }
        }
    }

    float w, h;
    Theme theme;
    bool spectrum;
    double last = -1000;
    juce::Colour accent;
    std::array<float, bins> levels {}, caps {};
    std::array<std::complex<float>, size> fft {};
    std::array<juce::Path, 2> traces;
};
} // namespace

std::unique_ptr<Look> makeScope (float w, float h, float, const Theme& t) { return std::make_unique<ScopeLook> (w, h, t, false); }

// --- the looks ----------------------------------------------------------------------------------------------------
std::unique_ptr<Look> make (Style s, float w, float h, float dpr, const Theme& theme)
{
    switch (s)
    {
        case Style::paper: return makePaper (w, h, dpr, theme);
        case Style::strings: return makeStrings (w, h, dpr, theme);
        case Style::koi: return makeKoi (w, h, dpr, theme);
        case Style::ink: return makeInk (w, h, dpr, theme);
        case Style::spectrum: return std::make_unique<ScopeLook> (w, h, theme, true);
        case Style::scope: return makeScope (w, h, dpr, theme);
    }
    return nullptr;
}

const char* styleName (Style s)
{
    switch (s)
    {
        case Style::paper: return "paper";
        case Style::strings: return "strings";
        case Style::koi: return "koi";
        case Style::ink: return "ink";
        case Style::scope: return "scope";
        case Style::spectrum: return "spectrum";
    }
    return "";
}
} // namespace pond
