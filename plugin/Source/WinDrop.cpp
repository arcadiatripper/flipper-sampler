// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "FlipperFolder.h"
#include "WinDrop.h"
#include "FileCommit.h"
#include "Unicode.h"
#include "I18n.h"
#include "SheetDialog.h"
#include <juce_audio_formats/juce_audio_formats.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <ole2.h>
 #include <shlobj.h>
 #include <shellapi.h>
 #pragma comment(lib, "Ole32.lib")
 #pragma comment(lib, "Shell32.lib")
#endif

namespace flipperplug::windrop
{
juce::File logFile()
{
   #if JUCE_MAC
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support/" FLIPPER_SETTINGS_FOLDER "/drop-log.txt");
   #else
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (FLIPPER_SETTINGS_FOLDER "/drop-log.txt");
   #endif
}

bool logOn()
{
    return juce::SystemStats::getEnvironmentVariable ("FLIPPER_DROP_LOG", {}) == "1"
           || logFile().getSiblingFile ("drop-log.on").existsAsFile();
}

static juce::File testDropped;
void useDroppedFolderForTests (const juce::File& f) { testDropped = f; }

juce::File droppedFolder()
{
    if (testDropped != juce::File())
        return testDropped;
    return flipperplug::folder::sub ("dropped");  // (after 0.7.3: the flipper folder)
}

// --- shared by the Windows and the Mac drop (0.7.5: the Mac drop, MacDrop.mm) ---

void log (const juce::String& s)
{
    if (! logOn())
        return;
   #if JUCE_WINDOWS
    static constexpr const char* eol = "\r\n";
   #else
    static constexpr const char* eol = "\n";
   #endif
    auto f = logFile();
    f.getParentDirectory().createDirectory();
    if (f.getSize() > 2 * 1024 * 1024)
        f.deleteFile();
    f.appendText (juce::Time::getCurrentTime().toString (true, true, true, true) + "  " + s + eol, false, false, eol);
}


// a look at the first bytes: text if it reads as text, hex otherwise
juce::String preview (const void* data, size_t size)
{
    const auto n = std::min<size_t> (size, 200);
    auto* b = static_cast<const uint8_t*> (data);
    juce::String text, hex;
    bool printable = true;
    for (size_t i = 0; i < n; ++i)
    {
        hex << juce::String::toHexString (b[i]).paddedLeft ('0', 2) << ' ';
        const auto c = b[i];
        if (c != 0 && (c < 32 || c > 126) && c != '\r' && c != '\n' && c != '\t')
            printable = false;
    }
    // UTF-16 text (every second byte 0) shows as text too
    if (! printable && n >= 4 && b[1] == 0 && b[3] == 0)
        return "utf16: " + juce::String (juce::CharPointer_UTF16 ((const juce::CharPointer_UTF16::CharType*) data),
                                         juce::CharPointer_UTF16 ((const juce::CharPointer_UTF16::CharType*) (b + (n & ~(size_t) 1))))
                                 .replace ("\r", "\\r").replace ("\n", "\\n").replace (juce::String::charToString (0), "\\0");
    if (printable)
    {
        for (size_t i = 0; i < n; ++i)
            text << (b[i] == 0 ? juce::String ("\\0") : juce::String::charToString ((juce::juce_wchar) b[i]));
        return "text: " + text.replace ("\r", "\\r").replace ("\n", "\\n");
    }
    return "hex: " + hex.trimEnd();
}


const juce::StringArray& audioExts()
{
    static const juce::StringArray e { "wav", "wave", "aif", "aiff", "flac", "mp3", "ogg", "m4a", "caf", "opus", "flip" };
    return e;
}

// what the first bytes say the file is (a clip offered without a usable name)
juce::String sniff (const juce::File& f)
{
    juce::FileInputStream in (f);
    uint8_t b[12] {};
    if (! in.openedOk() || in.read (b, 12) < 12)
        return {};
    auto is = [&] (int at, const char* s) { return std::memcmp (b + at, s, std::strlen (s)) == 0; };
    if ((is (0, "RIFF") || is (0, "RF64") || is (0, "BW64")) && is (8, "WAVE"))
        return "wav";
    if (is (0, "FORM") && (is (8, "AIFF") || is (8, "AIFC")))
        return "aif";
    if (is (0, "fLaC"))
        return "flac";
    if (is (0, "OggS"))
        return "ogg";
    if (is (0, "ID3") || (b[0] == 0xff && (b[1] & 0xe0) == 0xe0))
        return "mp3";
    if (is (4, "ftyp"))
        return "m4a";
    if (is (0, "caff"))
        return "caf";
    return {};
}

juce::String usableName (juce::String name)
{
    name = name.fromLastOccurrenceOf ("\\", false, false).fromLastOccurrenceOf ("/", false, false);
    name = unicode::legalFileName (name.trim().isEmpty() ? juce::String ("dropped") : name);
    if (! audioExts().contains (juce::File (name).getFileExtension().trimCharactersAtStart (".").toLowerCase()))
        name << ".wav";  // a guess for the drag; the drop looks at the bytes
    return name;
}

juce::File freeFileFor (const juce::String& name)
{
    const auto file = droppedFolder().getChildFile (name);
    auto candidate = file;
    const auto stem = file.getFileNameWithoutExtension();
    const auto suffix = file.getFileExtension();
    for (int k = 2; candidate.exists() || candidate.isSymbolicLink(); ++k)
    {
        if (k > 1024)
            return file.getSiblingFile (stem + " " + juce::Uuid().toString() + suffix);
        candidate = file.getSiblingFile (stem + " (" + juce::String (k) + ")" + suffix);
    }
    return candidate;
}

bool publishDrop (const juce::File& staged, const juce::File& destination)
{
    return staged.existsAsFile() && staged.getSize() > 0 && files::publishNew (staged, destination);
}

// (0.6.4) Cubase drags an event from a track or the Pool as text: <vst-xml><region><filename>…</filename><start>…
// </start><length>…</length>… (frames of the file). Each region's file; a region that is part of its file is written out
// as that part alone (Music\flipper\dropped, the original untouched), with write; without, the file itself (the drag)
juce::StringArray filesInVstXml (const juce::String& text, bool write)
{
    juce::StringArray out;
    const auto xml = juce::parseXML (text);
    if (xml == nullptr || ! xml->getTagName().equalsIgnoreCase ("vst-xml"))
        return out;
    std::function<void (const juce::XmlElement&)> visit = [&] (const juce::XmlElement& e) {
        for (auto* c : e.getChildIterator())
        {
            if (! c->getTagName().equalsIgnoreCase ("region"))
            {
                visit (*c);
                continue;
            }
            const auto path = c->getChildElementAllSubText ("filename", {}).trim();
            const juce::File file (path);
            if (! juce::File::isAbsolutePath (path) || ! file.existsAsFile())
                continue;
            auto number = [&] (const char* tag) {
                const auto t = c->getChildElementAllSubText (tag, {}).trim();
                return t.isEmpty() ? -1.0 : t.getDoubleValue();
            };
            const double start = number ("start"), length = number ("length"), end = number ("end");
            if (! write || (start <= 0.0 && length < 0.0 && end < 0.0))
            {
                out.addIfNotAlreadyThere (file.getFullPathName());
                continue;
            }
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (file));
            if (rd == nullptr)
            {
                out.addIfNotAlreadyThere (file.getFullPathName());
                continue;
            }
            const auto total = rd->lengthInSamples;
            if (total <= 0 || ! std::isfinite (start) || ! std::isfinite (length) || ! std::isfinite (end))
                continue;
            const auto frame = [] (double x, juce::int64 limit) -> juce::int64 {
                if (x <= 0) return 0;
                if (x >= (double) limit) return limit;
                return (juce::int64) std::llround (x);
            };
            const auto a = frame (start, total);
            const auto b = length >= 0.0 ? a + frame (length, total - a)
                                         : end >= 0.0 ? frame (end, total) : total;
            log ("vst-xml region: " + juce::String (b - a) + " frames");
            if (b - a <= 0 || (a == 0 && b == total))
            {
                out.addIfNotAlreadyThere (file.getFullPathName());
                continue;
            }
            // the part alone, as a WAV beside the other dropped files
            const auto to = freeFileFor (juce::File::createLegalFileName (file.getFileNameWithoutExtension()) + " (" + juce::String (a) + "-" + juce::String (b) + ").wav");
            to.getParentDirectory().createDirectory();
            juce::TemporaryFile stage (to, files::stagingFile (to));
            // (0.7.0) copied a piece at a time (the whole region was read into memory at once, and past 2^31 frames
            // its length overflowed); a part that could not be written goes, the whole file loads instead
            const int channels = (int) std::max<unsigned> (1, rd->numChannels);
            bool ok = false;
            {
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::OutputStream> os (stage.getFile().createOutputStream().release());
                if (os != nullptr)
                    if (auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}
                                                              .withSampleRate (rd->sampleRate)
                                                              .withNumChannels (channels)
                                                              .withBitsPerSample (24)))
                    {
                        constexpr int piece = 65536;
                        juce::AudioBuffer<float> buf (channels, piece);
                        ok = true;
                        for (juce::int64 at = a; ok && at < b;)
                        {
                            const int n = (int) std::min<juce::int64> (piece, b - at);
                            ok = rd->read (&buf, 0, n, at, true, true) && w->writeFromAudioSampleBuffer (buf, 0, n);
                            at += n;
                        }
                    }
            }
            if (ok && stage.getFile().existsAsFile())
            {
                // The writer finishes the header in its destructor. Check the actual completed region.
                juce::WavAudioFormat format;
                auto stream = stage.getFile().createInputStream();
                std::unique_ptr<juce::AudioFormatReader> check (stream ? format.createReaderFor (stream.release(), true) : nullptr);
                ok = check != nullptr && check->lengthInSamples == b - a && check->numChannels == (unsigned) channels;
                check.reset();
                ok = ok && publishDrop (stage.getFile(), to);
            }
            else
                ok = false;
            out.addIfNotAlreadyThere (ok ? to.getFullPathName() : file.getFullPathName());
        }
    };
    visit (*xml);
    return out;
}

