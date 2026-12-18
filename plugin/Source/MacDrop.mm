// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Drops on the Mac (0.7.5, 레네 in Logic: "an audio region dragged onto flipper does nothing; a bounced file works").
// JUCE's view takes a file URL or plain text, and lists the promised-file type without being able to keep the promise:
// a drag that offers only a promise (as a DAW's region does: the file is written when it lands) was refused.
//
// The editor's NSView is JUCE's own class (one per plug-in binary, named at random). Its drag methods are wrapped once
// for that class: each wrapper calls JUCE's own first, and only when JUCE wants none of the drag, and the view is a
// flipper editor's, does flipper look at it (Finder drops go to JUCE exactly as before). Then:
//   - promises (NSFilePromiseReceiver, and the older "Apple files promise" type): written into a folder of their own
//     under the selected flipper grain folder, moved beside the other dropped files, and dropped on the place under the mouse
//   - text that is a path or a file:// URL of an existing file, or Cubase's <vst-xml> (a part written out alone)
// Optional diagnostics cover this editor only. Never log pasteboard values, file paths or Logic session metadata.
// Message thread only (AppKit calls a destination on the main thread, a plug-in's message thread).

#include "WinDrop.h"
#include "I18n.h"
#include "SheetDialog.h"

#if JUCE_MAC
#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <sys/stat.h>
#include <unistd.h>
#include <map>

