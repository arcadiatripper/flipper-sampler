// tripper ui — shared parts for tripper plugins. (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Presets: factory starting points (given by the plugin) and user presets (XML files).
// A preset holds every parameter except the excluded ones (e.g. bypass).
// User presets live in   macOS: ~/Library/Audio/Presets/<company>/<product>
//                        Windows: %APPDATA%/<company>/<product>/Presets
// The current preset name is kept in the plugin state (properties "preset", "presetUser").
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <map>

namespace tripper
{
class PresetManager
{
public:
    struct Factory
    {
        juce::String name;
        std::vector<std::pair<juce::String, float>> values;  // parameter id -> real value; anything not listed = default
        juce::String category;  // groups the factory menu ("" = top level)
    };
    struct Config
    {
        juce::String company, product, extension;  // extension without dot, e.g. "mallangpreset"
        std::vector<Factory> factory;
        juce::StringArray excluded { "bypass" };
    };
    struct Entry
    {
        juce::String name;
        bool factory = true;
        juce::File file;  // user presets only
        juce::String category;  // factory presets only
    };

    PresetManager (juce::AudioProcessorValueTreeState&, Config);

    std::vector<Entry> list() const;  // factory first, then user presets (A–Z)
    bool load (const Entry&);
    // creates or overwrites; a user preset whose name differs only in case is overwritten too (macOS and Windows
    // disks see one file there)
    bool saveUser (const juce::String& name);
    bool deleteUser (const Entry&);            // moves the file to the Trash
    // renames a user preset's file: it keeps what it holds (unsaved changes stay unsaved, and stay marked). Another
    // user preset with the new name (in any case) goes to the Trash: ask first. A change of case only renames the
    // file in place
    bool renameUser (const Entry& from, const juce::String& newName);
    // the user preset with this name, ignoring case (-1 = none), skipping the file `except`
    int findUser (const std::vector<Entry>&, const juce::String& name, const juce::File& except = {}) const;
    void step (int delta);                     // previous / next in list()

    juce::String currentName() const;          // "" before any preset was chosen
    bool currentIsUser() const;
    bool isModified() const;                   // parameters differ from the loaded preset
    void restoreAfterStateLoad();              // re-reads the named preset as the comparison point
    void startOnFirstFactory();                // new instance: "default" preset, unmodified

    juce::File userFolder() const;             // default location (above)
    juce::File folder() const { return folderOverride != juce::File() ? folderOverride : userFolder(); }
    void setFolder (const juce::File& f) { folderOverride = f; }  // tests
    static juce::String sanitise (const juce::String& name);
    bool isExcluded (const juce::String& id) const { return config.excluded.contains (id); }
    const std::vector<Factory>& factoryPresets() const { return config.factory; }

private:
    using Values = std::map<juce::String, float>;
    Values factoryValues (int index) const;
    static Values readFile (const juce::File&);
    static bool sameFile (const juce::File&, const juce::File&);  // also two spellings of one file on a disk that ignores case
    void apply (const Values&);
    Values current() const;
    void setCurrent (const Entry&, Values);

    juce::AudioProcessorValueTreeState& apvts;
    Config config;
    Values loaded;
    juce::File folderOverride;
};
} // namespace tripper