// a text naming files: each line an existing file's path or file:// URL
juce::StringArray filesInText (const juce::String& text)
{
    juce::StringArray out;
    for (auto line : juce::StringArray::fromLines (text))
    {
        line = line.trim().unquoted();
        if (line.isEmpty())
            continue;
        if (line.startsWithIgnoreCase ("file:"))
            line = juce::URL (line).getLocalFile().getFullPathName();
        if (! juce::File::isAbsolutePath (line) || ! juce::File (line).existsAsFile())
            return {};
        out.add (line);
    }
    return out;
}

#if JUCE_WINDOWS
namespace
{
juce::String formatName (CLIPFORMAT cf)
{
    switch (cf)
    {
        case CF_TEXT: return "CF_TEXT";
        case CF_BITMAP: return "CF_BITMAP";
        case CF_OEMTEXT: return "CF_OEMTEXT";
        case CF_DIB: return "CF_DIB";
        case CF_WAVE: return "CF_WAVE";
        case CF_RIFF: return "CF_RIFF";
        case CF_UNICODETEXT: return "CF_UNICODETEXT";
        case CF_HDROP: return "CF_HDROP";
        case CF_LOCALE: return "CF_LOCALE";
        default: break;
    }
    wchar_t name[256] {};
    if (GetClipboardFormatNameW (cf, name, 255) > 0)
        return juce::String (name);
    return "#" + juce::String ((int) cf);
}

juce::String tymedName (DWORD t)
{
    juce::StringArray s;
    if (t & TYMED_HGLOBAL) s.add ("hglobal");
    if (t & TYMED_FILE) s.add ("file");
    if (t & TYMED_ISTREAM) s.add ("stream");
    if (t & TYMED_ISTORAGE) s.add ("storage");
    if (t & TYMED_GDI) s.add ("gdi");
    if (t & TYMED_MFPICT) s.add ("mfpict");
    if (t & TYMED_ENHMF) s.add ("enhmf");
    return s.joinIntoString ("|");
}

struct Global
{
    Global (IDataObject* o, CLIPFORMAT cf, LONG index = -1)
    {
        FORMATETC f { cf, nullptr, DVASPECT_CONTENT, index, TYMED_HGLOBAL };
        if (SUCCEEDED (o->GetData (&f, &medium)) && medium.tymed == TYMED_HGLOBAL && medium.hGlobal != nullptr)
        {
            size = GlobalSize (medium.hGlobal);
            data = GlobalLock (medium.hGlobal);
        }
    }
    ~Global()
    {
        if (data != nullptr)
            GlobalUnlock (medium.hGlobal);
        if (medium.tymed != TYMED_NULL)
            ReleaseStgMedium (&medium);
    }
    STGMEDIUM medium {};
    void* data = nullptr;
    SIZE_T size = 0;
};

juce::String describeFormats (IDataObject* o)
{
    juce::String out;
    IEnumFORMATETC* e = nullptr;
    if (FAILED (o->EnumFormatEtc (DATADIR_GET, &e)) || e == nullptr)
        return "  (no format list)";
    FORMATETC f {};
    ULONG got = 0;
    while (e->Next (1, &f, &got) == S_OK && got == 1)
    {
        out << "  " << formatName (f.cfFormat) << "  (" << (int) f.cfFormat << ", " << tymedName (f.tymed) << ", aspect " << (int) f.dwAspect
            << ", index " << (int) f.lindex << ")";
        if (f.tymed & TYMED_HGLOBAL)
        {
            Global g (o, f.cfFormat, f.lindex);
            if (g.data != nullptr)
                out << "  " << (int) g.size << " bytes  " << preview (g.data, g.size);
            else
                out << "  (no hglobal given)";
        }
        else if (f.tymed & TYMED_ISTREAM)
        {
            FORMATETC fs = f;
            fs.tymed = TYMED_ISTREAM;
            STGMEDIUM m {};
            if (SUCCEEDED (o->GetData (&fs, &m)) && m.tymed == TYMED_ISTREAM && m.pstm != nullptr)
            {
                STATSTG st {};
                if (SUCCEEDED (m.pstm->Stat (&st, STATFLAG_NONAME)))
                    out << "  stream of " << juce::String ((juce::int64) st.cbSize.QuadPart) << " bytes";
                ReleaseStgMedium (&m);
            }
        }
        if (f.ptd != nullptr)
            CoTaskMemFree (f.ptd);
        out << "\r\n";
    }
    e->Release();
    return out.trimEnd();
}
bool writeContents (IDataObject* o, CLIPFORMAT cfContents, LONG index, juce::int64 knownSize, const juce::File& to)
{
    FORMATETC f { cfContents, nullptr, DVASPECT_CONTENT, index, TYMED_HGLOBAL | TYMED_ISTREAM };
    STGMEDIUM m {};
    if (FAILED (o->GetData (&f, &m)))
    {
        log ("FileContents " + juce::String ((int) index) + ": GetData failed");
        return false;
    }
    to.getParentDirectory().createDirectory();
    bool ok = false;
    {
        juce::FileOutputStream out (to);
        if (out.openedOk())
        {
            out.setPosition (0);
            out.truncate();
            if (m.tymed == TYMED_HGLOBAL && m.hGlobal != nullptr)
            {
                const auto size = (size_t) (knownSize >= 0 ? std::min<juce::int64> (knownSize, (juce::int64) GlobalSize (m.hGlobal))
                                                           : (juce::int64) GlobalSize (m.hGlobal));
                if (auto* p = GlobalLock (m.hGlobal))
                {
                    ok = out.write (p, size);
                    GlobalUnlock (m.hGlobal);
                }
            }
            else if (m.tymed == TYMED_ISTREAM && m.pstm != nullptr)
            {
                LARGE_INTEGER zero {};
                m.pstm->Seek (zero, STREAM_SEEK_SET, nullptr);
                std::vector<char> buf (1 << 16);
                ok = true;
                for (;;)
                {
                    ULONG n = 0;
                    const auto hr = m.pstm->Read (buf.data(), (ULONG) buf.size(), &n);
                    if (n > 0 && ! out.write (buf.data(), n))
                    {
                        ok = false;
                        break;
                    }
                    if (FAILED (hr))
                    {
                        ok = false;
                        break;
                    }
                    if (hr == S_FALSE || n == 0)
                        break;
                }
            }
            out.flush();
        }
    }
    ReleaseStgMedium (&m);
    if (! ok || to.getSize() == 0)
    {
        to.deleteFile();
        log ("FileContents " + juce::String ((int) index) + ": nothing written");
        return false;
    }
    return true;
}

} // namespace

