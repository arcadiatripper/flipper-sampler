// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Format.h"
#include "StallWatch.h"
#include "PadGrid.h"
#include "I18n.h"
#include "Widgets.h"
#include <array>

using theme::Weight;

namespace
{
constexpr float rowGap = 6.0f;  // (0.6.1: two rows of 90 px pads in 186)
constexpr float flashMs = 170.0f;  // a lazy chop tap (the mock's pad press)

using numfmt::noteName;  // (0.7.2, #52: Format.h; 60 = C3)

// one line of text, its CSS line box centred in `box` (JUCE centres the font's height in the box, as a browser
// centres the content area in a line box)
void line (juce::Graphics& g, const juce::String& s, juce::Rectangle<float> box, const juce::Font& f, juce::Colour c,
           juce::Justification j = juce::Justification::centredLeft, bool ellipsis = false)
{
    g.setFont (f);
    g.setColour (c);
    g.drawText (s, box, j, ellipsis);
}

uint64_t mixIn (uint64_t h, uint64_t v) { return (h ^ v) * 0x100000001b3ull; }

uint64_t mixIn (uint64_t h, const theme::PadLook& l)
{
    return mixIn (h, (uint64_t) ((l.sounding ? 1 : 0) | (l.selected ? 2 : 0) | (l.empty ? 4 : 0) | (l.deep ? 8 : 0) | (l.lit ? 16 : 0)
                                 | (l.white ? 32 : 0) | (l.hover ? 64 : 0)));
}

// a line with a 1 px drop shadow under it (purple's print: text-shadow 1px 1px 0 rgba(0,0,0,.4))
void shadowed (juce::Graphics& g, const juce::String& s, juce::Rectangle<float> box, const juce::Font& f, juce::Colour c,
               juce::Justification j = juce::Justification::centredLeft, bool ellipsis = false)
{
    if (theme::skin == theme::Skin::purple && c.getPerceivedBrightness() > 0.6f)
        line (g, s, box.translated (1.0f, 1.0f), f, juce::Colours::black.withAlpha (0.4f * c.getFloatAlpha()), j, ellipsis);
    line (g, s, box, f, c, j, ellipsis);
}
} // namespace

PadGrid::PadGrid (FlipperProcessor& p) : proc (p)
{
    setPaintingIsUnclipped (true);  // shadows and pressed faces reach 3 px past the right and bottom edges
}

void PadGrid::setPage (int p)
{
    p = juce::jlimit (0, pageCount() - 1, p);
    if (p != page)
    {
        page = p;
        repaint();
    }
}

void PadGrid::setOneRow (bool one)
{
    if (one != oneRow)
    {
        oneRow = one;
        repaintWithShadows();
    }
}

void PadGrid::showSlice (int slice)
{
    if (slice >= 0)
        setPage (slice / perPage());
}

juce::Colour PadGrid::colour (int slice) const
{
    if (colourOf)
        return colourOf (slice);
    return theme::sliceColour (slice, 0.5f, proc.getPadColours() == 1 ? theme::PadColours::sixteen : theme::PadColours::sound);
}

// two rows filling the bounds (38 px pads and a 7 px gap at 83 px); 8 columns with 8 px gaps or 16 with 6 px.
// Edges are rounded to whole pixels so the 2 px borders stay crisp.
juce::Rectangle<float> PadGrid::padBounds (int index) const
{
    const int cols = columns(), nRows = oneRow ? 1 : rows();
    const float gap = cols > 8 ? 6.0f : 8.0f;
    const auto b = gridArea();
    const float w = (b.getWidth() - (float) (cols - 1) * gap) / (float) cols;
    const int col = index % cols;
    const bool bottom = index < cols;  // pad 1 bottom left
    if (oneRow)
    {
        if (! bottom)
            return {};
        const float x0 = std::round ((float) col * (w + gap)), x1 = std::round ((float) col * (w + gap) + w);
        return { b.getX() + x0, b.getY(), x1 - x0, b.getHeight() };
    }
    // rows from the bottom (pad 1 bottom left; 32 on a page: 17 .. 32 the top two rows)
    const int row = index / cols;
    if (row >= nRows)
        return {};
    const float h = (b.getHeight() - rowGap * (float) (nRows - 1)) / (float) nRows;
    const float x0 = std::round ((float) col * (w + gap)), x1 = std::round ((float) col * (w + gap) + w);
    const int fromTop = nRows - 1 - row;
    const float y0 = std::round ((float) fromTop * (h + rowGap)), y1 = fromTop == nRows - 1 ? b.getHeight() : std::round ((float) fromTop * (h + rowGap) + h);
    return { b.getX() + x0, b.getY() + y0, x1 - x0, y1 - y0 };
}

int PadGrid::indexAt (juce::Point<float> pos) const
{
    if (showsKeys())
    {
        // the black keys lie on the white ones: they come first
        if (! keysArea().contains (pos))
            return -1;
        for (bool black : { true, false })
            for (int i = 0; i < pianoKeys; ++i)
                if (isBlackKey (i) == black && keyBounds (i).contains (pos))
                    return i;
        return -1;
    }
    for (int i = 0; i < perPage(); ++i)
        if (padBounds (i).contains (pos))
            return i;
    return -1;
}

// --- melody mode: the piano ----------------------------------------------------------------------------------

namespace
{
constexpr int whiteCount = flipper::keys::whiteIndex (127) + 1;  // 75: C-2 .. G8
constexpr int fewestWhites = 14;                                   // zoomed in all the way: two octaves
constexpr float frameRadius = 10.0f, blackWidth = 0.62f, blackHeight = 0.58f;
} // namespace

float PadGrid::maxZoom() { return (float) whiteCount / (float) fewestWhites; }

