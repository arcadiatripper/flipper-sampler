// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "UserSettings.h"
#include <atomic>
#include <mutex>

namespace flipperplug::UserSettings
{
namespace
{
std::mutex lock;
std::atomic<uint64_t> rev { 1 };
juce::File testFolder;

juce::PropertiesFile& file()
{
    static std::unique_ptr<juce::PropertiesFile> props;
    if (props == nullptr)
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "settings";
        o.filenameSuffix = ".xml";
        o.folderName = FLIPPER_SETTINGS_FOLDER;
        o.osxLibrarySubFolder = "Application Support";
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        // (0.6.4) a host test's own folder (FLIPPER_SETTINGS_DIR): this computer's settings never change what it hears
        if (testFolder == juce::File())
            if (const auto dir = juce::SystemStats::getEnvironmentVariable ("FLIPPER_SETTINGS_DIR", {}); dir.isNotEmpty() && juce::File::isAbsolutePath (dir))
                testFolder = juce::File (dir);
        props = testFolder != juce::File() ? std::make_unique<juce::PropertiesFile> (testFolder.getChildFile ("settings.xml"), o)
                                           : std::make_unique<juce::PropertiesFile> (o);
    }
    return *props;
}
} // namespace

bool getBool (const juce::String& key, bool fallback)
{
    std::lock_guard lk (lock);
    return file().getBoolValue (key, fallback);
}

void setBool (const juce::String& key, bool value)
{
    std::lock_guard lk (lock);
    file().setValue (key, value);
    file().saveIfNeeded();
    rev.fetch_add (1, std::memory_order_release);
}

int getInt (const juce::String& key, int fallback)
{
    std::lock_guard lk (lock);
    return file().getIntValue (key, fallback);
}

void setInt (const juce::String& key, int value)
{
    std::lock_guard lk (lock);
    file().setValue (key, value);
    file().saveIfNeeded();
    rev.fetch_add (1, std::memory_order_release);
}

juce::String getString (const juce::String& key, const juce::String& fallback)
{
    std::lock_guard lk (lock);
    return file().getValue (key, fallback);
}

void setString (const juce::String& key, const juce::String& value)
{
    std::lock_guard lk (lock);
    file().setValue (key, value);
    file().saveIfNeeded();
    rev.fetch_add (1, std::memory_order_release);
}

void useFolderForTests (const juce::File& folder)
{
    std::lock_guard lk (lock);
    testFolder = folder;
    rev.fetch_add (1, std::memory_order_release);
}

uint64_t revision() { return rev.load (std::memory_order_acquire); }
} // namespace flipperplug::UserSettings