Read read (void* dataObject, bool write)
{
    auto* o = static_cast<IDataObject*> (dataObject);
    Read r;
    if (o == nullptr)
        return r;
    if (logOn())
        r.formats = describeFormats (o);

    {
        Global g (o, CF_HDROP);
        if (g.data != nullptr)
        {
            auto drop = (HDROP) g.data;
            const auto n = DragQueryFileW (drop, ~0u, nullptr, 0);
            for (UINT i = 0; i < n; ++i)
            {
                std::vector<wchar_t> name (DragQueryFileW (drop, i, nullptr, 0) + 1);
                DragQueryFileW (drop, i, name.data(), (UINT) name.size());
                r.files.add (juce::String (name.data()));
            }
            if (! r.files.isEmpty())
                return r;
        }
    }

    // virtual files: a descriptor (names, sizes) and each one's contents
    const auto cfW = (CLIPFORMAT) RegisterClipboardFormatW (L"FileGroupDescriptorW");
    const auto cfA = (CLIPFORMAT) RegisterClipboardFormatW (L"FileGroupDescriptor");
    const auto cfContents = (CLIPFORMAT) RegisterClipboardFormatW (L"FileContents");
    struct Item { juce::String name; juce::int64 size; };
    std::vector<Item> items;
    {
        Global g (o, cfW);
        if (g.data != nullptr && g.size >= sizeof (UINT))
        {
            auto* d = static_cast<const FILEGROUPDESCRIPTORW*> (g.data);
            for (UINT i = 0; i < d->cItems && sizeof (UINT) + (i + 1) * sizeof (FILEDESCRIPTORW) <= g.size; ++i)
            {
                const auto& fd = d->fgd[i];
                const bool dir = (fd.dwFlags & FD_ATTRIBUTES) != 0 && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                const juce::int64 size = (fd.dwFlags & FD_FILESIZE) != 0 ? ((juce::int64) fd.nFileSizeHigh << 32) | fd.nFileSizeLow : -1;
                items.push_back ({ dir ? juce::String() : juce::String (fd.cFileName), size });
            }
        }
    }
    if (items.empty())
    {
        Global g (o, cfA);
        if (g.data != nullptr && g.size >= sizeof (UINT))
        {
            auto* d = static_cast<const FILEGROUPDESCRIPTORA*> (g.data);
            for (UINT i = 0; i < d->cItems && sizeof (UINT) + (i + 1) * sizeof (FILEDESCRIPTORA) <= g.size; ++i)
            {
                const auto& fd = d->fgd[i];
                const bool dir = (fd.dwFlags & FD_ATTRIBUTES) != 0 && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                const juce::int64 size = (fd.dwFlags & FD_FILESIZE) != 0 ? ((juce::int64) fd.nFileSizeHigh << 32) | fd.nFileSizeLow : -1;
                items.push_back ({ dir ? juce::String() : juce::String (fd.cFileName), size });
            }
        }
    }
    bool nonAudio = false;
    for (size_t i = 0; i < items.size(); ++i)
    {
        if (items[i].name.isEmpty())
            continue;
        const auto name = usableName (items[i].name);
        r.virtualFiles = true;
        if (! write)
        {
            r.files.add (droppedFolder().getChildFile (name).getFullPathName());
            continue;
        }
        auto to = freeFileFor (name);
        if (! writeContents (o, cfContents, (LONG) i, items[i].size, to))
            continue;
        const auto kind = sniff (to);
        const auto ext = to.getFileExtension().trimCharactersAtStart (".").toLowerCase();
        // (0.7.0) a virtual file that is no audio (its name had no audio extension and its bytes are none): it goes
        // (it stayed in the dropped folder for good, and failed to load)
        if (kind.isEmpty() && ! audioExts().contains (juce::File (items[i].name).getFileExtension().trimCharactersAtStart (".").toLowerCase()))
        {
            log ("not audio, removed: " + to.getFullPathName());
            to.deleteFile();
            nonAudio = true;
            continue;
        }
        if (kind.isNotEmpty() && kind != ext && ! (kind == "aif" && ext == "aiff") && ! (kind == "wav" && ext == "wave"))
        {
            const auto renamed = freeFileFor (to.getFileNameWithoutExtension() + "." + kind);
            if (to.moveFileTo (renamed))
                to = renamed;
        }
        log ("wrote " + to.getFullPathName() + " (" + juce::String (to.getSize()) + " bytes)");
        r.files.add (to.getFullPathName());
    }
    if (! r.files.isEmpty())
        return r;
    if (write && r.virtualFiles)
        r.error = nonAudio ? "this file type can't be read" : "the dropped file could not be saved";  // (0.7.0 sweep) said on the drop (unless the text below has files)

    {
        Global g (o, CF_UNICODETEXT);
        if (g.data != nullptr)
        {
            auto* p = (const wchar_t*) g.data;
            r.text = juce::String (p, (size_t) wcsnlen (p, g.size / sizeof (wchar_t)));
            r.files = r.text.contains ("<vst-xml") ? filesInVstXml (r.text, write) : filesInText (r.text);
            if (! r.files.isEmpty())
                r.text.clear();
        }
    }
    return r;
}

