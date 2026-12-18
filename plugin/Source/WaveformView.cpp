// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "StallWatch.h"
#include "Widgets.h"
#include "WaveformView.h"
#include "UserSettings.h"
#include "Controls.h"
#include "Icons.h"
#include <bit>
#include "I18n.h"
#include "Theme.h"

using theme::Weight;

namespace
{
// the body's layout (px from the top; the band and the scroll bar from the bottom), from the mock at 920 × 160
constexpr float tabStrip = 20.0f;      // S / E strip
constexpr float reverseMarkWidth = 12.0f;  // (0.7.1) a reversed slice's flag: its mark after the number
constexpr float markerTop = 22.0f;     // markers, skipped parts, tint and playheads: 22 .. bottom - 38
constexpr float markerBottomGap = 38.0f;
constexpr float waveTop = 24.0f, waveBottomGap = 40.0f;  // the sample: 24 .. bottom - 40
constexpr float sideInset = 4.0f;      // the sample and the band, from the sides
constexpr float bandFromBottom = 34.0f, bandHeight = 18.0f;
constexpr float recordStrip = 14.0f;
constexpr float cleanMarkAlpha = 0.55f;  // (after 0.7.2) clean's marker lines, the ink at this: 3.4 : 1 on the card, 3.3 on the pick
constexpr float needleInset = 3.0f;  // (the needle's ▼ this far inside the view's sides, off the box's border; purple 6)
constexpr float hintArrow = 9.0f, hintArrowGap = 3.0f;  // (0.7.2, #71) the scratch hint's arrows and their gap to the word  // (0.6.1) the record's strip: the needle's mark and the scratch hint
constexpr float scrollFromBottom = 15.0f, scrollHeight = 11.0f, scrollInset = 6.0f;
constexpr float flagHeight = 17.0f, flagRowStep = 19.0f;  // 14 px line + 1.5 px borders; the second row under it
constexpr float grab = 5.0f;           // how close the mouse must be to a marker
constexpr float snapPixels = 8.0f;
constexpr float bodyRadius = 12.0f;    // the box's inner radius (its bottom corners)

const juce::String times = juce::String::charToString ((juce::juce_wchar) 0x00d7);  // "×"

// the flags' and the tabs' print: clean the ui font; black, grey and purple their screens' value fonts
juce::Font flagFont()
{
    switch (theme::skin)
    {
        case theme::Skin::black:
        case theme::Skin::cyan: return theme::valueFont (12.0f, Weight::semibold);
        case theme::Skin::grey: return theme::valueFont (11.0f, Weight::medium);
        case theme::Skin::purple: return theme::valueFont (11.0f, Weight::semibold);
        case theme::Skin::clean: break;
    }
    return theme::font (10.5f, Weight::semibold);
}
juce::Font tabFont()
{
    switch (theme::skin)
    {
        case theme::Skin::black:
        case theme::Skin::cyan: return theme::valueFont (11.0f, Weight::semibold);
        case theme::Skin::grey: return theme::valueFont (10.0f, Weight::medium);
        case theme::Skin::purple: return theme::valueFont (10.0f, Weight::semibold);
        case theme::Skin::clean: break;
    }
    return theme::font (11.0f, Weight::bold);
}

bool inRange (const flipperplug::Chop& c, int64_t pos) { return pos >= c.rangeStart && pos < c.rangeEnd; }

// a dashed rounded outline (the mock's 1.5 px dashed borders)
void dashed (juce::Graphics& g, juce::Rectangle<float> r, float radius, float thickness, float dash, float gap)
{
    juce::Path p, d;
    p.addPath (theme::faceShape (r.reduced (thickness * 0.5f), std::max (0.0f, radius - thickness * 0.5f)));
    const float pattern[] = { dash, gap };
    juce::PathStrokeType (thickness).createDashedStroke (d, p, pattern, 2);
    g.fillPath (d);
}
} // namespace

WaveformView::WaveformView (FlipperProcessor& p) : proc (p)
{
    // (0.6.3, 레네: REAPER's virtual keyboard stopped while the plugin window had the keys) the waveform takes the keys
    // only while markers are picked (Delete takes them out) and gives them back to the host when none are
    setWantsKeyboardFocus (false);
    setMouseClickGrabsKeyboardFocus (false);
}

void WaveformView::followMarkerFocus()
{
    const bool want = ! selectedMarkers.empty() && isShowing();
    if (want && ! hasKeyboardFocus (false))
    {
        setWantsKeyboardFocus (true);
        grabKeyboardFocus();
    }
    else if (! want && getWantsKeyboardFocus())
    {
        if (hasKeyboardFocus (false))
            giveAwayKeyboardFocus();
        setWantsKeyboardFocus (false);
    }
}

void WaveformView::setSample (std::shared_ptr<const flipperplug::SampleData> s, bool keepView)
{
    if (s == sample)
        return;
    sample = std::move (s);
    if (keepView && sample != nullptr)
    {
        cache = {};  // (the same frames heard otherwise: drawn again where it is)
        repaint();
        return;
    }
    selectedMarkers.clear();
    zoomToFit();
}

void WaveformView::setLanes (bool on, std::shared_ptr<const flipperplug::SampleData> stored, int channelsMode)
{
    if (stored != nullptr && stored->audio.channels() < 2)
        stored = nullptr;  // (a mono sample: one wave)
    if (on == lanesOn && stored == laneSource && channelsMode == laneMode)
        return;
    if (stored != laneSource && stored != nullptr)
    {
        // each channel's peaks alone (Peaks mixes the channels it is given)
        const auto& a = stored->audio;
        const int64_t n = a.frames();
        const auto buckets = (size_t) ((n + flipperplug::Peaks::bucket - 1) / flipperplug::Peaks::bucket);
        for (int c = 0; c < 2; ++c)
        {
            auto& p = lanePeaks[(size_t) c];
            p.lo.assign (buckets, 0.0f);
            p.hi.assign (buckets, 0.0f);
            const float* x = a.channel (c);
            for (size_t b = 0; b < buckets; ++b)
            {
                const int64_t from = (int64_t) b * flipperplug::Peaks::bucket, to = std::min<int64_t> (n, from + flipperplug::Peaks::bucket);
                float mn = x[from], mx = x[from];
                for (int64_t i = from + 1; i < to; ++i)
                {
                    mn = std::min (mn, x[i]);
                    mx = std::max (mx, x[i]);
                }
                p.lo[b] = mn;
                p.hi[b] = mx;
            }
        }
    }
    lanesOn = on;
    laneSource = std::move (stored);
    laneMode = channelsMode;
    cache = {};
    repaint();
}

std::pair<float, float> WaveformView::laneRange (int c, int64_t a, int64_t b) const
{
    const auto& audio = laneSource->audio;
    const auto& p = lanePeaks[(size_t) c];
    a = std::clamp<int64_t> (a, 0, audio.frames());
    b = std::clamp<int64_t> (b, a, audio.frames());
    const float* x = audio.channel (c);
    float mn = 0.0f, mx = 0.0f;
    bool first = true;
    for (int64_t i = a; i < b;)
    {
        float l, h;
        if (i % flipperplug::Peaks::bucket == 0 && i + flipperplug::Peaks::bucket <= b)
        {
            l = p.lo[(size_t) (i / flipperplug::Peaks::bucket)];
            h = p.hi[(size_t) (i / flipperplug::Peaks::bucket)];
            i += flipperplug::Peaks::bucket;
        }
        else
            l = h = x[i++];
        mn = first ? l : std::min (mn, l);
        mx = first ? h : std::max (mx, h);
        first = false;
    }
    return { mn, mx };
}

void WaveformView::sync()
{
    auto mix = [] (uint64_t h, uint64_t v) { return (h ^ v) * 0x100000001b3ull; };
    uint64_t h = mix (0xcbf29ce484222325ull, (uint64_t) reinterpret_cast<std::uintptr_t> (sample.get()));
    if (sample != nullptr)
    {
        const auto& chop = proc.chop();
        h = mix (h, proc.chopRevision());
        const auto info = proc.sampleInfo();
        if (info.mode == flipper::Mode::grain)
        {
            h = mix (h, std::bit_cast<uint64_t> (info.grain.position));
            h = mix (h, std::bit_cast<uint64_t> (info.grain.sizeMs));
            h = mix (h, std::bit_cast<uint64_t> (info.grain.density));
            h = mix (h, (uint64_t) (shownSlice() + 1));
            h = mix (h, std::bit_cast<uint64_t> (info.grain.depth));
            if (info.grain.depth > 0 && shownSlice() >= 0 && shownSlice() < chop.sliceCount())
            {
                const auto status = proc.sliceStatus (shownSlice());
                h = mix (h, status.playing ? 1u + (uint64_t) std::lround (status.position * 4096) : 0u);
            }
        }
        h = mix (h, std::bit_cast<uint64_t> (chop.sensitivity));  // the hits shown
        h = mix (h, (uint64_t) (i18n::korean() ? 1 : 0));  // "skip"
        for (int k = 0; k < chop.sliceCount(); ++k)
            h = mix (h, (uint64_t) colour (k).getARGB());
        h = mix (h, (uint64_t) (uint32_t) chop.sliceCount());
        if (proc.isLazyChopping())
            h = mix (h, std::bit_cast<uint64_t> (proc.lazyPosition()));
        if (recordMode)
        {
            // the needle (to half a pixel), the hand and the motor (the hint goes once the record is played or held)
            const auto st = proc.recordStatus();
            if (st.playing || st.hand)
                hintDone = true;
            h = mix (h, (uint64_t) (st.hand ? 1 : 0) << 1 | (uint64_t) (st.playing ? 1 : 0) << 2 | (uint64_t) (hintDone ? 1 : 0) << 3);
        }
    }
    watchHits();
    // (0.7.4) the picked slices and the one shown (the drawer's): each slice's state, apart from the rest
    std::vector<uint8_t> marks;
    int shown = -1;
    if (sample != nullptr)
    {
        marks.resize ((size_t) proc.chop().sliceCount());
        for (int k = 0; k < (int) marks.size(); ++k)
            marks[(size_t) k] = marked (k) ? 1 : 0;
        shown = shownSlice();
    }
    // (0.7.0, 레네: a click froze the screen a moment) the playheads alone moved: only their strips (old and new) are
    // drawn again, not the whole view over the window's background (30 times a second while a note sounds)
    auto heads = playheadXs();
    if (h != shownSeen)
    {
        shownSeen = h;
        headsSeen = std::move (heads);
        marksSeen = std::move (marks);
        shownSliceSeen = shown;
        needleSeen = needleArea();
        needleSeenX = recordMode && sample != nullptr ? std::round (xOf (proc.needleFrame()) * 2.0f) * 0.5f : -1.0f;
        repaint();
        return;
    }
    // (0.7.4, CPU 16) the needle alone moved (to half a pixel): its old place and its new one, the whole height (the
    // record's waveform repainted 30 times a second while it turned)
    if (recordMode && sample != nullptr)
    {
        const float nx = std::round (xOf (proc.needleFrame()) * 2.0f) * 0.5f;
        if (nx != needleSeenX)
        {
            const auto now = needleArea();
            repaint (needleSeen);
            repaint (now);
            needleSeen = now;
            needleSeenX = nx;
        }
    }
    // (0.7.4) the selection alone moved (a pad clicked): the slices it left and the ones it took, each from its start
    // to its end with its flag (and the skins' edges), the whole height; the rest is as it was
    if (marks != marksSeen || shown != shownSliceSeen)
    {
        juce::RectangleList<int> dirty;
        const auto& chop = proc.chop();
        const auto fl = flags();
        auto column = [&] (int k) {
            if (k < 0 || k >= chop.sliceCount())
                return;
            float x0 = xOf ((double) chop.sliceStart (k)), x1 = xOf ((double) chop.sliceEnd (k));
            for (const auto& f : fl)
                if (! f.skip && f.marker >= 0 && chop.sliceOfMarker (f.marker) == k)
                {
                    x0 = std::min (x0, f.box.getX());
                    x1 = std::max (x1, f.box.getRight());
                }
            dirty.add (juce::Rectangle<float> (x0 - 12.0f, 0.0f, x1 - x0 + 24.0f, (float) getHeight()).getSmallestIntegerContainer().getIntersection (getLocalBounds()));
        };
        for (int k = 0; k < (int) std::max (marks.size(), marksSeen.size()); ++k)
            if ((k < (int) marks.size() ? marks[(size_t) k] : 0) != (k < (int) marksSeen.size() ? marksSeen[(size_t) k] : 0))
                column (k);
        if (shown != shownSliceSeen)
        {
            column (shown);
            column (shownSliceSeen);
        }
        marksSeen = std::move (marks);
        shownSliceSeen = shown;
        dirty.consolidate();
        for (const auto& r : dirty)
            repaint (r);
    }
    if (heads != headsSeen)
    {
        // a strip wide enough for every skin's playhead and its glow (black's 8 px from x - 3, purple's snapped 7 px)
        auto strip = [this] (float x) { return juce::Rectangle<int> ((int) std::floor (x) - 10, 0, 22, getHeight()); };
        juce::RectangleList<int> dirty;
        for (float x : headsSeen)
            if (std::find (heads.begin(), heads.end(), x) == heads.end())
                dirty.add (strip (x));
        for (float x : heads)
            if (std::find (headsSeen.begin(), headsSeen.end(), x) == headsSeen.end())
                dirty.add (strip (x));
        headsSeen = std::move (heads);
        dirty.consolidate();
        for (const auto& r : dirty)
            repaint (r);
    }
}

