// tripper ui — shared parts for tripper plugins. (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "tripper_Presets.h"

namespace tripper
{
namespace
{
const juce::Identifier presetProp { "preset" }, presetUserProp { "presetUser" };
} // namespace

PresetManager::PresetManager (juce::AudioProcessorValueTreeState& s, Config c) : apvts (s), config (std::move (c)) {}

juce::File PresetManager::userFolder() const
{
#if JUCE_MAC
    return juce::File::getSpecialLocation (juce::File::userHomeDirectory)
        .getChildFile ("Library/Audio/Presets").getChildFile (config.company).getChildFile (config.product);
#else
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile (config.company).getChildFile (config.product).getChildFile ("Presets");
#endif
}

juce::String PresetManager::sanitise (const juce::String& name)
{
    return juce::File::createLegalFileName (name.trim()).substring (0, 60);
}

std::vector<PresetManager::Entry> PresetManager::list() const
{
    std::vector<Entry> out;
    for (auto& f : config.factory)
        out.push_back ({ f.name, true, {}, f.category });
    auto files = folder().findChildFiles (juce::File::findFiles, false, "*." + config.extension);
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) {
        return a.getFileNameWithoutExtension().compareIgnoreCase (b.getFileNameWithoutExtension()) < 0;
    });
    for (auto& f : files)
        out.push_back ({ f.getFileNameWithoutExtension(), false, f, {} });
    return out;
}

PresetManager::Values PresetManager::factoryValues (int index) const
{
    Values v;
    for (auto* p : apvts.processor.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && ! isExcluded (r->getParameterID()))
            v[r->getParameterID()] = r->convertFrom0to1 (r->getDefaultValue());
    if (! config.factory.empty())
        for (auto& [id, value] : config.factory[(size_t) juce::jlimit (0, (int) config.factory.size() - 1, index)].values)
            v[id] = value;
    return v;
}

PresetManager::Values PresetManager::readFile (const juce::File& f)
{
    Values v;
    if (auto xml = juce::XmlDocument::parse (f))
        if (xml->hasTagName ("tripperPreset") || xml->hasTagName ("mallangPreset"))
            for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
                v[e->getStringAttribute ("id")] = (float) e->getDoubleAttribute ("value");
    return v;
}

PresetManager::Values PresetManager::current() const
{
    Values v;
    for (auto* p : apvts.processor.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && ! isExcluded (r->getParameterID()))
            v[r->getParameterID()] = r->convertFrom0to1 (r->getValue());
    return v;
}

void PresetManager::apply (const Values& values)
{
    for (auto* p : apvts.processor.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && ! isExcluded (r->getParameterID()))
        {
            const auto it = values.find (r->getParameterID());
            // parameters missing from an older preset file go to their default
            const float norm = it != values.end() ? r->convertTo0to1 (it->second) : r->getDefaultValue();
            r->beginChangeGesture();
            r->setValueNotifyingHost (norm);
            r->endChangeGesture();
        }
}

void PresetManager::setCurrent (const Entry& e, Values v)
{
    apvts.state.setProperty (presetProp, e.name, nullptr);
    apvts.state.setProperty (presetUserProp, ! e.factory, nullptr);
    loaded = std::move (v);
}

bool PresetManager::load (const Entry& e)
{
    Values v;
    if (e.factory)
    {
        const int numFactory = (int) config.factory.size();
        int index = 0;
        while (index < numFactory && e.name != config.factory[(size_t) index].name)
            ++index;
        if (index == numFactory)
            return false;
        v = factoryValues (index);
    }
    else
    {
        v = readFile (e.file);
        if (v.empty())
            return false;
    }
    apply (v);
    setCurrent (e, current());  // compare against what the parameters actually hold (snapped / clamped)
    return true;
}

bool PresetManager::sameFile (const juce::File& a, const juce::File& b)
{
    if (a == b)  // juce::File ignores case where the platform's disks do
        return true;
    return a.existsAsFile() && b.existsAsFile() && a.getFileIdentifier() != 0 && a.getFileIdentifier() == b.getFileIdentifier();
}

int PresetManager::findUser (const std::vector<Entry>& all, const juce::String& name, const juce::File& except) const
{
    for (int i = 0; i < (int) all.size(); ++i)
    {
        const auto& e = all[(size_t) i];
        if (! e.factory && e.name.equalsIgnoreCase (name) && (except == juce::File() || ! sameFile (e.file, except)))
            return i;
    }
    return -1;
}