void PadGrid::setView (float z, float firstWhite)
{
    z = juce::jlimit (1.0f, maxZoom(), z);
    const float shown = (float) whiteCount / z;
    firstWhite = juce::jlimit (0.0f, (float) whiteCount - shown, firstWhite);
    if (! juce::exactlyEqual (z, zoom) || ! juce::exactlyEqual (firstWhite, first))
    {
        zoom = z;
        first = firstWhite;
        repaint();
    }
}

void PadGrid::zoomAround (float x, float factor)
{
    const auto in = keysArea();
    const float shown = (float) whiteCount / zoom, w = in.getWidth() / shown;
    const float at = first + (x - in.getX()) / w;  // the white key position under x stays under x
    const float z = juce::jlimit (1.0f, maxZoom(), zoom * factor);
    const float w2 = in.getWidth() / ((float) whiteCount / z);
    setView (z, at - (x - in.getX()) / w2);
}

void PadGrid::showKey (int note)
{
    // A black key straddles two whites. Its left neighbour can be fully visible
    // while the key itself is cut in half, or vice versa after a fractional scroll.
    note = juce::jlimit (0, 127, note);
    const auto key = keyBounds (note);
    const auto area = keysArea();
    if (key.getX() >= area.getX() - 0.01f && key.getRight() <= area.getRight() + 0.01f)
        return;
    const float centre = (float) flipper::keys::whiteIndex (note) + (isBlackKey (note) ? 1.0f : 0.5f);
    const float shown = (float) whiteCount / zoom;
    setView (zoom, centre - shown * 0.5f);
}

juce::Rectangle<float> PadGrid::keysArea() const { return gridArea().reduced (2.0f); }

// every MIDI note, C-2 .. G8, across the frame (all of them at zoom 1, two octaves at the most); a black key over
// the line between two white keys, 62 % of a white key wide and 58 % of the height
juce::Rectangle<float> PadGrid::keyBounds (int note) const
{
    const auto in = keysArea();
    const float w = in.getWidth() / ((float) whiteCount / zoom);
    const int k = flipper::keys::whiteIndex (note);  // a black key: the white key on its left
    if (! isBlackKey (note))
        return { in.getX() + ((float) k - first) * w, in.getY(), w, in.getHeight() };
    const float centre = in.getX() + ((float) k + 1.0f - first) * w, bw = std::max (3.0f, w * blackWidth);
    return { centre - bw * 0.5f, in.getY(), bw, in.getHeight() * blackHeight };
}

int PadGrid::keyNote (int index) const
{
    if (index < 0 || index >= pianoKeys)
        return -1;
    int slice = 0;
    double transpose = 0.0;
    return proc.mapNote (index, slice, transpose) ? index : -1;
}

// The keyboard (0.2.6, 레네: narrow like a big sampler's, the whole of it, the slice's root marked): one sticker frame with
// the keys inside it. White keys in card, black keys in ink; the root in the slice's colour with its name under
// it, the keys a whole octave from it tinted with the colour, keys that play nothing greyed, sounding keys in the
// play colour. Each C is named at its foot.
void PadGrid::paintKeyboard (juce::Graphics& g, const std::array<Face, pianoKeys>& faces)
{
    const auto frame = gridArea();
    theme::sticker (g, frame, theme::card, frameRadius, 2.0f, 3.0f);
    const auto in = keysArea();
    juce::Graphics::ScopedSaveState keep (g);
    {
        juce::Path clip;
        clip.addPath (theme::faceShape (in, frameRadius - 2.0f));
        g.reduceClipRegion (clip);
    }
    const float w = in.getWidth() / ((float) whiteCount / zoom);
    const auto slice = colour (proc.keysSlice());
    const auto blackInk = theme::night ? theme::butterNight.shadow : theme::butter.ink;
    auto visible = [&] (juce::Rectangle<float> r) { return r.getRight() > in.getX() && r.getX() < in.getRight(); };
    for (int note = 0; note < pianoKeys; ++note)
    {
        if (isBlackKey (note))
            continue;
        const auto r = keyBounds (note);
        if (! visible (r))
            continue;
        const auto& f = faces[(size_t) note];
        juce::Colour fill = theme::card;
        if (f.look.sounding)
            fill = theme::play;
        else if (f.dot)
            fill = slice;
        else if (f.look.empty)
            fill = theme::mix (theme::well, theme::card, 0.7f);
        else if (f.look.selected)
            fill = theme::padFill (slice);
        g.setColour (fill);
        g.fillRect (r);
        g.setColour (theme::ink.withAlpha (0.3f));
        g.fillRect (r.getX(), r.getY(), 1.0f, r.getHeight());
    }
    for (int note = 0; note < pianoKeys; ++note)
    {
        if (! isBlackKey (note))
            continue;
        const auto r = keyBounds (note);
        if (! visible (r))
            continue;
        const auto& f = faces[(size_t) note];
        juce::Colour fill = blackInk;
        if (f.look.sounding)
            fill = theme::play;
        else if (f.dot)
            fill = slice;
        else if (f.look.empty)
            fill = theme::mix (blackInk, theme::card, 0.35f);
        else if (f.look.selected)
            fill = theme::mix (slice, blackInk, 0.45f);
        const float rad = std::min (3.0f, r.getWidth() * 0.3f);
        g.setColour (fill);
        theme::fillFace (g, r.withTrimmedTop (-rad), rad);
        if (f.dot || f.look.sounding)
        {
            g.setColour (blackInk);
            theme::strokeFace (g, r.withTrimmedTop (-rad).reduced (0.75f), rad, 1.5f);
        }
    }
    // the names: the root's (bold, ink) and each C's (soft), at the foot of the keys, centred on the key
    const int root = proc.getKeysRoot();
    const auto rootFont = theme::font (theme::text::micro, Weight::bold), cFont = theme::font (theme::text::micro, Weight::medium);  // (0.7.2, #47: the C's were 8.5)
    const float labelH = 12.0f, labelY = in.getBottom() - labelH - 3.0f;
    const auto rootKey = keyBounds (root);
    const auto rootText = noteName (root);
    const float rootW = theme::textWidth (rootFont, rootText) + 6.0f;
    // At C-2 and G8 the tag is wider than the key. Keep the name inside the
    // keyboard, but don't pin a tag to the edge when its key is scrolled away.
    const auto rootBox = visible (rootKey)
        ? juce::Rectangle<float> (rootKey.getCentreX() - rootW * 0.5f, labelY, rootW, labelH).constrainedWithin (in.reduced (2.0f, 0.0f))
        : juce::Rectangle<float>();
    for (int note = 0; note < pianoKeys; note += 12)
    {
        const auto r = keyBounds (note);
        const auto t = noteName (note);
        const float tw = theme::textWidth (cFont, t) + 2.0f;
        const juce::Rectangle<float> box (r.getCentreX() - tw * 0.5f, labelY, tw, labelH);
        if (note == root || ! visible (box) || box.intersects (rootBox))
            continue;
        line (g, t, box, cFont, theme::soft, juce::Justification::centred);
    }
    if (! rootBox.isEmpty())
    {
        // a small tag, so the name reads on any key under it
        g.setColour (theme::card);
        theme::fillFace (g, rootBox, 4.0f);
        g.setColour (theme::ink);
        theme::strokeFace (g, rootBox.reduced (0.5f), 4.0f, 1.0f);
        line (g, rootText, rootBox, rootFont, theme::ink, juce::Justification::centred);
    }
}

