// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "SampleData.h"
#include "Unicode.h"
#include "Chop.h"
#include <flipper/Interp.h>
#include <mutex>

namespace flipperplug
{
namespace
{
std::atomic<uint64_t> nextId { 1 };

// one format manager for the process; reader creation is guarded (loads can come from two threads)
std::mutex formatsMutex;
juce::AudioFormatManager& formats()
{
    static juce::AudioFormatManager m;
    static const bool registered = (m.registerBasicFormats(), true);
    juce::ignoreUnused (registered);
    return m;
}

// (0.7.0 sweep) where the sound of a data chunk without a usable size ends: at a chain of chunks a writer puts after it
// (LIST, id3 ...) that runs exactly to the end of the file, else at the end of the file. Only the last 16 MB are
// looked at (such chunks are small); a run of audio bytes that happens to spell a chunk never chains to the end
juce::int64 soundEnd (const char* b, juce::int64 from, juce::int64 size)
{
    static const char* const ids[] = { "LIST", "id3 ", "ID3 ", "bext", "cue ", "smpl", "inst", "acid", "JUNK", "junk", "PAD ", "fact",
                                       "iXML", "_PMX", "umid", "cart", "DISP", "PEAK", "levl", "axml", "ResU", "FLLR" };
    const auto known = [] (const char* at) {
        for (auto* id : ids)
            if (std::memcmp (at, id, 4) == 0)
                return true;
        return false;
    };
    const auto chainsToEnd = [&] (juce::int64 p) {
        for (int k = 0; k < 64 && p + 8 <= size && known (b + p); ++k)
        {
            const auto len = (juce::int64) juce::ByteOrder::littleEndianInt (b + p + 4);
            p += 8 + len;
            if (p == size || (p + 1 == size && (len & 1) != 0))
                return true;
            p += len & 1;
        }
        return false;
    };
    for (auto p = std::max (from, size - ((juce::int64) 1 << 24)); p + 8 <= size; ++p)
        if (chainsToEnd (p))
            return p;
    return size;
}

// (0.6.4) a WAV cut short (a recording or a copy that stopped): its header promises more sound than the file holds (or
// none). The file's bytes with the sizes put right, so what is there is read as audio editors do, never refused as
// "empty"; empty when the file needs no help
juce::MemoryBlock salvageWav (const juce::File& file)
{
    if (! file.hasFileExtension ("wav;wave") || file.getSize() < 44 || file.getSize() > ((juce::int64) 1 << 31))
        return {};
    {
        // most files are whole: their chunk sizes are checked from the disk first, the file read only when one is not
        juce::FileInputStream in (file);
        char head[12];
        if (! in.openedOk() || in.read (head, 12) != 12 || std::memcmp (head, "RIFF", 4) != 0 || std::memcmp (head + 8, "WAVE", 4) != 0)
            return {};
        bool cut = false;
        for (;;)
        {
            char id[4];
            if (in.read (id, 4) != 4)
                return {};
            const auto len = (juce::int64) (juce::uint32) in.readInt();
            if (std::memcmp (id, "data", 4) == 0)
            {
                const auto held = in.getTotalLength() - in.getPosition();
                cut = held > 0 && (len == 0 || len > held);
                break;
            }
            if (! in.setPosition (in.getPosition() + len + (len & 1)) || in.isExhausted())
                return {};
        }
        if (! cut)
            return {};
    }
    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb))
        return {};
    auto* b = static_cast<char*> (mb.getData());
    const auto size = (juce::int64) mb.getSize();
    if (std::memcmp (b, "RIFF", 4) != 0 || std::memcmp (b + 8, "WAVE", 4) != 0)
        return {};
    for (juce::int64 at = 12; at + 8 <= size;)
    {
        const auto len = (juce::int64) juce::ByteOrder::littleEndianInt (b + at + 4);
        if (std::memcmp (b + at, "data", 4) == 0)
        {
            juce::int64 held = size - (at + 8);
            if (held <= 0 || (len > 0 && len <= held))
                return {};  // whole (or nothing there at all)
            held = soundEnd (b, at + 8, size) - (at + 8);  // (0.7.0 sweep) a LIST after it is not sound
            if (held <= 0)
                return {};
            const auto put = [] (char* where, juce::uint32 v) { for (int k = 0; k < 4; ++k) where[k] = (char) ((v >> (8 * k)) & 0xff); };
            put (b + at + 4, (juce::uint32) held);
            put (b + 4, (juce::uint32) (size - 8));
            return mb;
        }
        at += 8 + len + (len & 1);
    }
    return {};
}

