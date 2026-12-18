// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT

#include "KitImport.h"
#include <cctype>
#include <functional>
#include <map>
#include <string_view>
#include <cstring>
#include <set>
#include <sstream>

namespace flipperplug::kitimport
{
namespace
{
const juce::StringArray& audioExtensions()
{
    static const juce::StringArray exts { "wav", "wave", "aif", "aiff", "flac", "mp3", "ogg", "m4a", "caf", "opus" };
    return exts;
}

bool isAudio (const juce::File& f)
{
    return f.existsAsFile() && audioExtensions().contains (f.getFileExtension().trimCharactersAtStart (".").toLowerCase());
}

juce::Array<juce::File> audioIn (const juce::File& folder)
{
    juce::Array<juce::File> out;
    for (const auto& e : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFiles))
        if (isAudio (e.getFile()) && ! e.getFile().getFileName().startsWithChar ('.'))
            out.add (e.getFile());
    return out;
}

// a sample the kit names that is not where it says: the same name next to the kit, or in a folder under it (kits
// moved from another computer keep their folders, not their paths). The folder is listed once per kit
struct Near
{
    explicit Near (const juce::File& f) : folder (f) {}
    juce::File find (const juce::File& named)
    {
        if (named.existsAsFile())
            return named;
        const auto name = named.getFileName().toLowerCase();
        if (name.isEmpty())
            return {};
        if (! listed)
        {
            listed = true;
            int looked = 0;
            for (const auto& e : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
            {
                if (++looked > 20000)
                    break;  // (a kit next to a whole library: not the whole disk)
                byName.emplace (e.getFile().getFileName().toLowerCase(), e.getFile());
            }
        }
        const auto it = byName.find (name);
        return it != byName.end() ? it->second : juce::File();
    }
    juce::File folder;
    bool listed = false;
    std::map<juce::String, juce::File> byName;
};

// --- a folder ---------------------------------------------------------------------------------------------------

Read readFolder (const juce::File& folder)
{
    Read r;
    auto files = audioIn (folder);
    sortForCells (files);
    // numbered 1 - 16 once each (a kit flipper wrote: "01 kick.wav", "05 clap.wav"): each on its own cell
    std::set<int> numbers;
    bool own = files.size() <= numCells;
    for (auto& f : files)
    {
        const auto n = f.getFileName().initialSectionContainingOnly ("0123456789");
        const int v = n.isNotEmpty() ? n.getIntValue() : 0;
        own = own && v >= 1 && v <= numCells && numbers.insert (v).second;
    }
    for (int i = 0; i < files.size(); ++i)
    {
        if ((int) r.pads.size() == numCells)
        {
            r.notes.add (files[i].getFileName() + "\t" + "only 16 cells: left out");
            continue;
        }
        Pad p;
        p.file = files[i];
        if (own)
            p.cell = files[i].getFileName().initialSectionContainingOnly ("0123456789").getIntValue() - 1;
        r.pads.push_back (p);
    }
    if (r.pads.empty())
        r.error = "no samples in that folder";
    return r;
}

// --- one WAV of 16 slices ---------------------------------------------------------------------------------------

Read readSlices (const juce::File& file)
{
    Read r;
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release(), true));
    if (reader == nullptr || reader->lengthInSamples <= 0)
    {
        r.error = "the kit could not be opened";
        return r;
    }
    const int64_t frames = reader->lengthInSamples;
    // its cue markers (as a sample editor sets them), else 16 equal parts
    std::set<int64_t> cues;
    const int n = reader->metadataValues.getValue ("NumCuePoints", "0").getIntValue();
    for (int i = 0; i < n; ++i)
        if (const auto at = reader->metadataValues.getValue ("Cue" + juce::String (i) + "Offset", "-1").getLargeIntValue(); at > 0 && at < frames)
            cues.insert (at);
    std::vector<int64_t> edges { 0 };
    if (! cues.empty())
        edges.insert (edges.end(), cues.begin(), cues.end());
    else
        for (int i = 1; i < numCells; ++i)
            edges.push_back (frames * i / numCells);
    edges.push_back (frames);
    const int slices = (int) edges.size() - 1;
    for (int i = 0; i < slices; ++i)
    {
        if (i == numCells)
        {
            r.notes.add (file.getFileName() + "\t" + "only 16 cells: the slices after 16 left out");
            break;
        }
        Pad p;
        p.file = file;
        p.start = edges[(size_t) i];
        p.end = edges[(size_t) i + 1];
        r.pads.push_back (p);
    }
    return r;
}

// --- SFZ ----------------------------------------------------------------------------------------------------------

using Opcodes = std::map<juce::String, juce::String>;

// the text without comments, its #define names put in and its #include files read in their place (bytes, one pass:
// an SFZ may be one line of megabytes)
std::string sfzText (const juce::File& file, std::map<std::string, std::string>& defines, int depth)
{
    const std::string text = file.loadFileAsString().toStdString();
    std::string plain;
    plain.reserve (text.size());
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/')
        {
            while (i < text.size() && text[i] != '\n')
                ++i;
            plain += '\n';
            continue;
        }
        if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '*')
        {
            const auto close = text.find ("*/", i + 2);
            if (close == std::string::npos)
                break;
            i = close + 1;
            plain += ' ';
            continue;
        }
        plain += text[i];
    }
    std::string out;
    out.reserve (plain.size());
    size_t at = 0;
    while (at < plain.size())
    {
        auto nl = plain.find ('\n', at);
        if (nl == std::string::npos)
            nl = plain.size();
        std::string line = plain.substr (at, nl - at);
        at = nl + 1;
        const auto first = line.find_first_not_of (" \t\r");
        if (first != std::string::npos && line.compare (first, 7, "#define") == 0)
        {
            std::istringstream in (line.substr (first + 7));
            std::string name, value;
            in >> name;
            std::getline (in, value);
            const auto v0 = value.find_first_not_of (" \t");
            const auto v1 = value.find_last_not_of (" \t\r");
            if (! name.empty() && name[0] == '$')
                defines[name] = v0 == std::string::npos ? std::string() : value.substr (v0, v1 - v0 + 1);
            continue;
        }
        if (first != std::string::npos && line.compare (first, 8, "#include") == 0)
        {
            const auto q0 = line.find ('"', first);
            const auto q1 = q0 == std::string::npos ? q0 : line.find ('"', q0 + 1);
            if (depth < 8 && q1 != std::string::npos && q1 > q0 + 1)
                out += sfzText (file.getParentDirectory().getChildFile (juce::String (line.substr (q0 + 1, q1 - q0 - 1)).replaceCharacter ('\\', '/')),
                                defines, depth + 1) + "\n";
            continue;
        }
        // the longest names first ($AB before $A)
        if (! defines.empty() && line.find ('$') != std::string::npos)
        {
            std::vector<std::pair<std::string, std::string>> byLength (defines.begin(), defines.end());
            std::sort (byLength.begin(), byLength.end(), [] (auto& x, auto& y) { return x.first.size() > y.first.size(); });
            for (auto& [k, v] : byLength)
                for (size_t pos = line.find (k); pos != std::string::npos; pos = line.find (k, pos + v.size()))
                    line.replace (pos, k.size(), v);
        }
        out += line;
        out += '\n';
    }
    return out;
}

struct Region
{
    Opcodes op;
};

