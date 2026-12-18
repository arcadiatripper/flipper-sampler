// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Chop.h"
#include <flipper/Scratch.h>
#include <flipper/Slicer.h>

namespace flipperplug
{
namespace
{
bool inRange (const Chop& c, int64_t pos) { return pos >= c.rangeStart && pos < c.rangeEnd; }
bool kept (const Chop& c, const Marker& m) { return inRange (c, m.pos) && ! m.skip; }  // starts a slice
} // namespace

int Chop::sliceCount() const { return slicesThrough (rangeEnd); }

int Chop::slicesThrough (int64_t pos) const
{
    int n = 0;
    for (auto& m : markers)
    {
        if (m.pos > pos || n == sliceLimit)
            break;
        if (kept (*this, m))
            ++n;
    }
    return n;
}

int Chop::markerOfSlice (int slice) const
{
    if (slice < 0 || slice >= sliceLimit)
        return -1;
    int n = 0;
    for (int i = 0; i < (int) markers.size(); ++i)
        if (kept (*this, markers[(size_t) i]) && n++ == slice)
            return i;
    return -1;
}

int Chop::sliceOfMarker (int marker) const
{
    if (marker < 0 || marker >= (int) markers.size() || ! kept (*this, markers[(size_t) marker]))
        return -1;
    int n = 0;
    for (int i = 0; i < marker; ++i)
        n += kept (*this, markers[(size_t) i]) ? 1 : 0;
    return n < sliceLimit ? n : -1;
}

int64_t Chop::sliceStart (int slice) const
{
    const int m = markerOfSlice (slice);
    return m >= 0 ? markers[(size_t) m].pos : 0;
}

// a slice ends at the next marker of any kind: the slice before a skipped part stops where the part starts
int64_t Chop::sliceEnd (int slice) const
{
    const int m = markerOfSlice (slice);
    if (m < 0)
        return 0;
    for (size_t i = (size_t) m + 1; i < markers.size(); ++i)
        if (inRange (*this, markers[i].pos))
            return markers[i].pos;
    return rangeEnd;
}

int64_t Chop::sliceStop (int slice) const
{
    const int m = markerOfSlice (slice);
    return m >= 0 ? sliceEnd (slice) + markers[(size_t) m].endOffset : 0;
}

int Chop::sliceAt (int64_t pos) const { return sliceOfMarker (markerAt (pos)); }

int Chop::markerAt (int64_t pos) const
{
    if (! inRange (*this, pos))
        return -1;
    // a skipped part's marker is the first of its run
    int found = -1;
    for (int i = 0; i < (int) markers.size() && markers[(size_t) i].pos <= pos; ++i)
    {
        const bool sameRun = found >= 0 && markers[(size_t) found].skip && markers[(size_t) i].skip;
        if (inRange (*this, markers[(size_t) i].pos) && ! sameRun)
            found = i;
    }
    return found;
}

bool Chop::skippedAt (int64_t pos) const
{
    const int m = markerAt (pos);
    return m >= 0 && markers[(size_t) m].skip;
}

int Chop::skippedCount() const
{
    int n = 0;
    bool inSkip = false;
    for (auto& m : markers)
        if (inRange (*this, m.pos))
        {
            n += m.skip && ! inSkip ? 1 : 0;
            inSkip = m.skip;
        }
    return n;
}

std::vector<int> Chop::skippedRun (int marker) const
{
    if (marker < 0 || marker >= (int) markers.size() || ! markers[(size_t) marker].skip)
        return {};
    if (! inRange (*this, markers[(size_t) marker].pos))
        return { marker };
    // markers are sorted, so the ones in the range sit together: back to the run's first, then on to its end
    int first = marker;
    while (first > 0 && markers[(size_t) first - 1].skip && inRange (*this, markers[(size_t) first - 1].pos))
        --first;
    std::vector<int> run;
    for (int i = first; i < (int) markers.size() && markers[(size_t) i].skip && inRange (*this, markers[(size_t) i].pos); ++i)
        run.push_back (i);
    return run;
}

// A run of skip markers is one part: markers added inside a skipped part keep it skipped, and it comes back whole
std::vector<Chop::Part> Chop::parts() const
{
    std::vector<Part> out;
    int slice = 0;
    for (int i = 0; i < (int) markers.size(); ++i)
    {
        const auto& m = markers[(size_t) i];
        if (! inRange (*this, m.pos) || (m.skip && ! out.empty() && out.back().skip))
            continue;
        if (! out.empty())
            out.back().end = m.pos;
        Part p;
        p.marker = i;
        p.start = p.end = m.pos;
        p.skip = m.skip;
        if (! m.skip)
        {
            p.slice = slice < sliceLimit ? slice : -1;
            ++slice;
        }
        out.push_back (p);
    }
    if (! out.empty())
        out.back().end = rangeEnd;
    return out;
}

int Chop::markerNear (int64_t pos, int64_t within) const
{
    int best = -1;
    int64_t bestDist = within + 1;
    for (int i = 0; i < (int) markers.size(); ++i)
    {
        const int64_t d = std::abs (markers[(size_t) i].pos - pos);
        if (d < bestDist)
        {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

int Chop::add (int64_t pos)
{
    if (pos < 0 || pos >= frames)
        return -1;
    auto it = std::lower_bound (markers.begin(), markers.end(), pos, [] (const Marker& m, int64_t p) { return m.pos < p; });
    if ((it != markers.end() && it->pos - pos < minGap) || (it != markers.begin() && pos - std::prev (it)->pos < minGap))
        return -1;
    Marker m;
    m.pos = m.origin = pos;
    if (it != markers.begin())
    {
        auto& before = *std::prev (it);
        m.s = before.s;  // the slice it splits
        // inside a skipped part the part stays skipped (a skipped marker left of the range has no part in it)
        m.skip = before.skip && (inRange (*this, before.pos) || ! inRange (*this, pos));
        // the split slice's end (trimmed or extended) is the new slice's now; the first half ends at the new marker
        m.endOffset = before.endOffset;
        before.endOffset = 0;
    }
    const auto added = markers.insert (it, m);  // insert first: it may reallocate, so begin() is read after it
    const int index = (int) std::distance (markers.begin(), added);
    clampEnds();
    return index;
}

void Chop::remove (int marker)
{
    if (marker < 0 || marker >= (int) markers.size())
        return;
    // the joined slice ends where the removed one did (a skip marker's part had no end of its own)
    if (marker > 0 && ! markers[(size_t) marker].skip)
        markers[(size_t) marker - 1].endOffset = markers[(size_t) marker].endOffset;
    markers.erase (markers.begin() + marker);
    clampEnds();
}

int Chop::move (int marker, int64_t pos)
{
    if (marker < 0 || marker >= (int) markers.size())
        return -1;
    const int64_t lo = marker > 0 ? markers[(size_t) marker - 1].pos + minGap : 0;
    const int64_t hi = marker + 1 < (int) markers.size() ? markers[(size_t) marker + 1].pos - minGap : frames - 1;
    if (hi >= lo)
    {
        auto& m = markers[(size_t) marker];
        m.pos = std::clamp (pos, lo, hi);
        m.origin = m.pos;  // a marker dragged by hand is where the hand placed it: its start knob reads 0 again
    }
    clampEnds();
    return marker;
}

namespace
{
// a skipped part keeps both its ends: re-chopping must not move what the user took out
bool stays (const Chop& c, size_t i)
{
    const auto& m = c.markers;
    return m[i].locked || m[i].skip || (i > 0 && m[i - 1].skip && inRange (c, m[i - 1].pos));
}
} // namespace

std::vector<int64_t> Chop::staying() const
{
    std::vector<int64_t> out;
    for (size_t i = 0; i < markers.size(); ++i)
        if (stays (*this, i))
            out.push_back (markers[i].pos);
    return out;
}

void Chop::replaceUnlocked (std::vector<int64_t> positions)
{
    std::vector<Marker> old;
    for (size_t i = 0; i < markers.size(); ++i)
        if (stays (*this, i))
            old.push_back (markers[i]);
    const auto stayCount = old.size();
    for (size_t i = 0; i < markers.size(); ++i)
        if (! stays (*this, i))
            old.push_back (markers[i]);
    markers.assign (old.begin(), old.begin() + (std::ptrdiff_t) stayCount);
    const size_t stayed = markers.size();
    int slices = 0;
    for (auto& m : markers)
        slices += kept (*this, m) ? 1 : 0;
    // the slice budget is spent on positions that become slices: one inside a skipped part costs nothing, so a
    // skipped count-in leaves its share to the rest of the range
    for (int64_t p : positions)
    {
        if (p < 0 || p >= frames || (inRange (*this, p) && slices >= sliceLimit))
            continue;
        bool clash = false;
        for (auto& m : markers)
            clash = clash || std::abs (m.pos - p) < minGap;
        if (clash)
            continue;
        // inside a skipped part in the range: dropped (new markers never land inside one, so the markers that
        // stayed alone say where the parts are)
        int before = -1;
        for (size_t i = 0; i < stayed && markers[i].pos <= p; ++i)
            before = (int) i;
        if (before >= 0 && markers[(size_t) before].skip && inRange (*this, markers[(size_t) before].pos))
            continue;
        Marker m;
        m.pos = p;
        for (auto& o : old)
            if (o.pos == p)
                m.s = o.s;
        markers.push_back (m);
        slices += inRange (*this, p) ? 1 : 0;
    }
    std::sort (markers.begin(), markers.end(), [] (const Marker& a, const Marker& b) { return a.pos < b.pos; });
    // a new chop: every start where the chop puts it, every end at the next marker (the markers that stayed too)
    for (auto& m : markers)
    {
        m.origin = m.pos;
        m.endOffset = 0;
    }
}

void Chop::setRange (int64_t start, int64_t end)
{
    if (frames <= 0)
    {
        rangeStart = rangeEnd = 0;  // no sample
        return;
    }
    rangeStart = std::clamp<int64_t> (start, 0, frames - 1);
    rangeEnd = std::clamp<int64_t> (end, rangeStart + 1, frames);
    clampEnds();
}

void Chop::reset (int64_t sampleFrames, double rate)
{
    markers.clear();
    frames = std::max<int64_t> (0, sampleFrames);
    sampleRate = rate > 0.0 && std::isfinite (rate) ? rate : 0.0;
    rangeStart = 0;
    rangeEnd = frames;
}

// a slice ends at least minLen after its start (or at its next marker, when the markers sit closer than that: a
// slice nobody trimmed stays as it is) and at most at the range's end
void Chop::clampEnds()
{
    const int64_t shortest = minLen();
    for (size_t i = 0; i < markers.size(); ++i)
    {
        auto& m = markers[i];
        if (! kept (*this, m))
            continue;
        int64_t next = rangeEnd;
        for (size_t j = i + 1; j < markers.size(); ++j)
            if (inRange (*this, markers[j].pos))
            {
                next = markers[j].pos;
                break;
            }
        const int64_t lo = std::min (next, m.pos + shortest), hi = std::min (rangeEnd, frames);
        m.endOffset = std::clamp (next + m.endOffset, lo, std::max (lo, hi)) - next;
    }
}

// "flipper-chop 3 <frames> <rangeStart> <rangeEnd> <method> <sensitivity> <beats>" then one line per marker:
// "<pos> <locked> <tune> <reverse> <level> <attack> <release> <skip> <start offset> <end offset>" (the offsets in
// frames: pos - origin, and the slice's end from its next marker). Version 1 (0.2.0, 0.2.1) had no skip field;
// 0.2.1 reads version 2 and ignores the field (it plays a skipped part as a slice); 0.4.x reads version 3 as 2 (the
// starts where they were moved to, the ends at the next marker).
// 0.5.0's dice: the head goes on with "<seed> <chaos>" (the last roll's) once the die has been rolled; method 4 is
// dice. An older flipper reads the head's first eight words only and takes method 4 as a hand-made chop.
// 0.5.0 step 7: a marker whose pad has its own scratch pattern goes on with "<pattern>" (0 .. 7, flipper/Scratch.h);
// The header can also end in "<split count> <split selected>", following the seed and chaos.
// Without a scratch pattern the pad takes the record row's pick. An older flipper reads the first ten fields only.
juce::String Chop::toString() const
{
    juce::String t;
    t << "flipper-chop 3 " << frames << " " << rangeStart << " " << rangeEnd << " " << (int) method << " "
      << juce::String (sensitivity, 3) << " " << juce::String (beats, 3);
    if (method == ChopMethod::dice || seed != 0 || splitGrid || splitCount != 16)
        t << " " << juce::String ((juce::int64) seed) << " " << juce::String (chaos, 2);
    if (splitGrid || splitCount != 16)
        t << " " << splitCount << " " << (splitGrid ? 1 : 0);
    for (auto& m : markers)
    {
        t << "\n" << m.pos << " " << (m.locked ? 1 : 0) << " " << m.s.tune << " " << (m.s.reverse ? 1 : 0) << " "
          << juce::String (m.s.level, 1) << " " << juce::String (m.s.attack, 1) << " " << juce::String (m.s.release, 1) << " "
          << (m.skip ? 1 : 0) << " " << (m.pos - m.origin) << " " << m.endOffset;
        const bool hasFilter = std::abs (m.s.filter) >= 0.001f;
        if (m.s.scratch >= 0 || hasFilter)
            t << " " << (m.s.scratch >= 0 ? juce::String (m.s.scratch) : juce::String ("-"));
        if (hasFilter)
            t << " " << juce::String (m.s.filter, 3);
    }
    return t;
}

Chop Chop::fromString (const juce::String& text, int64_t sampleFrames, double rate)
{
    Chop c;
    c.reset (sampleFrames, rate);
    auto lines = juce::StringArray::fromLines (text);
    if (lines.isEmpty())
        return c;
    auto head = juce::StringArray::fromTokens (lines[0], " ", "");
    if (head.size() < 8 || head[0] != "flipper-chop" || head[2].getLargeIntValue() != sampleFrames)
        return c;  // another sample (or none): start over
    const int version = head[1].getIntValue();  // a newer version: the fields this one knows
    c.method = (ChopMethod) juce::jlimit (0, (int) ChopMethod::dice, head[5].getIntValue());
    c.sensitivity = juce::jlimit (0.0, 1.0, head[6].getDoubleValue());
    c.beats = juce::jlimit (0.25, 4.0, head[7].getDoubleValue());
    if (head.size() >= 10)
    {
        c.seed = (uint32_t) juce::jlimit<juce::int64> (0, 0xffffffffLL, head[8].getLargeIntValue());
        const double chaos = head[9].getDoubleValue();
        c.chaos = std::isfinite (chaos) ? juce::jlimit (0.0, 1.0, chaos) : 0.0;
    }
    if (head.size() >= 12)
    {
        c.splitCount = juce::jlimit (1, maxSlices, head[10].getIntValue());
        c.splitGrid = head[11].getIntValue() != 0;
    }
    for (int i = 1; i < lines.size(); ++i)
    {
        auto f = juce::StringArray::fromTokens (lines[i], " ", "");
        if (f.size() < 7)
            continue;
        Marker m;
        m.pos = f[0].getLargeIntValue();
        m.locked = f[1].getIntValue() != 0;
        m.s.tune = juce::jlimit (-2400, 2400, f[2].getIntValue());
        m.s.reverse = f[3].getIntValue() != 0;
        m.s.level = juce::jlimit (-60.0f, 12.0f, f[4].getFloatValue());
        m.s.attack = juce::jlimit (0.0f, 2000.0f, f[5].getFloatValue());
        m.s.release = juce::jlimit (0.0f, 5000.0f, f[6].getFloatValue());
        m.skip = version >= 2 && f.size() >= 8 && f[7].getIntValue() != 0;
        m.origin = m.pos;
        if (version >= 3 && f.size() >= 10)
        {
            m.origin = std::clamp<int64_t> (m.pos - f[8].getLargeIntValue(), 0, std::max<int64_t> (0, sampleFrames - 1));
            m.endOffset = std::clamp<int64_t> (f[9].getLargeIntValue(), -sampleFrames, sampleFrames);
        }
        if (version >= 3 && f.size() >= 11)
        {
            // (a shape a newer flipper added, or anything but a number: the record row's pick)
            const int shape = f[10].containsOnly ("0123456789") ? f[10].getIntValue() : -1;
            m.s.scratch = shape >= 0 && shape < flipper::scratch::numShapes ? shape : -1;
        }
        if (version >= 3 && f.size() >= 12)
        {
            const float fv = f[11].getFloatValue();
            m.s.filter = std::isfinite (fv) ? juce::jlimit (-1.0f, 1.0f, fv) : 0.0f;
        }
        if (m.pos < 0 || m.pos >= sampleFrames || (! c.markers.empty() && m.pos - c.markers.back().pos < minGap))
            continue;  // damaged or out of order: dropped
        c.markers.push_back (m);
    }
    c.setRange (head[3].getLargeIntValue(), head[4].getLargeIntValue());  // (and every end inside its limits)
    return c;
}

SliceTable makeTable (const Chop& c)
{
    SliceTable t;
    t.frames = c.frames;
    t.rangeStart = c.rangeStart;
    t.rangeEnd = c.rangeEnd;
    t.minLen = c.minLen();
    t.sampleRate = c.sampleRate;
    t.count = c.sliceCount();
    for (int k = 0; k < t.count; ++k)
    {
        const int mi = c.markerOfSlice (k);
        const auto& m = c.markers[(size_t) mi];
        auto& s = t.slices[(size_t) k];
        s.start = m.pos;
        s.origin = m.origin;
        s.next = c.rangeEnd;
        s.nextOrigin = c.rangeEnd;
        for (size_t j = (size_t) mi + 1; j < c.markers.size(); ++j)
            if (inRange (c, c.markers[j].pos))
            {
                s.next = c.markers[j].pos;
                s.nextOrigin = c.markers[j].origin;
                s.nextIsSlice = ! c.markers[j].skip && k + 1 < Chop::maxSlices ? 1 : 0;
                break;
            }
        s.end = std::clamp (s.next + m.endOffset, std::min (s.next, s.start + 1), std::max (s.next, c.rangeEnd));
        s.prev = mi > 0 && inRange (c, c.markers[(size_t) mi - 1].pos) ? c.markers[(size_t) mi - 1].pos : -1;
        s.tune = m.s.tune;
        s.reverse = m.s.reverse ? 1 : 0;
        s.level = m.s.level;
        s.attack = m.s.attack;
        s.release = m.s.release;
        s.scratch = (int8_t) std::clamp (m.s.scratch, -1, flipper::scratch::numShapes - 1);
        s.filter = std::isfinite (m.s.filter) ? juce::jlimit (-1.0f, 1.0f, m.s.filter) : 0.0f;
    }
    return t;
}

void applyTable (Chop& c, const SliceTable& t)
{
    if (t.count != c.sliceCount() || t.frames != c.frames)
        return;
    std::array<int, Chop::maxSlices> mk {};
    for (int k = 0; k < t.count; ++k)
        mk[(size_t) k] = c.markerOfSlice (k);
    for (int k = 0; k < t.count; ++k)
    {
        auto& m = c.markers[(size_t) mk[(size_t) k]];
        const auto& s = t.slices[(size_t) k];
        m.pos = s.start;
        m.s.tune = s.tune;
        m.s.reverse = s.reverse != 0;
        m.s.level = s.level;
        m.s.attack = s.attack;
        m.s.release = s.release;
        m.s.scratch = s.scratch;
        m.s.filter = s.filter;
    }
    for (int k = 0; k < t.count; ++k)
        c.markers[(size_t) mk[(size_t) k]].endOffset = t.slices[(size_t) k].end - c.sliceEnd (k);
}

namespace trim
{
int64_t clampStart (const SliceTable& t, int k, int64_t pos)
{
    if (k < 0 || k >= t.count)
        return pos;
    const auto& s = t.slices[(size_t) k];
    int64_t lo = t.rangeStart, hi = std::min (s.next, s.end) - t.minLen;
    if (s.prev >= 0)
        lo = std::max (lo, s.prev + t.minLen);  // the part before it keeps minLen too
    if (k > 0 && t.slices[(size_t) k - 1].next == s.start)
    {
        // the slice before it ends here, plus its own end offset: that end stays minLen after its start, in the range
        const auto& p = t.slices[(size_t) k - 1];
        const int64_t e = p.end - p.next;
        lo = std::max (lo, p.start + t.minLen - e);
        hi = std::min (hi, t.rangeEnd - e);
    }
    hi = std::min (hi, t.frames - 1);
    lo = std::min (lo, s.start);  // where it is now is always allowed (markers closer than minLen)
    hi = std::max (hi, s.start);
    return std::clamp (pos, lo, hi);
}

int64_t clampEnd (const SliceTable& t, int k, int64_t end)
{
    if (k < 0 || k >= t.count)
        return end;
    const auto& s = t.slices[(size_t) k];
    int64_t lo = std::min (s.next, s.start + t.minLen), hi = std::min (t.rangeEnd, t.frames);
    lo = std::min (lo, s.end);
    hi = std::max (hi, s.end);
    return std::clamp (end, lo, hi);
}

void moveStart (SliceTable& t, int k, int64_t pos)
{
    if (k < 0 || k >= t.count)
        return;
    auto& s = t.slices[(size_t) k];
    const int64_t old = s.start, to = clampStart (t, k, pos), d = to - old;
    if (d == 0)
        return;
    s.start = to;
    if (k > 0 && t.slices[(size_t) k - 1].next == old)
    {
        auto& p = t.slices[(size_t) k - 1];
        p.next = to;
        p.end += d;  // its end offset stays: its end moves with the marker
    }
    if (k + 1 < t.count && t.slices[(size_t) k + 1].prev == old)
        t.slices[(size_t) k + 1].prev = to;
}

void moveEnd (SliceTable& t, int k, int64_t end, bool linked)
{
    if (k < 0 || k >= t.count)
        return;
    auto& s = t.slices[(size_t) k];
    if (linked && s.nextIsSlice != 0 && k + 1 < t.count && t.slices[(size_t) k + 1].start == s.next)
    {
        moveStart (t, k + 1, end - (s.end - s.next));  // the next slice's start, and this end with it
        return;
    }
    s.end = clampEnd (t, k, end);
}

int64_t zeroCrossing (const float* const* channels, int numChannels, int64_t frames, int64_t pos, int64_t window)
{
    return flipper::slicer::zeroCrossing (channels, numChannels, frames, pos, window);  // the engine's (the dice's too)
}
} // namespace trim
} // namespace flipperplug