// (0.7.0 sweep) a FLAC cut short promises in its header sound the file no longer holds (JUCE's reader fills it with
// silence). This reads the file with the header's length left out (STREAMINFO's total samples, bytes 21 to 25 of the
// file, read as 0): the reader then counts the frames the decoder really finds
template <typename Stream>
class FlacWithoutLength final : public juce::InputStream
{
public:
    template <typename... Args>
    explicit FlacWithoutLength (Args&&... args) : in (std::forward<Args> (args)...) {}
    bool openedOk() const { return in.openedOk(); }
    juce::int64 getTotalLength() override { return in.getTotalLength(); }
    bool isExhausted() override { return in.isExhausted(); }
    juce::int64 getPosition() override { return in.getPosition(); }
    bool setPosition (juce::int64 p) override { return in.setPosition (p); }
    int read (void* dest, int n) override
    {
        const auto from = in.getPosition();
        const int got = in.read (dest, n);
        auto* d = static_cast<juce::uint8*> (dest);
        for (auto k = std::max<juce::int64> (from, 21); k < std::min<juce::int64> (from + got, 26); ++k)
            d[k - from] = k == 21 ? (juce::uint8) (d[k - from] & 0xf0) : (juce::uint8) 0;
        return got;
    }

private:
    Stream in;
};

std::unique_ptr<juce::AudioFormatReader> flacCounted (const juce::File& file)
{
    {
        juce::FileInputStream in (file);
        char head[5];
        if (! in.openedOk() || in.read (head, 5) != 5 || std::memcmp (head, "fLaC", 4) != 0 || (head[4] & 0x7f) != 0)
            return {};  // (STREAMINFO first, as every FLAC writes it)
    }
    auto stream = std::make_unique<FlacWithoutLength<juce::FileInputStream>> (file);
    if (! stream->openedOk())
        return {};
    juce::FlacAudioFormat flac;
    return std::unique_ptr<juce::AudioFormatReader> (flac.createReaderFor (stream.release(), true));
}

flipper::Audio fromReader (juce::AudioFormatReader& reader, juce::String& error, const LoadCancelled& cancelled = {})
{
    const auto n = reader.lengthInSamples;
    const double sr = reader.sampleRate;
    if (! (sr >= 1000.0 && sr <= 768000.0))
    {
        error = "this file has no usable sample rate";
        return {};
    }
    if (n <= 0)
    {
        error = "the file is empty";
        return {};
    }
    if ((double) n / sr > SampleData::maxSeconds)
    {
        error = "files longer than 10 minutes can't be loaded yet";
        return {};
    }
    const int channels = juce::jlimit (1, 2, (int) reader.numChannels);
    if (cancelled && cancelled()) return {};
    flipper::Audio a (channels, n, sr);
    // Decode directly into owned storage. File changes can interrupt long reads
    // at block boundaries without leaving a partly decoded sample behind.
    float* data[] { a.data[0].data(), channels == 2 ? a.data[1].data() : nullptr };
    juce::AudioBuffer<float> buf (data, channels, (int) n);
    for (int pos = 0; pos < (int) n;)
    {
        if (cancelled && cancelled()) return {};
        const int count = std::min (65536, (int) n - pos);
        if (! reader.read (&buf, pos, count, pos, true, channels > 1))
        {
            error = "the file could not be read to the end";
            return {};
        }
        pos += count;
    }
    flipper::sanitize (a);
    return a;
}