// headers and opcodes in order: every region with what its control, global, master and group say (the nearest wins)
std::vector<Region> sfzRegions (const std::string& text, Opcodes& control)
{
    // (bytes: a juce::String's [] walks its UTF-8 from the start, and a converted GM bank runs to megabytes)
    auto isSpace = [] (char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    auto isWord = [] (char c) { return std::isalnum ((unsigned char) c) || c == '_' || c == '$'; };
    auto cut = [&] (size_t from, size_t to) { return juce::String (text.substr (from, to - from)).trim(); };
    std::vector<Region> regions;
    Opcodes global, master, group, region;
    juce::String header;
    bool inRegion = false;
    auto closeRegion = [&] {
        if (! inRegion)
            return;
        Region r;
        for (auto* level : { &global, &master, &group, &region })
            for (auto& [k, v] : *level)
                r.op[k] = v;
        regions.push_back (std::move (r));
        region.clear();
        inRegion = false;
    };
    auto target = [&] () -> Opcodes& {
        if (header == "control") return control;
        if (header == "global") return global;
        if (header == "master") return master;
        if (header == "group") return group;
        return region;
    };
    size_t i = 0;
    const size_t n = text.size();
    while (i < n)
    {
        const char c = text[i];
        if (isSpace (c))
        {
            ++i;
            continue;
        }
        if (c == '<')
        {
            const auto close = text.find ('>', i);
            if (close == std::string::npos)
                break;
            closeRegion();
            header = cut (i + 1, close).toLowerCase();
            if (header == "group")
                group.clear();
            else if (header == "master")
            {
                master.clear();
                group.clear();
            }
            else if (header == "global")
            {
                global.clear();
                master.clear();
                group.clear();
            }
            inRegion = header == "region";
            i = close + 1;
            continue;
        }
        // name=value; a value runs to the next "name=" or header (a sample's name may hold spaces)
        const auto eq = text.find ('=', i);
        if (eq == std::string::npos)
            break;
        const auto name = cut (i, eq).toLowerCase();
        size_t end = n;
        for (size_t k = eq + 1; k < n; ++k)
        {
            if (text[k] == '<')
            {
                end = k;
                break;
            }
            if (isSpace (text[k]))
            {
                size_t m = k;
                while (m < n && isSpace (text[m]))
                    ++m;
                size_t w = m;
                while (w < n && isWord (text[w]))
                    ++w;
                if (w > m && w < n && text[w] == '=')
                {
                    end = k;
                    break;
                }
                k = m - 1;
            }
        }
        const auto value = cut (eq + 1, end);
        if (name.isNotEmpty() && ! name.containsAnyOf (" \t\r\n"))
            target()[name] = value;
        i = end;
    }
    closeRegion();
    return regions;
}

double number (const Opcodes& op, const char* name, double otherwise)
{
    const auto it = op.find (name);
    if (it == op.end())
        return otherwise;
    const double v = it->second.getDoubleValue();
    return std::isfinite (v) ? v : otherwise;
}

bool has (const Opcodes& op, const char* name) { return op.find (name) != op.end(); }

int keyOf (const Opcodes& op, int noteOffset)
{
    auto get = [&] (const char* name) {
        const auto it = op.find (name);
        return it == op.end() ? -1 : sfzNote (it->second);
    };
    int k = get ("key");
    if (k < 0)
    {
        const int lo = get ("lokey"), hi = get ("hikey");
        if (lo >= 0 && (hi < 0 || hi == lo))
            k = lo;
        else if (lo >= 0 || hi >= 0)
            k = get ("pitch_keycenter") >= 0 ? get ("pitch_keycenter") : (lo >= 0 ? lo : hi);
    }
    if (k < 0)
        k = get ("pitch_keycenter");
    return k < 0 ? -1 : juce::jlimit (0, 127, k + noteOffset);
}

Read readSfz (const juce::File& file)
{
    Read r;
    std::map<std::string, std::string> defines;
    Opcodes control;
    const auto regions = sfzRegions (sfzText (file, defines, 0), control);
    const auto base = file.getParentDirectory();
    juce::String defaultPath = control.count ("default_path") ? control["default_path"].replaceCharacter ('\\', '/') : juce::String();
    const int noteOffset = (int) number (control, "note_offset", 0.0) + 12 * (int) number (control, "octave_offset", 0.0);
    // the pads: one per key, lowest key first; on a key, its loudest layer (the highest hivel), then its first
    // round robin; release triggers and regions without a sample left out
    struct Candidate
    {
        const Region* region;
        int key, hivel, seq, order;
    };
    std::map<int, Candidate> byKey;
    int order = 0;
    std::set<int> layered;
    for (const auto& reg : regions)
    {
        ++order;
        const auto& op = reg.op;
        if (! has (op, "sample"))
            continue;
        if (const auto t = op.find ("trigger"); t != op.end() && (t->second == "release" || t->second == "release_key"))
            continue;
        const int key = keyOf (op, noteOffset);
        if (key < 0)
            continue;
        Candidate c { &reg, key, (int) number (op, "hivel", 127.0), (int) number (op, "seq_position", 1.0), order };
        auto it = byKey.find (key);
        if (it == byKey.end())
            byKey.emplace (key, c);
        else
        {
            layered.insert (key);
            const auto& b = it->second;
            if (c.hivel > b.hivel || (c.hivel == b.hivel && c.seq < b.seq))
                it->second = c;
        }
    }
    if (byKey.empty())
    {
        r.error = "the kit could not be opened";
        return r;
    }
    // choke: a group and the group its off_by names cut one another in a cell choke group (flipper's choke is
    // both ways: a closed hi-hat cuts the open one, and the open one the closed); each linked set of two or more of
    // the kit's groups is one choke group (1 .. 4, in key order)
    std::map<int, int> parent;
    std::function<int (int)> root = [&] (int g) {
        if (! parent.count (g))
            parent[g] = g;
        return parent[g] == g ? g : parent[g] = root (parent[g]);
    };
    for (const auto& reg : regions)
        if (has (reg.op, "off_by") && has (reg.op, "group"))
        {
            const int a = (int) number (reg.op, "group", 0.0), b = (int) number (reg.op, "off_by", 0.0);
            if (a != 0 && b != 0 && a != b)
                parent[root (a)] = root (b);
        }
    std::map<int, int> members;
    for (const auto& [g, p] : parent)
        ++members[root (g)];
    std::map<int, int> chokeOfRoot;
    std::map<int, int> chokeOf;
    for (const auto& [key, c] : byKey)
    {
        const int g = (int) number (c.region->op, "group", 0.0);
        if (g == 0 || ! parent.count (g) || members[root (g)] < 2)
            continue;
        const int top = root (g);
        if (! chokeOfRoot.count (top) && chokeOfRoot.size() < (size_t) 4)
            chokeOfRoot[top] = (int) chokeOfRoot.size() + 1;
        if (chokeOfRoot.count (top))
            chokeOf[g] = chokeOfRoot[top];
    }
    Near near (base);
    int cells = 0;
    for (const auto& [key, c] : byKey)
    {
        const auto& op = c.region->op;
        const auto sampleName = op.at ("sample").replaceCharacter ('\\', '/');
        const auto named = juce::File::isAbsolutePath (sampleName) ? juce::File (sampleName) : base.getChildFile (defaultPath + sampleName);
        const auto shown = named.getFileName();
        if (cells == numCells)
        {
            r.notes.add (shown + "\t" + "only 16 cells: left out");
            continue;
        }
        const auto found = near.find (named);
        if (found == juce::File())
        {
            r.notes.add (shown + "\t" + "not found next to the kit");
            continue;
        }
        Pad p;
        p.file = found;
        p.start = std::max<int64_t> (0, (int64_t) number (op, "offset", 0.0));
        if (has (op, "end"))
        {
            const auto e = (int64_t) number (op, "end", -1.0);
            p.end = e > p.start ? e + 1 : -1;  // (SFZ's end is the last frame played)
        }
        p.volumeDb = (float) number (op, "volume", 0.0);
        if (has (op, "amplitude"))
        {
            const double a = number (op, "amplitude", 100.0);
            p.volumeDb += a > 0.0 ? (float) (20.0 * std::log10 (a / 100.0)) : -60.0f;
        }
        p.pan = (float) (number (op, "pan", 0.0) / 100.0);
        // pitch: transpose and tune, and how far its key is from the key it was sampled at when the kit says so
        double semis = number (op, "transpose", 0.0) + number (op, "tune", 0.0) / 100.0;
        if (has (op, "pitch_keycenter"))
            if (const int centre = sfzNote (op.at ("pitch_keycenter")); centre >= 0)
                semis += (key - noteOffset - centre) * number (op, "pitch_keytrack", 100.0) / 100.0;
        p.pitch = (float) semis;
        const int g = (int) number (op, "group", 0.0);
        p.choke = chokeOf.count (g) ? chokeOf[g] : 0;
        r.pads.push_back (p);
        ++cells;
        if (layered.count (key))
            r.notes.add (shown + "\t" + "layered: its loudest layer only");
    }
    if (r.pads.empty())
        r.error = "none of the kit's samples were found";
    return r;
}

// --- a Maschine group (.mxgrp) -------------------------------------------------------------------------------------
// Read as data only (flipper-notes/kits/MASCHINE_GROUP.md, outside the repo): its object archive holds each pad's
// sound as its name, then its modules; a sampler's zones each as a sample path relative to a library, that library's
// folder and its name. Strings are a size byte (1, 2), the length, the bytes. Each sound's first zone, in pad order.
// (0.7.1) Saved by Maschine 3: its values too (tune, start, end, volume, pan, choke), each found by the archive's object
// numbers (every object takes the next one) at the place a 3.7 save holds it, and taken only when the checks hold
// (each value written twice and the same, the end the sample's last frame, the pad's index in order); else the cell's
// default. Older saves place them elsewhere: samples only, as before

struct ArchiveString
{
    size_t at = 0, end = 0;  // where the size byte is; past the last byte
    std::string text;
};

// the length-prefixed string at i (or none)
bool stringAt (const juce::MemoryBlock& data, size_t i, ArchiveString& out)
{
    const auto* b = static_cast<const uint8_t*> (data.getData());
    const size_t n = data.getSize();
    if (i + 2 >= n || (b[i] != 1 && b[i] != 2))
        return false;
    const size_t size = b[i];
    if (i + 1 + size > n)
        return false;
    const size_t len = size == 1 ? b[i + 1] : (size_t) b[i + 1] | ((size_t) b[i + 2] << 8);
    const size_t from = i + 1 + size;
    if (len < 3 || len > 1024 || from + len > n)
        return false;
    for (size_t k = from; k < from + len; ++k)
        if (b[k] < 0x20 || b[k] == 0x7f)
            return false;  // (text only; UTF-8 bytes pass)
    out.at = i;
    out.end = from + len;
    out.text.assign (reinterpret_cast<const char*> (b + from), len);
    return true;
}

// the version of Maschine that saved it (its first UTF-16 tag "3.7.1.0" near the start); 0 when there is none
int maschineMajor (const juce::MemoryBlock& data)
{
    const auto* b = static_cast<const uint8_t*> (data.getData());
    const size_t n = std::min<size_t> (data.getSize(), 8192);
    for (size_t i = 0; i + 1 < n; ++i)
    {
        std::string t;
        size_t k = i;
        for (; k + 1 < n && b[k + 1] == 0 && (std::isdigit (b[k]) || b[k] == '.'); k += 2)
            t += (char) b[k];
        if (t.size() < 5)
            continue;
        int parts = 0, digits = 0;
        bool ok = std::isdigit ((unsigned char) t.front()) && std::isdigit ((unsigned char) t.back());
        for (char c : t)
        {
            if (c == '.')
            {
                ok = ok && digits > 0 && digits <= 2;
                ++parts;
                digits = 0;
            }
            else
                ++digits;
        }
        if (ok && (parts == 2 || parts == 3))
            return std::atoi (t.c_str());
        i = k;
    }
    return 0;
}

// the archive's objects: object k's number (size byte 1 .. 3, then it) at objects[k - 1]; found in order from the start
struct ArchiveObjects
{
    std::vector<std::pair<size_t, size_t>> at;  // where the number is; past it
    const uint8_t* b = nullptr;
    size_t size = 0;

    ArchiveObjects (const juce::MemoryBlock& data, size_t from)
        : b (static_cast<const uint8_t*> (data.getData())), size (data.getSize())
    {
        for (size_t p = from; p < size;)
        {
            const size_t k = b[p];
            if (k >= 1 && k <= 3 && p + 1 + k <= size)
            {
                size_t v = 0;
                for (size_t j = 0; j < k; ++j)
                    v |= (size_t) b[p + 1 + j] << (8 * j);
                if (v == at.size() + 1)
                {
                    at.emplace_back (p, p + 1 + k);
                    p += 1 + k;
                    continue;
                }
            }
            ++p;
        }
    }
    bool has (size_t id) const { return id >= 1 && id <= at.size(); }
    // the last object before a byte; 0 when none
    size_t before (size_t pos) const
    {
        const auto it = std::lower_bound (at.begin(), at.end(), pos, [] (const auto& a, size_t x) { return a.first < x; });
        return (size_t) (it - at.begin());
    }
    // the first object at or after a byte; 0 when none
    size_t from (size_t pos) const
    {
        const auto it = std::lower_bound (at.begin(), at.end(), pos, [] (const auto& a, size_t x) { return a.first < x; });
        return it == at.end() ? 0 : (size_t) (it - at.begin()) + 1;
    }
    // a value's bytes: after the run of objects (back to back) that holds `id`, up to the next object
    std::pair<const uint8_t*, size_t> value (size_t id) const
    {
        if (! has (id))
            return { nullptr, 0 };
        size_t last = id;
        while (has (last + 1) && at[last].first == at[last - 1].second)
            ++last;
        const size_t from = at[last - 1].second, to = has (last + 1) ? at[last].first : size;
        return { b + from, to - from };
    }
    // a value as written: 0, then the value twice (the same); an integer (size byte, then it) or a float32
    bool integer (size_t id, int64_t& out) const
    {
        const auto [v, n] = value (id);
        if (v == nullptr || n < 3 || v[0] != 0 || v[1] > 8)
            return false;
        const size_t k = v[1];
        if (n < 3 + 2 * k || v[2 + k] != k || std::memcmp (v + 2, v + 3 + k, k) != 0)
            return false;
        uint64_t x = 0;
        for (size_t j = 0; j < k; ++j)
            x |= (uint64_t) v[2 + j] << (8 * j);
        out = (int64_t) x;
        return k < 8;
    }
    bool real (size_t id, float& out) const
    {
        const auto [v, n] = value (id);
        if (v == nullptr || n < 9 || v[0] != 0 || std::memcmp (v + 1, v + 5, 4) != 0)
            return false;
        std::memcpy (&out, v + 1, 4);
        return std::isfinite (out);
    }
};

bool isSamplePath (const std::string& t)
{
    const auto dot = t.find_last_of ('.');
    if (dot == std::string::npos)
        return false;
    auto ext = juce::String (t.substr (dot + 1)).toLowerCase();
    return (ext == "wav" || ext == "aif" || ext == "aiff") && (t.find ('/') != std::string::npos || t.find ('\\') != std::string::npos);
}

// the folder of the library a group belongs to: the one above it that holds a Samples folder (or an .nicnt)
juce::File libraryOf (const juce::File& group)
{
    auto d = group.getParentDirectory();
    for (int up = 0; up < 5 && d.exists() && ! d.isRoot(); ++up, d = d.getParentDirectory())
        if (d.getChildFile ("Samples").isDirectory() || ! d.findChildFiles (juce::File::findFiles, false, "*.nicnt").isEmpty())
            return d;
    return group.getParentDirectory();
}

Read readMaschine (const juce::File& file)
{
    Read r;
    juce::MemoryBlock data;
    if (! file.loadFileAsData (data))
    {
        r.error = "the kit could not be opened";
        return r;
    }
    const auto* b = static_cast<const char*> (data.getData());
    const std::string_view all (b, data.getSize());
    const auto start = all.find ("serialization::archive");
    if (start == std::string_view::npos)
    {
        r.error = "the kit could not be opened";
        return r;
    }
    // each sound: the name before its first zone's path; a path with the same name before it is another zone of it
    struct Sound
    {
        std::string name, path, root;
        std::vector<std::pair<std::string, std::string>> zones;  // every zone's path and folder, the first one too
        size_t nameAt = 0, zoneEnd = 0;  // (0.7.1) where its name is; past its first zone (its path and the strings after it)
    };
    std::vector<Sound> sounds;
    std::string lastName;
    size_t lastNameAt = 0;
    size_t skipUntil = 0;  // (the library's folder and name after a path are not a sound's name)
    int skipStrings = 0;
    bool zoneOfLast = false;
    for (size_t i = start; i < data.getSize();)
    {
        ArchiveString t;
        if (! stringAt (data, i, t))
        {
            ++i;
            continue;
        }
        i = t.end;
        if (t.text.rfind ("NI::", 0) == 0)
            continue;
        if (isSamplePath (t.text))
        {
            // its library's folder: the next string, when it is one
            std::string root;
            ArchiveString u;
            for (size_t k = t.end; k < t.end + 16 && k < data.getSize(); ++k)
                if (stringAt (data, k, u))
                {
                    if (u.text.find ('/') != std::string::npos || u.text.find ('\\') != std::string::npos)
                        root = u.text;
                    break;
                }
            if (! zoneOfLast)
                sounds.push_back ({ lastName, t.text, root, {}, lastNameAt, t.end });
            sounds.back().zones.emplace_back (t.text, root);
            zoneOfLast = true;
            skipUntil = t.end + 300;
            skipStrings = 3;
            continue;
        }
        if (t.at < skipUntil && skipStrings > 0)
        {
            --skipStrings;  // the library's folder, its name, its kind (3.x: "Standard User Directory") after a path
            if (! sounds.empty() && sounds.back().zones.size() == 1)
                sounds.back().zoneEnd = t.end;
            continue;
        }
        lastName = t.text;
        lastNameAt = t.at;
        zoneOfLast = false;
    }
    // a loop group: one sound whose zones are the loop's slices, each zone a cell
    if (sounds.size() == 1 && sounds[0].zones.size() > 1)
    {
        std::vector<Sound> slices;
        for (auto& [path, root] : sounds[0].zones)
            if (slices.empty() || slices.back().path != path)
                slices.push_back ({ sounds[0].name, path, root, {}, 0, 0 });  // (a slice's values: the cell's defaults)
        sounds = std::move (slices);
    }
    const auto library = libraryOf (file);
    Near near (library);
    // (0.7.1) the values, from a Maschine 3 save only
    const int major = maschineMajor (data);
    std::unique_ptr<ArchiveObjects> objects;
    if (major >= 3 && major <= 5)
        objects = std::make_unique<ArchiveObjects> (data, start + 22);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    int64_t lastIndex = -1;
    float loudest = 0.0f;
    std::map<int64_t, int> chokeOf;
    for (const auto& snd : sounds)
    {
        auto rel = juce::String::fromUTF8 (snd.path.c_str()).replaceCharacter ('\\', '/');
        juce::File found;
        if (juce::File::isAbsolutePath (rel) && juce::File (rel).existsAsFile())
            found = juce::File (rel);
        if (found == juce::File() && ! snd.root.empty())
            if (const auto f = juce::File (juce::String::fromUTF8 (snd.root.c_str())).getChildFile (rel); f.existsAsFile())
                found = f;
        if (found == juce::File() && ! juce::File::isAbsolutePath (rel))
            if (const auto f = library.getChildFile (rel); f.existsAsFile())
                found = f;
        if (found == juce::File())
            found = near.find (juce::File::isAbsolutePath (rel) ? juce::File (rel) : library.getChildFile (rel));
        const auto shown = rel.fromLastOccurrenceOf ("/", false, false);
        if (found == juce::File())
        {
            r.notes.add (shown + "\t" + "not found next to the kit");
            continue;
        }
        if ((int) r.pads.size() == numCells)
        {
            r.notes.add (shown + "\t" + "only 16 cells: left out");
            continue;
        }
        Pad p;
        p.file = found;
        if (objects != nullptr && snd.nameAt > 0)
        {
            const auto& o = *objects;
            // the sampler's: after its zone, from its first object
            const size_t z = o.from (snd.zoneEnd);
            int64_t first = 0, last = 0, frames = -1;
            if (std::unique_ptr<juce::AudioFormatReader> in (formats.createReaderFor (found)); in != nullptr)
                frames = (int64_t) in->lengthInSamples;
            if (z > 0 && o.integer (z, first) && o.integer (z + 4, last) && frames > 0 && last == frames - 1 && first < last)
            {
                p.start = first;
                p.end = last + 1;
                float tune = 0.0f;
                if (o.real (z + 111, tune) && std::abs (tune) <= 1.0f)
                    p.pitch = tune * 36.0f;  // (-1 .. 1: -36 .. 36 semitones)
                int64_t reversed = 0;
                if (o.integer (z + 107, reversed) && reversed == 1)
                {
                    p.reversed = true;
                    r.notes.add (found.getFileName() + "\t" + "reversed in the kit: put in reversed");
                }
            }
            // the sound's own (before its name): its pad's index, then volume, pan, choke at their places from it
            const size_t n = o.before (snd.nameAt);
            int64_t index = -1, choke = 0;
            float volume = 0.0f, pan = 0.0f;
            if (n > 694 && o.integer (n - 657, index) && index > lastIndex && index < 16 && o.real (n - 694, volume)
                && volume >= 0.0f && volume <= 1.0f && o.real (n - 690, pan) && std::abs (pan) <= 1.0f)
            {
                lastIndex = index;
                // 0.75 is 0 dB; the curve fits the 3.7 save's -6 dB (0.6156)
                p.volumeDb = volume > 0.0f ? std::max (-60.0f, 70.0f * std::log10 (volume / 0.75f)) : -60.0f;
                p.pan = pan;
                if (o.integer (n - 569, choke) && choke > 0 && choke <= 16)
                {
                    if (! chokeOf.count (choke) && chokeOf.size() < (size_t) 4)
                        chokeOf[choke] = (int) chokeOf.size() + 1;
                    p.choke = chokeOf.count (choke) ? chokeOf[choke] : 0;
                }
            }
            loudest = std::max (loudest, p.volumeDb);
        }
        r.pads.push_back (p);
    }
    // never louder than the kit was: a pad above 0 dB brings them all down by as much (the balance kept)
    if (loudest > 0.0f)
        for (auto& p : r.pads)
            p.volumeDb = std::max (-60.0f, p.volumeDb - loudest);
    // pads made with the built-in drum synths or a plugin: no sample to take
    for (auto* cls : { "NI::MASCHINE::DATA::Kick", "NI::MASCHINE::DATA::Snare", "NI::MASCHINE::DATA::Hihat", "NI::MASCHINE::DATA::Tom",
                       "NI::MASCHINE::DATA::Perc", "NI::MASCHINE::DATA::Cymbal", "NI::MASCHINE::DATA::Bass", "NI::MASCHINE::DATA::PluginHost" })
        if (const auto at = all.find (cls, start); at != std::string_view::npos)
        {
            const char next = at + std::strlen (cls) < all.size() ? all[at + std::strlen (cls)] : 0;
            if (! std::isalnum ((unsigned char) next))
            {
                r.notes.add (file.getFileNameWithoutExtension() + "\t" + "pads with built-in sounds or plugins (no sample) left out");
                break;
            }
        }
    if (r.pads.empty() && r.error.isEmpty())
        r.error = sounds.empty() ? "no samples in that kit" : "none of the kit's samples were found";
    return r;
}

// --- MPC programs (.xpm: XML; .xtd: gzip, a few header lines, JSON) ------------------------------------------------
// Read as data only (flipper-notes/kits/MPC_FORMAT.md, outside the repo). A pad's instrument holds up to 8 layers, each
// a sample (often one slice of a "chain" WAV, the slice table in the WAV's own chunks); one layer per cell: the
// loudest (its velocities' top), or the first of a round robin

struct MpcLayer
{
    double volume = 1.0, pan = 0.5, coarse = 0.0, fine = 0.0;
    int velStart = 0, velEnd = 127, slice = -1;
    int64_t start = 0, end = 0;
    juce::String name, file;
};

struct MpcPad
{
    int pad = 0;  // 1 ..
    double volume = 1.0, pan = 0.5, coarse = 0.0, fine = 0.0;
    int muteGroup = 0;
    std::vector<int> targets;  // pads it cuts
    std::vector<MpcLayer> layers;  // the active ones with a sample
};

// slice `index` of a WAV's own slice table (its "atem" JSON, else its "slic" chunk): [start, end) in frames
bool wavSlice (const juce::File& wav, int index, int64_t& start, int64_t& end)
{
    if (index < 0)
        return false;
    std::unique_ptr<juce::FileInputStream> in (wav.createInputStream());
    if (in == nullptr)
        return false;
    char riff[12] {};
    if (in->read (riff, 12) != 12 || std::memcmp (riff, "RIFF", 4) != 0 || std::memcmp (riff + 8, "WAVE", 4) != 0)
        return false;
    juce::MemoryBlock slic;
    while (! in->isExhausted())
    {
        char id[4] {};
        if (in->read (id, 4) != 4)
            break;
        const auto size = (juce::int64) (uint32_t) in->readInt();
        const auto next = in->getPosition() + size + (size & 1);
        if (std::memcmp (id, "atem", 4) == 0 && size > 0 && size < (1 << 22))
        {
            juce::MemoryBlock text;
            in->readIntoMemoryBlock (text, static_cast<int> (size));
            const auto json = juce::JSON::parse (text.toString());
            const auto table = json["value0"];
            const auto one = table[juce::Identifier ("Slice " + juce::String (index))];
            if (one.isObject())
            {
                start = (int64_t) (juce::int64) one["Start"];
                end = (int64_t) (juce::int64) one["End"];
                return end > start;
            }
        }
        else if (std::memcmp (id, "slic", 4) == 0 && size >= 6 && size < (1 << 22))
            in->readIntoMemoryBlock (slic, static_cast<int> (size));
        else if (std::memcmp (id, "data", 4) == 0)
        {
            // (a slice table after the audio: read on past it)
        }
        if (! in->setPosition (next))
            break;
    }
    // u16 version, u16 count, u16 0, then count x { u32 start, u32 end, u32 loop start, u16 loop mode }
    if (slic.getSize() >= 6)
    {
        const auto* b = static_cast<const uint8_t*> (slic.getData());
        const int count = b[2] | (b[3] << 8);
        if (index < count && 6 + (size_t) (index + 1) * 14 <= slic.getSize())
        {
            const auto* e = b + 6 + (size_t) index * 14;
            start = (int64_t) (e[0] | (e[1] << 8) | (e[2] << 16) | ((uint32_t) e[3] << 24));
            end = (int64_t) (e[4] | (e[5] << 8) | (e[6] << 16) | ((uint32_t) e[7] << 24));
            return end > start;
        }
    }
    return false;
}

Read readMpcPads (std::vector<MpcPad> pads, const juce::File& programFolder, const juce::File& relativeTo)
{
    Read r;
    std::sort (pads.begin(), pads.end(), [] (const MpcPad& a, const MpcPad& b) { return a.pad < b.pad; });
    pads.erase (std::remove_if (pads.begin(), pads.end(), [] (const MpcPad& p) { return p.layers.empty(); }), pads.end());
    if (pads.empty())
    {
        r.error = "no samples in that kit";
        return r;
    }
    Near near (programFolder);
    auto fileOf = [&] (const MpcLayer& l) {
        if (l.file.isNotEmpty())
        {
            const auto f = juce::File::isAbsolutePath (l.file) ? juce::File (l.file) : relativeTo.getChildFile (l.file.replaceCharacter ('\\', '/'));
            if (f.existsAsFile())
                return f;
            if (const auto n = near.find (f); n != juce::File())
                return n;
        }
        for (auto* ext : { ".wav", ".WAV", ".aif", ".aiff", ".AIF" })
            if (const auto n = near.find (programFolder.getChildFile (l.name + ext)); n != juce::File())
                return n;
        return juce::File();
    };
    // the kept pads (the first 16 with a sample found) and their loudest
    struct Kept
    {
        const MpcPad* pad;
        const MpcLayer* layer;
        juce::File file;
        double gain;
    };
    std::vector<Kept> kept;
    for (const auto& p : pads)
    {
        // one layer: a round robin (every layer the whole velocity range) its first, else the one that plays loudest
        const MpcLayer* best = &p.layers.front();
        const bool roundRobin = std::all_of (p.layers.begin(), p.layers.end(), [] (const MpcLayer& l) { return l.velStart <= 0 && l.velEnd >= 127; });
        if (! roundRobin)
            for (const auto& l : p.layers)
                if (l.velEnd > best->velEnd || (l.velEnd == best->velEnd && l.velStart > best->velStart))
                    best = &l;
        const auto shown = best->name + (best->slice > 0 ? " #" + juce::String (best->slice + 1) : juce::String());  // (a chain's slice)
        if ((int) kept.size() == numCells)
        {
            r.notes.add (shown + "\t" + "only 16 cells: left out");
            continue;
        }
        const auto f = fileOf (*best);
        if (f == juce::File())
        {
            r.notes.add (shown + "\t" + "not found next to the kit");
            continue;
        }
        if (p.layers.size() > 1)
            r.notes.add (shown + "\t" + "layered: its loudest layer only");
        kept.push_back ({ &p, best, f, std::max (0.0, p.volume) * std::max (0.0, best->volume) });
    }
    // volume: the kit's balance kept, its loudest pad at 0 dB (the curve of its volumes is not known: linear, never
    // above the sample's own level)
    double loudest = 0.0;
    for (auto& k : kept)
        loudest = std::max (loudest, k.gain);
    // choke: pads in one mute group, and a pad and the pads it cuts, one choke group (both ways, as flipper's is)
    std::map<int, int> parent;
    std::function<int (int)> root = [&] (int a) {
        if (! parent.count (a))
            parent[a] = a;
        return parent[a] == a ? a : parent[a] = root (parent[a]);
    };
    std::set<int> keptPads;
    for (auto& k : kept)
        keptPads.insert (k.pad->pad);
    std::map<int, int> firstOfGroup;
    for (auto& k : kept)
    {
        if (k.pad->muteGroup > 0)
        {
            if (firstOfGroup.count (k.pad->muteGroup))
                parent[root (k.pad->pad)] = root (firstOfGroup[k.pad->muteGroup]);
            else
                firstOfGroup[k.pad->muteGroup] = k.pad->pad;
        }
        for (int t : k.pad->targets)
            if (t != k.pad->pad && keptPads.count (t))
                parent[root (k.pad->pad)] = root (t);
    }
    std::map<int, int> size, chokeOfRoot;
    for (auto& k : kept)
        if (parent.count (k.pad->pad))
            ++size[root (k.pad->pad)];
    for (auto& k : kept)
    {
        Pad p;
        p.file = k.file;
        int64_t a = 0, b = 0;
        if (wavSlice (k.file, k.layer->slice, a, b))
        {
            p.start = a;
            p.end = b;
        }
        else if (k.layer->end > k.layer->start)
        {
            p.start = k.layer->start;
            p.end = k.layer->end;
        }
        p.volumeDb = loudest > 0.0 && k.gain > 0.0 ? (float) (20.0 * std::log10 (k.gain / loudest)) : -60.0f;
        p.pan = (float) juce::jlimit (-1.0, 1.0, (k.pad->pan - 0.5) * 2.0 + (k.layer->pan - 0.5) * 2.0);
        p.pitch = (float) (k.pad->coarse + k.pad->fine / 100.0 + k.layer->coarse + k.layer->fine / 100.0);
        if (parent.count (k.pad->pad) && size[root (k.pad->pad)] >= 2)
        {
            const int top = root (k.pad->pad);
            if (! chokeOfRoot.count (top) && chokeOfRoot.size() < (size_t) 4)
                chokeOfRoot[top] = (int) chokeOfRoot.size() + 1;
            p.choke = chokeOfRoot.count (top) ? chokeOfRoot[top] : 0;
        }
        r.pads.push_back (p);
    }
    if (r.pads.empty())
        r.error = "none of the kit's samples were found";
    return r;
}

double xmlNumber (const juce::XmlElement* e, const char* tag, double otherwise)
{
    if (e == nullptr)
        return otherwise;
    if (auto* c = e->getChildByName (tag))
    {
        const auto t = c->getAllSubText().trim();
        if (t.isNotEmpty())
        {
            const double v = t.getDoubleValue();
            return std::isfinite (v) ? v : otherwise;
        }
    }
    return otherwise;
}

// an .xpm's pads (error: why none)
std::vector<MpcPad> xpmPads (const juce::File& file, juce::String& error)
{
    const auto xml = juce::XmlDocument::parse (file);
    auto* program = xml != nullptr ? xml->getChildByName ("Program") : nullptr;
    std::vector<MpcPad> pads;
    if (program == nullptr || ! program->getStringAttribute ("type").equalsIgnoreCase ("Drum"))
    {
        error = program == nullptr ? "the kit could not be opened" : "not a drum kit";
        return pads;
    }
    if (auto* instruments = program->getChildByName ("Instruments"))
        for (auto* ins : instruments->getChildWithTagNameIterator ("Instrument"))
        {
            MpcPad p;
            p.pad = ins->getIntAttribute ("number");
            p.volume = xmlNumber (ins, "Volume", 1.0);
            p.pan = xmlNumber (ins, "Pan", 0.5);
            p.coarse = xmlNumber (ins, "TuneCoarse", 0.0);
            p.fine = xmlNumber (ins, "TuneFine", 0.0);
            p.muteGroup = (int) xmlNumber (ins, "MuteGroup", 0.0);
            for (int t = 1; t <= 4; ++t)
                if (const int v = (int) xmlNumber (ins, ("MuteTarget" + juce::String (t)).toRawUTF8(), 0.0); v > 0)
                    p.targets.push_back (v);
            if (auto* layers = ins->getChildByName ("Layers"))
                for (auto* l : layers->getChildWithTagNameIterator ("Layer"))
                {
                    MpcLayer m;
                    m.name = l->getChildElementAllSubText ("SampleName", {}).trim();
                    m.file = l->getChildElementAllSubText ("SampleFile", {}).trim();
                    const bool active = ! l->getChildElementAllSubText ("Active", "True").trim().equalsIgnoreCase ("False");
                    if (m.file.endsWithChar ('/') || m.file.endsWithChar ('\\'))
                        m.file = {};
                    if (! active || (m.name.isEmpty() && m.file.isEmpty()))
                        continue;
                    m.volume = xmlNumber (l, "Volume", 1.0);
                    m.pan = xmlNumber (l, "Pan", 0.5);
                    m.coarse = xmlNumber (l, "TuneCoarse", 0.0);
                    m.fine = xmlNumber (l, "TuneFine", 0.0);
                    m.velStart = (int) xmlNumber (l, "VelStart", 0.0);
                    m.velEnd = (int) xmlNumber (l, "VelEnd", 127.0);
                    m.start = (int64_t) xmlNumber (l, "SampleStart", 0.0);
                    m.end = (int64_t) xmlNumber (l, "SampleEnd", 0.0);
                    m.slice = (int) xmlNumber (l, "SliceIndex", -1.0);
                    p.layers.push_back (m);
                }
            pads.push_back (std::move (p));
        }
    return pads;
}

Read readXpm (const juce::File& file)
{
    Read r;
    auto pads = xpmPads (file, r.error);
    if (r.error.isNotEmpty())
        return r;
    return readMpcPads (std::move (pads), file.getParentDirectory(), file.getParentDirectory());
}

// an .xtd's pads (error: why none)
std::vector<MpcPad> xtdPads (const juce::File& file, juce::String& error)
{
    std::vector<MpcPad> pads;
    std::unique_ptr<juce::InputStream> raw (file.createInputStream());
    if (raw == nullptr)
    {
        error = "the kit could not be opened";
        return pads;
    }
    juce::GZIPDecompressorInputStream gz (raw.get(), false, juce::GZIPDecompressorInputStream::gzipFormat);
    juce::MemoryOutputStream text;
    text.writeFromInputStream (gz, 64 << 20);  // (64 MB of JSON at most)
    const auto all = text.toString();
    const int brace = all.indexOfChar ('{');
    const auto json = brace >= 0 ? juce::JSON::parse (all.substring (brace)) : juce::var();
    const auto data = json["data"];
    const auto program = data["program"];
    const auto* instruments = program["drum"]["instruments"].getArray();
    if (instruments == nullptr)
    {
        error = data.isObject() ? "not a drum kit" : "the kit could not be opened";
        return pads;
    }
    auto num = [] (const juce::var& v, double otherwise) {
        if (v.isVoid() || v.isUndefined())
            return otherwise;
        const double d = (double) v;
        return std::isfinite (d) ? d : otherwise;
    };
    for (int i = 0; i < instruments->size(); ++i)
    {
        const auto& ins = instruments->getReference (i);
        MpcPad p;
        p.pad = i + 1;
        p.volume = num (ins["mixable"]["volume"], 1.0);
        p.pan = num (ins["mixable"]["pan"], 0.5);
        p.coarse = num (ins["coarseTune"], 0.0);
        p.fine = num (ins["fineTune"], 0.0);
        p.muteGroup = (int) num (ins["whichMuteGroup"], 0.0);
        for (int t = 0; t < 4; ++t)
            if (const int v = (int) num (ins["muteTargets"][juce::Identifier ("value" + juce::String (t))], 0.0); v > 0)
                p.targets.push_back (v);
        if (const auto* layers = ins["layersv"].getArray())
            for (const auto& l : *layers)
            {
                MpcLayer m;
                m.name = l["sampleName"].toString().trim();
                m.file = l["sampleFile"].toString().trim();
                // (an empty layer: no name, its file a folder: "../Samples/")
                if (m.file.endsWithChar ('/') || m.file.endsWithChar ('\\'))
                    m.file = {};
                if (! (bool) l["active"] || (m.name.isEmpty() && m.file.isEmpty()))
                    continue;
                m.volume = num (l["volume"]["gainCoefficient"], 1.0);
                m.pan = num (l["pan"], 0.5);
                m.coarse = num (l["coarseTune"], 0.0);
                m.fine = num (l["fineTune"], 0.0);
                m.velStart = (int) num (l["velocityStart"], 0.0);
                m.velEnd = (int) num (l["velocityEnd"], 127.0);
                m.start = (int64_t) num (l["sampleStart"], 0.0);
                m.end = (int64_t) num (l["sampleEnd"], 0.0);
                m.slice = (int) num (l["sliceIndex"], -1.0);
                p.layers.push_back (m);
            }
        pads.push_back (std::move (p));
    }
    return pads;
}

// its samples' paths are relative to "<kit>_[TrackData]/" next to it
juce::File trackDataOf (const juce::File& xtd) { return xtd.getParentDirectory().getChildFile (xtd.getFileNameWithoutExtension() + "_[TrackData]"); }

Read readXtd (const juce::File& file)
{
    Read r;
    auto pads = xtdPads (file, r.error);
    if (r.error.isNotEmpty())
        return r;
    return readMpcPads (std::move (pads), file.getParentDirectory(), trackDataOf (file));
}

// --- an Ableton drum rack (.adg: gzip, XML) ------------------------------------------------------------------------
// Read as data only. Each drum pad is a branch (its note: 128 - ReceivingNote; its choke group) holding devices; a
// sampler device (Simpler, Sampler, Drum Sampler) holds the sample (a file reference: its name, a path or the parts of
// one) and its part's start and end; racks may sit inside racks

double liveValue (const juce::XmlElement* e, const char* path, double otherwise)
{
    // "A/B/C": the child chain; the value in Value="..." (or in Manual's)
    for (auto& part : juce::StringArray::fromTokens (path, "/", {}))
    {
        if (e == nullptr)
            return otherwise;
        e = e->getChildByName (part);
    }
    if (e == nullptr)
        return otherwise;
    const auto* holder = e->hasAttribute ("Value") ? e : e->getChildByName ("Manual");
    if (holder == nullptr || ! holder->hasAttribute ("Value"))
        return otherwise;
    const double v = holder->getDoubleAttribute ("Value", otherwise);
    return std::isfinite (v) ? v : otherwise;
}

struct LivePad
{
    int note = -1, order = 0, choke = 0;
    double volumeDb = 0.0, pan = 0.0, pitch = 0.0;
    int64_t start = 0, end = -1;
    juce::File file;
    juce::String shown;
    bool layered = false;
};

// a file reference's file: its path, else its relative path's parts and name under the rack's folders, else its name
juce::File liveFile (const juce::XmlElement& ref, Near& near, const juce::File& base)
{
    const auto name = ref.getChildByName ("Name") != nullptr ? ref.getChildByName ("Name")->getStringAttribute ("Value") : juce::String();
    if (auto* p = ref.getChildByName ("Path"); p != nullptr && p->getStringAttribute ("Value").isNotEmpty())
        if (const juce::File f (p->getStringAttribute ("Value")); juce::File::isAbsolutePath (f.getFullPathName()) && f.existsAsFile())
            return f;
    if (auto* r = ref.getChildByName ("RelativePath"))
    {
        if (const auto v = r->getStringAttribute ("Value").replaceCharacter ('\\', '/'); v.isNotEmpty())
            for (auto d = base; d.exists() && ! d.isRoot(); d = d.getParentDirectory())
                if (const auto f = d.getChildFile (v); f.existsAsFile())
                    return f;
        juce::StringArray dirs;
        for (auto* e : r->getChildWithTagNameIterator ("RelativePathElement"))
            dirs.add (e->getStringAttribute ("Dir"));
        // (Live 9: the folders from the rack's own, ".." as an empty Dir)
        auto f = base;
        for (auto& d : dirs)
            f = d.isEmpty() ? f.getParentDirectory() : f.getChildFile (d);
        if (name.isNotEmpty() && f.getChildFile (name).existsAsFile())
            return f.getChildFile (name);
    }
    return name.isNotEmpty() ? near.find (base.getChildFile (name)) : juce::File();
}

void walkLive (const juce::XmlElement& e, LivePad* branch, std::vector<LivePad>& pads, int& order, Near& near, const juce::File& base)
{
    for (auto* c : e.getChildIterator())
    {
        const auto tag = c->getTagName();
        if (tag == "DrumBranchPreset" || tag == "DrumBranch")
        {
            LivePad b;
            b.order = order++;
            const auto* zone = c->getChildByName ("ZoneSettings");
            if (const double rn = liveValue (zone, "ReceivingNote", -1.0); rn >= 1.0 && rn <= 128.0)
                b.note = 128 - (int) rn;
            b.choke = (int) liveValue (zone, "ChokeGroup", 0.0);
            walkLive (*c, &b, pads, order, near, base);
            continue;
        }
        const bool sampler = tag == "OriginalSimpler" || tag == "MultiSampler" || tag == "DrumCell";
        if (sampler && branch != nullptr)
        {
            // its parts (zones): the one that plays loudest (velocity's top), the first of equals
            const juce::XmlElement* best = nullptr;
            int bestVel = -1, parts = 0;
            for (auto* part : c->getChildWithTagNameIterator ("Player"))
                if (auto* map = part->getChildByName ("MultiSampleMap"))
                    if (auto* list = map->getChildByName ("SampleParts"))
                        for (auto* sp : list->getChildWithTagNameIterator ("MultiSamplePart"))
                        {
                            ++parts;
                            const int vel = (int) liveValue (sp, "VelocityRange/Max", 127.0);
                            if (vel > bestVel)
                            {
                                bestVel = vel;
                                best = sp;
                            }
                        }
            const juce::XmlElement* ref = nullptr;
            if (best != nullptr)
            {
                if (auto* sr = best->getChildByName ("SampleRef"))
                    ref = sr->getChildByName ("FileRef");
            }
            else
                for (auto* sr : c->getChildWithTagNameIterator ("UserSample"))  // (Drum Sampler: its sample)
                    if (auto* v = sr->getChildByName ("Value"))
                        if (auto* sampleRef = v->getChildByName ("SampleRef"))
                            ref = sampleRef->getChildByName ("FileRef");
            if (ref == nullptr)
                continue;
            LivePad p = *branch;
            p.file = liveFile (*ref, near, base);
            p.shown = ref->getChildByName ("Name") != nullptr ? ref->getChildByName ("Name")->getStringAttribute ("Value") : juce::String ("?");
            p.layered = parts > 1;
            if (best != nullptr)
            {
                p.start = (int64_t) liveValue (best, "SampleStart", 0.0);
                const auto end = (int64_t) liveValue (best, "SampleEnd", -1.0);
                p.end = end > p.start ? end : -1;
                p.pan = liveValue (best, "Panorama", 0.0);
                p.pitch = liveValue (best, "Detune", 0.0) / 100.0;
                const double partGain = liveValue (best, "Volume", 1.0);
                p.volumeDb = partGain > 0.0 ? 20.0 * std::log10 (partGain) : -60.0;
            }
            p.volumeDb += liveValue (c, "VolumeAndPan/Volume", 0.0);
            p.pan += liveValue (c, "VolumeAndPan/Panorama", 0.0);
            p.pitch += liveValue (c, "Pitch/TransposeKey", 0.0) + liveValue (c, "Pitch/TransposeFine", 0.0) / 100.0;
            pads.push_back (p);
            continue;  // (its own racks inside: none in a sampler)
        }
        walkLive (*c, branch, pads, order, near, base);
    }
}

Read readAdg (const juce::File& file)
{
    Read r;
    std::unique_ptr<juce::InputStream> raw (file.createInputStream());
    if (raw == nullptr)
    {
        r.error = "the kit could not be opened";
        return r;
    }
    juce::GZIPDecompressorInputStream gz (raw.get(), false, juce::GZIPDecompressorInputStream::gzipFormat);
    juce::MemoryOutputStream text;
    text.writeFromInputStream (gz, 256 << 20);
    const auto xml = juce::parseXML (text.toString());
    if (xml == nullptr || xml->getTagName() != "Ableton")
    {
        r.error = "the kit could not be opened";
        return r;
    }
    bool drum = false;
    for (auto* e : xml->getChildIterator())
        if (e->getChildByName ("Device") != nullptr && e->getChildByName ("Device")->getChildByName ("DrumGroupDevice") != nullptr)
            drum = true;
    if (! drum)
    {
        r.error = "not a drum kit";
        return r;
    }
    // the rack's own folder and the ones above it (a pack: its Presets folder beside its Samples)
    auto base = file.getParentDirectory();
    Near near (base.getParentDirectory().exists() && base.getFileName().equalsIgnoreCase ("Presets") ? base.getParentDirectory() : base);
    std::vector<LivePad> pads;
    int order = 0;
    walkLive (*xml, nullptr, pads, order, near, base);
    // by note (the pads' order), a pad's first sampler only
    std::stable_sort (pads.begin(), pads.end(), [] (const LivePad& a, const LivePad& b) { return a.note < b.note; });
    std::set<int> seen;
    std::map<int, int> chokeOf;
    double loudest = -1.0e9;
    std::vector<const LivePad*> kept;
    for (const auto& p : pads)
    {
        if (! seen.insert (p.order).second)
            continue;
        if ((int) kept.size() == numCells)
        {
            r.notes.add (p.shown + "\t" + "only 16 cells: left out");
            continue;
        }
        if (p.file == juce::File())
        {
            r.notes.add (p.shown + "\t" + "not found next to the kit");
            continue;
        }
        if (p.layered)
            r.notes.add (p.shown + "\t" + "layered: its loudest layer only");
        kept.push_back (&p);
        loudest = std::max (loudest, p.volumeDb);
    }
    for (const auto* p : kept)
    {
        Pad out;
        out.file = p->file;
        out.start = std::max<int64_t> (0, p->start);
        out.end = p->end;
        // the kit's balance, its loudest pad at 0 dB (a sampler's own -12 dB is how loud it starts, not the kit's)
        out.volumeDb = (float) (p->volumeDb - loudest);
        out.pan = (float) juce::jlimit (-1.0, 1.0, p->pan);
        out.pitch = (float) p->pitch;
        if (p->choke > 0)
        {
            if (! chokeOf.count (p->choke) && chokeOf.size() < (size_t) 4)
                chokeOf[p->choke] = (int) chokeOf.size() + 1;
            out.choke = chokeOf.count (p->choke) ? chokeOf[p->choke] : 0;
        }
        r.pads.push_back (out);
    }
    if (r.pads.empty())
        r.error = pads.empty() ? "no samples in that kit" : "none of the kit's samples were found";
    return r;
}

// --- an MPC expansion (.xpn: a zip) ---------------------------------------------------------------------------------

// an entry's path made safe to write under a folder: its own parts only (no "..", no root, no drive)
juce::String safeEntryPath (const juce::String& name)
{
    juce::StringArray parts;
    for (auto& part : juce::StringArray::fromTokens (name.replaceCharacter ('\\', '/'), "/", {}))
        if (part.isNotEmpty() && part != "." && part != ".." && ! part.containsChar (':'))
            parts.add (juce::File::createLegalFileName (part));
    return parts.joinIntoString ("/");
}

bool extractEntry (juce::ZipFile& zip, int index, const juce::File& to)
{
    const auto* e = zip.getEntry (index);
    if (e == nullptr || e->uncompressedSize > ((juce::int64) 1 << 31))
        return false;  // (2 GB a file at most)
    if (to.existsAsFile() && to.getSize() == e->uncompressedSize)
        return true;  // (taken out before)
    std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (index));
    if (in == nullptr || ! to.getParentDirectory().createDirectory())
        return false;
    to.deleteFile();
    juce::FileOutputStream out (to);
    return out.openedOk() && out.writeFromInputStream (*in, -1) == e->uncompressedSize;
}


} // namespace

