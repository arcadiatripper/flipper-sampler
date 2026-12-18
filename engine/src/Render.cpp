// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Render.h"
#include "flipper/Interp.h"

#include <numbers>

namespace flipper::render
{
std::vector<double> adsr (int64_t nHold, double sr, const PadParams& p)
{
    const int64_t a = std::max<int64_t> (1, (int64_t) (p.attack * sr));
    const int64_t d = (int64_t) (p.decay * sr);
    const int64_t r = std::max<int64_t> (1, (int64_t) (p.release * sr));
    std::vector<double> env;
    env.reserve ((size_t) (std::max<int64_t> (0, nHold) + r));
    for (int64_t t = 0; t < nHold; ++t)
    {
        double v;
        if (t < a)
            v = (double) t / (double) a;
        else if (t < a + d)
            v = 1.0 - (1.0 - p.sustain) * (double) (t - a) / (double) std::max<int64_t> (d, 1);
        else
            v = p.sustain;
        env.push_back (v);
    }
    const double last = nHold > 0 ? env.back() : 0.0;
    for (int64_t k = 1; k <= r; ++k)
        env.push_back (last * (1.0 - (double) k / (double) r));
    return env;
}

void keepAttack (const Audio& dry, Audio& wet, double seconds, double fade)
{
    const double sr = wet.sampleRate;
    const int64_t k = (int64_t) (seconds * sr), f = std::max<int64_t> (1, (int64_t) (fade * sr));
    const int64_t n = std::min ({ dry.frames(), wet.frames(), k + f });
    if (n <= f)
        return;
    for (int64_t i = 0; i < n; ++i)
    {
        // (0.7.0 loudness) an equal-gain crossfade: the dry and the stretch are the same sound at the seam (an equal-power
        // one lifted it 3 dB for the fade at every slice)
        double g = 1.0;
        if (i >= k + f)
            g = 0.0;
        else if (i >= k)
            g = 0.5 + 0.5 * std::cos (std::numbers::pi * (double) (i - k) / (double) f);
        const double h = 1.0 - g;
        for (int c = 0; c < wet.channels(); ++c)
        {
            auto& w = wet.data[(size_t) c][(size_t) i];
            w = (float) ((double) dry.channel (c)[i] * g + (double) w * h);
        }
    }
}

Audio attackAtKey (const Audio& seg, double semitones, double keepSeconds)
{
    if (semitones == 0.0)
        return seg;
    const double rate = std::pow (2.0, semitones / 12.0);
    const auto need = (int64_t) std::ceil ((keepSeconds + 0.01) * seg.sampleRate * rate) + 64;
    const Audio head = slice (seg, 0, std::min (need, seg.frames()));
    if (rate > interp::maxRate)  // (0.7.0 sweep) above +36 st too (it was kept at +36's pitch)
        return interp::readAny (head, rate, interp::readAnyLength (head.frames(), rate));
    return interp::repitch (head, rate);
}

Audio note (const Audio& sampleIn, const Note& nt, double holdSeconds)
{
    const double sr = sampleIn.sampleRate;
    const int64_t end = nt.end < 0 ? sampleIn.frames() : std::min (nt.end, sampleIn.frames());
    Audio seg = slice (sampleIn, nt.start, end, nt.pad.reverse);
    sanitize (seg);
    auto r = resolve (nt.pad, nt.info, nt.hostBpm, nt.transpose);
    const bool classic = nt.info.mode == Mode::classic;
    const double semis = classic ? r.semis : nt.info.semitones() + nt.pad.semitones() + nt.transpose;
    Audio bodyAudio;
    const bool repitch = classic || (r.ratio == 1.0 && semis == 0.0)
                         || (! nt.noShortcut && r.path == Resolved::Path::repitch);
    if (repitch)
        bodyAudio = r.ratio != 1.0 ? interp::repitch (seg, r.ratio) : seg;
    else
    {
        bodyAudio = stretch::render (seg, r.ratio, semis, nt.backend);
        if (nt.keepAttack > 0)
            keepAttack (attackAtKey (seg, semis, nt.keepAttack), bodyAudio, nt.keepAttack);
    }
    const bool loop = nt.pad.play == Play::loop;
    if (loop && holdSeconds >= 0 && bodyAudio.frames() > 0)
    {
        const auto need = (int64_t) (holdSeconds * sr);
        Audio tiled (bodyAudio.channels(), need, sr);
        for (int c = 0; c < bodyAudio.channels(); ++c)
            for (int64_t i = 0; i < need; ++i)
                tiled.data[(size_t) c][(size_t) i] = bodyAudio.data[(size_t) c][(size_t) (i % bodyAudio.frames())];
        bodyAudio = std::move (tiled);
    }
    const int64_t nHold = holdSeconds < 0 ? bodyAudio.frames() : std::min (bodyAudio.frames(), (int64_t) (holdSeconds * sr));
    const auto env = adsr (nHold, sr, nt.pad);
    Audio out (std::max (1, bodyAudio.channels()), (int64_t) env.size(), sr);
    for (int c = 0; c < bodyAudio.channels(); ++c)
        for (size_t i = 0; i < env.size(); ++i)
        {
            const double v = (int64_t) i < bodyAudio.frames() ? (double) bodyAudio.data[(size_t) c][i] : 0.0;
            out.data[(size_t) c][i] = (float) (v * env[i] * nt.pad.gain);
        }
    return out;
}

Audio bySlices (const Audio& seg, double speed, double semitones, const std::vector<int64_t>& hits, bool wrap,
                const std::atomic<bool>* cancel)
{
    const double sr = seg.sampleRate;
    const int64_t n = seg.frames();
    const int64_t m = (int64_t) std::nearbyint ((double) n / speed);
    Audio out (std::max (1, seg.channels()), m + (int64_t) sr, sr);
    PadParams p;
    p.attack = 0.001;
    p.release = 0.008;
    SampleInfo info;
    info.loop = false;
    info.key = semitones;
    info.speed = speed;
    info.sync = false;
    for (auto [a, b] : slicer::bounds (hits, n))
    {
        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
            return {};
        Note nt;
        nt.start = a;
        nt.end = b;
        nt.pad = p;
        nt.info = info;
        nt.backend = stretch::Backend::signalsmith;
        nt.keepAttack = drumKeepAttack;
        const double hold = (double) (b - a) / speed / sr;
        const Audio y = note (seg, nt, hold);
        const auto pos = (int64_t) std::nearbyint ((double) a / speed);
        for (int c = 0; c < out.channels(); ++c)
            for (int64_t i = 0; i < y.frames() && pos + i < out.frames(); ++i)
                out.data[(size_t) c][(size_t) (pos + i)] += y.channel (c)[i];
    }
    if (wrap && m > 0)  // a loop: the last slice's tail sounds again at the top
        for (int c = 0; c < out.channels(); ++c)
            for (int64_t i = m; i < out.frames(); ++i)
                out.data[(size_t) c][(size_t) ((i - m) % m)] += out.data[(size_t) c][(size_t) i];
    for (auto& ch : out.data)
        ch.resize ((size_t) m);
    return out;
}

Audio body (const Audio& sample, int64_t start, int64_t end, const Body& b, const std::vector<int64_t>& hitsInRegion,
             const std::atomic<bool>* cancel)
{
    start = std::clamp<int64_t> (start, 0, sample.frames());
    end = std::clamp<int64_t> (end, start, sample.frames());
    Audio seg = slice (sample, start, end, b.reverse);
    sanitize (seg);
    const int64_t n = seg.frames();
    if (n == 0)
        return seg;
    if (b.drums && ! b.reverse)
    {
        auto hits = hitsInRegion;
        if (hits.empty() || hits.front() > 0)  // whatever comes before the first hit is a slice too
            hits.insert (hits.begin(), 0);
        return bySlices (seg, b.speed, b.semitones, hits, b.loop, cancel);
    }
    const int64_t m = stretch::outputLength (n, b.speed);
    Audio in;
    int64_t pre = 0;
    if (b.loop)
    {
        // the region repeats: stretch three copies and keep the middle one, so both ends hear the wrap
        in = Audio (seg.channels(), 3 * n, seg.sampleRate);
        for (int c = 0; c < seg.channels(); ++c)
            for (int k = 0; k < 3; ++k)
                std::copy (seg.data[(size_t) c].begin(), seg.data[(size_t) c].end(), in.data[(size_t) c].begin() + (long) (k * n));
        pre = n;
    }
    else if (b.context > 0)
    {
        // the stretcher hears what is around the region (as in the listening rounds), then it is cut back
        const auto ctx = (int64_t) (b.context * sample.sampleRate);
        const int64_t before = std::min (ctx, b.reverse ? sample.frames() - end : start);
        const int64_t after = std::min (ctx, b.reverse ? start : sample.frames() - end);
        in = b.reverse ? slice (sample, start - after, end + before, true) : slice (sample, start - before, end + after);
        sanitize (in);
        pre = before;
    }
    else
        in = seg;
    Audio y = stretch::render (in, b.speed, b.semitones, b.backend, cancel);
    if (y.empty() && in.frames() > 0)
        return y;  // cancelled
    const auto from = pre > 0 ? (int64_t) std::nearbyint ((double) pre / b.speed) : 0;
    Audio out (std::max (1, y.channels()), m, seg.sampleRate);
    for (int c = 0; c < y.channels(); ++c)
        for (int64_t i = 0; i < m; ++i)
        {
            const int64_t j = from + i;
            out.data[(size_t) c][(size_t) i] = j < y.frames() ? y.data[(size_t) c][(size_t) j] : 0.0f;
        }
    return out;
}
} // namespace flipper::render