bool encodeFlac (const flipper::Audio& a, juce::MemoryBlock& dest, const LoadCancelled& cancelled)
{
    dest.reset();
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::MemoryOutputStream> (dest, false);
    auto writer = flac.createWriterFor (out, juce::AudioFormatWriterOptions()
                                                 .withSampleRate (a.sampleRate)
                                                 .withNumChannels (a.channels())
                                                 .withBitsPerSample (24)
                                                 .withQualityOptionIndex (5));
    if (writer == nullptr)
        return false;
    for (int pos = 0; pos < (int) a.frames();)
    {
        if (cancelled && cancelled()) return false;
        const int count = std::min (65536, (int) a.frames() - pos);
        const float* data[] { a.data[0].data() + pos, a.channels() == 2 ? a.data[1].data() + pos : nullptr };
        if (! writer->writeFromFloatArrays (data, a.channels(), count)) return false;
        pos += count;
    }
    writer.reset();  // flushes into dest
    return dest.getSize() > 0;
}

// An embedded sample must be complete. A standalone file may be salvaged by loadFileAll,
// but accepting a short stored stream would replace a working project with zero padding.
// RFC 9639, sections 8.2 and 9.3. Every frame including its own CRC has residue zero,
// so the same is true across concatenated frames. Counting also catches a missing whole frame.
static int64_t storedFlacLength (const juce::MemoryBlock& bytes)
{
    const auto* p = static_cast<const uint8_t*> (bytes.getData());
    const auto size = bytes.getSize();
    if (size < 42 || std::memcmp (p, "fLaC", 4) != 0 || (p[4] & 127) != 0
        || p[5] != 0 || p[6] != 0 || p[7] != 34)
        return 0;
    const auto frames = ((int64_t) (p[21] & 15) << 32) | juce::ByteOrder::bigEndianInt (p + 22);
    const auto sr = juce::ByteOrder::bigEndianInt (p + 18) >> 12;
    if (sr < 1000 || sr > 768000 || frames == 0 || frames > sr * SampleData::maxSeconds
        || ((p[20] >> 1) & 7) > 1)
        return 0;
    size_t offset = 4;
    for (;;)
    {
        if (size - offset < 4)
            return 0;
        const auto header = juce::ByteOrder::bigEndianInt (p + offset);
        const size_t len = header & 0xffffffu;
        offset += 4;
        if (len > size - offset)
            return 0;
        offset += len;
        if ((header >> 31) != 0)
            break;
    }
    if (offset >= size)
        return 0;
    static constexpr auto table = [] {
        std::array<uint16_t, 256> t {};
        for (unsigned i = 0; i < t.size(); ++i)
        {
            unsigned x = i << 8;
            for (int bit = 0; bit < 8; ++bit)
                x = (x << 1) ^ ((x & 0x8000) != 0 ? 0x8005u : 0u);
            t[i] = (uint16_t) x;
        }
        return t;
    }();
    uint16_t crc = 0;
    for (; offset < size; ++offset)
        crc = (uint16_t) ((crc << 8) ^ table[(crc >> 8) ^ p[offset]]);
    return crc == 0 ? frames : 0;
}

flipper::Audio decodeFlac (const juce::MemoryBlock& flacBytes, juce::String& error, const LoadCancelled& cancelled = {})
{
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatReader> reader (
        flac.createReaderFor (new juce::MemoryInputStream (flacBytes, false), true));
    if (reader == nullptr)
    {
        error = "the stored sample is damaged";
        return {};
    }
    return fromReader (*reader, error, cancelled);
}