namespace testing
{
void* newObject()
{
    IDataObject* o = nullptr;
    SHCreateDataObject (nullptr, 0, nullptr, nullptr, IID_IDataObject, (void**) &o);
    return o;
}

void release (void* o)
{
    if (o != nullptr)
        static_cast<IDataObject*> (o)->Release();
}

static bool putCf (void* object, CLIPFORMAT cf, const void* data, size_t size, LONG index)
{
    auto h = GlobalAlloc (GMEM_MOVEABLE, size);
    if (h == nullptr)
        return false;
    std::memcpy (GlobalLock (h), data, size);
    GlobalUnlock (h);
    FORMATETC f { cf, nullptr, DVASPECT_CONTENT, index, TYMED_HGLOBAL };
    STGMEDIUM m {};
    m.tymed = TYMED_HGLOBAL;
    m.hGlobal = h;
    if (SUCCEEDED (static_cast<IDataObject*> (object)->SetData (&f, &m, TRUE)))
        return true;
    GlobalFree (h);
    return false;
}

bool put (void* object, const char* format, const void* data, size_t size, long index)
{
    const auto cf = juce::String (format) == "text" ? (CLIPFORMAT) CF_UNICODETEXT
                                                     : (CLIPFORMAT) RegisterClipboardFormatW (juce::String (format).toWideCharPointer());
    return putCf (object, cf, data, size, (LONG) index);
}

bool putFileList (void* object, const juce::StringArray& paths)
{
    std::vector<char> d (sizeof (DROPFILES));
    for (auto& p : paths)
    {
        const auto at = d.size();
        d.resize (at + (size_t) (p.length() + 1) * sizeof (wchar_t), 0);
        std::memcpy (d.data() + at, p.toWideCharPointer(), (size_t) p.length() * sizeof (wchar_t));
    }
    d.resize (d.size() + sizeof (wchar_t), 0);
    auto* df = (DROPFILES*) d.data();
    df->pFiles = sizeof (DROPFILES);
    df->fWide = TRUE;
    return putCf (object, CF_HDROP, d.data(), d.size(), -1);
}

bool putVirtualFile (void* object, const juce::String& name, const juce::MemoryBlock& contents)
{
    FILEGROUPDESCRIPTORW g {};
    g.cItems = 1;
    g.fgd[0].dwFlags = FD_FILESIZE;
    g.fgd[0].nFileSizeLow = (DWORD) contents.getSize();
    name.copyToUTF16 ((juce::CharPointer_UTF16::CharType*) g.fgd[0].cFileName, sizeof (g.fgd[0].cFileName));
    return putCf (object, (CLIPFORMAT) RegisterClipboardFormatW (L"FileGroupDescriptorW"), &g, sizeof g, -1)
           && putCf (object, (CLIPFORMAT) RegisterClipboardFormatW (L"FileContents"), contents.getData(), contents.getSize(), 0);
}
} // namespace testing

