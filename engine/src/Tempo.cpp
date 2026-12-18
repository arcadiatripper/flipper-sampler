// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "flipper/Tempo.h"
#include "flipper/Slicer.h"

#include <regex>

namespace flipper::tempo
{
namespace
{
constexpr int barCounts[] { 1, 2, 4, 8, 16 };
constexpr double lo = 60.0, hi = 200.0;

double prior (double bpm)
{
    // log-normal bump centred near 105 BPM, wide enough that 70 and 150 still score well
    const double z = std::log2 (bpm / 105.0) / 0.6;
    return std::exp (-0.5 * z * z);
}

double gridScore (const std::vector<double>& flux, double sr, int64_t frames, double bpm)
{
    const double step = 60.0 / bpm / 2.0 * sr;  // 8th note in samples
    double on = 0.0, off = 0.0;
    int nOn = 0, nOff = 0;
    for (size_t i = 0; i < flux.size(); ++i)
    {
        const double t = (double) ((int64_t) i * slicer::hop - slicer::fftSize / 2);
        if (t < 0 || t >= (double) frames)
            continue;
        const double phase = std::fmod (t, step) / step;  // t >= 0 here, so fmod matches Python's %
        if (std::min (phase, 1.0 - phase) < 0.08)
        {
            on += flux[i];
            ++nOn;
        }
        if (std::abs (phase - 0.5) < 0.2)
        {
            off += flux[i];
            ++nOff;
        }
    }
    if (nOn == 0 || nOff == 0)
        return 0.0;
    return on / nOn - off / nOff;
}

std::string lower (std::string s)
{
    for (auto& ch : s)
        if (ch >= 'A' && ch <= 'Z')
            ch = (char) (ch - 'A' + 'a');
    return s;
}
} // namespace

std::vector<Candidate> candidates (int64_t frames, double sr, int beatsPerBar)
{
    std::vector<Candidate> out;
    if (frames <= 0 || sr <= 0)
        return out;
    const double secs = (double) frames / sr;
    for (int bars : barCounts)
    {
        const double bpm = 60.0 * bars * beatsPerBar / secs;
        if (bpm >= lo && bpm <= hi)
            out.push_back ({ bpm, bars, 0.0 });
    }
    return out;
}

std::vector<Candidate> estimateFrom (int64_t frames, double sr, std::vector<double> flux, int beatsPerBar)
{
    auto cands = candidates (frames, sr, beatsPerBar);
    if (cands.empty())
        return cands;
    double peak = 0.0;
    for (double v : flux)
        peak = std::max (peak, v);
    if (peak > 0)
        for (auto& v : flux)
            v /= peak;
    for (auto& c : cands)
        c.score = (std::max (gridScore (flux, sr, frames, c.bpm), 0.0) + 1e-3) * prior (c.bpm);
    std::stable_sort (cands.begin(), cands.end(), [] (const Candidate& a, const Candidate& b) { return a.score > b.score; });
    return cands;
}

std::vector<Candidate> estimate (const Audio& x, int beatsPerBar)
{
    if (candidates (x.frames(), x.sampleRate, beatsPerBar).empty())
        return {};
    return estimateFrom (x.frames(), x.sampleRate, slicer::novelty (slicer::mono (x)), beatsPerBar);
}

double bpmFromName (const std::string& fileName)
{
    auto name = lower (fileName);
    if (auto dot = name.find_last_of ('.'); dot != std::string::npos && name.size() - dot <= 5)
        name = name.substr (0, dot);
    std::smatch m;
    static const std::regex written (R"((\d{2,3}(?:\.\d+)?)\s*-?\s*bpm|bpm\s*-?\s*(\d{2,3}(?:\.\d+)?))");
    if (std::regex_search (name, m, written))
    {
        const double v = std::stod (m[1].matched ? m[1].str() : m[2].str());
        if (v >= 40 && v <= 300)
            return v;
    }
    // sample-pack style: a bare number between separators, e.g. "hurrylove_93_D" or "loop 120 Cm"
    static const std::regex bare (R"((?:^|[\s_\-\(\[])(\d{2,3})(?=$|[\s_\-\)\]]))");
    for (auto it = std::sregex_iterator (name.begin(), name.end(), bare); it != std::sregex_iterator(); ++it)
    {
        const double v = std::stod ((*it)[1].str());
        if (v >= 60 && v <= 200)
            return v;
    }
    return 0.0;
}

bool guessLoop (int64_t frames, double sr, const std::string& fileName)
{
    const auto low = lower (fileName);
    static const std::regex loopWords (R"(loop|\d{2,3}\s*-?\s*bpm|bpm\s*-?\s*\d{2,3})");
    if (std::regex_search (low, loopWords))
        return true;
    for (const char* w : { "one shot", "oneshot", "one-shot", "one_shot", "hit", "kick", "snare", "clap", "stab" })
        if (low.find (w) != std::string::npos)
            return false;
    if (sr <= 0 || (double) frames / sr < 1.5)
        return false;
    return ! candidates (frames, sr).empty();
}

bool guessDrums (const std::string& path)
{
    auto p = lower (path);
    for (auto& ch : p)
        if (ch == '_')
            ch = ' ';
        else if (ch == '\\')
            ch = '/';
    // last three path parts: the file and its two parent folders
    std::vector<std::string> parts;
    size_t start = 0;
    for (size_t i = 0; i <= p.size(); ++i)
        if (i == p.size() || p[i] == '/')
        {
            parts.push_back (p.substr (start, i - start));
            start = i + 1;
        }
    std::string tail;
    for (size_t i = parts.size() >= 3 ? parts.size() - 3 : 0; i < parts.size(); ++i)
        tail += (tail.empty() ? "" : " ") + parts[i];
    static const std::regex drumWords (
        "drum|break|perc|groove|top ?loop|tops|hi-?hats?|\\bhats?\\b|kick|snare|shaker|clap|cymbal|\\brides?\\b"
        "|\\brim|\\btoms?\\b|conga|bongo|tamb|\xEB\x93\x9C\xEB\x9F\xBC|\xEB\xB8\x8C\xEB\xA0\x88\xEC\x9D\xB4\xED\x81\xAC"  // 드럼|브레이크
        // the same words decomposed (NFD): macOS hands Finder's names over this way
        "|\xE1\x84\x83\xE1\x85\xB3\xE1\x84\x85\xE1\x85\xA5\xE1\x86\xB7"
        "|\xE1\x84\x87\xE1\x85\xB3\xE1\x84\x85\xE1\x85\xA6\xE1\x84\x8B\xE1\x85\xB5\xE1\x84\x8F\xE1\x85\xB3");
    return std::regex_search (tail, drumWords);
}
} // namespace flipper::tempo