// encode, decode the encoding (so this session already plays what a reopened project will), analyse
LoadResult finish (flipper::Audio audio, const juce::String& name, const juce::String& path, juce::MemoryBlock flacBytes, const LoadCancelled& cancelled = {})
{
    LoadResult r;
    auto s = std::make_shared<SampleData>();
    s->name = flipperplug::unicode::nfc (name);  // (0.6.4) a Mac's decomposed name composed, as every computer shows it
    s->path = path;
    if (flacBytes.isEmpty())
    {
        // (0.7.0 loudness) over 0 dBFS (a float file): stored at peak 1.0, the rest carried as a gain
        float peak = 0.0f;
        for (auto& ch : audio.data)
            for (float x : ch)
                if (std::isfinite (x))
                    peak = std::max (peak, std::abs (x));
        if (peak > 1.0f)
        {
            for (auto& ch : audio.data)
                for (float& x : ch)
                    x = std::isfinite (x) ? x / peak : 0.0f;
            s->carriedDb = std::min (24.0f, std::floor (juce::Decibels::gainToDecibels (peak) * 10.0f) / 10.0f);
        }
        if (! encodeFlac (audio, flacBytes, cancelled))
        {
            if (cancelled && cancelled()) return {};
            // FLAC wants a whole-number rate: an odd file is moved to 48 kHz once; (0.7.0 sweep) one above FLAC's
            // 384 kHz to the top rate of its own family (705.6 kHz to 352.8, 768 to 384)
            const double rate = audio.sampleRate;
            audio = flipper::interp::resample (audio, rate <= 384000.0 ? 48000.0 : std::fmod (rate, 11025.0) == 0.0 ? 352800.0 : 384000.0);
            if (! encodeFlac (audio, flacBytes, cancelled))
            {
                r.error = "the sample could not be stored";
                return r;
            }
        }
        if (cancelled && cancelled()) return {};
        audio = {}; // release the float source before decoding its 24-bit project copy
        audio = decodeFlac (flacBytes, r.error, cancelled);
        if (cancelled && cancelled()) return {};
        if (! r.error.isEmpty())
            return r;
    }
    s->audio = std::move (audio);
    s->flac = std::move (flacBytes);

    const auto& a = s->audio;
    // Compute mono mix and STFT novelty once and reuse for both transient detection and tempo estimation
    const auto mono = flipper::slicer::mono (a);
    auto flux = flipper::slicer::novelty (mono, cancelled);
    if (cancelled && cancelled()) return {};
    s->tempos = flipper::tempo::estimateFrom (a.frames(), a.sampleRate, flux);
    s->hits = flipper::slicer::transientsFrom (mono, a.sampleRate, std::move (flux), 1.0);  // every hit with its margin: the sensitivity slider picks from them
    const std::string fileName = s->name.toStdString();
    s->nameBpm = flipper::tempo::bpmFromName (fileName);
    s->loopGuess = flipper::tempo::guessLoop (a.frames(), a.sampleRate, fileName);
    // the file name and its two parent folders
    juce::File f (path);
    const auto parent = f.getParentDirectory();
    const auto folders = flipperplug::unicode::nfc ((path.isEmpty() ? juce::String() : parent.getParentDirectory().getFileName() + "/" + parent.getFileName() + "/") + name);
    s->drumsGuess = flipper::tempo::guessDrums (folders.toStdString());
    s->peaks.build (a);
    s->id = nextId++;
    r.sample = std::move (s);
    return r;
}
} // namespace