juce::String PadGrid::settingsSummary (const flipperplug::SliceSettings& s)
{
    juce::StringArray parts;
    if (s.tune != 0)
        parts.add (widgets::Knob::pitchText (s.tune));
    if (std::abs (s.level) >= 0.05f)
    {
        const bool whole = std::abs (s.level - std::round (s.level)) < 0.05f;
        parts.add ((s.level > 0.0f ? "+" : "") + juce::String (s.level, whole ? 0 : 1) + " dB");
    }
    if (s.reverse)
        parts.add (i18n::tr ("rev"));
    if (s.scratch >= 0 && s.scratch < flipper::scratch::numShapes)  // first: a narrow pad cuts the end
        parts.insert (0, i18n::tr (flipper::scratch::name ((flipper::scratch::Shape) s.scratch), "pattern"));
    // (0.7.2, #44) the parts two spaces apart: a narrow pad drops whole ones from the end (in this order of weight:
    // the pattern, the pitch, the volume, reverse), never "…"
    return parts.joinIntoString ("  ");
}

namespace
{
// (0.7.2, #44) a settings tag that fits: its last parts dropped whole (the "…" cut "-24 st +50 ct" to "-24 st +50…")
juce::String fitTag (const juce::String& tag, const juce::Font& f, float width)
{
    juce::StringArray whole;  // (the parts: "-24 st +50 ct" has spaces of its own)
    for (const auto& p : juce::StringArray::fromTokens (tag.replace ("  ", "\x01"), "\x01", ""))
        if (p.isNotEmpty())
            whole.add (p);
    while (whole.size() > 0 && theme::textWidth (f, whole.joinIntoString ("  ")) > width)
        whole.remove (whole.size() - 1);
    return whole.joinIntoString ("  ");
}
} // namespace

// Sample peaks are already built by the loader. Cache the display by source and trimmed region.
void PadGrid::drawOverview (juce::Graphics& g, juce::Rectangle<float> face, const Face& f, int index,
                            const flipperplug::SampleData& sample)
{
    const auto inner = theme::padInner (face, f.text);
    if (inner.getHeight() < 60 || index < 0 || index >= (int) overviews.size()) return;
    const int slice = sliceOf (index);
    const auto a = proc.sliceStartFrame (slice);
    const auto b = std::min<int64_t> (proc.sliceStopFrame (slice), sample.audio.frames());
    if (a < 0 || b <= a) return;
    auto& m = overviews[(size_t) index];
    constexpr int columns = 44;
    if (m.id != sample.id || m.start != a || m.end != b)
    {
        m.id = sample.id;
        m.start = a;
        m.end = b;
        float peak = 0.02f;
        for (int k = 0; k < columns; ++k)
        {
            const auto l = a + (b - a) * k / columns, r = a + (b - a) * (k + 1) / columns;
            const auto [lo, hi] = sample.peaks.range (l, std::max (l + 1, r), sample.audio);
            m.bars[(size_t) k] = std::max (std::abs (lo), std::abs (hi));
            peak = std::max (peak, m.bars[(size_t) k]);
        }
        for (auto& v : m.bars) v = std::pow (v / peak, 0.76f);
    }
    const auto box = inner.reduced (10.0f, 0.0f).withTrimmedTop (32.0f).withTrimmedBottom (23.0f);
    const float step = box.getWidth() / columns;
    const auto ink = theme::padText (f.text, false);
    const auto tint = f.colour.interpolatedWith (ink, theme::isDark() ? 0.18f : 0.50f);
    g.setColour (tint.withAlpha (f.look.sounding || f.look.selected ? 0.93f : 0.58f));
    for (int i = 0; i < columns; ++i)
    {
        const float height = std::max (1.0f, m.bars[(size_t) (f.reversed ? columns - i - 1 : i)] * box.getHeight());
        g.fillRect (box.getX() + i * step, box.getCentreY() - 0.5f * height, step * 0.75f, height);
    }
}

