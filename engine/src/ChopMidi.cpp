// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/ChopMidi.h"

#include <algorithm>
#include <cmath>

namespace flipper::chopmidi
{
namespace
{
bool usable (double v) { return std::isfinite (v) && v > 0.0; }

void put16 (std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back ((uint8_t) (v >> 8));
    out.push_back ((uint8_t) v);
}

void put32 (std::vector<uint8_t>& out, uint32_t v)
{
    put16 (out, v >> 16);
    put16 (out, v & 0xffff);
}

// a variable-length quantity: 7 bits a byte, the high bit set on every byte but the last
void putVarLen (std::vector<uint8_t>& out, uint32_t v)
{
    uint8_t bytes[5];
    int n = 0;
    do
    {
        bytes[n++] = (uint8_t) (v & 0x7f);
        v >>= 7;
    } while (v != 0 && n < 5);
    while (n > 0)
    {
        const uint8_t b = bytes[--n];
        out.push_back (n > 0 ? (uint8_t) (b | 0x80) : b);
    }
}

struct Event
{
    int64_t tick = 0;
    int order = 0;  // at the same tick: the meta events, then note-offs, then note-ons
    std::vector<uint8_t> bytes;
};
} // namespace

Timing timing (const SampleInfo& s, double hostBpm)
{
    const auto r = resolve (PadParams {}, s, hostBpm);  // the whole sample, as the loop plays
    const double own = resultBpm (s, r);                // its tempo as it plays (0: none)
    Timing t;
    t.tempo = usable (hostBpm) ? hostBpm : (usable (own) ? own : fallbackTempo);
    t.beatsPerSecond = t.tempo / (60.0 * (usable (r.ratio) ? r.ratio : 1.0));
    return t;
}

int64_t ticksAt (const Clip& c, int64_t frame)
{
    const double rate = usable (c.sampleRate) ? c.sampleRate : 48000.0;
    const double bps = usable (c.timing.beatsPerSecond) ? c.timing.beatsPerSecond : 2.0;
    const double ticks = (double) (frame - c.rangeStart) / rate * bps * (double) ticksPerBeat;
    return std::isfinite (ticks) ? (int64_t) std::llround (std::clamp (ticks, -1.0e12, 1.0e12)) : 0;
}

namespace
{
constexpr bool white[12] { true, false, true, false, true, true, false, true, false, true, false, true };
} // namespace

int whiteKeyNote (int firstNote, int pad)
{
    int note = firstNote;
    for (int k = 0; k < pad; ++k)
        do
            ++note;
        while (! white[((note % 12) + 12) % 12]);
    return note;
}

int whiteKeyPad (int firstNote, int note)
{
    if (note < firstNote || ! white[((note % 12) + 12) % 12])
        return -1;
    int pad = 0;
    for (int n = firstNote + 1; n <= note; ++n)
        pad += white[((n % 12) + 12) % 12] ? 1 : 0;
    return pad;
}

namespace
{
bool usable (int note, bool whiteKeys, int skipFrom, int skipTo)
{
    return (! whiteKeys || white[((note % 12) + 12) % 12]) && ! (skipFrom >= 0 && note >= skipFrom && note < skipTo);
}
} // namespace

int keyOfPad (int firstNote, bool whiteKeys, int skipFrom, int skipTo, int pad)
{
    if (skipFrom < 0 || skipTo <= skipFrom)
        return whiteKeys ? whiteKeyNote (firstNote, pad) : firstNote + pad;
    int note = firstNote;
    // pad 1 on the first key (as whiteKeyNote has it), unless the run takes it
    if (skipFrom >= 0 && note >= skipFrom && note < skipTo)
        do
            ++note;
        while (! usable (note, whiteKeys, skipFrom, skipTo) && note < 400);
    for (int k = 0; k < pad && note < 400; ++k)
        do
            ++note;
        while (! usable (note, whiteKeys, skipFrom, skipTo) && note < 400);
    return note;
}

int padOfKey (int firstNote, bool whiteKeys, int skipFrom, int skipTo, int note)
{
    if (skipFrom < 0 || skipTo <= skipFrom)
        return whiteKeys ? whiteKeyPad (firstNote, note) : (note >= firstNote ? note - firstNote : -1);
    if (note < firstNote || (note >= skipFrom && note < skipTo) || (whiteKeys && ! white[((note % 12) + 12) % 12]))
        return -1;
    int pad = 0;
    for (int k = keyOfPad (firstNote, whiteKeys, skipFrom, skipTo, 0); k < note; ++pad)
        do
            ++k;
        while (! usable (k, whiteKeys, skipFrom, skipTo) && k < 400);
    return keyOfPad (firstNote, whiteKeys, skipFrom, skipTo, pad) == note ? pad : -1;
}

std::vector<Note> notes (const Clip& c)
{
    std::vector<Note> out;
    for (size_t n = 0; n < c.slices.size(); ++n)
    {
        const int note = keyOfPad (c.firstNote, c.whiteKeys, c.skipFrom, c.skipTo, (int) n);
        if (note < 0 || note > 127)
            continue;
        const auto& s = c.slices[n];
        Note x;
        x.note = note;
        x.on = std::max<int64_t> (0, ticksAt (c, s.start));
        x.off = std::max (x.on + 1, ticksAt (c, s.stop));
        out.push_back (x);
    }
    return out;
}

int64_t length (const Clip& c)
{
    int64_t end = std::max<int64_t> (0, ticksAt (c, c.rangeEnd));
    for (const auto& n : notes (c))
        end = std::max (end, n.off);
    return end;
}

std::vector<uint8_t> write (const Clip& c)
{
    std::vector<Event> events;
    auto meta = [&events] (uint8_t type, std::vector<uint8_t> data) {
        Event e;
        e.bytes = { 0xff, type };
        putVarLen (e.bytes, (uint32_t) data.size());
        e.bytes.insert (e.bytes.end(), data.begin(), data.end());
        events.push_back (std::move (e));
    };
    if (! c.name.empty())
        meta (0x03, std::vector<uint8_t> (c.name.begin(), c.name.end()));  // the track's name
    const double tempo = usable (c.timing.tempo) ? c.timing.tempo : fallbackTempo;
    const auto micros = (uint32_t) std::clamp<double> (std::round (60.0e6 / tempo), 1.0, (double) 0xffffff);
    meta (0x51, { (uint8_t) (micros >> 16), (uint8_t) (micros >> 8), (uint8_t) micros });
    meta (0x58, { 4, 2, 24, 8 });  // 4/4, a click every quarter, eight 32nds a quarter
    for (const auto& n : notes (c))
    {
        events.push_back ({ n.on, 2, { 0x90, (uint8_t) n.note, (uint8_t) velocity } });
        events.push_back ({ n.off, 1, { 0x80, (uint8_t) n.note, 64 } });
    }
    std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b) {
        return a.tick != b.tick ? a.tick < b.tick : a.order < b.order;
    });

    std::vector<uint8_t> track;
    int64_t at = 0;
    for (const auto& e : events)
    {
        putVarLen (track, (uint32_t) std::clamp<int64_t> (e.tick - at, 0, 0x0fffffff));
        at = std::max (at, e.tick);
        track.insert (track.end(), e.bytes.begin(), e.bytes.end());
    }
    putVarLen (track, (uint32_t) std::clamp<int64_t> (length (c) - at, 0, 0x0fffffff));
    track.insert (track.end(), { 0xff, 0x2f, 0x00 });  // the end of the track: the range's end

    std::vector<uint8_t> out { 'M', 'T', 'h', 'd' };
    put32 (out, 6);
    put16 (out, 0);  // format 0: one track
    put16 (out, 1);
    put16 (out, (uint32_t) ticksPerBeat);
    out.insert (out.end(), { 'M', 'T', 'r', 'k' });
    put32 (out, (uint32_t) track.size());
    out.insert (out.end(), track.begin(), track.end());
    return out;
}
} // namespace flipper::chopmidi