void Peaks::build (const flipper::Audio& a)
{
    const int64_t n = a.frames();
    const auto buckets = (size_t) ((n + bucket - 1) / bucket);
    lo.assign (buckets, 0.0f);
    hi.assign (buckets, 0.0f);
    for (size_t b = 0; b < buckets; ++b)
    {
        float mn = 0.0f, mx = 0.0f;
        bool first = true;
        const int64_t from = (int64_t) b * bucket, to = std::min<int64_t> (n, from + bucket);
        for (int c = 0; c < a.channels(); ++c)
            for (int64_t i = from; i < to; ++i)
            {
                const float v = a.data[(size_t) c][(size_t) i];
                mn = first ? v : std::min (mn, v);
                mx = first ? v : std::max (mx, v);
                first = false;
            }
        lo[b] = mn;
        hi[b] = mx;
    }
    // 3-level mipmap pyramid (64 -> 512 -> 4096 frames) for fast zoomed-out waveform queries
    const auto b1 = (size_t) (n / bucket1);
    lo1.resize (b1);
    hi1.resize (b1);
    for (size_t k = 0; k < b1; ++k)
    {
        float mn = lo[k * 8], mx = hi[k * 8];
        for (size_t j = 1; j < 8; ++j)
        {
            mn = std::min (mn, lo[k * 8 + j]);
            mx = std::max (mx, hi[k * 8 + j]);
        }
        lo1[k] = mn;
        hi1[k] = mx;
    }
    const auto b2 = (size_t) (n / bucket2);
    lo2.resize (b2);
    hi2.resize (b2);
    for (size_t k = 0; k < b2; ++k)
    {
        float mn = lo1[k * 8], mx = hi1[k * 8];
        for (size_t j = 1; j < 8; ++j)
        {
            mn = std::min (mn, lo1[k * 8 + j]);
            mx = std::max (mx, hi1[k * 8 + j]);
        }
        lo2[k] = mn;
        hi2[k] = mx;
    }
}

std::pair<float, float> Peaks::range (int64_t a, int64_t b, const flipper::Audio& audio) const
{
    a = std::clamp<int64_t> (a, 0, audio.frames());
    b = std::clamp<int64_t> (b, a, audio.frames());
    float mn = 0.0f, mx = 0.0f;
    bool first = true;
    auto take = [&] (float l, float h) {
        mn = first ? l : std::min (mn, l);
        mx = first ? h : std::max (mx, h);
        first = false;
    };
    int64_t i = a;
    while (i < b)
    {
        if ((i & (bucket2 - 1)) == 0 && i + bucket2 <= b)
        {
            const auto k = (size_t) (i >> 12);
            take (lo2[k], hi2[k]);
            i += bucket2;
        }
        else if ((i & (bucket1 - 1)) == 0 && i + bucket1 <= b)
        {
            const auto k = (size_t) (i >> 9);
            take (lo1[k], hi1[k]);
            i += bucket1;
        }
        else if ((i & (bucket - 1)) == 0 && i + bucket <= b)
        {
            const auto k = (size_t) (i >> 6);
            take (lo[k], hi[k]);
            i += bucket;
        }
        else
        {
            const int64_t next = std::min (b, ((i >> 6) + 1) << 6);
            for (int c = 0; c < audio.channels(); ++c)
            {
                const float* ch = audio.data[(size_t) c].data();
                for (int64_t j = i; j < next; ++j)
                    take (ch[j], ch[j]);
            }
            i = next;
        }
    }
    return { mn, mx };
}

double SampleData::firstBpmGuess() const
{
    if (! loopGuess)
        return 0.0;
    if (nameBpm > 0.0)
        return nameBpm;
    return tempos.empty() ? 0.0 : std::round (tempos.front().bpm * 100.0) / 100.0;
}

