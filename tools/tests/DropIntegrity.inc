// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
static void testDropIntegrity()
{
    section ("dropintegrity: regional audio and simultaneous drop names");
    namespace wd = flipperplug::windrop;
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("drops-" + juce::Uuid().toString());
    const auto folder = root.getChildFile ("dropped");
    if (! folder.createDirectory().wasOk()) { check (false, "drop integrity: fixture staging"); wd::useDroppedFolderForTests ({}); return; }
    wd::useDroppedFolderForTests (folder);
    auto src = root.getChildFile ("loop.wav");
    {
        juce::WavAudioFormat wav;
        auto stream = std::unique_ptr<juce::OutputStream> (src.createOutputStream().release());
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000).withNumChannels (1).withBitsPerSample (16));
        juce::AudioBuffer<float> b (1, 512);
        b.clear();
        if (! writer || ! writer->writeFromAudioSampleBuffer (b, 0, 512)) { check (false, "drop integrity: fixture staging"); wd::useDroppedFolderForTests ({}); return; }
    }
    auto region = [&] (const char* length, bool write) {
        return wd::filesInVstXml ("<vst-xml><region><filename>" + src.getFullPathName() + "</filename><start>1</start><length>"
                                  + length + "</length></region></vst-xml>", write);
    };
    check (region ("4", false) == juce::StringArray { src.getFullPathName() } && folder.getNumberOfChildFiles (juce::File::findFiles) == 0, "drag without drop writes nothing");
    juce::File sentinel;
    for (int i = 1; i <= 999; ++i)
    {
        sentinel = folder.getChildFile ("loop (1-5)" + (i == 1 ? juce::String() : " (" + juce::String (i) + ")") + ".wav");
        if (! sentinel.replaceWithText ("previous clipped audio")) { check (false, "drop integrity: fixture staging"); wd::useDroppedFolderForTests ({}); return; }
    }
    check (! wd::freeFileFor ("loop (1-5).wav").exists(), "candidate remains free past 999 collisions");
    auto result = region ("4", true);
    check (result.size() == 1 && result[0] != sentinel.getFullPathName() && result[0] != src.getFullPathName(), "new region receives a fresh path");
    check (sentinel.loadFileAsString() == "previous clipped audio", "existing 999th region remains unchanged");
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    auto reader = std::unique_ptr<juce::AudioFormatReader> (result.isEmpty() ? nullptr : fm.createReaderFor (juce::File (result[0])));
    check (reader && reader->lengthInSamples == 4, "written region has exactly four frames");
    auto staged = root.getChildFile ("staged.wav");
    check (staged.replaceWithText ("incoming") && ! wd::publishDrop (staged, sentinel)
        && staged.loadFileAsString() == "incoming" && sentinel.loadFileAsString() == "previous clipped audio", "a new file appearing at commit time is preserved");
    auto dest = folder.getChildFile (juce::String::fromUTF8 ("새로운 비트 🎧.wav"));
    check (wd::publishDrop (staged, dest) && dest.loadFileAsString() == "incoming" && ! staged.exists(), "Korean, spaces and emoji supported by file publication");
    auto huge = region ("9223372036854774784", true);
    auto bounded = std::unique_ptr<juce::AudioFormatReader> (huge.isEmpty() ? nullptr : fm.createReaderFor (juce::File (huge[0])));
    check (bounded && bounded->lengthInSamples == 511, "extreme lengths clamp to remaining frames");
    reader.reset();
    wd::useDroppedFolderForTests ({});
    root.deleteRecursively();
}