void PadGrid::paint (juce::Graphics& g)
{
    const flipperplug::StallWatch::Scope stall (proc.stallWatch, "drawing the pads");
    const bool keys = showsKeys();
    const auto source = proc.sample();
    const int cols = columns(), slices = source != nullptr ? proc.sliceCount() : 0;
    // what reaches past the right and bottom edges: the bottom row and the right column (the white keys)
    uint64_t edge = mixIn (mixIn (0xcbf29ce484222325ull, (uint64_t) getWidth() << 32 | (uint64_t) getHeight()), (uint64_t) cols);
    edge = mixIn (mixIn (mixIn (edge, theme::shadow.getARGB()), theme::play.getARGB()), theme::ink.getARGB());
    edge = mixIn (edge, keys ? 1u : 0u);
    uint64_t faces = shownSeed();
    if (keys)
    {
        std::array<Face, pianoKeys> all;
        for (int i = 0; i < pianoKeys; ++i)
        {
            all[(size_t) i] = keyFace (i);
            faces = digest (faces, all[(size_t) i]);  // in the order sync takes them
        }
        paintKeyboard (g, all);
        edge = mixIn (edge, 7u);  // the frame's shadow is all that reaches outside
    }
    for (int i = 0; ! keys && i < perPage(); ++i)
    {
        if (oneRow && i >= cols)
            break;  // the top row is the fx pads'
        const auto f = padFace (i, slices);
        // (0.7.5) a pad drawn whole: its face is on the screen. One drawn in part keeps what it had: the window paints each
        // area on its own (macOS), and the pads' areas overlap, so a pad is often drawn in two pieces. Its face set to
        // "unknown" then made every later change repaint all 16 pads (40 areas a note)
        if (i < (int) faceSeen.size() && g.getClipBounds().contains (padArea (i).getIntersection (getLocalBounds())))
            faceSeen[(size_t) i] = digest (shownSeed(), f) | 1u;
        faces = digest (faces, f);
        const auto& look = f.look;
        if (i < cols || i % cols == cols - 1)
            edge = mixIn (edge, (uint64_t) (look.empty ? 1 : 2 + (look.sounding ? 2 : 0) + (look.selected ? 1 : 0)));
        // (0.7.5, 레네: "heavy in Logic") a pad wholly outside the repaint is not drawn (the area its sticker, shadow and
        // pressed face can reach: 8 px round it); its mark and tag stay as last painted. A pad's flash repainted some 40
        // small areas of the window, and each one drew all 16 stickers and labels
        if (! drawAllForTests && ! g.getClipBounds().intersects (padArea (i)))
            continue;
        const auto face = theme::padSticker (g, padBounds (i), f.colour, f.look);
        if (! oneRow && perPage() == 16 && source && sliceOf (i) < slices && f.lazyAction < 0 && ! proc.isLazyChopping())
            drawOverview (g, face, f, i, *source);
        if (i < (int) marksDrawn.size())
            marksDrawn[(size_t) i] = f.reversed && f.label ? reverseMarkIn (theme::padInner (face, f.text)) : juce::Rectangle<float>();
        juce::String cut;
        if (f.lazyAction >= 0)
        {
            const auto inner = theme::padInner (face, f.look).reduced (4.0f, 0.0f);
            const auto ink = f.text.sounding || f.text.hover ? theme::pick
                             : f.text.empty ? theme::soft.withMultipliedAlpha (0.55f) : theme::soft;
            const float x = inner.getX(), y = inner.getCentreY();
            if (f.lazyAction == 3)
            {
                g.setColour (ink.withAlpha (cueBright ? 0.95f : 0.30f));
                theme::strokeFace (g, face.reduced (1.0f), 5.0f, 1.5f);
            }
            if (f.lazyAction == 2)
                theme::pixelIcon (g, theme::Icon::undo, { x, y - 7.0f, 14.0f, 14.0f }, ink);
            else
                widgets::drawGlyph (g, f.lazyAction == 0 || f.lazyAction == 3 ? widgets::Key::Glyph::scissors : widgets::Key::Glyph::cueBack, x, y, ink);
            const auto text = inner.withTrimmedLeft (18.0f);
            const auto label = text.withSizeKeepingCentre (text.getWidth(), 22.0f);
            g.setColour (ink);
            g.setFont (theme::font (theme::Role::value, 10.5f, theme::Weight::semibold));
            g.drawFittedText (f.big, label.withHeight (12.0f).toNearestInt(), juce::Justification::centredLeft, 1);
            shadowed (g, f.small, label.withTrimmedTop (12.0f), theme::font (theme::text::micro, theme::Weight::medium),
                      ink, juce::Justification::centredLeft);
        }
        else if (f.label)
            cut = paintLabel (g, face, f.text, f.big, f.small, f.summary, f.dot, f.reversed);
        if (i < (int) tagsCut.size())
            tagsCut[(size_t) i] = cut;
    }
    if (sweepOn)
        paintSweep (g);
    shownSeen = faces;  // what is on the screen now
    seedSeen = keys ? 0u : shownSeed();
    if (edge != edgeSeen)
    {
        // Only repaint the 4 px exterior shadow strips outside PadGrid (the changed pad itself was already painted inside)
        edgeSeen = edge;
        if (auto* parent = getParentComponent(); parent != nullptr && isVisible())
        {
            const auto b = getBounds();
            parent->repaint (b.getRight(), b.getY(), 4, b.getHeight() + 4);
            parent->repaint (b.getX(), b.getBottom(), b.getWidth() + 4, 4);
        }
    }
}

// the bounds and the strip right and below them where the shadows fall, where they are now and where they were
void PadGrid::repaintWithShadows()
{
    auto* parent = getParentComponent();
    const auto now = parent != nullptr && isVisible() ? getBounds().withSize (getWidth() + 4, getHeight() + 4) : juce::Rectangle<int>();
    if (parent != nullptr && ! painted.isEmpty() && painted != now)
        parent->repaint (painted);
    if (parent != nullptr && ! now.isEmpty())
        parent->repaint (now);
    painted = now;
}