namespace
{
LoadResult loadFileAll (const juce::File& file, const LoadCancelled& cancelled)
{
    LoadResult r;
    std::unique_ptr<juce::AudioFormatReader> reader;
    {
        std::lock_guard lk (formatsMutex);
        reader.reset (formats().createReaderFor (file));
    }
    if (reader == nullptr)
    {
        r.error = file.existsAsFile() ? "this file type can't be read" : "the file was not found";
       #if ! JUCE_MAC
        // (0.7.0) m4a and caf are read by the Mac's own decoder: on Windows they are offered but cannot open
        if (file.existsAsFile() && (file.hasFileExtension ("m4a") || file.hasFileExtension ("caf")))
            r.error = "m4a and caf files open on the Mac only: save it as wav or flac";
       #endif
        return r;
    }
    if (auto fixed = salvageWav (file); ! fixed.isEmpty())
    {
        std::lock_guard lk (formatsMutex);
        if (auto* f = formats().findFormatForFileExtension (file.getFileExtension()))
            if (auto* fixedReader = f->createReaderFor (new juce::MemoryInputStream (std::move (fixed)), true))
                reader.reset (fixedReader);
    }
    // (0.7.0 sweep) a FLAC cut short: what the decoder really finds counts (also for the 10 minutes), never the
    // header's length padded with silence. Asked when the header says too long, or when the sound ends on an exact 0
    // (as the padding does; a whole file that ends so is decoded a second time, to the same length)
    const bool isFlac = reader->getFormatName() == juce::FlacAudioFormat().getFormatName();
    bool counted = false;
    if (isFlac && reader->sampleRate > 0.0 && (double) reader->lengthInSamples / reader->sampleRate > SampleData::maxSeconds)
        if (auto c = flacCounted (file))
        {
            reader = std::move (c);
            counted = true;
        }
    auto audio = fromReader (*reader, r.error, cancelled);
    if (cancelled && cancelled()) return {};
    if (! r.error.isEmpty())
        return r;
    if (isFlac && ! counted && std::all_of (audio.data.begin(), audio.data.end(), [] (const std::vector<float>& ch) { return ch.back() == 0.0f; }))
        if (const auto c = flacCounted (file); c != nullptr && c->lengthInSamples < audio.frames())
        {
            if (c->lengthInSamples <= 0)
            {
                r.error = "the file is empty";
                return r;
            }
            for (auto& ch : audio.data)
                ch.resize ((size_t) c->lengthInSamples);
        }
    return finish (std::move (audio), file.getFileName(), file.getFullPathName(), {}, cancelled);
}

LoadResult tooLarge()
{
    LoadResult r;
    r.error = "the file is too large for memory";
    return r;
}
} // namespace

// (0.7.0 sweep) a sample too big for this computer's memory (decoding, the FLAC copy, the analysis): an error, never
// a crash of the host
LoadResult loadFile (const juce::File& file, const LoadCancelled& cancelled)
{
    try
    {
        return loadFileAll (file, cancelled);
    }
    catch (const std::bad_alloc&)
    {
        return tooLarge();
    }
}

LoadResult loadFlac (const juce::MemoryBlock& flacBytes, const juce::String& name, const juce::String& path)
{
    try
    {
        LoadResult r;
        const auto expected = storedFlacLength (flacBytes);
        juce::FlacAudioFormat flac;
        std::unique_ptr<juce::AudioFormatReader> counted;
        if (expected > 0)
            counted.reset (flac.createReaderFor (new FlacWithoutLength<juce::MemoryInputStream> (flacBytes, false), true));
        if (counted == nullptr || counted->lengthInSamples != expected)
        {
            r.error = "the stored sample is damaged";
            return r;
        }
        auto audio = fromReader (*counted, r.error);
        if (! r.error.isEmpty())
            return r;
        return finish (std::move (audio), name, path, flacBytes);
    }
    catch (const std::bad_alloc&)
    {
        return tooLarge();
    }
}

LoadResult loadAudio (flipper::Audio audio, const juce::String& name, const juce::String& path, const LoadCancelled& cancelled)
{
    LoadResult r;
    if (audio.frames() <= 0 || audio.channels() < 1)
    {
        r.error = "the file is empty";
        return r;
    }
    try
    {
        if (audio.channels() > 2)
            audio.data.resize (2);
        flipper::sanitize (audio);
        return finish (std::move (audio), name, path, {}, cancelled);
    }
    catch (const std::bad_alloc&)
    {
        return tooLarge();
    }
}

