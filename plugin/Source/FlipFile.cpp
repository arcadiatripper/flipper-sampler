// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "FlipFile.h"
#include "FileCommit.h"
#include <limits>

namespace flipperplug
{
namespace
{
constexpr char magic[4] = { 'F', 'L', 'I', 'P' };
constexpr size_t headerBytes = 8, sectionHeaderBytes = 16;

bool validId (const juce::String& id)
{
    if (id.length() != 4)
        return false;
    for (auto c : id)
        if (c < 0x20 || c > 0x7e)
            return false;
    return true;
}
} // namespace

const FlipFile::Section* FlipFile::find (const juce::String& id) const
{
    for (auto& s : sections)
        if (s.id == id)
            return &s;
    return nullptr;
}

void FlipFile::set (const juce::String& id, juce::MemoryBlock data, uint32_t flags)
{
    jassert (validId (id));
    for (auto& s : sections)
        if (s.id == id)
        {
            s.data = std::move (data);
            s.flags = flags;
            return;
        }
    sections.push_back ({ id, flags, std::move (data) });
}

void FlipFile::setText (const juce::String& id, const juce::String& utf8Text, uint32_t flags)
{
    const auto utf8 = utf8Text.toUTF8();
    set (id, juce::MemoryBlock (utf8.getAddress(), utf8.sizeInBytes() - 1), flags);
}

juce::String FlipFile::text (const juce::String& id) const
{
    const auto* s = find (id);
    return s != nullptr ? juce::String::fromUTF8 ((const char*) s->data.getData(), (int) s->data.getSize()) : juce::String();
}

namespace
{
bool writeSections (const FlipFile& flip, juce::OutputStream& out)
{
    if (! out.write (magic, 4) || ! out.writeShort ((short) FlipFile::format) || ! out.writeShort (0))
        return false;
    for (const auto& s : flip.sections)
    {
        if (! validId (s.id) || ! out.write (s.id.toRawUTF8(), 4) || ! out.writeInt ((int) s.flags)
            || ! out.writeInt64 ((juce::int64) s.data.getSize()) || (! s.data.isEmpty() && ! out.write (s.data.getData(), s.data.getSize())))
            return false;
    }
    return true;
}

// Read the header and each section from the same stream. Pin the initial
// length so a short read at a section boundary cannot look like clean EOF.
std::optional<FlipFile> readSections (juce::InputStream& in, const juce::StringArray& knownIds, juce::String& error)
{
    error = {};
    const auto length = in.getTotalLength();
    char head[headerBytes] {};
    if (length < (juce::int64) headerBytes || in.read (head, headerBytes) != (int) headerBytes || std::memcmp (head, magic, 4) != 0)
    {
        error = "not a flip file";
        return std::nullopt;
    }
    const auto version = juce::ByteOrder::littleEndianShort (head + 4);
    const auto damaged = [&] {
        error = "the flip is damaged";
        return std::nullopt;
    };
    if (version < 1)
        return damaged();
    if (version > FlipFile::format)
    {
        error = "this flip was made with a newer flipper. update flipper to open it";
        return std::nullopt;
    }
    FlipFile flip;
    while (in.getPosition() < length)
    {
        char header[sectionHeaderBytes] {};
        if (length - in.getPosition() < (juce::int64) sectionHeaderBytes || in.read (header, sectionHeaderBytes) != (int) sectionHeaderBytes)
            return damaged();
        for (int i = 0; i < 4; ++i)
            if (header[i] < 0x20 || header[i] > 0x7e)
                return damaged();
        const auto flags = juce::ByteOrder::littleEndianInt (header + 4);
        const auto bytes = juce::ByteOrder::littleEndianInt64 (header + 8);
        if (bytes > (juce::uint64) (length - in.getPosition()) || bytes > std::numeric_limits<size_t>::max())
            return damaged();
        FlipFile::Section s { juce::String::fromUTF8 (header, 4), flags, {} };
        if (! knownIds.contains (s.id) && (flags & FlipFile::needed) != 0)
        {
            error = "this flip was made with a newer flipper. update flipper to open it";
            return std::nullopt;
        }
        s.data.setSize ((size_t) bytes);
        auto* data = static_cast<char*> (s.data.getData());
        for (size_t pos = 0; pos < bytes;)
        {
            const auto count = (int) std::min<size_t> ((size_t) bytes - pos, 1024 * 1024);
            const int got = data != nullptr ? in.read (data + pos, count) : 0;
            if (got <= 0)
                return damaged();
            pos += (size_t) got;
        }
        flip.sections.push_back (std::move (s));
    }
    if (in.getPosition() != length || in.getTotalLength() != length)
        return damaged();
    return flip;
}
} // namespace

juce::MemoryBlock FlipFile::toMemory() const
{
    juce::MemoryBlock block;
    juce::MemoryOutputStream out (block, false);
    if (! writeSections (*this, out))
        return {};
    out.flush();
    return block;
}

bool FlipFile::write (const juce::File& file) const
{
    // Write directly from the individual sections. A large kit need not be
    // duplicated into a second, contiguous block before it can be saved.
    constexpr juce::uint64 limit = (juce::uint64) std::numeric_limits<juce::int64>::max();
    juce::uint64 bytes = headerBytes;
    for (const auto& s : sections)
    {
        if (bytes > limit - sectionHeaderBytes || s.data.getSize() > limit - bytes - sectionHeaderBytes)
            return false;
        bytes += (juce::uint64) sectionHeaderBytes + s.data.getSize();
    }
    return files::writeReplacement (file, (juce::int64) bytes, [this] (juce::OutputStream& out) { return writeSections (*this, out); });
}

std::optional<FlipFile> FlipFile::read (const void* data, size_t size, const juce::StringArray& knownIds, juce::String& error)
{
    juce::MemoryInputStream in (data, size, false);
    return readSections (in, knownIds, error);
}

std::optional<FlipFile> FlipFile::read (const juce::File& file, const juce::StringArray& knownIds, juce::String& error)
{
    auto in = file.existsAsFile() ? file.createInputStream() : nullptr;
    if (in == nullptr)
    {
        error = "the flip could not be opened";
        return std::nullopt;
    }
    return readSections (*in, knownIds, error);
}
} // namespace flipperplug