void PadGrid::moved() { repaintWithShadows(); }
void PadGrid::resized() { repaintWithShadows(); }
void PadGrid::visibilityChanged()
{
    if (! isVisible())
        releasePress();
    repaintWithShadows();
}

void PadGrid::parentHierarchyChanged()
{
    painted = {};  // that area belonged to the old parent
    repaintWithShadows();
}

// the label inside a pad's face (moved with it when it sounds): the mock's flex boxes, inside the border
juce::String PadGrid::paintLabel (juce::Graphics& g, juce::Rectangle<float> face, const theme::PadLook& look, const juce::String& big,
                          const juce::String& small, const juce::String& summary, bool dot, bool reversed)
{
    // inside the border (the skins: black's strip on top, grey's along the bottom), in the skin's print and faces
    const auto inner = theme::padInner (face, look);
    const auto ink = theme::padText (look, false);
    const auto soft = theme::padText (look, true);
    // (0.7.1, 레네) a slice that plays backwards: the slice row's ⟵ at the top right, in the label's colour; the
    // settings' dot (when more than that changed) moves to its left
    const auto mark = reverseMarkIn (inner);
    if (reversed)
        widgets::drawGlyph (g, widgets::Key::Glyph::reverse, mark.getX(), mark.getCentreY(), ink);
    const float dotShift = reversed ? mark.getWidth() + 3.0f : 0.0f;
    using theme::Role;
    if (isWide() && inner.getHeight() >= 56.0f)
    {
        // (0.6.1) a big pad (8 x 2 at 90 px): the number (bold 18) and the note (11) at the top left, what the slice
        // changes along the bottom (the draft's pads)
        auto box = inner.reduced (10.0f, 7.0f);
        const auto bigFont = theme::font (Role::pad, 18.0f, Weight::bold), smallFont = theme::font (Role::value, 11.0f, Weight::medium);
        const auto top = box.removeFromTop (24.0f);
        const float bw = theme::textWidth (bigFont, big);
        shadowed (g, big, top, bigFont, ink);
        shadowed (g, small, top.withLeft (top.getX() + bw + 6.0f), smallFont, soft);
        if (summary.isNotEmpty())
        {
            const auto f = theme::font (Role::value, 10.5f, Weight::semibold);
            const auto room = box.removeFromBottom (16.0f);
            const auto shown = fitTag (summary, f, room.getWidth());
            shadowed (g, shown, room, f, ink, juce::Justification::centredLeft);
            return shown != summary ? summary.replace ("  ", " ") : juce::String();
        }
        return {};
    }
    if (isWide())
    {
        // one line, centred: number (bold 15) and note (10.5), 5 apart, padding 0 9; the summary at the right
        auto row = inner.reduced (9.0f, 0.0f);
        const auto bigFont = theme::font (Role::pad, 15.0f, Weight::bold), smallFont = theme::font (Role::value, 10.5f, Weight::medium);
        const float bw = theme::textWidth (bigFont, big);
        shadowed (g, big, row, bigFont, ink);
        const float noteX = row.getX() + bw + 5.0f;
        const float noteW = theme::textWidth (smallFont, small);
        shadowed (g, small, row.withLeft (noteX), smallFont, soft);
        if (summary.isNotEmpty())
        {
            const auto f = theme::font (Role::value, 10.0f, Weight::semibold);
            const auto room = row.withLeft (noteX + noteW + 6.0f).withTrimmedRight (reversed ? mark.getWidth() + 4.0f : 0.0f);
            const auto shown = fitTag (summary, f, room.getWidth());
            shadowed (g, shown, room, f, ink, juce::Justification::centredRight);
            return shown != summary ? summary.replace ("  ", " ") : juce::String();
        }
        return {};
    }
    // stacked: number (13.5 bold) over note (9.5), gap 2, padding 4 0 0 7, centred in what is left
    auto box = inner.withTrimmedTop (4.0f).withTrimmedLeft (7.0f).withTrimmedRight (2.0f);
    const auto bigFont = theme::font (Role::pad, 13.5f, Weight::bold), smallFont = theme::font (Role::value, 9.5f, Weight::medium);
    const float bigH = theme::sizeFor (Role::pad, 13.5f), smallH = theme::sizeFor (Role::value, 9.5f);
    const float total = bigH + 2.0f + smallH;
    const float y = box.getY() + (box.getHeight() - total) * 0.5f;
    shadowed (g, big, { box.getX(), y, box.getWidth(), bigH }, bigFont, ink);
    shadowed (g, small, { box.getX(), y + bigH + 2.0f, box.getWidth(), smallH }, smallFont, soft);
    if (dot)
    {
        // right 6, top 11, 6 px (from inside the border); black 5 px at 13, purple a white square
        g.setColour (ink);
        switch (theme::skin)
        {
            case theme::Skin::black:
            case theme::Skin::cyan: g.fillEllipse (inner.getRight() - dotShift - 11.0f, inner.getY() + 13.0f - 3.0f, 5.0f, 5.0f); break;
            case theme::Skin::purple: g.fillRect (inner.getRight() - dotShift - 12.0f, inner.getY() + 11.0f, 6.0f, 6.0f); break;
            case theme::Skin::grey:
            case theme::Skin::clean: g.fillEllipse (inner.getRight() - dotShift - 12.0f, inner.getY() + 11.0f, 6.0f, 6.0f); break;
        }
    }
    return {};
}

// (0.7.1) the reverse mark's box inside a pad's label area: where the settings' dot is (right 6, its middle 14 down)
juce::Rectangle<float> PadGrid::reverseMarkIn (juce::Rectangle<float> inner)
{
    return { inner.getRight() - 6.0f - 11.0f, inner.getY() + 14.0f - 5.5f, 11.0f, 11.0f };
}