int sfzNote (const juce::String& text)
{
    const auto t = text.trim().toLowerCase();
    if (t.isEmpty())
        return -1;
    if (t.containsOnly ("-0123456789"))
    {
        const int v = t.getIntValue();
        return v >= 0 && v <= 127 ? v : -1;
    }
    static const int steps[] = { 9, 11, 0, 2, 4, 5, 7 };  // a b c d e f g
    const auto letter = t[0];
    if (letter < 'a' || letter > 'g')
        return -1;
    int semis = steps[letter - 'a'];
    int i = 1;
    if (i < t.length() && (t[i] == '#' || t[i] == 'b'))
    {
        semis += t[i] == '#' ? 1 : -1;
        ++i;
    }
    const auto octave = t.substring (i);
    if (octave.isEmpty() || ! octave.containsOnly ("-0123456789"))
        return -1;
    const int v = (octave.getIntValue() + 1) * 12 + semis;  // c4 = 60
    return v >= 0 && v <= 127 ? v : -1;
}

void sortForCells (juce::Array<juce::File>& files)
{
    auto leading = [] (const juce::File& f) {
        const auto name = f.getFileName();
        int i = 0;
        while (i < name.length() && juce::CharacterFunctions::isDigit (name[i]))
            ++i;
        return i > 0 ? name.substring (0, i).getLargeIntValue() : (juce::int64) -1;
    };
    bool numbered = ! files.isEmpty();
    for (auto& f : files)
        numbered = numbered && leading (f) >= 0;
    std::stable_sort (files.begin(), files.end(), [&] (const juce::File& a, const juce::File& b) {
        if (numbered && leading (a) != leading (b))
            return leading (a) < leading (b);
        return a.getFileName().compareNatural (b.getFileName()) < 0;
    });
}