// where paint() puts the sounding slices' playheads (its own sums, to the pixel it draws at)
std::vector<float> WaveformView::playheadXs() const
{
    std::vector<float> xs;
    if (sample == nullptr)
        return xs;
    const auto& chop = proc.chop();
    for (int k = 0; k < chop.sliceCount(); ++k)
    {
        const auto st = proc.sliceStatus (k);
        if (! st.playing)
            continue;
        const auto set = proc.sliceSettings (k);
        const double s0 = (double) chop.sliceStart (k), s1 = (double) chop.sliceEnd (k);
        const double fr = set.reverse ? s1 - (double) st.position * (s1 - s0) : s0 + (double) st.position * (s1 - s0);
        xs.push_back (std::round (xOf (fr) * 2.0f) * 0.5f);
    }
    // (0.7.1) the preview while ▶ is held: its playhead, and its tick on the scroll bar when zoomed in
    if (const double pf = proc.previewFrame (sample.get()); pf >= 0.0 && ! recordMode)
    {
        xs.push_back (std::round (xOf (pf) * 2.0f) * 0.5f);
        if (zoomedIn())
            xs.push_back (std::round (previewTickX (pf) * 2.0f) * 0.5f);
    }
    return xs;
}

// (0.7.1) where the preview's tick sits on the scroll bar (the whole sample along its track)
float WaveformView::previewTickX (double frame) const
{
    const auto t = scrollArea().reduced (2.0f);
    const double total = sample != nullptr ? (double) std::max<int64_t> (1, sample->audio.frames()) : 1.0;
    return t.getX() + (float) juce::jlimit (0.0, 1.0, frame / total) * t.getWidth();
}

bool WaveformView::followSetting() { return flipperplug::UserSettings::getBool ("followPlayhead", true); }
void WaveformView::setFollowSetting (bool on) { flipperplug::UserSettings::setBool ("followPlayhead", on); }

// the editor's tick (30 Hz): a slice starting (or starting again) or the preview starting is a hit; the view follows it
void WaveformView::watchHits()
{
    if (sample == nullptr || recordMode)
    {
        followWho = noFollow;
        return;
    }
    const auto& chop = proc.chop();
    const int n = chop.sliceCount();
    followSeen.resize ((size_t) n, -1.0f);
    int hit = noFollow;
    for (int k = 0; k < n; ++k)
    {
        const auto st = proc.sliceStatus (k);
        const float p = st.playing ? st.position : -1.0f;
        if (p >= 0.0f && (followSeen[(size_t) k] < 0.0f || p < followSeen[(size_t) k] - 0.02f))
            hit = k;
        followSeen[(size_t) k] = p;
    }
    const bool preview = proc.previewFrame (sample.get()) >= 0.0;
    if (preview && ! previewOn)
        hit = followPreview;
    previewOn = preview;
    if (hit != noFollow)
    {
        followWho = hit;
        followPaused = false;
        followHit = true;
        followLast = -1.0;
        followDir = hit >= 0 && proc.sliceSettings (hit).reverse ? -1 : 1;
    }
    // the one followed stopped: another that sounds, else none
    if ((followWho >= 0 && (followWho >= n || followSeen[(size_t) followWho] < 0.0f)) || (followWho == followPreview && ! previewOn))
    {
        followWho = previewOn ? followPreview : noFollow;
        for (int k = n - 1; k >= 0 && followWho == noFollow; --k)
            if (followSeen[(size_t) k] >= 0.0f)
                followWho = k;
        followLast = -1.0;
    }
    if (isFollowing() && drag == Drag::none && ! isTimerRunning() && followSetting())
        startTimerHz (60);  // smooth 60 fps waveform zoom/pan glide
}

double WaveformView::followedFrame() const
{
    if (sample == nullptr)
        return -1.0;
    if (followWho == followPreview)
        return proc.previewFrame (sample.get());
    if (followWho < 0 || followWho >= proc.chop().sliceCount())
        return -1.0;
    const auto st = proc.sliceStatus (followWho);
    if (! st.playing)
        return -1.0;
    const auto& chop = proc.chop();
    const double s0 = (double) chop.sliceStart (followWho), s1 = (double) chop.sliceEnd (followWho);
    return proc.sliceSettings (followWho).reverse ? s1 - (double) st.position * (s1 - s0) : s0 + (double) st.position * (s1 - s0);
}

bool WaveformView::followStep (double now)
{
    if (! isFollowing() || drag != Drag::none || ! followSetting())
        return false;
    const double f = followedFrame();
    if (f < 0.0)
        return false;
    if (followLast >= 0.0 && std::abs (f - followLast) > 0.5)
        followDir = f > followLast ? 1 : -1;
    followLast = f;
    const double before = viewStart;
    const double at = followDir > 0 ? 0.25 : 0.75;  // where a glide puts it
    if (followHit)
    {
        followHit = false;
        if (f < viewStart || f > viewStart + viewLength)
        {
            glideFrom = viewStart;
            glideAt = now;
        }
    }
    if (glideAt >= 0.0)
    {
        const double t = juce::jlimit (0.0, 1.0, (now - glideAt) / 180.0);
        const double eased = 1.0 - std::pow (1.0 - t, 3.0);
        viewStart = glideFrom + (f - at * viewLength - glideFrom) * eased;  // (the target moves with the playhead)
        if (t >= 1.0)
            glideAt = -1.0;
    }
    else if (f > viewStart + 0.8 * viewLength)
        viewStart = f - 0.8 * viewLength;
    else if (f < viewStart + 0.2 * viewLength && followDir < 0)
        viewStart = f - 0.2 * viewLength;
    clampView();
    if (viewStart == before)
        return false;
    repaint();
    return true;
}

void WaveformView::zoomToFit()
{
    viewStart = 0.0;
    viewLength = sample != nullptr ? (double) std::max<int64_t> (1, sample->audio.frames()) : 1.0;
    cache = {};
    repaint();
}

void WaveformView::showFrames (double start, double length)
{
    viewStart = start;
    viewLength = length;
    clampView();
    repaint();
}

juce::String WaveformView::getTooltip()
{
    // (0.6.1) the record's thin waveform: a skipped part's word (its "×" alone is drawn), else how to scratch it
    if (! recordMode || sample == nullptr)
        return {};
    const auto pos = getMouseXYRelative().toFloat();
    for (const auto& z : skipZones())
        if (z.zone.contains (pos))
            return i18n::tr ("skip");
    return i18n::tr ("drag the waveform to scratch");
}

void WaveformView::setRecordMode (bool on)
{
    if (on == recordMode)
        return;
    if (drag == Drag::scratch)
    {
        proc.handLetGo();
        drag = Drag::none;
    }
    recordMode = on;
    cache = {};  // (0.6.1) the record's waveform has its own height
    setMouseCursor (juce::MouseCursor::NormalCursor);
    repaint();
}

// (0.7.4) what the needle draws (its line, black's glow, its mark), 4 px more, the whole height
juce::Rectangle<int> WaveformView::needleArea() const
{
    const auto mark = needleMark();
    if (mark.isEmpty())
        return {};
    const float x = mark.getCentreX();
    const float x0 = std::min (mark.getX(), x - 3.0f) - 4.0f, x1 = std::max (mark.getRight(), x + 3.0f) + 4.0f;
    return juce::Rectangle<float> (x0, 0.0f, x1 - x0, (float) getHeight()).getSmallestIntegerContainer().getIntersection (getLocalBounds());
}

juce::Rectangle<float> WaveformView::needleMark() const
{
    if (! recordMode || sample == nullptr)
        return {};
    const float x = xOf (proc.needleFrame());
    if (x < -6.0f || x > (float) getWidth() + 6.0f)
        return {};
    // (0.6.1: on the record's thin strip) (레네, after 0.7.2: the red ▼ "박스에 걸쳐있는게 안예뻐보여") 5 px down, under the
    // box's border, its tip on the strip's bottom line where the needle starts; its base kept inside the view at the
    // sample's ends (the tip stays on the needle: a slanted ▼ there)
    const float inset = theme::skin == theme::Skin::purple ? 6.0f : needleInset;  // (purple's screen: its cut corners)
    const float left = juce::jlimit (inset, (float) getWidth() - inset - 12.0f, x - 6.0f);
    return { left, 5.0f, 12.0f, recordStrip - 5.0f };
}

void WaveformView::setDeckState (const juce::String& text, bool strong, const juce::StringArray& every)
{
    if (text == stateText && strong == stateStrong && every == stateEvery)
        return;
    const auto before = deckStateArea();
    stateText = text;
    stateStrong = strong;
    stateEvery = every;
    repaint (before.getUnion (deckStateArea()).getSmallestIntegerContainer().expanded (1));
}

juce::Rectangle<float> WaveformView::deckStateArea() const
{
    if (! recordMode || sample == nullptr || stateText.isEmpty() || ! scratchHint().isEmpty())
        return {};
    float widest = theme::textWidth (hintFont(), stateText);
    for (const auto& s : stateEvery)
        widest = std::max (widest, theme::textWidth (hintFont(), s));
    const float w = std::ceil (widest) + 14.0f;
    const float down = theme::skin == theme::Skin::purple ? 3.0f : 0.0f;  // (purple's frame is thick over the strip's top)
    return { (float) getWidth() - 10.0f - w, down, w, recordStrip };
}

juce::Rectangle<float> WaveformView::scratchHint() const
{
    if (! recordMode || sample == nullptr || hintDone)
        return {};
    const auto st = proc.recordStatus();
    if (st.playing || st.hand)
        return {};
    // (0.6.1) off the sample and the cue line: words at the strip's right end, where nothing else is drawn
    const auto f = hintFont();
    const float w = std::ceil (theme::textWidth (f, hintText())) + 2.0f * (hintArrow + hintArrowGap) + 4.0f;  // (0.7.2, #71: the arrows the table's)
    return { (float) getWidth() - 10.0f - w, 0.0f, w, recordStrip };
}

juce::Font WaveformView::hintFont() { return theme::font (10.0f, Weight::semibold); }
juce::String WaveformView::hintText() { return theme::cased (theme::Role::ui, i18n::tr ("scratch")); }  // (0.7.2, #71: its arrows drawn apart)

juce::Colour WaveformView::colour (int slice) const
{
    if (colourOf)
        return colourOf (slice);
    return theme::sliceColour (slice, 0.5f, proc.getPadColours() == 1 ? theme::PadColours::sixteen : theme::PadColours::sound);
}

// --- layout -----------------------------------------------------------------------------------------------------

// (0.6.1) the record (the fx screen's thin waveform) shows the marker lines, the needle and the sample only: a thin
// strip on top for the needle's mark (and the scratch hint at its right end), no range tabs, no flags, no band of
// slices (the chips under it number them), no scroll bar
juce::Rectangle<float> WaveformView::tabArea() const { return { 0.0f, 0.0f, (float) getWidth(), recordMode ? recordStrip : tabStrip }; }

juce::Rectangle<float> WaveformView::markerArea() const
{
    if (recordMode)
        return { 0.0f, recordStrip, (float) getWidth(), std::max (1.0f, (float) getHeight() - recordStrip - 3.0f) };
    return { 0.0f, markerTop, (float) getWidth(), std::max (1.0f, (float) getHeight() - markerTop - markerBottomGap) };
}

juce::Rectangle<float> WaveformView::waveArea() const
{
    if (recordMode)
        return { sideInset, recordStrip + 2.0f, std::max (1.0f, (float) getWidth() - 2.0f * sideInset),
                 std::max (1.0f, (float) getHeight() - recordStrip - 2.0f - 5.0f) };
    return { sideInset, waveTop, std::max (1.0f, (float) getWidth() - 2.0f * sideInset),
             std::max (1.0f, (float) getHeight() - waveTop - waveBottomGap) };
}

juce::Rectangle<float> WaveformView::bandArea() const
{
    if (recordMode)
        return {};
    return { sideInset, (float) getHeight() - bandFromBottom, std::max (1.0f, (float) getWidth() - 2.0f * sideInset), bandHeight };
}

juce::Rectangle<float> WaveformView::scrollArea() const
{
    if (recordMode)
        return {};
    return { scrollInset, (float) getHeight() - scrollFromBottom, std::max (1.0f, (float) getWidth() - 2.0f * scrollInset), scrollHeight };
}

// the scroll bar's thumb: the part of the sample on screen
juce::Rectangle<float> WaveformView::thumb() const
{
    const auto t = scrollArea().reduced (2.0f);
    const double total = sample != nullptr ? (double) std::max<int64_t> (1, sample->audio.frames()) : 1.0;
    const float w = std::max (28.0f, (float) (viewLength / total) * t.getWidth());
    const float x = t.getX() + (float) (viewStart / std::max (1.0, total - viewLength)) * (t.getWidth() - w);
    return { viewLength >= total ? t.getX() : x, t.getY(), viewLength >= total ? t.getWidth() : w, t.getHeight() };
}