std::shared_ptr<const SampleData> heardAs (const SampleData& s, Channels mode)
{
    if (mode == Channels::stereo || s.audio.channels() < 2 || s.audio.frames() <= 0)
        return nullptr;
    auto h = std::make_shared<SampleData>();
    h->name = s.name;
    h->path = s.path;
    h->audio = flipper::Audio (1, s.audio.frames(), s.audio.sampleRate);
    const float* l = s.audio.channel (0);
    const float* r = s.audio.channel (1);
    float* out = h->audio.channel (0);
    const int64_t n = s.audio.frames();
    for (int64_t i = 0; i < n; ++i)
        out[i] = mode == Channels::left ? l[i] : mode == Channels::right ? r[i] : mode == Channels::mid ? 0.5f * (l[i] + r[i]) : 0.5f * (l[i] - r[i]);
    h->hits = flipper::slicer::transients (h->audio, 1.0);  // the auto chop and the magnet: what is heard
    h->tempos = s.tempos;                                     // (a loop's length is the sample's)
    h->nameBpm = s.nameBpm;
    h->loopGuess = s.loopGuess;
    h->drumsGuess = s.drumsGuess;
    h->carriedDb = s.carriedDb;
    h->peaks.build (h->audio);
    h->id = nextId++;  // (its own: the caches keyed by a sample see a new one)
    return h;
}

std::shared_ptr<const flipper::Source> makeSource (const SampleData& s, double engineRate)
{
    auto src = std::make_shared<flipper::Source>();
    const double fileRate = s.audio.sampleRate;
    const bool same = std::abs (fileRate - engineRate) < 1e-6;
    src->audio = same ? s.audio : flipper::interp::resample (s.audio, engineRate);
    src->audio.sampleRate = engineRate;
    src->hits.reserve (s.hits.size());
    for (auto& h : s.hits)
        src->hits.push_back (same ? h.start : (int64_t) std::llround ((double) h.start * engineRate / fileRate));
    src->id = nextId++;  // bakes are keyed by it: a new rate is a new source
    return src;
}

std::vector<float> sliceBrightness (const SampleData& s, const Chop& c)
{
    const auto& a = s.audio;
    const int count = c.sliceCount();
    std::vector<float> out ((size_t) count, 0.5f);
    const int64_t frames = a.frames();
    if (frames < 2 || a.sampleRate <= 0.0)
        return out;
    const float* l = a.channel (0);
    const float* r = a.channel (1);  // a mono sample: the same channel twice
    const auto window = (int64_t) (0.5 * a.sampleRate);  // the start says what the pad sounds like; long slices cost no more
    const double lo = std::log2 (150.0), hi = std::log2 (6000.0);
    for (int k = 0; k < count; ++k)
    {
        const int64_t from = std::clamp<int64_t> (c.sliceStart (k), 0, frames);
        const int64_t to = std::clamp<int64_t> (std::min (c.sliceEnd (k), from + window), from, frames);
        if (to - from < 2)
            continue;
        // float sums in short runs, double across them: fast, and exact enough over 0.5 s
        double energy = 0.0, change = 0.0;
        float prev = 0.5f * (l[from] + r[from]);
        energy += (double) (prev * prev);
        for (int64_t i = from + 1; i < to;)
        {
            const int64_t runEnd = std::min (to, i + 256);
            float e = 0.0f, d = 0.0f;
            for (; i < runEnd; ++i)
            {
                const float x = 0.5f * (l[i] + r[i]);
                const float step = x - prev;
                e += x * x;
                d += step * step;
                prev = x;
            }
            energy += (double) e;
            change += (double) d;
        }
        const double meanSquare = energy / (double) (to - from), meanChange = change / (double) (to - from - 1);
        // a recording's quiet part is its noise floor, and noise measures as bright as it gets: below -60 dB RMS a
        // slice counts as silent (the middle colour), easing into its own colour up to -50 dB so a slice near the
        // floor does not jump between the ends
        const double weight = juce::jlimit (0.0, 1.0, (10.0 * std::log10 (std::max (meanSquare, 1e-20)) + 60.0) / 10.0);
        if (weight <= 0.0)
            continue;
        const double f = a.sampleRate / juce::MathConstants<double>::twoPi * std::sqrt (meanChange / meanSquare);
        const double b = juce::jlimit (0.0, 1.0, (std::log2 (std::max (f, 1.0)) - lo) / (hi - lo));
        out[(size_t) k] = (float) (0.5 + weight * (b - 0.5));
    }
    return out;
}
} // namespace flipperplug