juce::StringArray programsIn (const juce::File& xpn)
{
    juce::StringArray out;
    juce::ZipFile zip (xpn);
    for (int i = 0; i < zip.getNumEntries() && out.size() < 4000; ++i)
        if (const auto* e = zip.getEntry (i))
        {
            const auto n = e->filename.replaceCharacter ('\\', '/');
            const auto leaf = n.fromLastOccurrenceOf ("/", false, false);
            if (! leaf.startsWithChar ('.') && ! n.contains ("__MACOSX") && (n.endsWithIgnoreCase (".xpm") || n.endsWithIgnoreCase (".xtd")))
                out.add (n);
        }
    out.sortNatural();
    return out;
}

Read readExpansionProgram (const juce::File& xpn, const juce::String& entry, const juce::File& cache)
{
    Read r;
    juce::ZipFile zip (xpn);
    const int at = zip.getIndexOfFileName (entry, true);
    const auto here = safeEntryPath (entry);
    if (at < 0 || here.isEmpty())
    {
        r.error = "the kit could not be opened";
        return r;
    }
    const auto folder = cache.getChildFile (juce::File::createLegalFileName (xpn.getFileNameWithoutExtension()));
    const auto program = folder.getChildFile (here);
    if (! extractEntry (zip, at, program))
    {
        r.error = "the kit could not be opened";
        return r;
    }
    // the samples its pads name (their loudest layer's, or any layer's: all of each pad), taken out with their folders
    juce::String error;
    const bool xtd = program.hasFileExtension (".xtd");
    const auto pads = xtd ? xtdPads (program, error) : xpmPads (program, error);
    std::set<juce::String> stems, paths;
    const auto base = xtd ? trackDataOf (program) : program.getParentDirectory();
    for (auto& p : pads)
        for (auto& l : p.layers)
        {
            if (l.name.isNotEmpty())
                stems.insert (l.name.toLowerCase());
            if (l.file.isNotEmpty())
            {
                const auto f = base.getChildFile (l.file.replaceCharacter ('\\', '/'));
                stems.insert (f.getFileNameWithoutExtension().toLowerCase());
                if (f.isAChildOf (folder))
                    paths.insert (f.getRelativePathFrom (folder).replaceCharacter ('\\', '/').toLowerCase());
            }
        }
    const auto programDir = here.containsChar ('/') ? here.upToLastOccurrenceOf ("/", false, false).toLowerCase() : juce::String();  // (none: at the top)
    for (int i = 0; i < zip.getNumEntries(); ++i)
        if (const auto* e = zip.getEntry (i))
        {
            const auto n = safeEntryPath (e->filename);
            const auto low = n.toLowerCase();
            const auto f = juce::File (n);
            const auto ext = f.getFileExtension().toLowerCase();
            if (n.isEmpty() || n.contains ("__MACOSX") || (ext != ".wav" && ext != ".aif" && ext != ".aiff"))
                continue;
            const auto stem = n.fromLastOccurrenceOf ("/", false, false).upToLastOccurrenceOf (".", false, false).toLowerCase();
            // by its path (an .xtd's), else by its name in the program's own folder or one under it
            if (paths.count (low) || (stems.count (stem) && (programDir.isEmpty() || low.startsWith (programDir.upToFirstOccurrenceOf ("/", false, false)))))
                extractEntry (zip, i, folder.getChildFile (n));
        }
    return read (program);
}