bool WaveformView::zoomedIn() const
{
    return sample != nullptr && viewLength < (double) std::max<int64_t> (1, sample->audio.frames()) - 0.5;
}

float WaveformView::xOf (double frame) const
{
    const auto a = waveArea();
    return a.getX() + (float) ((frame - viewStart) / viewLength) * a.getWidth();
}

double WaveformView::frameAt (float x) const
{
    const auto a = waveArea();
    return viewStart + (double) ((x - a.getX()) / std::max (1.0f, a.getWidth())) * viewLength;
}

// the range's tabs: S starts at the range's first frame, E ends at its end (min 20 wide, padding 0 5, radius 8)
juce::Rectangle<float> WaveformView::rangeTab (bool end) const
{
    const auto& c = proc.chop();
    const float w = std::max (20.0f, theme::textWidth (tabFont(), end ? "E" : "S") + 10.0f);
    const float x = xOf ((double) (end ? c.rangeEnd : c.rangeStart));
    return { end ? x + 1.0f - w : x - 1.0f, 2.0f, w, 16.0f };
}

// Stay centred until a range handle enters the title. Then keep as much
// text as possible in the nearest free span, including outside a short trim.
juce::Rectangle<int> WaveformView::sampleTitleArea (int idealWidth) const
{
    if (! sample || recordMode || getWidth() <= 24)
        return {};
    const int edge = 12, right = getWidth() - edge;
    auto a = rangeTab (false).expanded (10.0f, 0.0f);
    auto b = rangeTab (true).expanded (10.0f, 0.0f);
    if (a.getX() > b.getX())
        std::swap (a, b);
    const auto clip = [=] (float x) { return juce::jlimit ((float) edge, (float) right, x); };
    juce::Rectangle<int> best;
    const int centre = getWidth() / 2;
    auto consider = [&] (float start, float end) {
        const int l = (int) std::ceil (clip (start)), r = (int) std::floor (clip (end));
        const int w = std::min (idealWidth, r - l);
        if (w <= 0)
            return;
        const int x = juce::jlimit (l, r - w, centre - w / 2);
        if (w > best.getWidth() || (w == best.getWidth() && std::abs (x + w / 2 - centre) < std::abs (best.getCentreX() - centre)))
            best = { x, 1, w, (int) tabStrip - 2 };
    };
    consider ((float) edge, a.getX());
    consider (a.getRight(), b.getX());
    consider (b.getRight(), (float) right);
    return best;
}

// Flags sit 3 px right of their 2 px line (the line is centred on the marker), 2 px under the strip; one that would
// run past the body's right edge (the last markers of a fine chop) hangs left of its line instead. A flag that
// would cover the one before drops to a second row, and goes without a flag when both rows are taken there.
// Slices show their number; a skipped part shows "×" on its first marker; the rest have none.
std::vector<WaveformView::Flag> WaveformView::flags() const
{
    std::vector<Flag> out;
    if (sample == nullptr || recordMode)  // (0.6.1: the record shows no numbers)
        return out;
    const auto& c = proc.chop();
    const auto m = markerArea();
    const auto f = flagFont();
    float rowEnd[2] { -1e9f, -1e9f };
    for (int i = 0; i < (int) c.markers.size(); ++i)
    {
        const auto& mk = c.markers[(size_t) i];
        const float x = xOf ((double) mk.pos);
        if (x < m.getX() - 40.0f || x > m.getRight() + 1.0f || ! inRange (c, mk.pos))
            continue;
        Flag flag;
        flag.marker = i;
        if (mk.skip)
        {
            const bool first = i == 0 || ! c.markers[(size_t) i - 1].skip || ! inRange (c, c.markers[(size_t) i - 1].pos);
            if (! first)
                continue;  // a marker inside a skipped part: the part is one
            flag.text = times;
            flag.skip = true;
        }
        else
        {
            const int k = c.sliceOfMarker (i);
            if (k < 0)
                continue;
            flag.text = juce::String (k + 1);
            flag.reversed = proc.sliceSettings (k).reverse;
        }
        const float w = theme::textWidth (f, flag.text) + 11.0f + (flag.reversed ? reverseMarkWidth : 0.0f);  // padding 0 4, border 1.5
        const float left = x + 2.0f + w <= m.getRight() - 1.0f ? x + 2.0f : x - 2.0f - w;
        const int row = left >= rowEnd[0] + 1.0f ? 0 : (left >= rowEnd[1] + 1.0f ? 1 : -1);
        if (row < 0)
            continue;
        rowEnd[row] = left + w;
        flag.box = { left, m.getY() + 2.0f + (float) row * flagRowStep, w, flagHeight };
        out.push_back (flag);
    }
    return out;
}

// a skipped part: hatched from its first line's right edge to the next line's left edge, the "skip" label in the
// middle when it fits
std::vector<WaveformView::SkipZone> WaveformView::skipZones() const
{
    std::vector<SkipZone> out;
    if (sample == nullptr)
        return out;
    const auto m = markerArea();
    const auto f = flagFont();
    const float lw = theme::textWidth (f, i18n::tr ("skip")) + 13.0f, lh = 18.0f;  // padding 0 5, line 15, border 1.5
    for (const auto& p : proc.chop().parts())
    {
        if (! p.skip)
            continue;
        const float x0 = std::max (m.getX(), xOf ((double) p.start) + 1.0f), x1 = std::min (m.getRight(), xOf ((double) p.end) - 1.0f);
        if (x1 - x0 < 1.0f)
            continue;
        SkipZone z;
        z.marker = p.marker;
        z.zone = { x0, m.getY(), x1 - x0, m.getHeight() };
        if (z.zone.getWidth() >= lw - 2.0f && ! recordMode)  // it may reach into the 1 px gaps beside the lines, as in the mock
                                                              // (0.6.1: the record's thin waveform: a "×" only, the word its tooltip)
            z.label = z.zone.withSizeKeepingCentre (lw, lh);
        out.push_back (z);
    }
    return out;
}

void WaveformView::clampView()
{
    if (sample == nullptr)
        return;
    const double total = (double) std::max<int64_t> (1, sample->audio.frames());
    const double minLen = std::min (total, (double) std::max (64.0f, waveArea().getWidth() * 0.25f));
    viewLength = juce::jlimit (minLen, total, viewLength);
    viewStart = juce::jlimit (0.0, total - viewLength, viewStart);
}

void WaveformView::zoom (double factor, float aroundX)
{
    if (sample == nullptr)
        return;
    const double anchor = frameAt (aroundX);
    const double rel = (anchor - viewStart) / viewLength;
    viewLength *= factor;
    clampView();
    viewStart = anchor - rel * viewLength;
    clampView();
    repaint();
}

// --- painting ---------------------------------------------------------------------------------------------------

namespace
{
using theme::Skin;
const juce::Colour white (0xffffffff), black (0xff000000);
const juce::Colour crtText (0xff1d1438);  // purple's tags' print (0.7.2, #45: the picked ones in pick)

bool skinned() { return true; }
juce::Colour glassOf() { return theme::c (theme::mat.disp); }
juce::Colour printOf() { return theme::c (theme::mat.dispInk); }

// the sample screen: the tab strip and the sample, 3 px under the chop bar and 3 px over the slice band
juce::Rectangle<float> screenArea (float w, float h, bool record = false)
{
    return { sideInset, 3.0f, std::max (1.0f, w - 2.0f * sideInset), std::max (1.0f, h - (record ? 6.0f : 40.0f)) };
}

float screenRadius() { return 5.0f; }

float bodyCorner() { return 7.0f; }

juce::Colour boxFill() { return theme::c (theme::mat.waveBg); }

// Always 1 px smooth high-DPI precision across all 4 engines (fixes ROADMAP §6.2 chop editing precision)
float cellOf() { return 1.0f; }

// switching on (the page's land-*): clean .44 s, black .5 s in 10 steps, grey .5 s in 16 steps, purple .42 s
double landLength()
{
    switch (theme::skin)
    {
        case Skin::black:
        case Skin::grey: return 500.0;
        case Skin::purple:
        case Skin::cyan: return 420.0;
        case Skin::clean: break;
    }
    return 440.0;
}

// CSS cubic-bezier (x1, y1, x2, y2) at x (Newton on x(t), then y(t))
float cubicBezier (float x1, float y1, float x2, float y2, float x)
{
    auto at = [] (float a, float b, float t) { const float u = 1.0f - t; return 3.0f * u * u * t * a + 3.0f * u * t * t * b + t * t * t; };
    auto slope = [] (float a, float b, float t) { const float u = 1.0f - t; return 3.0f * u * u * a + 6.0f * u * t * (b - a) + 3.0f * t * t * (1.0f - b); };
    float t = x;
    for (int i = 0; i < 8; ++i)
    {
        const float d = slope (x1, x2, t);
        if (std::abs (d) < 1.0e-5f)
            break;
        t = juce::jlimit (0.0f, 1.0f, t - (at (x1, x2, t) - x) / d);
    }
    return at (y1, y2, t);
}

// fills r with a small picture repeated every w × h points (drawn at the display's pixels), its phase from origin
void fillTiled (juce::Graphics& g, juce::Rectangle<float> r, const juce::Image& tile, float w, float h, juce::Point<float> origin)
{
    if (! tile.isValid() || r.isEmpty())
        return;
    juce::Graphics::ScopedSaveState keep (g);
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.setFillType (juce::FillType (tile, juce::AffineTransform::scale (w / (float) tile.getWidth(), h / (float) tile.getHeight())
                                             .translated (origin)));
    g.fillRect (r);
}

// a pixel bevel: light along the top and left, dark along the bottom and right
void bevel (juce::Graphics& g, juce::Rectangle<float> r, float w, juce::Colour light, juce::Colour dark)
{
    g.setColour (light);
    g.fillRect (r.withHeight (w));
    g.fillRect (r.withWidth (w).withTrimmedTop (w));
    g.setColour (dark);
    g.fillRect (r.withTrimmedTop (r.getHeight() - w).withTrimmedLeft (w));
    g.fillRect (r.withTrimmedLeft (r.getWidth() - w).withTrimmedTop (w).withTrimmedBottom (w));
}

juce::Font bandFont()
{
    switch (theme::skin)
    {
        case Skin::black:
        case Skin::purple:
        case Skin::cyan: return theme::valueFont (12.0f, Weight::semibold);
        case Skin::grey: return theme::valueFont (11.0f, Weight::medium);
        case Skin::clean: break;
    }
    return flagFont();
}
} // namespace

void WaveformView::land()
{
    landAt = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (60);
    repaint();
}

void WaveformView::landForTests (double msAgo)
{
    stopTimer();
    landAt = juce::Time::getMillisecondCounterHiRes() - msAgo;
    repaint();
}

double WaveformView::landProgress() const
{
    if (landAt < 0.0)
        return 1.0;
    return juce::jlimit (0.0, 1.0, (juce::Time::getMillisecondCounterHiRes() - landAt) / landLength());
}

void WaveformView::timerCallback()
{
    if (landAt >= 0.0)
    {
        if (! isShowing() || landProgress() >= 1.0)
            landAt = -1.0;
        repaint();
    }
    const bool follow = isShowing() && isFollowing() && followSetting();
    if (follow)
        followStep (juce::Time::getMillisecondCounterHiRes());  // (it asks for the setting again: cheap, 30 a second)
    if (landAt < 0.0 && ! follow)
        stopTimer();
}