bool PresetManager::saveUser (const juce::String& rawName)
{
    const auto name = sanitise (rawName);
    if (name.isEmpty())
        return false;
    const auto dir = folder();
    if (! dir.createDirectory())
        return false;
    // "Boom Bap" over "boom bap": overwritten like the same name, one preset afterwards, spelled as typed
    for (auto& e : list())
        if (! e.factory && e.name != name && e.name.equalsIgnoreCase (name))
            e.file.deleteFile();
    juce::XmlElement xml ("tripperPreset");
    xml.setAttribute ("product", config.product);
    xml.setAttribute ("name", name);
    xml.setAttribute ("version", 1);
    const auto v = current();
    for (auto& [id, value] : v)
    {
        auto* e = xml.createNewChildElement ("PARAM");
        e->setAttribute ("id", id);
        e->setAttribute ("value", value);
    }
    const auto file = dir.getChildFile (name + "." + config.extension);
    if (! xml.writeTo (file))
        return false;
    setCurrent ({ name, false, file, {} }, v);
    return true;
}

bool PresetManager::deleteUser (const Entry& e)
{
    if (e.factory || ! e.file.existsAsFile() || ! e.file.moveToTrash())  // to the Trash, not gone for good
        return false;
    if (currentName() == e.name && currentIsUser())
    {
        apvts.state.setProperty (presetProp, "", nullptr);
        loaded.clear();
    }
    return true;
}

bool PresetManager::renameUser (const Entry& from, const juce::String& rawName)
{
    const auto name = sanitise (rawName);
    if (from.factory || name.isEmpty() || ! from.file.existsAsFile())
        return false;
    auto xml = juce::XmlDocument::parse (from.file);
    if (xml == nullptr)
        return false;
    const auto target = from.file.getSiblingFile (name + "." + config.extension);
    if (target.getFullPathName() == from.file.getFullPathName())
        return true;
    // the preset being replaced (the caller asked): never the file being renamed, which a change of case only
    // spells another way on macOS and Windows
    auto all = list();
    for (int i = findUser (all, name, from.file); i >= 0; i = findUser (all, name, from.file))
    {
        if (! all[(size_t) i].file.moveToTrash())
            return false;
        all.erase (all.begin() + i);
    }
    xml->setAttribute ("name", name);
    if (! xml->writeTo (from.file))
        return false;
    // by way of a free name: a change of case is then a real rename on any disk
    const auto step = from.file.getParentDirectory().getNonexistentChildFile ("rename", "." + config.extension, false);
    if (! from.file.moveFileTo (step) || ! step.moveFileTo (target))
        return false;
    if (currentIsUser() && currentName() == from.name)
        apvts.state.setProperty (presetProp, name, nullptr);  // `loaded` stays: it is still what the file holds
    return true;
}

void PresetManager::step (int delta)
{
    const auto all = list();
    if (all.empty())
        return;
    int index = -1;
    for (int i = 0; i < (int) all.size(); ++i)
        if (all[(size_t) i].name == currentName() && all[(size_t) i].factory != currentIsUser())
            index = i;
    const int n = (int) all.size();
    const int next = index < 0 ? (delta > 0 ? 0 : n - 1) : ((index + delta) % n + n) % n;
    load (all[(size_t) next]);
}

juce::String PresetManager::currentName() const { return apvts.state.getProperty (presetProp, "").toString(); }
bool PresetManager::currentIsUser() const { return (bool) apvts.state.getProperty (presetUserProp, false); }

bool PresetManager::isModified() const
{
    if (currentName().isEmpty() || loaded.empty())
        return false;
    for (auto& [id, value] : current())
    {
        const auto it = loaded.find (id);
        auto* r = apvts.getParameter (id);
        if (it == loaded.end() || r == nullptr || std::abs (r->convertTo0to1 (value) - r->convertTo0to1 (it->second)) > 1e-4f)
            return true;
    }
    return false;
}

void PresetManager::restoreAfterStateLoad()
{
    loaded.clear();
    const auto name = currentName();
    if (name.isEmpty())
        return;
    for (auto& e : list())
        if (e.name == name && e.factory != currentIsUser())
        {
            if (e.factory)
            {
                for (size_t i = 0; i < config.factory.size(); ++i)
                    if (name == config.factory[i].name)
                        loaded = factoryValues ((int) i);
            }
            else
                loaded = readFile (e.file);
        }
}

void PresetManager::startOnFirstFactory()
{
    if (config.factory.empty())
        return;
    apvts.state.setProperty (presetProp, config.factory[0].name, nullptr);
    apvts.state.setProperty (presetUserProp, false, nullptr);
    restoreAfterStateLoad();
}
} // namespace tripper
