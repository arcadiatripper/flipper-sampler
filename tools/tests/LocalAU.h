// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#pragma once

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>
#include <atomic>
#include <dlfcn.h>
#include <memory>
#include <sys/stat.h>
#include <type_traits>

// A path passed to JUCE's ordinary AU host identifies the *installed* component by type,
// subtype and manufacturer. Opt in to this helper to test exactly one staged flipper AU
// within the host process. This does not exercise Logic or the system install/cache.
namespace localAU
{
inline AudioComponentFactoryFunction factory = nullptr;
inline std::atomic<unsigned> calls { 0 };

inline AudioComponentPlugInInterface* instantiate (const AudioComponentDescription* desc)
{
    auto* instance = factory (desc);
    if (instance != nullptr)
        ++calls;
    return instance;
}

inline bool matches (CFDictionaryRef dict, CFStringRef key, CFStringRef expected)
{
    const auto value = CFDictionaryGetValue (dict, key);
    return value != nullptr && CFEqual (value, expected);
}

inline bool registerStaged (const juce::File& bundle)
{
    if (bundle.getFileName() != FLIPPER_PRODUCT_NAME ".component" || ! bundle.isDirectory() || bundle.isSymbolicLink())
        return false;
    const auto contents = bundle.getChildFile ("Contents");
    const auto binary = contents.getChildFile ("MacOS/" FLIPPER_PRODUCT_NAME);
    if (contents.isSymbolicLink() || contents.getChildFile ("Info.plist").isSymbolicLink()
        || binary.getParentDirectory().isSymbolicLink() || binary.isSymbolicLink() || ! binary.existsAsFile())
        return false;

    const auto& path = bundle.getFullPathName();
    auto url = CFURLCreateFromFileSystemRepresentation (nullptr, (const UInt8*) path.toRawUTF8(),
                                                         (CFIndex) path.getNumBytesAsUTF8(), true);
    if (url == nullptr)
        return false;

    // AudioComponentRegister has process lifetime. Keep the matching bundle loaded through GUI shutdown.
    static const std::unique_ptr<std::remove_pointer_t<CFBundleRef>, decltype (&CFRelease)> loaded {
        CFBundleCreate (nullptr, url), &CFRelease
    };
    CFRelease (url);
    auto info = loaded != nullptr ? CFBundleGetInfoDictionary (loaded.get()) : nullptr;
    if (info == nullptr || ! matches (info, CFSTR ("CFBundleIdentifier"), CFSTR (FLIPPER_BUNDLE_ID))
        || ! matches (info, CFSTR ("CFBundlePackageType"), CFSTR ("BNDL"))
        || ! matches (info, CFSTR ("CFBundleExecutable"), CFSTR (FLIPPER_PRODUCT_NAME))
        || ! matches (info, CFSTR ("CFBundleVersion"), CFSTR (FLIPPER_VERSION))
        || ! matches (info, CFSTR ("CFBundleShortVersionString"), CFSTR (FLIPPER_VERSION)))
        return false;

    auto components = (CFArrayRef) CFDictionaryGetValue (info, CFSTR ("AudioComponents"));
    if (components == nullptr || CFGetTypeID (components) != CFArrayGetTypeID() || CFArrayGetCount (components) != 1)
        return false;
    auto metadata = (CFDictionaryRef) CFArrayGetValueAtIndex (components, 0);
    if (metadata == nullptr || CFGetTypeID (metadata) != CFDictionaryGetTypeID()
        || ! matches (metadata, CFSTR ("type"), CFSTR ("aumu"))
        || ! matches (metadata, CFSTR ("subtype"), CFSTR (FLIPPER_PLUGIN_CODE))
        || ! matches (metadata, CFSTR ("manufacturer"), CFSTR ("Trpr"))
        || ! matches (metadata, CFSTR ("name"), CFSTR ("tripper: " FLIPPER_PRODUCT_NAME))
        || ! matches (metadata, CFSTR ("factoryFunction"), CFSTR (FLIPPER_AU_FACTORY)))
        return false;

    auto number = (CFNumberRef) CFDictionaryGetValue (metadata, CFSTR ("version"));
    SInt32 version = 0;
    const auto parts = juce::StringArray::fromTokens (FLIPPER_VERSION, ".", "");
    if (number == nullptr || CFGetTypeID (number) != CFNumberGetTypeID()
        || ! CFNumberGetValue (number, kCFNumberSInt32Type, &version) || parts.size() != 3
        || version != parts[0].getIntValue() * 65536 + parts[1].getIntValue() * 256 + parts[2].getIntValue())
        return false;

    // An identical install may already be registered. Verify the actual symbol's image, not its name alone.
    auto* symbol = CFBundleGetFunctionPointerForName (loaded.get(), CFSTR (FLIPPER_AU_FACTORY));
    Dl_info image {};
    struct stat actual {}, expected {};
    if (symbol == nullptr || dladdr (symbol, &image) == 0 || image.dli_fname == nullptr
        || ::stat (image.dli_fname, &actual) != 0 || ::stat (binary.getFullPathName().toRawUTF8(), &expected) != 0
        || actual.st_dev != expected.st_dev || actual.st_ino != expected.st_ino)
        return false;
    factory = reinterpret_cast<AudioComponentFactoryFunction> (symbol);
    const AudioComponentDescription desc { kAudioUnitType_MusicDevice, juce::ByteOrder::bigEndianInt (FLIPPER_PLUGIN_CODE), 'Trpr', 0, 0 };
    auto au = AudioComponentRegister (&desc, CFSTR ("tripper: " FLIPPER_PRODUCT_NAME), (UInt32) version, instantiate);
    if (au == nullptr)
    {
        std::puts ("AudioComponentRegister failed. Check the host's access to macOS audio services.");
        return false;
    }
    return AudioComponentFindNext (nullptr, &desc) == au;
}
} // namespace localAU