namespace flipperplug::windrop
{
namespace
{
juce::String str (NSString* s) { return s != nil ? juce::String::fromUTF8 ([s UTF8String]) : juce::String(); }
NSString* ns (const juce::String& s) { return [NSString stringWithUTF8String: s.toRawUTF8()]; }

NSString* const legacyPromiseType = @"Apple files promise pasteboard type";  // NSFilesPromisePboardType

// the types flipper's view listens for on top of JUCE's (JUCE: file URL, promised file URL, string)
NSArray* extraTypes()
{
    NSMutableArray* a = [NSMutableArray arrayWithArray: [NSFilePromiseReceiver readableDraggedTypes]];
    for (NSString* t in @[ legacyPromiseType, @"com.apple.pasteboard.promised-file-url", @"com.apple.NSFilePromiseItemMetaData",
                           @"com.apple.pasteboard.promised-file-content-type", @"NSFilenamesPboardType", @"public.url",
                           @"public.utf8-plain-text", @"public.file-url" ])
        if (! [a containsObject: t])
            [a addObject: t];
    return a;
}

// Only known drag formats are useful here. Custom types, text, URLs and binary properties can contain personal data.
juce::String describe (NSPasteboard* pb)
{
    const auto allowed = extraTypes();
    NSArray<NSPasteboardItem*>* items = [pb pasteboardItems];
    juce::String out;
    out << (int) [items count] << " item(s); types:";
    for (NSString* type in [pb types])
        if ([allowed containsObject: type] || [type isEqualToString: @"com.apple.musicapps.LGRegionsPboardType"])
            out << " " << str (type);

    // The promise content type describes the audio encoding. Never request a promised URL while hovering.
    NSString* uti = [pb stringForType: @"com.apple.pasteboard.promised-file-content-type"];
    if (uti != nil && [@[ @"com.microsoft.waveform-audio", @"public.aiff-audio", @"public.mp3", @"public.mpeg-4-audio",
                          @"org.xiph.flac", @"com.apple.coreaudio-format" ] containsObject: uti])
        out << " " << str (uti);
    return out;
}

int promiseCount (NSPasteboard* pb)
{
    NSArray* receivers = [pb readObjectsForClasses: @[ [NSFilePromiseReceiver class] ] options: @{}];
    int n = 0;
    for (NSFilePromiseReceiver* r in receivers)
        n += std::max (1, (int) [[r fileTypes] count]);
    if (n == 0 && [[pb types] containsObject: legacyPromiseType])
        n = 1;
    return n;
}

// the extension a promised file will have, from its type (unknown: "wav", the drop looks at the bytes)
juce::String extensionForType (const juce::String& uti)
{
    const auto t = uti.toLowerCase();
    if (t.contains ("midi")) return "mid";
    if (t.contains ("waveform") || t.contains ("wav")) return "wav";
    if (t.contains ("aif")) return "aif";
    if (t.contains ("flac")) return "flac";
    if (t.contains ("mp3")) return "mp3";
    if (t.contains ("m4a") || t.contains ("mpeg-4-audio")) return "m4a";
    if (t.contains ("coreaudio") || t.contains ("caf")) return "caf";
    if (t.contains ("ogg")) return "ogg";
    if (t == "public.folder" || t == "public.directory" || t.contains ("image") || t.contains ("movie")) return "not-audio";
    return "wav";
}

// the stand-ins a promise shows while dragging (no file is written before the drop): one name per promised file
juce::StringArray promisedStandIns (NSPasteboard* pb)
{
    juce::StringArray out;
    NSArray* receivers = [pb readObjectsForClasses: @[ [NSFilePromiseReceiver class] ] options: @{}];
    for (NSFilePromiseReceiver* r in receivers)
    {
        NSArray<NSString*>* types = [r fileTypes];
        if ([types count] == 0)
            out.add (droppedFolder().getChildFile ("dropped.wav").getFullPathName());
        for (NSString* t in types)
            out.add (droppedFolder().getChildFile ("dropped." + extensionForType (str (t))).getFullPathName());
    }
    if (out.isEmpty() && [[pb types] containsObject: legacyPromiseType])
        out.add (droppedFolder().getChildFile ("dropped.wav").getFullPathName());
    return out;
}

// the existing files a text names (a path, a file:// URL, Cubase's <vst-xml>); with write a <vst-xml> part is written out
juce::StringArray filesInStrings (NSPasteboard* pb, bool write)
{
    for (NSString* type in @[ NSPasteboardTypeString, @"public.url" ])
    {
        NSString* s = [pb stringForType: type];
        if (s == nil)
            continue;
        const auto text = str (s);
        auto files = text.contains ("<vst-xml") ? filesInVstXml (text, write) : filesInText (text);
        if (! files.isEmpty())
            return files;
    }
    return {};
}

// Logic's own type (com.apple.musicapps.LGRegionsPboardType): a property list, one entry per region, with the audio
// file's "fullpath" (and an archived ArrangeRegionInfo). Only the paths are needed, and only for the fallback.
juce::StringArray filesInLogicRegions (NSPasteboard* pb)
{
    juce::StringArray out;
    NSData* d = [pb dataForType: @"com.apple.musicapps.LGRegionsPboardType"];
    if (d == nil)
        return out;
    id pl = [NSPropertyListSerialization propertyListWithData: d options: NSPropertyListImmutable format: nil error: nil];
    NSArray* regions = [pl isKindOfClass: [NSArray class]] ? (NSArray*) pl : ([pl isKindOfClass: [NSDictionary class]] ? @[ pl ] : @[]);
    for (id r in regions)
    {
        if (! [r isKindOfClass: [NSDictionary class]])
            continue;
        NSDictionary* dict = (NSDictionary*) r;
        id path = dict[@"fullpath"];
        if ([path isKindOfClass: [NSString class]] && [(NSString*) path isAbsolutePath])
        {
            const juce::File f (str ((NSString*) path));
            if (f.existsAsFile())
                out.addIfNotAlreadyThere (f.getFullPathName());
        }
    }
    return out;
}

// --- the wrapped methods ----------------------------------------------------------------------------------------

struct DragState
{
    juce::Component::SafePointer<juce::Component> editor;
    juce::ComponentPeer::DragInfo info;  // flipper's own drag (empty: JUCE's or none)
    bool promised = false;               // info.files are stand-ins for promises
    bool ours = false;                   // the place under the mouse took flipper's drag
    bool looked = false;                 // this drag's pasteboard read
};

std::map<void*, DragState>& views()  // the NSView of each open flipper editor
{
    static std::map<void*, DragState> m;
    return m;
}

struct Originals
{
    IMP entered = nullptr, updated = nullptr, exited = nullptr, ended = nullptr, perform = nullptr;
};
std::map<Class, Originals>& originals()
{
    static std::map<Class, Originals> m;
    return m;
}

const Originals* originalsFor (id self)
{
    // the method may have been found on a superclass of self's class: walk up to the class wrapped
    for (Class c = object_getClass (self); c != nil; c = class_getSuperclass (c))
        if (auto it = originals().find (c); it != originals().end())
            return &it->second;
    return nullptr;
}

DragState* stateFor (id self)
{
    auto it = views().find ((__bridge void*) self);
    return it != views().end() ? &it->second : nullptr;
}

juce::ComponentPeer* peerOf (DragState& st)
{
    return st.editor != nullptr ? st.editor->getPeer() : nullptr;
}

juce::Point<int> positionIn (juce::ComponentPeer& peer, NSView* view, id<NSDraggingInfo> sender)
{
    const NSPoint p = [view convertPoint: [sender draggingLocation] fromView: nil];  // (JUCE's view is flipped)
    const auto screen = peer.localToGlobal (juce::Point<float> ((float) p.x, (float) p.y));
    return peer.getComponent().getLocalPoint (nullptr, screen).roundToInt();
}

NSDragOperation copyOperation (NSDragOperation mask)
{
    // A successful move may tell the drag source to remove the original region or file.
    for (auto op : { NSDragOperationCopy, NSDragOperationGeneric, NSDragOperationLink })
        if ((mask & op) != 0)
            return op;
    return NSDragOperationNone;
}

void leaveOurs (DragState& st)
{
    if (st.ours)
        if (auto* peer = peerOf (st))
            peer->handleDragExit (st.info);
    st.ours = false;
}

void clearDrag (DragState& st)
{
    leaveOurs (st);
    st.info.clear();
    st.promised = false;
    st.looked = false;
}

NSDragOperation moved (id self, SEL sel, id<NSDraggingInfo> sender, bool entering)
{
    const auto* o = originalsFor (self);
    IMP orig = o == nullptr ? nullptr : (entering ? o->entered : o->updated);
    const auto juceOp = orig != nullptr ? ((NSDragOperation (*) (id, SEL, id<NSDraggingInfo>)) orig) (self, sel, sender) : NSDragOperationNone;
    auto* st = stateFor (self);
    if (st == nullptr)
        return juceOp;
    if (entering)
    {
        clearDrag (*st);
        if (logOn())
            log ("drag enter (Mac): JUCE's own " + juce::String (juceOp != NSDragOperationNone ? "takes it" : "takes none of it")
                 + "\n" + describe ([sender draggingPasteboard]));
    }
    if (juceOp != NSDragOperationNone)
    {
        clearDrag (*st);  // (a file JUCE takes: as before)
        return juceOp;
    }
    const auto operation = copyOperation ([sender draggingSourceOperationMask]);
    if (operation == NSDragOperationNone)
    {
        clearDrag (*st);
        return NSDragOperationNone;
    }
    auto* peer = peerOf (*st);
    if (peer == nullptr)
        return NSDragOperationNone;
    if (! st->looked)
    {
        st->looked = true;
        NSPasteboard* pb = [sender draggingPasteboard];
        st->info.files = filesInStrings (pb, false);
        if (st->info.files.isEmpty())
        {
            st->info.files = promisedStandIns (pb);
            st->promised = ! st->info.files.isEmpty();
        }
        if (logOn())
            log (juce::String ("flipper drag: ") + juce::String (st->info.files.size()) + (st->promised ? " promise(s)" : " file(s)"));
    }
    if (st->info.files.isEmpty())
        return NSDragOperationNone;
    st->info.position = positionIn (*peer, (NSView*) self, sender);
    st->ours = peer->handleDragMove (st->info);
    return st->ours ? operation : NSDragOperationNone;
}

NSDragOperation entered (id self, SEL sel, id<NSDraggingInfo> sender) { return moved (self, sel, sender, true); }
NSDragOperation updated (id self, SEL sel, id<NSDraggingInfo> sender) { return moved (self, sel, sender, false); }

void left (id self, SEL sel, id<NSDraggingInfo> sender, bool ended)
{
    if (const auto* o = originalsFor (self))
        if (IMP orig = ended ? o->ended : o->exited)
            ((void (*) (id, SEL, id<NSDraggingInfo>)) orig) (self, sel, sender);
    if (auto* st = stateFor (self))
        clearDrag (*st);
}

void exited (id self, SEL sel, id<NSDraggingInfo> sender) { left (self, sel, sender, false); }
void ended (id self, SEL sel, id<NSDraggingInfo> sender) { left (self, sel, sender, true); }

// a promise kept: the files, once all are written (or failed), dropped on the place the mouse let go
struct Pending
{
    juce::Component::SafePointer<juce::Component> editor;
    juce::Point<int> position;
    juce::File folder;  // this drop's own folder (the source names the files; two drops never meet)
    int expected = 0, done = 0;
    juce::StringArray files;
    juce::String error;
    juce::StringArray fallback;  // (Logic) the regions' own files, whole: when the promise is not kept
    void* receivers = nullptr;   // the NSFilePromiseReceivers, held until their files come (this code has no ARC:
                                 // let go with the drop, they cancelled the promise at once, 0.7.5 in Logic)
    bool delivered = false;

