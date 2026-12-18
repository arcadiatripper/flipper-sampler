// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Drops on Windows (0.6.4, 레네 in Cubase: "an audio event dragged from a track onto flipper does nothing"). JUCE's own
// drop target takes only a file list (CF_HDROP) or plain text and refuses anything else. A DAW dragging a clip may offer
// the file's contents instead (FileGroupDescriptorW + FileContents, the shell's "virtual files", as from a zip or a mail)
// or a format of its own. This target stands in for JUCE's on the editor's window and passes the same drag to the same
// components (FileDragAndDropTarget), so a file from Explorer works as before. On top of that:
//   - virtual files: their contents are written to Music\flipper\dropped and that file is loaded
//   - text that is a path or a file:// URL of an existing file counts as that file
// The diagnosis (off by default): with the environment variable FLIPPER_DROP_LOG=1, or a file "drop-log.on" in
// %APPDATA%\tripper\flipper, every drag over the window writes the formats it offers to drop-log.txt beside it.
// Message thread only.
// (0.7.5) The Mac (MacDrop.mm, 레네 in Logic: "an audio region dragged onto flipper does nothing"): JUCE's view takes
// file URLs and text only. Hooked into the editor's own NSView (Finder drops go to JUCE exactly as before), it also takes
//   - file promises (NSFilePromiseReceiver, and the older "Apple files promise" type): the files are written to
//     Music/flipper/dropped and loaded from there
//   - text that is a path or a file:// URL of an existing file (and Cubase's <vst-xml>, as on Windows)
// Mac diagnostics use format metadata from this editor only, with no path or pasteboard payload.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace flipperplug::windrop
{
// Puts flipper's target on the window of the editor (and again when the window is made anew); takes it off when gone
class Installer final : private juce::Timer
{
public:
    explicit Installer (juce::Component& editor);
    ~Installer() override;

private:
    void timerCallback() override;
    void uninstall();

    juce::Component& editor;
    void* hwnd = nullptr;    // the HWND (Windows), the NSView (Mac)
    void* target = nullptr;  // the IDropTarget, one reference held here
    int failures = 0;        // (0.7.0) RegisterDragDrop's failures in a row on this window
};

bool logOn();
juce::File logFile();
void log (const juce::String&);  // a line in drop-log.txt (only while the log is on)
juce::File droppedFolder();  // Music\flipper\dropped
void useDroppedFolderForTests (const juce::File&);  // the selftest's own folder (empty: back to Music)

// shared by both drops
const juce::StringArray& audioExts();
juce::String sniff (const juce::File&);            // what the first bytes say a file is ("wav", "aif", ... or empty)
juce::String usableName (juce::String name);       // a legal file name with an audio extension (".wav" a guess)
juce::File freeFileFor (const juce::String& name); // in the dropped folder, "name (2)" when taken
bool publishDrop (const juce::File& staged, const juce::File& destination);
juce::StringArray filesInVstXml (const juce::String& text, bool write);
juce::StringArray filesInText (const juce::String& text);  // each line an existing file's path or file:// URL, else none
juce::String preview (const void* data, size_t size);

#if JUCE_MAC
// (the Mac's tests) what the drop makes of a pasteboard (an NSPasteboard*): the files (the existing ones a text or a
// URL names; promises are not resolved here, their count is in promises) and the types, as the log writes them
struct MacRead
{
    juce::StringArray files;
    int promises = 0;
    juce::String types;
    juce::StringArray logicRegionFiles;  // (Logic's region type) the regions' own files, the drop's fallback
};
MacRead macRead (void* pasteboard);
namespace macTesting  // a private pasteboard of the tests' own
{
    void* newPasteboard();
    void release (void*);
    void putString (void*, const juce::String& type, const juce::String& text);  // type empty: plain text
    void putData (void*, const juce::String& type, const juce::MemoryBlock&);
    void putLogicRegion (void*, const juce::String& fullpath);  // Logic's region type, as Logic 13 writes it
#if defined (FLIPPER_SELFTEST)
    juce::StringArray testPromises (const juce::File& temporaryRoot);
#endif
} // namespace macTesting
#endif

#if JUCE_WINDOWS
// What a drag holds, read the way the target reads it (the tests feed it a data object of their own). With write, the
// virtual files are written out (on the drop); without, their names only (while dragging: never a file written then)
struct Read
{
    juce::StringArray files;
    juce::String text;
    juce::String formats;  // one line per format, for the log
    bool virtualFiles = false;
    juce::String error;  // (0.7.0 sweep) on the drop, every virtual file failed to be written: "the dropped file could not be saved"
};
Read read (void* dataObject /* IDataObject* */, bool write);

// the selftest's data objects (a shell data object filled the way a drag source fills one)
namespace testing
{
    void* newObject();
    void release (void*);
    bool put (void* object, const char* format /* "text" */, const void* data, size_t size, long index);
    bool putFileList (void* object, const juce::StringArray& paths);
    bool putVirtualFile (void* object, const juce::String& name, const juce::MemoryBlock& contents);
} // namespace testing
#endif
} // namespace flipperplug::windrop