// The sample, at the pixels it lands on. Clean: ink 30 %, a filled outline at least 2 px thick (silence reads as a
// line, as in the mock). The skins draw a mask that paint() colours (one colour inside the selected slices, another
// outside): black holds each sample for 3 px in 12 levels; grey's LCD has 2 px dots with a faint ghost of the
// picture 2 px right and 1 down; purple 3 px blocks, a little shorter, with a glow.
void WaveformView::renderCache (float s)
{
    const auto a = waveArea();
    const int w = std::max (1, (int) a.getWidth()), h = std::max (1, (int) a.getHeight());
    const int cw = (int) std::ceil ((float) w * s), ch = (int) std::ceil ((float) h * s);
    if (cache.isValid() && cache.getWidth() == cw && cache.getHeight() == ch)
        cache.clear (cache.getBounds());
    else
        cache = juce::Image (juce::Image::ARGB, cw, ch, true);
    glow = {};
    cacheStart = viewStart;
    cacheLength = viewLength;
    cacheScale = s;
    cacheSkin = (int) theme::skin;
    cacheNight = theme::night;
    if (sample == nullptr)
        return;
    juce::Graphics g (cache);
    g.addTransform (juce::AffineTransform::scale (s));
    if (lanesShown() && laneSource->audio.frames() == sample->audio.frames())
    {
        // (0.7.1) two lanes, left over right, each a filled outline: those heard bright, the others dim; mid and side
        // both half, with their letter at the left
        const float half = std::floor ((float) h / 2.0f);
        const float perPxL = (float) (viewLength / (double) w);
        for (int c = 0; c < 2; ++c)
        {
            const bool fed = laneMode == 0 || (laneMode == 1 && c == 0) || (laneMode == 2 && c == 1);
            const float k = laneMode >= 3 ? 0.6f : fed ? 1.0f : 0.28f;
            const float top0 = c == 0 ? 0.0f : half, mid = std::floor (top0 + half / 2.0f), amp = half / 2.0f * 0.92f;
            juce::Path wave;
            std::vector<float> lo ((size_t) w), hi ((size_t) w);
            for (int x = 0; x < w; ++x)
            {
                const auto f0 = (int64_t) std::floor (viewStart + perPxL * x);
                const auto f1 = std::max (f0 + 1, (int64_t) std::floor (viewStart + perPxL * (x + 1)));
                const auto [mn, mx] = laneRange (c, f0, f1);
                lo[(size_t) x] = juce::jlimit (-1.0f, 1.0f, mn);
                hi[(size_t) x] = juce::jlimit (-1.0f, 1.0f, mx);
            }
            wave.startNewSubPath (0.0f, std::min (mid - 0.5f, mid - hi[0] * amp));
            for (int x = 1; x < w; ++x)
                wave.lineTo ((float) x, std::min (mid - 0.5f, mid - hi[(size_t) x] * amp));
            for (int x = w - 1; x >= 0; --x)
                wave.lineTo ((float) x + 0.999f, std::max (mid + 0.5f, mid - lo[(size_t) x] * amp));
            wave.closeSubPath();
            g.setColour (theme::skin == Skin::clean ? theme::ink.withAlpha (0.3f * k) : juce::Colours::white.withAlpha (k));
            g.fillPath (wave);
            g.setColour (theme::skin == Skin::clean ? theme::ink.withAlpha (0.55f * (fed ? 1.0f : 0.5f)) : juce::Colours::white.withAlpha (0.8f * k));
            g.setFont (theme::font (theme::text::small, theme::Weight::bold));
            g.drawText (i18n::tr (c == 0 ? "left" : "right", "channel"), juce::Rectangle<float> ((float) w - 64.0f, top0 + 3.0f, 60.0f, 14.0f), juce::Justification::centredRight, false);
        }
        if (laneMode >= 3)
        {
            g.setFont (theme::font (theme::text::small, theme::Weight::bold));
            g.setColour (theme::skin == Skin::clean ? theme::ink.withAlpha (0.7f) : juce::Colours::white);
            g.drawText (i18n::tr (laneMode == 3 ? "mid" : "side", "channel"), juce::Rectangle<float> ((float) w - 136.0f, half - 7.0f, 60.0f, 14.0f), juce::Justification::centredRight, false);
        }
        g.setColour (theme::skin == Skin::clean ? theme::ink.withAlpha (0.12f) : juce::Colours::white.withAlpha (0.25f));
        g.fillRect (0.0f, half - 0.5f, (float) w, 1.0f);
        return;
    }
    const auto& audio = sample->audio;
    const double perPx = viewLength / (double) w;
    std::vector<float> lo ((size_t) w), hi ((size_t) w);
    for (int x = 0; x < w; ++x)
    {
        const auto f0 = (int64_t) std::floor (viewStart + perPx * x);
        const auto f1 = std::max (f0 + 1, (int64_t) std::floor (viewStart + perPx * (x + 1)));
        const auto [mn, mx] = sample->peaks.range (f0, f1, audio);
        lo[(size_t) x] = juce::jlimit (-1.0f, 1.0f, mn);
        hi[(size_t) x] = juce::jlimit (-1.0f, 1.0f, mx);
    }
    // each column joined with its neighbours: a low tone spans less than a cycle per pixel and would draw as a comb
    // of half columns instead of one shape
    auto lowest = [&] (int x) { return std::min ({ lo[(size_t) std::max (0, x - 1)], lo[(size_t) x], lo[(size_t) std::min (w - 1, x + 1)] }); };
    auto highest = [&] (int x) { return std::max ({ hi[(size_t) std::max (0, x - 1)], hi[(size_t) x], hi[(size_t) std::min (w - 1, x + 1)] }); };

    // Unified high-DPI dual-layer studio waveform mask (outer peak silhouette + bright inner core)
    // drawn as white alpha so paintMarks() can smoothly tint each slice & machine phosphor colour.
    const float mid = std::floor ((float) h * 0.5f);
    const float amp = mid * 0.94f;
    auto buildWave = [&] (float scaleAmp, float minHalf) {
        juce::Path p;
        auto topAt = [&] (int x) { return std::min (mid - minHalf, mid - highest (x) * amp * scaleAmp); };
        auto botAt = [&] (int x) { return std::max (mid + minHalf, mid - lowest (x) * amp * scaleAmp); };
        p.startNewSubPath (0.0f, topAt (0));
        for (int x = 1; x < w; ++x)
            p.lineTo ((float) x, topAt (x));
        for (int x = w - 1; x >= 0; --x)
            p.lineTo ((float) x + 0.999f, botAt (x));
        p.closeSubPath();
        return p;
    };
    g.setColour (white.withAlpha (0.58f));
    g.fillPath (buildWave (1.0f, 0.8f));
    g.setColour (white);
    g.fillPath (buildWave (0.56f, 0.5f));
}

void WaveformView::makePurple (juce::Rectangle<float> screen, float scale)
{
    const auto glass = glassOf();
    if (purpleGlass.isValid() && purpleFor == screen && std::abs (purpleScale - scale) < 0.01f && purpleGlassColour == glass)
        return;
    purpleFor = screen;
    purpleScale = scale;
    purpleGlassColour = glass;
    const int w = std::max (1, (int) std::ceil (screen.getWidth() * scale)), h = std::max (1, (int) std::ceil (screen.getHeight() * scale));
    const auto local = screen.withZeroOrigin();
    auto start = [&] (juce::Image& im) {
        im = juce::Image (juce::Image::ARGB, w, h, true);
        auto g = std::make_unique<juce::Graphics> (im);
        g->addTransform (juce::AffineTransform::scale ((float) w / screen.getWidth(), (float) h / screen.getHeight()));
        return g;
    };
    {
        auto g = start (purpleGlass);
        g->setGradientFill (juce::ColourGradient (glass, 0.0f, 0.0f, juce::Colour (0xff0b0718), 0.0f, local.getBottom(), false));
        g->fillRect (local);
    }
    {
        auto g = start (purpleOver);
        fillTiled (*g, local, tiles.scan, 3.0f, 3.0f, {});
        const auto c = local.getCentre();
        const float r0 = std::min (local.getWidth(), local.getHeight()) * 0.3f, r1 = std::max (local.getWidth(), local.getHeight()) * 0.62f;
        juce::ColourGradient vignette (black.withAlpha (0.0f), c, black.withAlpha (0.5f), c.translated (r1, 0.0f), true);
        vignette.addColour (r0 / r1, black.withAlpha (0.0f));
        g->setGradientFill (vignette);
        g->fillRect (local);
    }
}

void WaveformView::makeTiles (float s)
{
    if (tiles.scale > 0.0f && std::abs (tiles.scale - s) < 0.01f && tiles.skin == (int) theme::skin && tiles.night == theme::night && tiles.sfc == theme::sfcVariant)
        return;
    tiles = {};
    tiles.scale = s;
    tiles.skin = (int) theme::skin;
    tiles.night = theme::night;
    tiles.sfc = theme::sfcVariant;
    const float P = cellOf();
    auto make = [s] (float w, float h, auto&& draw) {
        juce::Image im (juce::Image::ARGB, std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)), true);
        juce::Graphics tg (im);
        tg.addTransform (juce::AffineTransform::scale ((float) im.getWidth() / w, (float) im.getHeight() / h));
        draw (tg);
        return im;
    };
    // grey: faint lines every 2 px both ways
    tiles.grid = make (P, P, [P] (juce::Graphics& tg) {
        tg.setColour (black.withAlpha (0.045f));
        tg.fillRect (0.0f, 0.0f, 1.0f, P);
        tg.fillRect (1.0f, 0.0f, P - 1.0f, 1.0f);
    });
    // a skipped part: half the dots, a checkerboard (grey ink 55 %, purple's pick 70 %)
    const bool grey = theme::skin == Skin::grey;
    const auto dots = grey ? printOf().withAlpha (0.55f) : theme::pick.withAlpha (0.7f);
    tiles.dither = make (2.0f * P, 2.0f * P, [P, dots, grey] (juce::Graphics& tg) {
        const float c = grey ? P - 0.4f : P;
        tg.setColour (dots);
        tg.fillRect (0.0f, 0.0f, c, c);
        tg.fillRect (P, P, c, c);
    });
    // purple: a dark line every 3 px
    tiles.scan = make (3.0f, 3.0f, [] (juce::Graphics& tg) {
        tg.setColour (black.withAlpha (0.26f));
        tg.fillRect (0.0f, 2.0f, 3.0f, 1.0f);
    });
}

// Unified dark studio OLED waveform monitor with subtle, precision-safe retro machine glass atmosphere
void WaveformView::paintScreen (juce::Graphics& g)
{
    const auto screen = screenArea ((float) getWidth(), (float) getHeight(), recordMode);
    const auto a = waveArea();
    const auto glass = glassOf(), print = printOf();
    g.setGradientFill (juce::ColourGradient (glass.brighter (0.04f), 0.0f, screen.getY(), glass.darker (0.08f), 0.0f, screen.getBottom(), false));
    g.fillRect (screen);

    // Subtle machine-specific glass atmosphere (never obscures chop editing!)
    if (theme::skin == Skin::black)
    {
        // SP-1200 oscilloscope faint horizontal grid
        g.setColour (print.withAlpha (0.035f));
        for (float y = a.getY(); y < a.getBottom(); y += 8.0f)
            g.fillRect (screen.getX(), std::round (y), screen.getWidth(), 1.0f);
    }
    else if (theme::skin == Skin::grey)
    {
        // MPC60 backlit sage fine reference grid
        g.setColour (print.withAlpha (0.04f));
        for (float y = a.getY(); y < a.getBottom(); y += 8.0f)
            g.fillRect (screen.getX(), std::round (y), screen.getWidth(), 1.0f);
        for (float x = screen.getX(); x < screen.getRight(); x += 16.0f)
            g.fillRect (std::round (x), a.getY(), 1.0f, a.getHeight());
    }
    else if (theme::skin == Skin::purple)
    {
        // SNES ultra-subtle midnight CRT scanline sheen
        g.setColour (black.withAlpha (0.14f));
        for (float y = a.getY(); y < a.getBottom(); y += 3.0f)
            g.fillRect (screen.getX(), std::round (y), screen.getWidth(), 1.0f);
    }

    // Crisp zero-crossing center hairline
    g.setColour (print.withAlpha (0.10f));
    g.fillRect (screen.getX(), a.getY() + std::floor (a.getHeight() * 0.5f), screen.getWidth(), 1.0f);

    // Sleek recessed S / E range header strip
    const float strip = recordMode ? recordStrip : tabStrip;
    g.setColour (white.withAlpha (0.035f));
    g.fillRect (screen.withHeight (strip - screen.getY() - 1.0f));
    g.setColour (white.withAlpha (0.08f));
    g.fillRect (screen.getX(), strip - 1.0f, screen.getWidth(), 1.0f);
}