juce::Rectangle<float> PadGrid::reverseMark (int pad) const
{
    // (as last drawn: a pressed pad's face moves)
    if (showsKeys() || pad < 0 || pad >= (int) marksDrawn.size())
        return {};
    return marksDrawn[(size_t) pad];
}

juce::String PadGrid::getTooltip() { return tipAt (getMouseXYRelative().toFloat()); }

juce::String PadGrid::tipAt (juce::Point<float> at) const
{
    // over a reverse mark: what it means (an icon's tip: soon, 400 ms)
    for (int i = 0; i < perPage(); ++i)
        if (const auto m = reverseMark (i); ! m.isEmpty() && m.expanded (3.0f).contains (at))
            return i18n::tr ("reversed", "pad");
    // (0.7.2, #44) over a pad whose settings tag lost parts for room: the tag whole
    if (! showsKeys())
        for (int i = 0; i < perPage() && i < (int) tagsCut.size(); ++i)
            if (tagsCut[(size_t) i].isNotEmpty() && padArea (i).toFloat().contains (at))
                return tagsCut[(size_t) i];
    return {};
}

juce::String PadGrid::tagShownForTests (int pad) const { return pad >= 0 && pad < (int) tagsCut.size() ? tagsCut[(size_t) pad] : juce::String(); }

PadGrid::Face PadGrid::padFace (int index, int slices) const
{
    const int slice = sliceOf (index);
    const bool exists = slice < slices;
    Face f;
    f.look.sounding = index == flashing || (exists && (slice == held || proc.sliceStatus (slice).playing));
    f.look.selected = exists && (proc.isSelected (slice) || slice == proc.getSelectedSlice());
    f.look.lit = proc.isLazyChopping() && slice == proc.lazyNextSlice() && ! f.look.sounding;
    f.look.empty = ! exists && ! f.look.sounding && ! f.look.lit;  // a lazy chop tap past the last slice still presses in
    f.look.deep = proc.getPadColours() == 1 && slice % 32 >= 16;
    f.look.hover = index == hoverPad && exists && ! f.look.sounding && ! f.look.lit;
    f.look.white = theme::skin == theme::Skin::purple && f.look.sounding && index < (int) whiteUntil.size()
                   && whiteUntil[(size_t) index] > juce::Time::getMillisecondCounterHiRes();
    f.colour = colour (slice);
    auto settings = exists ? proc.sliceSettings (slice) : flipperplug::SliceSettings();
    const bool scratching = proc.isScratchMode();
    if (! scratching)
        settings.scratch = -1;  // (a pad's own pattern says something in scratch mode only)
    f.text = f.look;
    f.text.empty = ! exists && ! f.look.lit;  // dimmed text on a pad with nothing on it
    f.big = juce::String (slice + 1);
    // (0.5.2) the FX screen's row of slices under the fx pads: no note names (C3, C#3 read as the fx pads' notes)
    // (0.6.2) a pad past G8 (white keys only: from pad 41) has no MIDI note: "–", the mouse plays it
    const int padNote = proc.isLazyChopping() ? proc.lazyNoteOfPad (slice) : proc.noteOfPad (slice);
    f.small = oneRow ? juce::String() : (padNote > 127 ? juce::String::fromUTF8 ("\xe2\x80\x93") : noteName (padNote));
    if (! oneRow && proc.isLazyChopping() && proc.getLazyMode() == FlipperProcessor::LazyMode::classic && slice == proc.lazyNextSlice())
    {
        // Mark the destination as a command, never a completed slice.
        f.lazyAction = 3;
        f.look = {};
        f.look.empty = true;
        f.look.hover = index == hoverPad;
        f.text = f.look;
        f.text.empty = false;
        f.text.sounding = cueBright;
        f.big = i18n::tr (slice == 0 ? "start" : "next cut");
        return f;
    }
    if (proc.isLazyChopping() && proc.getLazyMode() == FlipperProcessor::LazyMode::oneKey && slice < 3)
    {
        const bool enabled = proc.lazyPadEnabled (slice);
        f.lazyAction = slice;
        f.look = {};
        f.look.empty = true;
        f.look.hover = enabled && index == hoverPad;
        f.colour = theme::well;
        f.text = f.look;
        f.text.empty = ! enabled;
        f.text.sounding = enabled && index == flashing;
        const char* actions[] { "start / cut", "replay", "undo cut" };
        f.big = i18n::tr (actions[slice]);
        return f;
    }
    f.dot = ! isWide() && settings != flipperplug::SliceSettings();
    f.reversed = exists && settings.reverse;
    if (f.reversed)
    {
        // (0.7.1) the mark says it; the dot only when more than that changed
        auto rest = settings;
        rest.reverse = false;
        f.dot = f.dot && rest != flipperplug::SliceSettings();
    }
    // scratch mode (0.5.1): every pad says the pattern it scratches (its own or the record row's), so the mode shows
    if (scratching && exists && settings.scratch < 0)
        settings.scratch = proc.recordPattern();
    f.summary = isWide() ? settingsSummary (settings) : juce::String();
    if (scratching && exists && ! isWide())  // a narrow pad (32 on a page, the default): the pattern in the note's place
        f.small = i18n::tr (flipper::scratch::name ((flipper::scratch::Shape) settings.scratch), "pattern");
    return f;
}

