// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "WavExport.h"
#include "FileCommit.h"
#include "Unicode.h"

namespace flipperplug::files
{
namespace
{
juce::File publishNumbered (const juce::File& staged, const juce::File& wanted, bool isFolder)
{
    const auto stem = isFolder ? wanted.getFileName() : wanted.getFileNameWithoutExtension();
    const auto ext = isFolder ? juce::String() : wanted.getFileExtension();
    for (int i = 1; i <= 1025; ++i)
    {
        const auto suffix = i > 1024 ? juce::Uuid().toString() : juce::String (i);
        const auto dest = i == 1 ? wanted : wanted.getSiblingFile (stem + " (" + suffix + ")" + ext);
        if (dest.exists() || dest.isSymbolicLink())
            continue;
        if (publishNew (staged, dest))
            return dest;
        if (! dest.exists() && ! dest.isSymbolicLink())
            break;
    }
    return {};
}

std::unique_ptr<juce::AudioFormatReader> readWav (const juce::File& f)
{
    juce::WavAudioFormat wav;
    auto stream = f.createInputStream();
    return std::unique_ptr<juce::AudioFormatReader> (stream ? wav.createReaderFor (stream.release(), true) : nullptr);
}

template <typename Write>
bool writeWav (const juce::File& f, const juce::AudioFormatWriterOptions& options, int64_t frames, Write write)
{
    if (frames <= 0 || f.exists() || f.isSymbolicLink() || ! std::isfinite (options.getSampleRate())
        || options.getSampleRate() < 1.0 || options.getSampleRate() > 768000.0)
        return false;
    auto stream = f.createOutputStream();
    if (stream == nullptr || ! stream->openedOk() || stream->getPosition() != 0)
        return false;
    auto* status = stream.get();
    std::unique_ptr<juce::OutputStream> out (std::move (stream));
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (out, options);
    if (! writer || ! write (*writer) || ! writer->flush())
        return false;
    const auto bytes = status->getPosition();
    status->flush();
    if (status->getStatus().failed())
        return false;
    writer.reset();
    // A WAV header alone can report a full duration after a short buffered write.
    const auto bits = options.getBitsPerSample();
    if (f.getSize() != bytes || bytes < 44 + frames * 2 * (bits / 8))
        return false;
    const auto reader = readWav (f);
    return reader != nullptr && reader->lengthInSamples == frames && reader->numChannels == 2
        && reader->bitsPerSample == (unsigned) bits && std::abs (reader->sampleRate - options.getSampleRate()) < 1.0;
}

juce::String safeName (const juce::String& name)
{
    // Leave space for numbering and the slice suffix, even with four-byte UTF-8 characters.
    return unicode::legalFileName (unicode::cutAt (unicode::nfc (name.trim()), 56));
}
} // namespace

juce::File saveTake (const juce::File& folder, const juce::String& baseName, const juce::AudioBuffer<float>& take, double sampleRate)
{
    if (folder == juce::File() || ! folder.createDirectory() || take.getNumChannels() != 2 || take.getNumSamples() <= 0)
        return {};
    const auto target = folder.getChildFile (safeName (baseName) + ".wav");
    juce::TemporaryFile temp (target, stagingFile (target));
    // Keep a hot sidechain as 32-bit float. A normal recording remains 24-bit PCM.
    auto options = juce::AudioFormatWriterOptions().withSampleRate (sampleRate).withNumChannels (2).withBitsPerSample (24);
    if (take.getMagnitude (0, take.getNumSamples()) > 1.0f)
        options = options.withBitsPerSample (32).withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    if (! writeWav (temp.getFile(), options, take.getNumSamples(), [&] (auto& w) {
            for (int pos = 0; pos < take.getNumSamples(); pos += 65536)
                if (! w.writeFromAudioSampleBuffer (take, pos, std::min (65536, take.getNumSamples() - pos)))
                    return false;
            return true;
        }))
        return {};
    return publishNumbered (temp.getFile(), target, false);
}

KitWavExport::KitWavExport (const juce::File& into, const juce::String& name, double sampleRate)
    : baseName (safeName (name.isNotEmpty() ? name : juce::String ("flipper kit"))),
      destination (into.getChildFile (baseName + " WAV kit")), stage (destination, stagingFile (destination)), rate (sampleRate)
{
}

bool KitWavExport::add (int index, const juce::String& name, const float* left, const float* right, int64_t frames,
                        const std::atomic<bool>& alive)
{
    if (index < 0 || index >= DrumKit::numCells || paths[(size_t) index] != juce::File() || left == nullptr || right == nullptr
        || frames <= 0 || frames > std::numeric_limits<int>::max() || ! alive.load() || ! stage.getFile().createDirectory())
        return false;
    const auto file = stage.getFile().getChildFile (juce::String (index + 1).paddedLeft ('0', 2) + " "
                                               + safeName (name.upToLastOccurrenceOf (".", false, false)) + ".wav");
    const auto opts = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (24);
    if (! writeWav (file, opts, frames, [&] (auto& w) {
            for (int64_t pos = 0; pos < frames; pos += 65536)
            {
                const float* channels[] { left + pos, right + pos };
                if (! alive.load() || ! w.writeFromFloatArrays (channels, 2, (int) std::min<int64_t> (65536, frames - pos)))
                    return false;
            }
            return true;
        }))
        return false;
    paths[(size_t) index] = file;
    lengths[(size_t) index] = (int) frames;
    slot = std::max (slot, (int) frames);
    return true;
}

juce::File KitWavExport::finish (const std::atomic<bool>& alive, juce::String& error)
{
    error = "the kit could not be saved";
    if (slot == 0 || ! alive.load())
        return {};
    const int64_t length = (int64_t) slot * DrumKit::numCells;
    if (length >= std::numeric_limits<int>::max() / 2)
    {
        error = "the kit is too long for one file of 16 slices";
        return {};
    }
    const auto dir = stage.getFile().getChildFile ("16 slices");
    if (! dir.createDirectory())
        return {};
    std::unordered_map<juce::String, juce::String> meta;
    meta["NumCuePoints"] = juce::String (DrumKit::numCells);
    for (int c = 0; c < DrumKit::numCells; ++c)
    {
        meta["Cue" + juce::String (c) + "Identifier"] = juce::String (c + 1);
        meta["Cue" + juce::String (c) + "Offset"] = juce::String (slot * c);
    }
    const auto opts = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (24).withMetadataValues (meta);
    const auto all = dir.getChildFile (baseName + " 16 slices.wav");
    const bool ok = writeWav (all, opts, length, [&] (auto& w) {
        juce::AudioBuffer<float> silence (2, 16384);
        silence.clear();
        for (size_t i = 0; i < paths.size(); ++i)
        {
            const auto& f = paths[i];
            int left = slot;
            if (f != juce::File())
            {
                const auto r = readWav (f);
                if (! r || r->lengthInSamples != lengths[i] || r->numChannels != 2 || r->bitsPerSample != 24
                    || std::abs (r->sampleRate - rate) >= 1.0 || f.getSize() < 44 + 6 * r->lengthInSamples)
                    return false;
                for (int pos = 0; pos < r->lengthInSamples;)
                {
                    const auto count = std::min (65536, (int) r->lengthInSamples - pos);
                    if (! alive.load() || ! w.writeFromAudioReader (*r, pos, count))
                        return false;
                    pos += count;
                    left -= count;
                }
            }
            while (left > 0)
            {
                const int n = std::min (silence.getNumSamples(), left);
                if (! alive.load() || ! w.writeFromAudioSampleBuffer (silence, 0, n))
                    return false;
                left -= n;
            }
        }
        return true;
    });
    if (! ok || ! alive.load())
        return {};
    const auto result = publishNumbered (stage.getFile(), destination, true);
    if (result != juce::File())
        error = {};
    return result;
}
} // namespace flipperplug::files