void WaveformView::paint (juce::Graphics& g)
{
    const flipperplug::StallWatch::Scope stall (proc.stallWatch, "drawing the waveform");
    const auto bounds = getLocalBounds().toFloat();
    const bool skins = skinned();
    {
        // the body: the box's inside, square on top (the chop bar), its bottom corners rounded with the box
        juce::Path body;
        const float r = bodyCorner();
        body.addRoundedRectangle (bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(), r, r, false, false, true, true);
        g.reduceClipRegion (body);
    }
    g.setColour (boxFill());
    g.fillRect (bounds);
    const auto screen = screenArea (bounds.getWidth(), bounds.getHeight(), recordMode);
    // at the pixels it lands on: the context's scale holds the display's (Retina) and every transform above (the
    // window size), so a new window size or a move to another display draws it again
    const float pixels = std::max (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (skins)
        makeTiles (pixels);

    if (sample == nullptr)
    {
        auto words = getLocalBounds().reduced (16, 8);
        if (skins)
        {
            juce::Graphics::ScopedSaveState s (g);
            juce::Path clip;
            clip.addPath (theme::faceShape (screen, screenRadius()));
            g.reduceClipRegion (clip);
            paintScreen (g);
            words = screen.toNearestInt().reduced (16, 8);
            g.setColour (printOf().withAlpha (0.8f));
        }
        else
            g.setColour (theme::soft);
        g.setFont (theme::font (theme::text::base, Weight::semibold));
        g.drawFittedText (theme::cased (theme::Role::ui, message), words, juce::Justification::centred, 3, 1.0f);
        return;
    }
    if (proc.chopRevision() != revisionSeen)
    {
        revisionSeen = proc.chopRevision();
        if (drag == Drag::none)
            selectedMarkers.clear();
    }
    if (! cache.isValid() || ! juce::exactlyEqual (cacheStart, viewStart) || ! juce::exactlyEqual (cacheLength, viewLength)
        || std::abs (cacheScale - pixels) > 0.01f || cacheSkin != (int) theme::skin || cacheNight != theme::night)
        renderCache (pixels);

    if (! skins)
        paintMarks (g);
    else
    {
        // the screen: everything on it switches on together, the rest of the box stays as it is
        juce::Graphics::ScopedSaveState s (g);
        juce::Path clip;
        clip.addPath (theme::faceShape (screen, screenRadius()));
        g.reduceClipRegion (clip);
        g.setColour (glassOf());
        g.fillRect (screen);  // the glass, what shows around the picture while it switches on
        const double t = landProgress();
        float dim = 0.0f, wash = 0.0f, flash = 0.0f;
        if (t < 1.0)
            switch (theme::skin)
            {
                case Skin::black:
                {
                    // lcdRows: the rows fill top down by 60 %, in 10 steps, the picture brightening from 35 %
                    const float p = std::floor ((float) t * 10.0f) / 10.0f;
                    g.reduceClipRegion (screen.withHeight (std::round (screen.getHeight() * std::min (1.0f, p / 0.6f))).getSmallestIntegerContainer());
                    dim = 0.65f * (1.0f - p);
                    break;
                }
                case Skin::grey:
                {
                    // lcdWarm: drawn left to right by 55 %, in 16 steps, washed out at first
                    const float p = std::floor ((float) t * 16.0f) / 16.0f;
                    g.reduceClipRegion (screen.withWidth (std::round (screen.getWidth() * std::min (1.0f, p / 0.55f))).getSmallestIntegerContainer());
                    wash = 0.85f * (1.0f - p);
                    break;
                }
                case Skin::purple:
                {
                    // crtOn: a dot opens into a bright line (32 %), the line into the picture, a touch past it (70 %),
                    // and settles; each step eased (.25, .7, .3, 1)
                    struct Key { float at, sx, sy, light; };
                    static constexpr Key keys[] { { 0.0f, 0.05f, 0.02f, 4.0f }, { 0.32f, 1.0f, 0.024f, 3.4f }, { 0.7f, 1.0f, 1.02f, 1.5f }, { 1.0f, 1.0f, 1.0f, 1.0f } };
                    int i = 0;
                    while (i < 2 && (float) t >= keys[i + 1].at)
                        ++i;
                    const auto& k0 = keys[i];
                    const auto& k1 = keys[i + 1];
                    const float e = cubicBezier (0.25f, 0.7f, 0.3f, 1.0f, ((float) t - k0.at) / (k1.at - k0.at));
                    const float sx = k0.sx + (k1.sx - k0.sx) * e, sy = k0.sy + (k1.sy - k0.sy) * e;
                    const float light = k0.light + (k1.light - k0.light) * e;
                    g.addTransform (juce::AffineTransform::scale (sx, sy, screen.getCentreX(), screen.getCentreY()));
                    flash = juce::jlimit (0.0f, 0.8f, (light - 1.0f) / 4.0f);
                    break;
                }
                case Skin::cyan:
                {
                    // VFD phosphor tube warm-up: crisp left-to-right column scan with brief filament glow
                    const float p = std::floor ((float) t * 14.0f) / 14.0f;
                    g.reduceClipRegion (screen.withWidth (std::round (screen.getWidth() * std::min (1.0f, p / 0.65f))).getSmallestIntegerContainer());
                    dim = 0.45f * (1.0f - p);
                    break;
                }
                case Skin::clean: break;
            }
        paintScreen (g);
        paintMarks (g);
        // Subtle 1px inner screen bezel
        g.setColour (black.withAlpha (0.55f));
        theme::strokeFace (g, screen.reduced (0.5f), screenRadius() - 0.5f, 1.0f);
        if (recordMode)
            paintDeckState (g);
        if (dim > 0.0f)
        {
            g.setColour (black.withAlpha (dim));
            g.fillRect (screen);
        }
        if (wash > 0.0f)
        {
            g.setColour (glassOf().withAlpha (wash));
            g.fillRect (screen);
        }
        if (flash > 0.0f)
        {
            g.setColour (white.withAlpha (flash));
            g.fillRect (screen);
        }
    }
    paintBand (g);

    // the scroll bar: the thumb when zoomed in (drag it, or click the track to jump), faint when it all fits (0.6.1: none
    // on the record)
    if (! recordMode)
    {
        const auto sa = scrollArea();
        const auto th = thumb();
        g.setColour (theme::isDark() ? juce::Colour (0xff0b0d12) : theme::track);
        theme::fillFace (g, sa, sa.getHeight() * 0.5f);
        g.setColour (zoomedIn() ? theme::pick : theme::soft.withAlpha (0.35f));
        theme::fillFace (g, th, th.getHeight() * 0.5f);
    }
}

// what sits on the sample: the selected slices, the sample, skipped parts, the range, hits, markers, flags,
// playheads and the range's tabs (in the skins all on the screen, in its print)
void WaveformView::paintMarks (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto skin = theme::skin;
    const bool skins = skinned();
    const auto& chop = proc.chop();
    const auto m = markerArea(), a = waveArea();
    const auto screen = screenArea (bounds.getWidth(), bounds.getHeight(), recordMode);
    const int count = chop.sliceCount();
    const float P = cellOf();
    const auto glass = skins ? glassOf() : theme::card, print = skins ? printOf() : theme::ink;
    auto clampX = [&bounds] (float x) { return juce::jlimit (bounds.getX(), bounds.getRight(), x); };
    auto span = [&] (double f0, double f1, juce::Rectangle<float> r) {
        const float x0 = clampX (xOf (f0)), x1 = clampX (xOf (f1));
        return r.withLeft (x0).withRight (std::max (x0, x1));
    };
    // on the screen's pixels (the skins)
    auto snap = [&] (float x) { return skins ? a.getX() + std::floor ((x - a.getX()) / P) * P : x; };
    auto snapped = [&] (juce::Rectangle<float> r) { return skins ? r.withLeft (snap (r.getX())).withRight (std::max (snap (r.getX()), snap (r.getRight()))) : r; };

    // the selected slices
    std::vector<juce::Rectangle<float>> picked;
    juce::RectangleList<int> pickedClip;
    for (int k = 0; k < count; ++k)
        if (marked (k))
        {
            const auto r = snapped (span ((double) chop.sliceStart (k), (double) chop.sliceEnd (k), m));
            if (! r.isEmpty())
            {
                picked.push_back (r);
                pickedClip.add (r.getSmallestIntegerContainer());
            }
        }
    auto inPicked = [&] (float x) {
        for (const auto& r : picked)
            if (x >= r.getX() && x < r.getRight())
                return true;
        return false;
    };

    // the strip along the top (its tabs are drawn last; the skins' screens draw their own)
    if (! skins)
    {
        g.setColour (theme::track);
        g.fillRect (tabArea());
    }

    // Selected slice regions: sleek Serato-style translucent highlight wash + crisp 2px accent top cap
    for (int k = 0; k < count; ++k)
    {
        if (! marked (k))
            continue;
        const auto r = span ((double) chop.sliceStart (k), (double) chop.sliceEnd (k), m);
        if (r.isEmpty())
            continue;
        const auto sc = colour (k);
        g.setGradientFill (juce::ColourGradient (sc.withAlpha (0.18f), 0.0f, r.getY(), sc.withAlpha (0.07f), 0.0f, r.getBottom(), false));
        g.fillRect (r);
        g.setColour (sc.withAlpha (0.9f));
        g.fillRect (r.withHeight (2.0f));
    }

    // The sample: neutral phosphor base outside slices, subtle slice-colored tint per slice, vivid bright tint on selected slices
    {
        // Neutral base for any un-sliced or skipped regions
        g.setColour (print.withAlpha (0.48f));
        g.drawImage (cache, a, juce::RectanglePlacement::stretchToFit, true);

        const auto clipR = g.getClipBounds().toFloat();
        for (int k = 0; k < count; ++k)
        {
            const auto sr = span ((double) chop.sliceStart (k), (double) chop.sliceEnd (k), a);
            if (sr.isEmpty() || sr.getRight() < clipR.getX() || sr.getX() > clipR.getRight())
                continue;
            const bool isSel = marked (k);
            const auto sc = colour (k);
            const auto waveCol = isSel ? theme::mix (sc, white, 0.72f) : theme::mix (sc, print, 0.30f).withAlpha (0.86f);
            juce::Graphics::ScopedSaveState s (g);
            g.reduceClipRegion (sr.getSmallestIntegerContainer());
            g.setColour (waveCol);
            g.drawImage (cache, a, juce::RectanglePlacement::stretchToFit, true);
        }
    }

    // Skipped parts: subtle clean hatching over the dark glass
    const auto zones = skipZones();
    for (const auto& z : zones)
    {
        g.setColour (glass.withAlpha (0.62f));
        g.fillRect (z.zone);
        theme::hatch (g, z.zone, print.withAlpha (0.13f), 2.0f, 6.0f);
    }

    // a slice's end moved by its end knob (0.5.0): the trimmed tail hatched (it stays the sample, the slice only stops
    // before it), and the end itself a dashed line (a trim, or an extension past the next marker)
    for (int k = 0; k < count; ++k)
    {
        const auto next = chop.sliceEnd (k), stop = chop.sliceStop (k);
        if (stop == next)
            continue;
        if (stop < next)
        {
            const auto tail = span ((double) stop, (double) next, m);
            if (! tail.isEmpty())
                switch (skin)
                {
                    case Skin::black:
                    case Skin::cyan: theme::hatch (g, tail, print.withAlpha (0.24f), 1.5f, 3.5f); break;
                    case Skin::grey: theme::hatch (g, snapped (tail), print.withAlpha (0.45f), 1.0f, 2.0f); break;
                    case Skin::purple: theme::hatch (g, snapped (tail), white.withAlpha (0.5f), 2.0f, 2.0f); break;
                    case Skin::clean: theme::hatch (g, tail, theme::ink.withAlpha (0.45f), 1.5f, 3.5f); break;
                }
        }
        const float x = xOf ((double) stop);
        if (x >= m.getX() - 1.0f && x <= m.getRight() + 1.0f)
        {
            const float lx = skins ? snap (x) : std::round (x) - 0.75f;
            juce::Path line, d;
            line.startNewSubPath (lx + 0.75f, m.getY());
            line.lineTo (lx + 0.75f, m.getBottom());
            const float pattern[] = { 3.0f, 2.5f };
            juce::PathStrokeType (1.5f).createDashedStroke (d, line, pattern, 2);
            g.setColour (skin == Skin::purple ? white : print);
            g.fillPath (d);
        }
    }

    // outside the range: dimmed
    g.setColour (glass.withAlpha (0.72f));
    g.fillRect (snapped (span (viewStart, (double) chop.rangeStart, m)));
    g.fillRect (snapped (span ((double) chop.rangeEnd, viewStart + viewLength + 1.0, m)));

    // hits at the chop's sensitivity: ticks along the bottom, taller for clearer hits (clip-culled to repaint rect)
    const auto clip = g.getClipBounds().toFloat();
    const float clipL = std::max (a.getX(), clip.getX() - 4.0f), clipR = std::min (a.getRight(), clip.getRight() + 4.0f);
    g.setColour (skins ? print.withAlpha (0.35f) : theme::soft.withAlpha (0.6f));
    if (clipR >= clipL)
        for (auto& h : proc.hitsNow())
        {
            const float x = xOf ((double) h.start);
            if (x < clipL || x > clipR)
                continue;
            const float len = 4.0f + 8.0f * (float) juce::jlimit (0.0, 1.0, h.margin);
            g.fillRect (juce::Rectangle<float> (skins ? std::round (x) : x - 0.5f, a.getBottom() - len, 1.0f, len));
        }

    // span being selected
    if (drag == Drag::span && moved)
    {
        g.setColour ((skin == Skin::grey ? print : theme::pick).withAlpha (0.3f));
        g.fillRect (span (std::min (spanFrom, spanTo), std::max (spanFrom, spanTo), m));
    }

    const auto f = flagFont();
    // a skin's dashed label ("×", "skip"): the glass, a 1 px dashed border in the print (purple white)
    auto dashedTag = [&] (juce::Rectangle<float> r, const juce::String& text) {
        const float rad = skin == Skin::black ? 2.0f : 0.0f;
        g.setColour (skin == Skin::black ? black.withAlpha (0.6f) : glass);
        theme::fillFace (g, r, rad);
        g.setColour (skin == Skin::purple ? white.withAlpha (0.7f) : print.withAlpha (skin == Skin::black ? 0.5f : 1.0f));
        dashed (g, r, rad, 1.0f, 3.0f, 2.0f);
        g.setColour (skin == Skin::purple ? white : print);
        g.setFont (f);
        g.drawText (text, r, juce::Justification::centred, false);
    };

    // (0.6.1) the record's thin waveform: a skipped part shows a "×" only (its word is the tooltip)
    if (recordMode)
        for (const auto& z : zones)
            if (z.zone.getWidth() >= 10.0f)
            {
                g.setColour (skins ? (skin == Skin::purple ? white : print) : theme::soft);
                g.setFont (f);
                g.drawText (times, z.zone.withSizeKeepingCentre (14.0f, 14.0f), juce::Justification::centred, false);
            }

    // the "skip" labels: card, dashed soft border
    for (const auto& z : zones)
        if (! z.label.isEmpty())
        {
            if (skins)
            {
                dashedTag (z.label.reduced (0.0f, 1.5f), i18n::tr ("skip"));
                continue;
            }
            g.setColour (theme::card);
            theme::fillFace (g, z.label, 6.0f);
            g.setColour (theme::soft);
            dashed (g, z.label, 6.0f, 1.5f, 3.0f, 2.0f);
            g.setFont (f);
            g.drawText (i18n::tr ("skip"), z.label.reduced (1.5f), juce::Justification::centred, false);
        }

    // marker lines: clean ink 2 px; black faint print 1 px; grey a dotted line; purple white dashes. A skipped part's
    // first marker softer, the markers inside it fainter; out of the range or past the last slice dim; the markers
    // selected here (for Delete) thicker
    for (int i = 0; i < (int) chop.markers.size(); ++i)
    {
        const auto& mk = chop.markers[(size_t) i];
        const float x = xOf ((double) mk.pos);
        if (x < std::max (-4.0f, clip.getX() - 6.0f) || x > std::min (bounds.getRight() + 4.0f, clip.getRight() + 6.0f))
            continue;
        float strength = 1.0f;  // 1 a slice's marker, .6 a skipped part's first, .35 inside it or dim
        if (! inRange (chop, mk.pos))
            strength = 0.45f;
        else if (mk.skip)
        {
            const bool first = i == 0 || ! chop.markers[(size_t) i - 1].skip || ! inRange (chop, chop.markers[(size_t) i - 1].pos);
            strength = first ? 0.6f : 0.35f;
        }
        else if (chop.sliceOfMarker (i) < 0)
            strength = 0.45f;
        const bool chosen = selectedMarkers.count (i) > 0;
        g.setColour (print.withAlpha (chosen ? 0.95f : 0.30f * strength));
        g.fillRect (juce::Rectangle<float> (std::round (x) - (chosen ? 1.0f : 0.0f), m.getY(), chosen ? 2.0f : 1.0f, m.getHeight()));
    }

    // A translucent flag can sit over a loud waveform. Keep its number legible even then,
    // with a quiet, display-tinted ink on a solid face for unselected slices.
    const auto quietInk = theme::mix (print, juce::Colour (0xff77797f), 0.20f);
    g.setFont (f);
    for (const auto& flag : flags())
    {
        const auto& mk = chop.markers[(size_t) flag.marker];
        const auto box = flag.box.withTrimmedBottom (2.0f);
        if (flag.skip)
        {
            dashedTag (box, flag.text);
            continue;
        }
        const int k = chop.sliceOfMarker (flag.marker);
        const bool sel = selectedMarkers.count (flag.marker) > 0 || marked (k);
        const bool weak = ! sel && ! mk.locked && ! flag.reversed;
        const auto sc = k >= 0 ? colour (k) : theme::pick;
        juce::Colour inkCol = print;
        if (mk.locked)
        {
            g.setColour (print.withAlpha (0.92f));
            theme::fillFace (g, box, 3.0f);
            inkCol = glass;
        }
        else if (sel)
        {
            g.setColour (sc);
            theme::fillFace (g, box, 3.0f);
            inkCol = theme::textOn (sc, juce::Colour (0xff121419));
        }
        else
        {
            g.setColour (juce::Colour (0xff161922).withAlpha (weak ? 1.0f : 0.85f));
            theme::fillFace (g, box, 3.0f);
            g.setColour (sc.withAlpha (weak ? 0.28f : 0.45f));
            theme::strokeFace (g, box.reduced (0.5f), 2.5f, 1.0f);
            inkCol = weak ? quietInk : print;
        }
        g.setColour (inkCol);
        const auto words = box.withTrimmedRight (flag.reversed ? reverseMarkWidth : 0.0f);
        g.drawText (flag.text, words, juce::Justification::centred, false);
        if (flag.reversed)
            widgets::drawGlyph (g, widgets::Key::Glyph::reverse, words.getRight() - 1.0f, words.getCentreY(), inkCol);
    }

    // Crisp glowing studio playhead
    auto playhead = [&] (float x, float bottom, bool lazy) {
        const float rx = std::round (x);
        g.setColour (theme::led.withAlpha (0.28f));
        g.fillRect (juce::Rectangle<float> (rx - 2.5f, m.getY(), 6.0f, bottom - m.getY()));
        g.setColour (theme::led);
        g.fillRect (juce::Rectangle<float> (rx - (lazy ? 1.0f : 0.5f), m.getY(), lazy ? 2.5f : 1.5f, bottom - m.getY()));
    };
    // The nominal window, not a new mouse target. Marker editing stays intact.
    const auto info = proc.sampleInfo();
    const int grainSlice = shownSlice();
    if (! recordMode && ! proc.isLazyChopping() && info.mode == flipper::Mode::grain
        && grainSlice >= 0 && grainSlice < count && sample != nullptr)
    {
        const double lo = (double) chop.sliceStart (grainSlice), hi = (double) chop.sliceEnd (grainSlice);
        const auto voice = proc.sliceStatus (grainSlice);
        const double read = voice.playing && info.grain.depth > 0 ? (double) voice.position : info.grain.position;
        const double pos = proc.sliceSettings (grainSlice).reverse ? 1.0 - read : read;
        const double center = lo + (hi - lo) * pos;
        const double span = std::min (hi - lo, sample->audio.sampleRate * info.grain.sizeMs * 0.001);
        const double start = std::max (lo, std::min (center - 0.5 * span, hi - span));
        const float x = xOf (start), w = xOf (start + span) - x;
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (a.getSmallestIntegerContainer());
        const auto tint = colour (grainSlice);
        const auto box = juce::Rectangle<float> (x, a.getY() + 1, w, a.getHeight() - 2);
        g.setColour (tint.withAlpha (0.20f));
        g.fillRect (box);
        g.setColour (tint.withAlpha (0.88f));
        g.drawRect (box, 1.0f);
        g.fillRect (xOf (center) - 0.75f, a.getY() + 1, 1.5f, a.getHeight() - 2);
        const int dots = 2 + juce::roundToInt (5 * info.grain.density);
        for (int i = 0; i < dots && w >= dots * 3.0f; ++i)
            g.fillEllipse (x + w * ((float) i + 0.5f) / (float) dots - 1.0f, a.getBottom() - 7.0f, 2.0f, 2.0f);
    }
    for (int k = 0; k < count; ++k)
    {
        const auto st = proc.sliceStatus (k);
        if (! st.playing)
            continue;
        const auto set = proc.sliceSettings (k);
        const double s0 = (double) chop.sliceStart (k), s1 = (double) chop.sliceEnd (k);
        const double fr = set.reverse ? s1 - (double) st.position * (s1 - s0) : s0 + (double) st.position * (s1 - s0);
        const float x = xOf (fr);
        if (x >= a.getX() - 2.0f && x <= a.getRight() + 2.0f)
            playhead (x, m.getBottom(), false);
    }
    if (proc.isLazyChopping())
    {
        const float x = xOf (proc.lazyPosition());
        if (x >= a.getX() - 2.0f && x <= a.getRight() + 2.0f)
            playhead (x, skins ? screen.getBottom() : (recordMode ? m.getBottom() : bandArea().getBottom()), true);
    }
    // (0.7.1) the preview (▶ held): where the audio thread plays the whole sample, a playhead in the skin's style (it
    // does not scroll the view: zoomed in, its tick on the scroll bar says where it is)
    if (const double pf = proc.previewFrame (sample.get()); pf >= 0.0 && ! recordMode)
    {
        const float x = std::round (xOf (pf) * 2.0f) * 0.5f;
        if (x >= a.getX() - 2.0f && x <= a.getRight() + 2.0f)
            playhead (x, m.getBottom(), false);
        if (zoomedIn())
        {
            const auto sa = scrollArea();
            const float tx = std::round (previewTickX (pf) * 2.0f) * 0.5f;
            g.setColour (theme::skin == Skin::purple ? juce::Colours::white : theme::led);
            g.fillRect (juce::Rectangle<float> (tx - 1.0f, sa.getY() - 2.0f, 2.0f, sa.getHeight() + 4.0f));
        }
    }

    // the range's tabs on the strip: clean ink with paper letters; black outlined in the print; grey inverted;
    // purple white with dark print (0.6.1: not on the record's thin waveform)
    g.setFont (tabFont());
    for (bool end : { false, true })
    {
        if (recordMode)
            break;
        const auto t = rangeTab (end);
        if (t.getRight() < 0.0f || t.getX() > bounds.getRight())
            continue;
        auto r = skins ? juce::Rectangle<float> (t.getX(), theme::skin == Skin::purple ? 6.0f : 4.0f, t.getWidth(), 13.0f) : t;
        if (skins)  // clear of the screen's round corners
        {
            const float in = screenRadius() * 0.5f;
            r.setX (juce::jlimit (screen.getX() + in, std::max (screen.getX() + in, screen.getRight() - in - r.getWidth()), r.getX()));
        }
        const auto letter = end ? "E" : "S";
        g.setColour (juce::Colour (0xff232732));
        theme::fillFace (g, r, 3.0f);
        g.setColour (print.withAlpha (0.45f));
        theme::strokeFace (g, r.reduced (0.5f), 2.5f, 1.0f);
        g.setColour (print);
        g.drawText (letter, r, juce::Justification::centred, false);
    }
    if (recordMode)
        paintNeedle (g);
}

// the record's needle: a line down the markers' area and a mark on the strip pointing at it (clean led with an ink
// edge, black led with its glow, grey the LCD's print, purple the CRT's red on whole pixels); and, until the record is
// first played or scratched, a "scratch" hint under it
void WaveformView::paintNeedle (juce::Graphics& g)
{
    const auto mark = needleMark();
    const auto m = markerArea();
    if (! mark.isEmpty())
    {
        const auto skin = theme::skin;
        const float x = skin == Skin::clean ? mark.getCentreX() : std::round (mark.getCentreX());
        const auto colour = skin == Skin::grey ? printOf() : theme::led;
        if (skin == Skin::black)
        {
            g.setColour (colour.withAlpha (0.3f));
            g.fillRect (juce::Rectangle<float> (x - 3.0f, m.getY(), 6.0f, m.getHeight()));
        }
        g.setColour (colour.withAlpha (skin == Skin::clean ? 0.85f : 1.0f));
        g.fillRect (juce::Rectangle<float> (x - 1.0f, m.getY(), 2.0f, m.getHeight()));
        juce::Path tri;
        const float tip = juce::jlimit (1.0f, (float) getWidth() - 1.0f, x);  // (on the needle; at the ends a slanted ▼)
        tri.addTriangle (mark.getX(), mark.getY(), mark.getRight(), mark.getY(), tip, mark.getBottom());
        g.setColour (colour);
        g.fillPath (tri);
        if (skin == Skin::clean)
        {
            g.setColour (theme::ink);
            g.strokePath (tri, juce::PathStrokeType (1.2f, juce::PathStrokeType::mitered));
        }
    }
    const auto hint = scratchHint();
    const bool skins = theme::skin != Skin::clean;
    const auto ink = skins ? (theme::skin == Skin::grey ? printOf() : juce::Colours::white.withAlpha (0.85f)) : theme::soft;
    if (theme::skin == Skin::clean)
        paintDeckState (g);  // (the skins': over the screen's glass, paint)
    if (hint.isEmpty())
        return;
    // (0.6.1) "← scratch →" in small words at the strip's right end, off the sample and the cue line
    g.setFont (hintFont());
    // (0.7.2, #71) "← scratch →": the arrows the one table's (Icons.h, the cue keys' rounded line), not the font's
    const float cy = hint.getCentreY();
    icons::draw (g, icons::Id::arrowLeft, { hint.getX() + 2.0f, cy - hintArrow * 0.5f, hintArrow, hintArrow }, ink);
    icons::draw (g, icons::Id::arrowRight, { hint.getRight() - hintArrow, cy - hintArrow * 0.5f, hintArrow, hintArrow }, ink);
    g.setColour (ink);
    g.drawText (hintText(), hint.withTrimmedLeft (2.0f + hintArrow + hintArrowGap).withTrimmedRight (hintArrow + hintArrowGap), juce::Justification::centred, false);
}

// (레네, after 0.7.2) the deck's state on the strip: a dot, then its words; dim as it should run, strong otherwise (the
// dot the skin's LED where it has one on this screen, else its print). On the skins' screens over their glass (purple's
// scan lines would grey it)
void WaveformView::paintDeckState (juce::Graphics& g)
{
    const bool skins = theme::skin != Skin::clean;
    const auto ink = skins ? (theme::skin == Skin::grey ? printOf() : juce::Colours::white.withAlpha (0.85f)) : theme::soft;
    if (const auto st = deckStateArea(); ! st.isEmpty())
    {
        const auto strongInk = skins ? (theme::skin == Skin::grey ? printOf() : juce::Colours::white) : theme::ink;
        const auto dotOn = theme::skin == Skin::black || theme::skin == Skin::purple ? theme::led : strongInk;
        const float cy = st.getCentreY();
        const juce::Rectangle<float> dot (st.getX() + 2.0f, std::round (cy - 2.5f), 5.0f, 5.0f);
        g.setColour (stateStrong ? dotOn : ink.withMultipliedAlpha (0.45f));
        if (theme::skin == Skin::purple)
            g.fillRect (dot);
        else
            g.fillEllipse (dot);
        g.setFont (hintFont());
        g.setColour (stateStrong ? strongInk : ink.withMultipliedAlpha (0.75f));
        g.drawText (stateText, st.withTrimmedLeft (11.0f), juce::Justification::centredLeft, false);
    }
}

// the slice band under the screen: each kept slice in its pad colour with its number, skipped parts hatched (gap
// 2). Clean radius 6 with dark text; black dark cells with a strip of the colour on top; grey the colour 72 % over
// the card, radius 2; purple tiles (80 % over the tile mix) with a pixel bevel and white numbers
void WaveformView::paintBand (juce::Graphics& g)
{
    if (recordMode)
        return;  // (0.6.1: the chips under the record number the slices)
    const auto skin = theme::skin;
    const auto& chop = proc.chop();
    const auto band = bandArea();
    const auto f = bandFont();
    const float rad = skin == Skin::clean ? 6.0f : (skin == Skin::purple ? 0.0f : 2.0f);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (band.getSmallestIntegerContainer());
    g.setFont (f);
    std::vector<SliceCell> cells;
    for (const auto& p : chop.parts())
    {
        const float x0 = xOf ((double) p.start) + 1.0f, x1 = xOf ((double) p.end) - 1.0f;
        if (x1 - x0 < 1.0f || x1 < band.getX() || x0 > band.getRight())
            continue;
        const juce::Rectangle<float> cell (x0, band.getY(), x1 - x0, band.getHeight());
        if (p.skip)
        {
            switch (skin)
            {
                case Skin::black:
                case Skin::cyan: theme::hatch (g, cell, theme::ink.withAlpha (0.14f), 2.0f, 4.0f, rad); break;
                case Skin::grey: theme::hatch (g, cell, black.withAlpha (0.14f), 2.0f, 3.0f, rad); break;
                case Skin::purple: theme::hatch (g, cell, theme::ink.withAlpha (0.22f), 2.0f, 2.0f); break;
                case Skin::clean: theme::hatch (g, cell, theme::ink.withAlpha (0.2f), 3.0f, 4.0f, 6.0f); break;
            }
            continue;
        }
        // (0.7.4) a cell wholly outside what is repainted changes no pixel: not drawn (the labels still count it)
        const bool shows = g.clipRegionIntersects (cell.expanded (2.0f).getSmallestIntegerContainer());
        if (p.slice < 0)
        {
            if (shows)
            {
                g.setColour (theme::ink.withAlpha (0.08f));
                theme::fillFace (g, cell, rad);
            }
            continue;
        }
        if (shows)
            paintSliceCell (g, cell, colour (p.slice), {}, false, band);
        if ((int) cells.size() <= p.slice)
            cells.resize ((size_t) p.slice + 1);
        cells[(size_t) p.slice] = { cell, colour (p.slice), false };
    }
    paintSliceLabels (g, cells, band);
}

// (0.7.2, #17) one slice's cell in the skin, the band's and the fx screen's chips' (they were clean's pastel stickers in
// every skin). picked (the chips' slice on the record): the cell in its full colour in every skin (clean: its ink
// border 2 px). The number where the visible part holds it
// (0.7.2, #17) the slice marked on the waveform: the sampler's picked ones; on the fx screen the one on the record, as
// its chips (the sampler's pick stayed lit there, so two slices read as picked)
int WaveformView::shownSlice() const { return recordMode ? proc.getPlatterSlice() : proc.getSelectedSlice(); }
bool WaveformView::marked (int k) const { return recordMode ? k == proc.getPlatterSlice() : (proc.isSelected (k) || k == proc.getSelectedSlice()); }

void WaveformView::paintSliceCell (juce::Graphics& g, juce::Rectangle<float> cell, juce::Colour c, const juce::String& label, bool picked,
                                   juce::Rectangle<float> visibleArea)
{
    const auto f = bandFont();
    constexpr float rad = 3.0f;
    g.setColour (picked ? c : theme::c (theme::mat.band));
    theme::fillFace (g, cell, rad);
    if (! picked)
    {
        g.setColour (c.withAlpha (0.9f));
        g.fillRoundedRectangle (cell.withHeight (2.5f).reduced (1.0f, 0.0f), 1.0f);
    }
    const auto inkCol = picked ? theme::textOn (c, juce::Colour (0xff121419)) : theme::ink;
    const auto visible = visibleArea.isEmpty() ? cell : cell.getIntersection (visibleArea);
    if (visible.getWidth() >= theme::textWidth (f, label) + 4.0f)
    {
        g.setFont (f);
        g.setColour (inkCol);
        g.drawText (label, visible, juce::Justification::centred, false);
    }
}

namespace
{
juce::Colour sliceInk (juce::Colour c, bool picked)
{
    return picked ? theme::textOn (c, juce::Colour (0xff121419)) : theme::ink;
}
} // namespace

juce::Font WaveformView::bandFontForTests() { return bandFont(); }

int WaveformView::sliceLabelStep (const std::vector<SliceCell>& cells, juce::Rectangle<float> visibleArea)
{
    // the least step at which each number shown, centred on its own cell, keeps 2 px from the next one shown
    const auto f = bandFont();
    const int n = (int) cells.size();
    for (int step : { 1, 2, 4, 8, 16 })
    {
        bool fits = true;
        float lastRight = -1.0e9f;
        for (int k = step - 1; k < n && fits; k += step)
        {
            const auto& c = cells[(size_t) k];
            if (c.box.isEmpty() || (! visibleArea.isEmpty() && ! c.box.intersects (visibleArea)))
                continue;
            const float w = theme::textWidth (f, juce::String (k + 1)) + 4.0f;
            const float left = c.box.getCentreX() - 0.5f * w;
            if (step == 1 ? w > c.box.getWidth() + 0.01f : left < lastRight + 2.0f)
                fits = false;
            lastRight = c.box.getCentreX() + 0.5f * w;
        }
        if (fits)
            return step;
    }
    return 32;
}

void WaveformView::paintSliceLabels (juce::Graphics& g, const std::vector<SliceCell>& cells, juce::Rectangle<float> visibleArea)
{
    const int step = sliceLabelStep (cells, visibleArea);
    const auto f = bandFont();
    g.setFont (f);
    for (int k = step - 1; k < (int) cells.size(); k += step)
    {
        const auto& c = cells[(size_t) k];
        if (c.box.isEmpty())
            continue;
        const auto label = juce::String (k + 1);
        // centred on its own cell, as wide as the number needs (over its neighbours when it needs them)
        const float w = theme::textWidth (f, label) + 4.0f;
        auto r = juce::Rectangle<float> (std::max (w, c.box.getWidth()), c.box.getHeight()).withCentre (c.box.getCentre());
        if (! visibleArea.isEmpty())
        {
            if (step == 1)
                r = r.getIntersection (visibleArea);  // (its own cell's visible part, as before)
            else if (! r.intersects (visibleArea))
                continue;
            else
                r = r.constrainedWithin (visibleArea);  // (at an end: inside, never cut)
        }
        if (! g.clipRegionIntersects (r.expanded (2.0f).getSmallestIntegerContainer()))
            continue;  // (0.7.4) outside what is repainted: no pixel of it shows (its place is still worked out above)
        if (theme::skin == Skin::purple)
        {
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.drawText (label, r.translated (1.0f, 1.0f), juce::Justification::centred, false);
        }
        g.setColour (sliceInk (c.colour, c.picked));
        g.drawText (label, r, juce::Justification::centred, false);
    }
}

// --- the mouse --------------------------------------------------------------------------------------------------

int WaveformView::markerAt (juce::Point<float> pos) const
{
    if (sample == nullptr)
        return -1;
    const auto fl = flags();
    for (auto it = fl.rbegin(); it != fl.rend(); ++it)
        if (it->box.expanded (1.0f).contains (pos))
            return it->marker;
    if (pos.y < markerArea().getY() - 2.0f || pos.y > bandArea().getBottom())
        return -1;
    const auto& m = proc.chop().markers;
    int best = -1;
    float bestDist = grab;
    for (int i = 0; i < (int) m.size(); ++i)
    {
        const float d = std::abs (xOf ((double) m[(size_t) i].pos) - pos.x);
        if (d <= bestDist)
        {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

int WaveformView::keepAt (juce::Point<float> pos) const
{
    if (sample == nullptr)
        return -1;
    for (const auto& f : flags())
        if (f.skip && f.box.expanded (1.0f).contains (pos))
            return f.marker;
    for (const auto& z : skipZones())
        if (! z.label.isEmpty() && z.label.expanded (1.0f).contains (pos))
            return z.marker;
    return -1;
}

WaveformView::Drag WaveformView::rangeTabAt (juce::Point<float> pos) const
{
    if (sample == nullptr || recordMode || ! tabArea().expanded (0.0f, 2.0f).contains (pos))
        return Drag::none;
    const auto s = rangeTab (false), e = rangeTab (true);
    const float d0 = std::abs (pos.x - s.getCentreX()), d1 = std::abs (pos.x - e.getCentreX());
    if (std::min (d0 - s.getWidth() * 0.5f, d1 - e.getWidth() * 0.5f) > 4.0f)
        return Drag::none;
    return d0 <= d1 ? Drag::rangeStart : Drag::rangeEnd;
}

int64_t WaveformView::snapped (double frame, bool alt) const
{
    const auto total = sample != nullptr ? sample->audio.frames() : 0;
    auto f = (int64_t) std::llround (juce::jlimit (0.0, (double) std::max<int64_t> (0, total - 1), frame));
    if (alt || ! proc.getSnap())
        return f;
    // the nearest hit within a few pixels
    const double w = (double) snapPixels / std::max (1.0f, waveArea().getWidth()) * viewLength;
    return proc.snapToHit (f, (int64_t) w, (int64_t) w);
}

void WaveformView::changed()
{
    revisionSeen = proc.chopRevision();
    if (onChopChanged)
        onChopChanged();
    followMarkerFocus();
    repaint();
}

void WaveformView::keep (int marker)
{
    proc.keepPart (marker);  // one undo step; the slices that come back keep the selection where it was
    selectedMarkers.clear();
    changed();
}

void WaveformView::mouseMove (const juce::MouseEvent& e)
{
    if (sample == nullptr)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }
    if (recordMode)
    {
        // the record: a hand over the sample (a drag scratches), the tabs and the scroll bar as ever
        const bool tab = rangeTabAt (e.position) != Drag::none;
        const bool scrollHere = zoomedIn() && scrollArea().contains (e.position);
        setMouseCursor (tab ? juce::MouseCursor::LeftRightResizeCursor
                            : (scrollHere || markerArea().contains (e.position) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor));
        return;
    }
    const bool keepHere = keepAt (e.position) >= 0;
    const bool edge = rangeTabAt (e.position) != Drag::none || markerAt (e.position) >= 0;
    const bool scroll = zoomedIn() && scrollArea().contains (e.position);
    setMouseCursor (keepHere ? juce::MouseCursor::PointingHandCursor
                             : edge ? juce::MouseCursor::LeftRightResizeCursor
                                    : (scroll ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor));
}

// the scroll bar: the thumb follows the mouse (grabbed where it was clicked)
void WaveformView::scrollTo (float x)
{
    const auto t = scrollArea().reduced (2.0f);
    const auto th = thumb();
    const double total = (double) std::max<int64_t> (1, sample->audio.frames());
    const float room = std::max (1.0f, t.getWidth() - th.getWidth());
    viewStart = (double) juce::jlimit (0.0f, 1.0f, (x - scrollGrab - t.getX()) / room) * (total - viewLength);
    clampView();
    repaint();
}

void WaveformView::mouseDown (const juce::MouseEvent& e)
{
    if (sample == nullptr)
        return;
    moved = false;
    drag = Drag::none;
    pendingKeep = -1;
    pauseFollow();  // (after 0.7.2) the hand takes the view: the follow waits for the next hit
    if (e.getNumberOfClicks() <= 1)
        keptThisClick = false;
    if (scrollArea().expanded (0.0f, 2.0f).contains (e.position))
    {
        if (! zoomedIn() || e.mods.isPopupMenu())
            return;
        drag = Drag::scroll;
        const auto th = thumb();
        scrollGrab = th.contains (e.position) ? e.position.x - th.getX() : th.getWidth() / 2.0f;  // the track: jump there
        scrollTo (e.position.x);
        return;
    }
    if (e.mods.isPopupMenu())
    {
        showMenu (e);
        return;
    }
    if (const auto tab = rangeTabAt (e.position); tab != Drag::none)
    {
        drag = tab;
        return;
    }
    if (recordMode)
    {
        // the record: the hand grabs it where it is (a drag on the sample scratches)
        if (markerArea().contains (e.position))
        {
            drag = Drag::scratch;
            scratchX = e.position.x;
            hintDone = true;
            proc.handGrab();
            repaint();
        }
        return;
    }
    if (const int k = keepAt (e.position); k >= 0)
    {
        // "×" and "skip" bring the part back on mouse up; the "×" sits on the part's first marker, which still
        // drags like any marker
        pendingKeep = k;
        if (markerAt (e.position) == k)
        {
            drag = Drag::marker;
            dragMarker = k;
        }
        return;
    }
    if (const int i = markerAt (e.position); i >= 0)
    {
        drag = Drag::marker;
        dragMarker = i;
        // shift adds, cmd adds or takes out (as with the slices), a plain click picks this one
        const bool toggle = e.mods.isCommandDown() && ! e.mods.isShiftDown();
        if (! e.mods.isShiftDown() && ! toggle)
            selectedMarkers.clear();
        bool picked = ! (toggle && selectedMarkers.count (i) > 0);
        if (const int k = proc.chop().sliceOfMarker (i); k >= 0 && onSelectSlice)
        {
            onSelectSlice (k, e.mods);
            const auto sel = proc.selection();
            picked = std::find (sel.begin(), sel.end(), k) != sel.end();  // follow what the slice pick became
        }
        if (picked)
            selectedMarkers.insert (i);
        else
            selectedMarkers.erase (i);
        repaint();
        return;
    }
    drag = Drag::span;
    spanFrom = spanTo = frameAt (e.position.x);
}

void WaveformView::mouseDrag (const juce::MouseEvent& e)
{
    if (sample == nullptr)
        return;
    // a press on "×" or "skip" that drags away is no click: the part stays skipped, and off the marker the drag
    // selects markers as it does anywhere else
    if (pendingKeep >= 0 && e.getDistanceFromDragStart() >= 3)
    {
        pendingKeep = -1;
        if (drag == Drag::none)
        {
            drag = Drag::span;
            spanFrom = spanTo = frameAt (e.getMouseDownPosition().x);
        }
    }
    if (drag == Drag::none)
        return;
    if (drag == Drag::scroll)
    {
        scrollTo (e.position.x);
        return;
    }
    if (drag == Drag::scratch)
    {
        // as far as the mouse moved over the sample (at this zoom), in the platter's turns: right is forwards
        const double perTurn = proc.framesPerTurn();
        const double frames = frameAt (e.position.x) - frameAt (scratchX);
        scratchX = e.position.x;
        if (perTurn > 0.0 && std::isfinite (frames))
            proc.handMove (frames / perTurn);
        moved = true;
        return;
    }
    if (! moved && e.getDistanceFromDragStart() < 3)
        return;
    const bool first = ! moved;
    moved = true;
    const double f = frameAt (e.position.x);
    switch (drag)
    {
        case Drag::marker:
        {
            if (first)
            {
                proc.beginChopGesture();  // the whole drag is one undo step
                inGesture = true;
                selectedMarkers = { dragMarker };
            }
            const auto to = snapped (f, e.mods.isAltDown());
            proc.editChop ([&] (flipperplug::Chop& c) { dragMarker = c.move (dragMarker, to); });
            changed();
            break;
        }
        case Drag::rangeStart:
        case Drag::rangeEnd:
        {
            if (first)
            {
                proc.beginChopGesture();
                inGesture = true;
            }
            const auto to = snapped (f, e.mods.isAltDown());
            const bool start = drag == Drag::rangeStart;
            proc.editChop ([&] (flipperplug::Chop& c) {
                if (start)
                    c.setRange (std::min<int64_t> (to, c.rangeEnd - 64), c.rangeEnd);
                else
                    c.setRange (c.rangeStart, std::max<int64_t> (to, c.rangeStart + 64));
            });
            changed();
            break;
        }
        case Drag::span:
        {
            spanTo = f;
            selectedMarkers.clear();
            const auto& m = proc.chop().markers;
            const double lo = std::min (spanFrom, spanTo), hi = std::max (spanFrom, spanTo);
            for (int i = 0; i < (int) m.size(); ++i)
                if ((double) m[(size_t) i].pos >= lo && (double) m[(size_t) i].pos <= hi)
                    selectedMarkers.insert (i);
            repaint();
            break;
        }
        case Drag::none:
        case Drag::scroll:
        case Drag::scratch: break;
    }
}

void WaveformView::mouseUp (const juce::MouseEvent& e)
{
    if (drag == Drag::scratch)
    {
        proc.handLetGo();
        drag = Drag::none;
        moved = false;
        repaint();
        return;
    }
    if (inGesture)
        proc.endChopGesture();
    inGesture = false;
    if (pendingKeep >= 0 && ! moved && sample != nullptr)
    {
        keep (pendingKeep);
        keptThisClick = true;
    }
    else if (drag == Drag::span && ! moved && sample != nullptr)
    {
        // a click on a slice selects it (in a skipped part: nothing)
        selectedMarkers.clear();
        const int k = proc.chop().sliceAt ((int64_t) frameAt (e.position.x));
        if (k >= 0 && onSelectSlice)
            onSelectSlice (k, e.mods);
    }
    pendingKeep = -1;
    drag = Drag::none;
    moved = false;
    followMarkerFocus();
    repaint();
}

void WaveformView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (sample == nullptr || e.mods.isPopupMenu() || rangeTabAt (e.position) != Drag::none || keptThisClick)
        return;
    if (scrollArea().expanded (0.0f, 2.0f).contains (e.position))
    {
        zoomToFit();  // a double-click on the scroll bar: the whole sample
        return;
    }
    if (recordMode)
    {
        // the needle goes here (the second click's grab is let go first)
        if (drag == Drag::scratch)
            proc.handLetGo();
        drag = Drag::none;
        if (markerArea().contains (e.position))
            proc.dropNeedle ((int64_t) std::llround (juce::jlimit (0.0, (double) sample->audio.frames() - 1.0, frameAt (e.position.x))));
        repaint();
        return;
    }
    if (inGesture)
        proc.endChopGesture();
    inGesture = false;
    drag = Drag::none;
    pendingKeep = -1;
    if (const int i = markerAt (e.position); i >= 0)
    {
        proc.editChop ([i] (flipperplug::Chop& c) { c.remove (i); });  // its slice joins the one before
        selectedMarkers.clear();
        changed();
        return;
    }
    const int i = proc.addMarker (snapped (frameAt (e.position.x), e.mods.isAltDown()), false);
    selectedMarkers.clear();
    if (i >= 0)
        selectedMarkers.insert (i);
    changed();
    if (const int k = i >= 0 ? proc.chop().sliceOfMarker (i) : -1; k >= 0 && onSelectSlice)
        onSelectSlice (k, false);
}

bool WaveformView::keyPressed (const juce::KeyPress& key)
{
    if ((key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) && ! selectedMarkers.empty())
    {
        deleteSelectedMarkers();
        return true;
    }
    return false;
}

WaveformView::~WaveformView() { releasePress(); }

void WaveformView::releasePress()
{
    if (drag == Drag::scratch)
        proc.handLetGo();
    if (inGesture)
        proc.endChopGesture();
    inGesture = false;
    drag = Drag::none;
    pendingKeep = -1;
    moved = false;
}

void WaveformView::visibilityChanged()
{
    if (! isShowing())
        releasePress();
}

void WaveformView::deleteSelectedMarkers()
{
    const std::set<int> doomed = selectedMarkers;
    proc.editChop ([&doomed] (flipperplug::Chop& c) {
        for (auto it = doomed.rbegin(); it != doomed.rend(); ++it)
            c.remove (*it);
    });
    selectedMarkers.clear();
    changed();
}

void WaveformView::showMenu (const juce::MouseEvent& e)
{
    using i18n::tr;
    const auto& chop = proc.chop();
    const int marker = markerAt (e.position);
    const auto at = (int64_t) std::llround (juce::jlimit (0.0, (double) sample->audio.frames() - 1.0, frameAt (e.position.x)));
    if (marker >= 0 && selectedMarkers.count (marker) == 0)
        selectedMarkers = { marker };
    // the part under the mouse: a skipped part (by its first marker) or a slice
    int skipped = -1, slice = -1;
    if (const int k = keepAt (e.position); k >= 0)
        skipped = k;
    else if (marker >= 0 && chop.markers[(size_t) marker].skip)
        skipped = chop.skippedRun (marker).front();
    else if (marker >= 0)
        slice = chop.sliceOfMarker (marker);
    else if (chop.skippedAt (at))
        skipped = chop.markerAt (at);
    else
        slice = chop.sliceAt (at);

    juce::PopupMenu m;
    if (marker >= 0)
    {
        const bool locked = chop.markers[(size_t) marker].locked;
        m.addItem (1, selectedMarkers.size() > 1 ? tr ("delete the selected markers") : tr ("delete marker"));
        m.addItem (2, locked ? tr ("unlock marker") : tr ("lock marker (stays when chopping again)"));
    }
    else
    {
        m.addItem (3, tr ("add a marker here"));
        if (! selectedMarkers.empty())
            m.addItem (1, tr ("delete the selected markers"));
    }
    if (slice >= 0 || skipped >= 0)
    {
        m.addSeparator();
        if (slice >= 0)
            m.addItem (8, tr ("skip this slice"), chop.sliceCount() > 1);  // the last slice stays
        else
            m.addItem (9, tr ("bring this slice back"));
    }
    m.addSeparator();
    m.addItem (4, tr ("range starts here"));
    m.addItem (5, tr ("range ends here"));
    m.addItem (6, tr ("range: the whole sample"));
    m.addSeparator();
    m.addItem (7, tr ("zoom to fit"));
    const auto original = proc.originalSample();
    if (original && ! proc.getDrumView())
    {
        juce::PopupMenu print;
        print.addSectionHeader (tr ("apply to entire sample") + juce::String::fromUTF8 (" · ") + tr ("undo available"));
        int id = 10;
        for (auto* type : { "vinyl", "cassette", "lossy", "delta only" })
        {
            if (id > 10) print.addSeparator();
            for (auto* strength : { "subtle", "medium", "heavy" })
                print.addItem (id++, tr (type) + juce::String::fromUTF8 (" · ") + tr (strength));
        }
        m.addSeparator();
        m.addSubMenu (tr ("print to entire sample"), print, ! proc.isLoading() && ! proc.isLazyChopping());
    }
    if (auto* look = dynamic_cast<FlipperLook*> (&getLookAndFeel()))
        look->useCurrentTheme();  // (day or night as now)
    m.setLookAndFeel (&getLookAndFeel());  // the editor's (FlipperLook)
    juce::Component::SafePointer<WaveformView> safe (this);
    // (0.6.3) the click's point through this component's transforms (the host's and the editor's scale), not the raw screen's
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (juce::Rectangle<int> (e.x, e.y, 1, 1))),
                     [safe, marker, at, slice, skipped, original] (int r) {
                         if (safe != nullptr && r >= 10 && r <= 21 && original == safe->proc.originalSample())
                         {
                             constexpr flipper::Texture kinds[] { flipper::Texture::vinyl, flipper::Texture::cassette,
                                                                  flipper::Texture::lossy, flipper::Texture::delta };
                             const auto kind = kinds[(r - 10) / 3];
                             safe->proc.printSample (kind, (r - 10) % 3);
                             return;
                         }
                         if (safe != nullptr && r > 0)
                             safe->menuAction (r, marker, at, slice, skipped);
                     });
}