PadGrid::Face PadGrid::keyFace (int index) const
{
    const int note = keyNote (index);
    int slice = 0;
    double transpose = 0.0;
    const bool ok = note >= 0 && proc.mapNote (note, slice, transpose);
    const int semis = (int) std::lround (transpose);
    Face f;
    f.look.empty = ! ok;
    f.look.sounding = ok && (note == heldNote || proc.isNoteSounding (note));
    f.look.selected = ok && semis % 12 == 0;  // whole octaves from the slice's own pitch
    f.dot = index == proc.getKeysRoot();       // the root: it plays the slice as it is
    f.text = f.look;
    f.colour = colour (proc.keysSlice());
    f.label = false;
    // a keyswitch (0.5.1): its own colour, and it plays nothing (it sets play mode)
    if (note >= 0 && proc.keyswitchOf (note) >= 0)
    {
        f.look.empty = f.text.empty = false;
        f.look.selected = f.text.selected = false;
        f.dot = false;
        f.colour = keyswitchColour();
    }
    return f;
}

juce::String PadGrid::padSummaryForTests (int index) const
{
    const auto f = padFace (index, proc.sample() != nullptr ? proc.sliceCount() : 0);
    return f.summary + "|" + f.small;
}

// the keyswitches' keys (0.5.1): apart from the slices' and the fx pads'. (0.7.2, #37) a deep neutral of the skin's ink,
// not a colour: the slices use the whole hue wheel, and the violet was purple's engine chip and a second accent there
juce::Colour PadGrid::keyswitchColour() { return theme::mix (theme::ink, theme::paper, 0.55f); }

uint64_t PadGrid::shownSeed() const
{
    const uint64_t h = mixIn (mixIn (0xcbf29ce484222325ull, (uint64_t) perPage() | (oneRow ? 1ull << 32 : 0ull)), (uint64_t) page);
    if (! showsKeys())
        return ! oneRow && perPage() == 16 ? mixIn (h, proc.chopRevision()) : h;
    // the view: how far in, where it starts
    return mixIn (mixIn (h, 0x6b657973ull), (uint64_t) std::lround (zoom * 4096.0f) << 32 | (uint64_t) std::lround (first * 4096.0f));
}

uint64_t PadGrid::digest (uint64_t h, const Face& f)
{
    h = mixIn (mixIn (h, f.look), f.text);
    h = mixIn (h, (uint64_t) ((f.label ? 1 : 0) | (f.dot ? 2 : 0) | (f.reversed ? 4 : 0)));
    h = mixIn (h, (uint64_t) (f.lazyAction + 1));
    h = mixIn (h, (uint64_t) f.colour.getARGB());
    for (auto* t : { &f.big, &f.small, &f.summary })
        h = mixIn (h, (uint64_t) t->hashCode64());
    return h;
}

void PadGrid::sync()
{
    const bool keys = showsKeys();
    const int next = proc.isLazyChopping() ? proc.lazyNextSlice() : -1;
    cueBright = next < 0 || ! proc.getAnimation() || (juce::Time::getMillisecondCounter() / 400u) % 2u == 0;
    const int lazyPage = next >= 0 ? std::min (pageCount() - 1, next / perPage()) : -1;
    if (lazyPage != lastLazyPage)
    {
        lastLazyPage = lazyPage;
        if (lazyPage >= 0)
            setPage (lazyPage);  // follow a newly lit page, then let the user browse earlier slices
    }
    const int slices = proc.sample() != nullptr ? proc.sliceCount() : 0;
    if (! keys && theme::skin == theme::Skin::purple)
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < perPage() && i < (int) whiteUntil.size(); ++i)
        {
            const bool sounding = padFace (i, slices).look.sounding;
            if (sounding && ! wasSounding[(size_t) i])
                whiteUntil[(size_t) i] = now + 60.0;
            wasSounding[(size_t) i] = sounding;
        }
    }
    uint64_t faces = shownSeed();
    std::array<uint64_t, 64> each {};
    for (int i = 0; i < shownCount(); ++i)
    {
        const auto f = keys ? keyFace (i) : padFace (i, slices);
        faces = digest (faces, f);
        if (! keys && i < (int) each.size())
            each[(size_t) i] = digest (shownSeed(), f) | 1u;
    }
    if (faces == shownSeen)
        return;
    shownSeen = faces;
    if (keys || seedSeen != shownSeed() || shownCount() > (int) each.size())
    {
        repaint();  // the keyboard, another page or count: all of it
        return;
    }
    // the pads whose faces changed (a pad lit or let go, the selection moved): those alone
    for (int i = 0; i < shownCount(); ++i)
        if (each[(size_t) i] != faceSeen[(size_t) i])
        {
            // (0.7.5) the face asked for: the paint draws this or a later one, and a later one is a change asked for again
            faceSeen[(size_t) i] = each[(size_t) i];
            repaint (padArea (i));
        }
}

// a pad and what it draws around it: its shadow and its pressed face (3 px right and down in clean, the skins less)
juce::Rectangle<int> PadGrid::padArea (int index) const
{
    return padBounds (index).expanded (8.0f).getSmallestIntegerContainer();
}

void PadGrid::flash (int index)
{
    flashing = index;
    startTimer ((int) flashMs);
    repaint();
}

void PadGrid::timerCallback()
{
    stopTimer();
    flashing = -1;
    repaint();
}

void PadGrid::sweep()
{
    sweepOn = true;
    sweepHeld = false;
    sweepStart = juce::Time::getMillisecondCounterHiRes();
    sweepTimer.startTimerHz (60);
    repaint();
}

void PadGrid::sweepForTests (int msAgo)
{
    sweepTimer.stopTimer();
    sweepOn = sweepHeld = true;
    sweepStart = (double) msAgo;
    repaint();
}

void PadGrid::stopSweep()
{
    sweepTimer.stopTimer();
    if (sweepOn)
    {
        sweepOn = sweepHeld = false;
        repaint();
    }
}

void PadGrid::SweepTimer::timerCallback()
{
    if (juce::Time::getMillisecondCounterHiRes() - grid.sweepStart >= sweepMs)
        grid.stopSweep();
    else
        grid.repaint();
}

