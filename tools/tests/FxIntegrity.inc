// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
static void testFxIntegrity()
{
    section ("fxintegrity: user files and preview navigation");
    const auto dir = flipTestFolder ("flipper_fx_integrity");
    const auto preset = dir.getChildFile ("broken.flipfx");
    auto p = makeProcessor (48000, 128, false);
    setParam (*p, "fx_echo", 0.33f);
    setParam (*p, "fx_tape_wow", 0.66f);
    for (auto* text : { "not a preset", "# flipper fx preset\nfx_echo=NaN\n", "fx_echo=0.7\nfx_space=bad",
                        "fx_echo=0.3\nfx_space=", "fx_echo=1e+", "fx_echo=0.8\nfx_echo=0.3", "fx_echo=1.2",
                        "fx_future=2", "fx_echo=1e500", "fx_echo=1x", "fx_echo=0.4\nFX" })
    {
        const auto before = p->history.snapshot();
        check (preset.replaceWithText (text) && ! p->loadFxPreset (preset) && p->history.snapshot() == before,
               "fxintegrity: rejected invalid file without changing rack or history", text);
    }
    check (! p->saveFxPreset ("   ") && ! p->stepFxPreset (0), "fxintegrity: empty name and no navigation");
    check (preset.replaceWithText ("# old\r\nfx_echo_mode=3\r\nfx_echo=1.2e-1\r\nfx_future=1\r\n")
           && p->loadFxPreset (preset) && paramValue (*p, "fx_echo_chip") == 1.0f
           && paramValue (*p, "fx_echo_mode") == 0.0f && std::abs (paramValue (*p, "fx_echo") - 0.12f) < 0.001f,
           "fxintegrity: older chip and missing or extra keys remain compatible");
    const auto name = juce::String::fromUTF8 ("새 프리셋 🎛");
    const auto file = p->fxPresetsFolder().getChildFile (name + ".flipfx");
    const bool saved = p->saveFxPreset (name);
    setParam (*p, "fx_echo", 0.8f);
    check (saved && p->loadFxPreset (file) && std::abs (paramValue (*p, "fx_echo") - 0.12f) < 0.001f,
           "fxintegrity: current rack and Unicode name round trip");
    file.deleteFile();
    dir.deleteRecursively();
}