void WaveformView::menuAction (int item, int marker, int64_t at, int slice, int skipped)
{
    switch (item)
    {
        case 1: deleteSelectedMarkers(); break;
        case 2:
            proc.editChop ([marker] (flipperplug::Chop& c) {
                if (marker >= 0 && marker < (int) c.markers.size())
                    c.markers[(size_t) marker].locked = ! c.markers[(size_t) marker].locked;
            });
            break;
        case 3:
        {
            // the selection holds marker indices: the ones after the new marker moved up one, so it selects the new
            // marker alone (as a double-click does), or Delete would remove other markers
            const int i = proc.addMarker (at, proc.getSnap());
            selectedMarkers.clear();
            if (i >= 0)
                selectedMarkers.insert (i);
            break;
        }
        case 4: proc.editChop ([at] (flipperplug::Chop& c) { c.setRange (std::min<int64_t> (at, c.rangeEnd - 64), c.rangeEnd); }); break;
        case 5: proc.editChop ([at] (flipperplug::Chop& c) { c.setRange (c.rangeStart, std::max<int64_t> (at, c.rangeStart + 64)); }); break;
        case 6: proc.editChop ([] (flipperplug::Chop& c) { c.setRange (0, c.frames); }); break;
        case 7: zoomToFit(); break;
        case 8: proc.skipSlices ({ slice }); selectedMarkers.clear(); break;
        case 9: proc.keepPart (skipped); selectedMarkers.clear(); break;
        default: break;
    }
    changed();
}

void WaveformView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (sample == nullptr)
        return;
    pauseFollow();
    if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
    {
        const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
        viewStart -= (double) d * viewLength * 0.5;
        clampView();
        repaint();
        return;
    }
    zoom (std::pow (2.0, (double) -w.deltaY * 2.0), e.position.x);
}

void WaveformView::mouseMagnify (const juce::MouseEvent& e, float scale)
{
    pauseFollow();
    if (scale > 0.0f)
        zoom (1.0 / (double) scale, e.position.x);
}