// the light: a soft white band, as wide as two pads, crossing the faces (never past the grid's bounds)
void PadGrid::paintSweep (juce::Graphics& g)
{
    const double ms = sweepHeld ? sweepStart : juce::Time::getMillisecondCounterHiRes() - sweepStart;
    const float t = (float) juce::jlimit (0.0, 1.0, ms / sweepMs);
    const auto all = gridArea();
    const float band = std::max (40.0f, all.getWidth() / (float) std::max (1, columns()) * 2.0f);
    const float x = all.getX() - band + (all.getWidth() + 2.0f * band) * t * t * (3.0f - 2.0f * t);  // eases in and out
    juce::Graphics::ScopedSaveState keep (g);
    juce::Path faces;
    if (showsKeys())
        faces.addPath (theme::faceShape (keysArea(), 6.0f));
    else
    {
        const int slices = proc.sample() != nullptr ? proc.sliceCount() : 0;
        for (int i = 0; i < perPage(); ++i)
            if (sliceOf (i) < slices && ! padBounds (i).isEmpty())  // the pads with a slice (an empty one stays an outline)
                faces.addPath (theme::faceShape (padBounds (i), 10.0f));
    }
    if (faces.isEmpty())
        return;
    g.reduceClipRegion (faces);
    const auto light = juce::Colours::white.withAlpha (theme::isDark() ? 0.35f : 0.7f);
    juce::ColourGradient grad (light.withAlpha (0.0f), x - band * 0.5f, 0.0f, light.withAlpha (0.0f), x + band * 0.5f, 0.0f, false);
    grad.addColour (0.5, light);
    g.setGradientFill (grad);
    g.fillRect (all);
}

void PadGrid::mouseMove (const juce::MouseEvent& e)
{
    const int i = indexAt (e.position);
    bool live = false;
    if (i >= 0)
        live = showsKeys() ? keyNote (i) >= 0
                                 : (proc.isLazyChopping() ? proc.lazyPadEnabled (sliceOf (i))
                                                          : proc.sample() != nullptr && sliceOf (i) < proc.sliceCount());
    setMouseCursor (live ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    // (0.7.2, #49) the pad under the mouse a step lighter (pads mode: the keys answer as keys do)
    const int now = live && ! showsKeys() ? i : -1;
    if (now != hoverPad)
    {
        for (int p : { hoverPad, now })
            if (p >= 0)
                repaint (padArea (p));
        hoverPad = now;
    }
}

void PadGrid::mouseExit (const juce::MouseEvent&)
{
    if (hoverPad >= 0)
        repaint (padArea (hoverPad));
    hoverPad = -1;
}

void PadGrid::mouseDown (const juce::MouseEvent& e)
{
    const int i = indexAt (e.position);
    if (i < 0)
        return;
    if (showsKeys())
    {
        if (e.mods.isPopupMenu())
        {
            if (onKeyMenu)
                onKeyMenu (i);  // any key can be the root
            return;
        }
        const int note = keyNote (i);
        if (note < 0)
            return;
        releasePress();
        heldNote = note;
        proc.noteDown (note, 1.0f);
        repaint();
        return;
    }
    const int slice = sliceOf (i);
    if (e.mods.isPopupMenu())
    {
        if (proc.isScratchMode() && ! proc.isLazyChopping() && onPadMenu && proc.sample() != nullptr && slice < proc.sliceCount())
            onPadMenu (slice);
        return;  // never play, select or lazy-chop a pad on right-click
    }
    if (proc.isLazyChopping())
    {
        if (proc.lazyPadEnabled (slice))
        {
            proc.padDown (slice, 1.0f);
            flash (i);
        }
        return;
    }
    if (proc.sample() == nullptr || slice >= proc.sliceCount())
        return;
    if (e.mods.isShiftDown() || e.mods.isCommandDown())
    {
        // picking slices to edit together: no sound
        if (onSelectSlice)
            onSelectSlice (slice, e.mods);
        repaint();
        return;
    }
    // the sound first: the screen follows once the note is queued
    releasePress();
    held = slice;
    proc.padDown (slice, 1.0f);
    if (onSelectSlice)
        onSelectSlice (slice, {});
    sync();  // (0.7.0) the pressed pad (and the one the selection left) on the next frame, nothing else
}

// a held key slides to the key under the mouse (a run up or down the keyboard)
void PadGrid::mouseDrag (const juce::MouseEvent& e)
{
    if (! showsKeys() || heldNote < 0)
        return;
    const int note = keyNote (indexAt (e.position));
    if (note < 0 || note == heldNote)
        return;
    proc.noteUp (heldNote);
    heldNote = note;
    proc.noteDown (note, 1.0f);
    repaint();
}

// over the keyboard: scroll moves along it, cmd (ctrl) + scroll or a pinch zooms around the mouse
void PadGrid::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (! showsKeys())
    {
        Component::mouseWheelMove (e, wheel);
        return;
    }
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        zoomAround (e.position.x, std::exp (wheel.deltaY * 1.5f));
        return;
    }
    const float along = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    setView (zoom, first - along * ((float) whiteCount / zoom) * 0.5f);
}

void PadGrid::mouseMagnify (const juce::MouseEvent& e, float scale)
{
    if (showsKeys())
        zoomAround (e.position.x, scale);
}

void PadGrid::releasePress()
{
    if (held >= 0)
        proc.padUp (held);
    if (heldNote >= 0)
        proc.noteUp (heldNote);
    held = heldNote = -1;
}

void PadGrid::mouseUp (const juce::MouseEvent&)
{
    const bool keys = heldNote >= 0;
    releasePress();
    if (keys)
        repaint();
    else
        sync();
}