    // A provider may replace the staging directory while writing asynchronously.
    // Only publish from or clean the exact directory this drop created.
    dev_t device {};
    ino_t inode {};
    bool createFolder (const juce::File& dir)
    {
        struct stat created {};
        const auto path = dir.getFullPathName();
        if (::mkdir (path.toRawUTF8(), 0700) != 0 || ::lstat (path.toRawUTF8(), &created) != 0 || ! S_ISDIR (created.st_mode))
            return false;
        folder = dir;
        device = created.st_dev;
        inode = created.st_ino;
        return true;
    }
    bool ownsFolder() const
    {
        struct stat current {};
        return folder != juce::File() && ::lstat (folder.getFullPathName().toRawUTF8(), &current) == 0
               && S_ISDIR (current.st_mode) && current.st_dev == device && current.st_ino == inode;
    }
    void cleanup() const
    {
        if (ownsFolder())
            folder.deleteRecursively (false);  // never follow links in an incomplete drop
    }
};

// The drag source writes a new file directly into this drop's private directory. A source can also
// report a path to an existing sample. Never move that original. Compare directory identities so
// aliases such as /var and /private/var, or different Unicode normalisations, still work.
bool isStagedFile (const Pending& drop, const juce::File& file)
{
    struct stat parent {}, item {};
    return drop.ownsFolder()
           && ::stat (file.getParentDirectory().getFullPathName().toRawUTF8(), &parent) == 0
           && drop.device == parent.st_dev && drop.inode == parent.st_ino
           && ::lstat (file.getFullPathName().toRawUTF8(), &item) == 0 && S_ISREG (item.st_mode)
           && item.st_nlink == 1 && item.st_size > 0;
}

void deliver (std::shared_ptr<Pending> p)
{
    if (p->delivered)
        return;
    p->delivered = true;
    if (p->receivers != nullptr)
    {
        [(NSArray*) p->receivers release];
        p->receivers = nullptr;
    }
    p->cleanup();
    if (p->files.isEmpty() && ! p->fallback.isEmpty())
    {
        log ("promise not kept: using the region source file");
        p->files = p->fallback;
        p->error.clear();
    }
    if (p->editor == nullptr)
        return;
    log ("promise drop: " + juce::String (p->files.size()) + (p->error.isEmpty() ? " file(s)" : " file(s), some failed"));
    if (p->files.isEmpty())
    {
        SheetDialog::show (*p->editor, { "flipper", i18n::tr (p->error.isNotEmpty() ? p->error : juce::String ("the dropped file could not be saved")),
                                         { i18n::tr ("ok") } });
        return;
    }
    if (auto* peer = p->editor->getPeer())
    {
        juce::ComponentPeer::DragInfo info;
        info.files = p->files;
        info.position = p->position;
        if (! peer->handleDragDrop (info))
            log ("promise drop: no place under the mouse takes it now");
    }
}

// one promised file written (message thread): kept beside the other dropped files if it is audio
void arrived (std::shared_ptr<Pending> p, const juce::String& path, const juce::String& error)
{
    if (p->delivered)
        return;
    if (p->editor == nullptr)
    {
        deliver (p);
        return;
    }
    ++p->done;
    const juce::File f = path.startsWithChar ('/') ? juce::File (path) : juce::File();
    if (error.isEmpty() && f != juce::File() && isStagedFile (*p, f))
    {
        const auto kind = sniff (f);
        const auto ext = f.getFileExtension().trimCharactersAtStart (".").toLowerCase();
        if (kind.isEmpty() && ! audioExts().contains (ext))
        {
            log ("promise: not audio");
            p->error = "this file type can't be read";
        }
        else
        {
            auto name = usableName (f.getFileName());
            if (kind.isNotEmpty() && kind != ext && ! (kind == "aif" && ext == "aiff") && ! (kind == "wav" && ext == "wave"))
                name = juce::File (name).getFileNameWithoutExtension() + "." + kind;
            const auto to = freeFileFor (name);
            if (to != juce::File() && to.getParentDirectory().createDirectory() && publishDrop (f, to))
                p->files.add (to.getFullPathName());
            else
            {
                log ("promise: could not publish file");
                p->error = "the dropped file could not be saved";
            }
        }
    }
    else
    {
        log (error.isEmpty() ? "promise: no file" : "promise: failed");
        if (p->error.isEmpty())
            p->error = "the dropped file could not be saved";
    }
    if (p->done >= p->expected)
        deliver (p);
}

// the older promise: the source is told the folder and writes the files there by itself; the names come back at once,
// the files a moment later (looked for every 100 ms for 30 s, each one done when its size holds still)
void waitForLegacy (std::shared_ptr<Pending> p, juce::StringArray names, int tries, juce::Array<juce::int64> sizes)
{
    if (p->delivered)
        return;
    if (p->editor == nullptr)
    {
        deliver (p);
        return;
    }
    bool all = true;
    for (int i = 0; i < names.size(); ++i)
    {
        if (names[i].isEmpty() || names[i] == "." || names[i] == ".." || names[i].containsChar ('/')
            || juce::File::isAbsolutePath (names[i]))
        {
            p->error = "the dropped file could not be saved";
            deliver (p);
            return;
        }
        const auto f = p->folder.getChildFile (names[i]);
        const auto size = isStagedFile (*p, f) ? f.getSize() : (juce::int64) -1;
        if (size <= 0 || size != sizes[i])
            all = false;
        sizes.set (i, size);
    }
    if (all || tries > 300)
    {
        p->expected = names.size();
        for (auto& n : names)
            arrived (p, p->folder.getChildFile (n).existsAsFile() ? p->folder.getChildFile (n).getFullPathName() : juce::String(),
                     all ? juce::String() : juce::String ("not written in 30 s"));
        return;
    }
    juce::Timer::callAfterDelay (100, [p, names, tries, sizes] { waitForLegacy (p, names, tries + 1, sizes); });
}

BOOL perform (id self, SEL sel, id<NSDraggingInfo> sender)
{
    auto* st = stateFor (self);
    const auto* o = originalsFor (self);
    if (st == nullptr || ! st->ours)
        return o != nullptr && o->perform != nullptr ? ((BOOL (*) (id, SEL, id<NSDraggingInfo>)) o->perform) (self, sel, sender) : NO;

    if (copyOperation ([sender draggingSourceOperationMask]) == NSDragOperationNone)
    {
        clearDrag (*st);
        return NO;
    }
    auto* peer = peerOf (*st);
    if (peer == nullptr)
        return NO;
    NSPasteboard* pb = [sender draggingPasteboard];
    st->info.position = positionIn (*peer, (NSView*) self, sender);
    if (! st->promised)
    {
        // a text naming files (a <vst-xml> part written out now)
        auto info = st->info;
        info.files = filesInStrings (pb, true);
        log ("drop (Mac, text): " + juce::String (info.files.size()) + " file(s)");
        st->ours = false;
        st->info.clear();
        return info.files.isEmpty() ? NO : (BOOL) peer->handleDragDrop (info);
    }

    // promises: the highlight goes now, the files are dropped when written
    const auto position = st->info.position;
    leaveOurs (*st);
    st->info.clear();
    auto p = std::make_shared<Pending>();
    p->editor = st->editor;
    p->position = position;
    const auto incoming = droppedFolder().getChildFile (".incoming");
    const auto staging = incoming.getChildFile (juce::Uuid().toString());
    if (incoming.isSymbolicLink() || ! incoming.createDirectory() || ! p->createFolder (staging))
    {
        log ("promise: could not create staging directory");
        p->error = "the dropped file could not be saved";
        p->expected = 0;
        deliver (p);
        return NO;
    }
    NSURL* dest = [NSURL fileURLWithPath: ns (p->folder.getFullPathName()) isDirectory: YES];
    p->fallback = filesInLogicRegions (pb);
    NSArray* receivers = [pb readObjectsForClasses: @[ [NSFilePromiseReceiver class] ] options: @{}];
    if ([receivers count] > 0)
    {
        p->receivers = [receivers retain];
        // (a promise never kept: what came, or the fallback, after a minute)
        juce::Timer::callAfterDelay (60000, [p] {
            if (! p->delivered)
            {
                log ("promise: not all kept in 60 s");
                deliver (p);
            }
        });
        p->expected = 0;
        for (NSFilePromiseReceiver* r in receivers)
            p->expected += std::max (1, (int) [[r fileTypes] count]);
        log ("drop (Mac): " + juce::String ((int) [receivers count]) + " promise receiver(s), " + juce::String (p->expected) + " file(s)");
        static NSOperationQueue* queue = [] {
            NSOperationQueue* q = [[NSOperationQueue alloc] init];
            q.qualityOfService = NSQualityOfServiceUserInitiated;
            return q;
        }();
        for (NSFilePromiseReceiver* r in receivers)
        {
            [r receivePromisedFilesAtDestination: dest
                                         options: @{}
                                  operationQueue: queue
                                          reader: ^(NSURL* url, NSError* error) {
                                              const auto path = [url isFileURL] ? str ([url path]) : juce::String();
                                              const auto why = error != nil ? juce::String ("failed") : juce::String();
                                              juce::MessageManager::callAsync ([p, path, why] { arrived (p, path, why); });
                                          }];
        }
        return YES;
    }
    if ([[pb types] containsObject: legacyPromiseType])
    {
        JUCE_BEGIN_IGNORE_DEPRECATION_WARNINGS
        NSArray<NSString*>* names = [sender namesOfPromisedFilesDroppedAtDestination: dest];
        JUCE_END_IGNORE_DEPRECATION_WARNINGS
        juce::StringArray n;
        for (id s in names)
            if ([s isKindOfClass: [NSString class]])
                n.add (str ((NSString*) s));
        log ("drop (Mac): older promise, " + juce::String (n.size()) + " file(s)");
        if (n.isEmpty())
        {
            p->error = "the dropped file could not be saved";
            deliver (p);
            return NO;
        }
        juce::Array<juce::int64> sizes;
        for (int i = 0; i < n.size(); ++i)
            sizes.add (-1);
        waitForLegacy (p, n, 0, sizes);
        return YES;
    }
    if (! p->fallback.isEmpty())
    {
        deliver (p);  // (the regions' files, whole)
        return YES;
    }
    p->cleanup();
    return NO;
}

void wrap (Class cls)
{
    if (originals().count (cls) != 0)
        return;
    Originals o;
    auto swap = [cls] (SEL sel, IMP imp) -> IMP {
        if (Method m = class_getInstanceMethod (cls, sel))
        {
            // the class's own method (JUCE adds all five to its class); one from a superclass is added, not replaced
            if (class_addMethod (cls, sel, imp, method_getTypeEncoding (m)))
                return method_getImplementation (m);
            return method_setImplementation (m, imp);
        }
        return nullptr;
    };
    o.entered = swap (@selector (draggingEntered:), (IMP) entered);
    o.updated = swap (@selector (draggingUpdated:), (IMP) updated);
    o.exited = swap (@selector (draggingExited:), (IMP) exited);
    o.ended = swap (@selector (draggingEnded:), (IMP) ended);
    o.perform = swap (@selector (performDragOperation:), (IMP) perform);
    originals()[cls] = o;
}
} // namespace

MacRead macRead (void* pasteboard)
{
    MacRead r;
    auto* pb = (__bridge NSPasteboard*) pasteboard;
    if (pb == nil)
        return r;
    r.types = describe (pb);
    r.files = filesInStrings (pb, false);
    r.promises = promiseCount (pb);
    r.logicRegionFiles = filesInLogicRegions (pb);
    return r;
}

namespace macTesting
{
void* newPasteboard() { return [[NSPasteboard pasteboardWithUniqueName] retain]; }  // (no ARC here)
void release (void* p)
{
    NSPasteboard* pb = (NSPasteboard*) p;
    [pb releaseGlobally];
    [pb release];
}
void putLogicRegion (void* p, const juce::String& fullpath)
{
    auto* pb = (NSPasteboard*) p;
    NSArray* regions = @[ @{ @"fullpath" : ns (fullpath), @"fileindex" : @0, @"segindex" : @0 } ];
    NSData* d = [NSPropertyListSerialization dataWithPropertyList: regions format: NSPropertyListBinaryFormat_v1_0 options: 0 error: nil];
    [pb addTypes: @[ @"com.apple.musicapps.LGRegionsPboardType" ] owner: nil];
    [pb setData: d forType: @"com.apple.musicapps.LGRegionsPboardType"];
}
void putString (void* p, const juce::String& type, const juce::String& text)
{
    auto* pb = (__bridge NSPasteboard*) p;
    NSString* t = type.isEmpty() ? NSPasteboardTypeString : ns (type);
    [pb addTypes: @[ t ] owner: nil];
    [pb setString: ns (text) forType: t];
}
void putData (void* p, const juce::String& type, const juce::MemoryBlock& d)
{
    auto* pb = (__bridge NSPasteboard*) p;
    [pb addTypes: @[ ns (type) ] owner: nil];
    [pb setData: [NSData dataWithBytes: d.getData() length: d.getSize()] forType: ns (type)];
}
#if defined (FLIPPER_SELFTEST)
 #include "../../tools/tests/MacPromises.inc"
#endif
} // namespace macTesting

Installer::Installer (juce::Component& e) : editor (e)
{
    juce::ignoreUnused (target, failures);  // (Windows')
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
    if (hwnd == nullptr)
        return;
    if (auto it = views().find (hwnd); it != views().end())
    {
        leaveOurs (it->second);
        views().erase (it);
    }
    hwnd = nullptr;
}

void Installer::timerCallback()
{
    auto* peer = editor.getPeer();
    auto* view = peer != nullptr ? peer->getNativeHandle() : nullptr;
    if (view == hwnd)
        return;
    uninstall();
    if (view == nullptr)
        return;
    NSView* v = (__bridge NSView*) view;
    wrap (object_getClass (v));
    NSMutableArray* types = [NSMutableArray arrayWithArray: [v registeredDraggedTypes]];
    for (NSString* t in extraTypes())
        if (! [types containsObject: t])
            [types addObject: t];
    [v registerForDraggedTypes: types];
    auto& st = views()[view];
    st = DragState {};
    st.editor = &editor;
    hwnd = view;
    log ("drop (Mac): observing the editor view");
}
} // namespace flipperplug::windrop
#endif