bool isLibrary (const juce::File& f)
{
    if (f.existsAsFile())
        return f.hasFileExtension (".nicnt");
    if (! f.isDirectory())
        return false;
    if (! f.findChildFiles (juce::File::findFiles, false, "*.nicnt").isEmpty())
        return true;
    for (auto* sub : { "Groups", "Kits" })
        if (const auto d = f.getChildFile (sub); d.isDirectory() && ! d.findChildFiles (juce::File::findFiles, true, "*.mxgrp").isEmpty())
            return true;
    return false;
}

juce::Array<juce::File> kitsIn (const juce::File& library)
{
    const auto root = library.existsAsFile() ? library.getParentDirectory() : library;
    juce::Array<juce::File> out;
    for (auto* sub : { "Groups", "Kits" })
    {
        const auto d = root.getChildFile (sub);
        if (! d.isDirectory())
            continue;
        for (const auto& e : juce::RangedDirectoryIterator (d, true, "*.mxgrp", juce::File::findFiles))
            if (out.size() < 4000 && ! e.getFile().getFileName().startsWithChar ('.'))
                out.add (e.getFile());
    }
    auto shelf = [&] (const juce::File& f) { return f.getParentDirectory().getRelativePathFrom (root); };
    std::stable_sort (out.begin(), out.end(), [&] (const juce::File& a, const juce::File& b) {
        const auto sa = shelf (a), sb = shelf (b);
        const bool ka = sa.endsWithIgnoreCase ("Kits"), kb = sb.endsWithIgnoreCase ("Kits");
        if (ka != kb)
            return ka;
        if (sa != sb)
            return sa.compareNatural (sb) < 0;
        return a.getFileName().compareNatural (b.getFileName()) < 0;
    });
    return out;
}

bool isKit (const juce::File& f, bool wavAsSlices)
{
    if (f.isDirectory())
        return ! audioIn (f).isEmpty();
    const auto ext = f.getFileExtension().toLowerCase();
    return ext == ".sfz" || ext == ".mxgrp" || ext == ".xpm" || ext == ".xtd" || ext == ".adg" || (wavAsSlices && (ext == ".wav" || ext == ".wave"));
}

Read read (const juce::File& f)
{
    if (f.isDirectory())
        return readFolder (f);
    const auto ext = f.getFileExtension().toLowerCase();
    if (ext == ".sfz")
        return readSfz (f);
    if (ext == ".xpm")
        return readXpm (f);
    if (ext == ".adg")
        return readAdg (f);
    if (ext == ".xtd")
        return readXtd (f);
    if (ext == ".mxgrp" || ext == ".mxsnd")
        return readMaschine (f);  // (a sound: one pad's, read the same way)
    if (ext == ".wav" || ext == ".wave")
        return readSlices (f);
    Read r;
    r.error = "the kit could not be opened";
    return r;
}
} // namespace flipperplug::kitimport