namespace
{
struct Target final : public IDropTarget
{
    explicit Target (juce::Component& e) : editor (&e) {}

    HRESULT __stdcall QueryInterface (REFIID id, void** out) override
    {
        if (out == nullptr)
            return E_POINTER;
        if (id == IID_IUnknown || id == IID_IDropTarget)
        {
            *out = static_cast<IDropTarget*> (this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG __stdcall AddRef() override { return (ULONG) ++refs; }
    ULONG __stdcall Release() override
    {
        const auto n = --refs;
        if (n == 0)
            delete this;
        return (ULONG) n;
    }

    HRESULT __stdcall DragEnter (IDataObject* o, DWORD keys, POINTL pt, DWORD* effect) override
    {
        const auto r = read (o, false);
        info.clear();
        info.files = r.files;
        info.text = r.text;
        if (logOn())
            log ("drag enter: " + juce::String (r.files.size()) + " file(s)" + (r.virtualFiles ? " (virtual)" : "")
                 + (r.files.isEmpty() ? juce::String() : ": " + r.files.joinIntoString (" | "))
                 + (r.text.isEmpty() ? juce::String() : ", text: " + r.text.substring (0, 2000)) + "\r\n" + r.formats);
        return DragOver (keys, pt, effect);
    }

    HRESULT __stdcall DragOver (DWORD, POINTL pt, DWORD* effect) override
    {
        auto* peer = getPeer();
        if (effect == nullptr)
            return E_INVALIDARG;
        *effect = DROPEFFECT_NONE;
        if (peer == nullptr || info.isEmpty())
            return S_OK;
        info.position = position (*peer, pt);
        *effect = peer->handleDragMove (info) ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }

    HRESULT __stdcall DragLeave() override
    {
        if (auto* peer = getPeer(); peer != nullptr && ! info.isEmpty())
            peer->handleDragExit (info);
        info.clear();
        return S_OK;
    }

    HRESULT __stdcall Drop (IDataObject* o, DWORD, POINTL pt, DWORD* effect) override
    {
        if (effect != nullptr)
            *effect = DROPEFFECT_NONE;
        auto* peer = getPeer();
        if (peer == nullptr || info.isEmpty())
            return S_OK;
        info.position = position (*peer, pt);
        // ask first (the place under the mouse may not want it): only then write a virtual file out
        if (! peer->handleDragMove (info))
        {
            peer->handleDragExit (info);
            info.clear();
            return S_OK;
        }
        const auto r = read (o, true);
        log ("drop: " + juce::String (r.files.size()) + " file(s): " + r.files.joinIntoString (" | "));
        if (r.files.isEmpty() && r.text.isEmpty())
        {
            peer->handleDragExit (info);
            info.clear();
            if (r.error.isNotEmpty() && editor != nullptr)  // (0.7.0 sweep) never a drop that silently does nothing
                SheetDialog::show (*editor, { "flipper", i18n::tr (r.error), { i18n::tr ("ok") } });
            return S_OK;
        }
        // the same target keeps it: handleDragMove with the same place (the files' names may have changed)
        info.files = r.files;
        info.text = r.text;
        const bool used = peer->handleDragDrop (info);
        info.clear();
        if (effect != nullptr)
            *effect = used ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }

    juce::ComponentPeer* getPeer() const { return editor != nullptr ? editor->getPeer() : nullptr; }

    static juce::Point<int> position (juce::ComponentPeer& peer, POINTL pt)
    {
        // the window's own pixels, then the peer's logical units (the same way whatever the host's DPI handling)
        POINT p { pt.x, pt.y };
        ScreenToClient ((HWND) peer.getNativeHandle(), &p);
        const auto scale = std::max (0.01, peer.getPlatformScaleFactor());
        return { juce::roundToInt (p.x / scale), juce::roundToInt (p.y / scale) };
    }

    std::atomic<long> refs { 1 };
    juce::Component::SafePointer<juce::Component> editor;
    juce::ComponentPeer::DragInfo info;
};
} // namespace

Installer::Installer (juce::Component& e) : editor (e)
{
    timerCallback();
    startTimer (500);
}

Installer::~Installer()
{
    stopTimer();
    uninstall();
}

void Installer::uninstall()
{
    if (target == nullptr)
        return;
    if (hwnd != nullptr && IsWindow ((HWND) hwnd))
        RevokeDragDrop ((HWND) hwnd);
    auto* t = static_cast<Target*> (target);
    t->editor = nullptr;
    t->Release();
    target = nullptr;
    hwnd = nullptr;
}

void Installer::timerCallback()
{
    auto* peer = editor.getPeer();
    auto* h = peer != nullptr ? peer->getNativeHandle() : nullptr;
    if (h == hwnd)
        return;
    uninstall();
    if (h == nullptr)
        return;
    // JUCE's own target is on the window: ours takes its place (JUCE's revoke when the window goes then finds ours gone)
    RevokeDragDrop ((HWND) h);
    auto* t = new Target (editor);
    const auto hr = RegisterDragDrop ((HWND) h, t);
    if (FAILED (hr))
    {
        log ("RegisterDragDrop failed: " + juce::String::toHexString ((int) hr));
        t->Release();
        // (0.7.0) a few tries, then this window is left alone (it revoked and retried every half second for good)
        if (++failures >= 5)
        {
            hwnd = h;
            log ("drop target: given up on this window");
        }
        return;
    }
    failures = 0;
    hwnd = h;
    target = t;
    log ("drop target on the window");
}
#elif ! JUCE_MAC  // (the Mac's Installer is in MacDrop.mm)
Installer::Installer (juce::Component& e) : editor (e) {}
Installer::~Installer() = default;
void Installer::timerCallback() {}
void Installer::uninstall() {}
#endif
} // namespace flipperplug::windrop
