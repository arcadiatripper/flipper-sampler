// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
static void testIntegrity()
{
    section ("integrity: invalid state and damaged portable projects");
    namespace fp = flipperplug;
    const auto dir = flipTestFolder ("flipper_integrity");
    juce::String err;
    const auto file = dir.getChildFile (juce::String::fromUTF8 ("한글 음원 🎹.flip"));
    const auto kit = dir.getChildFile ("sounds.flipkit");
    const juce::StringArray ids { "INFO", "STAT", "SMPL", "KIT ", "FX  ", "CELS" };
    auto p = makeProcessor (48000, 128, false);
    p->loadAudio (makeSine (48000, 440, 0.44), "first.wav");
    p->loadCellAudio (0, makeSine (48000, 100, 0.12), "kick.wav");
    p->setCellE16 (0, true);
    p->setCellReverse (0, true);
    setParam (*p,"sample_mode",2);
    setParam (*p,"fx_echo",0.33f);
    setParam (*p,"fx_echo_on",1);
    setParam (*p,"fx_tape_wow",0.66f);
    check (p->saveFlip (file).isEmpty() && p->saveKit (kit).isEmpty(), "integrity: mixed project saved");
    juce::MemoryBlock state;
    p->getStateInformation(state);
    auto saved = fp::FlipFile::read (file, ids, err);
    auto drums = fp::FlipFile::read (kit, ids, err);
    if (! saved || ! drums || ! saved->find ("SMPL") || ! drums->find ("KIT ")) {
        check (false, "integrity: read back fixtures");
        return;
    }
    auto fresh = [&] {
        auto live = makeProcessor (48000,128,false);
        live->loadAudio (makeSine(48000, 300, 0.2),"keep.wav");
        live->loadCellAudio (0, makeSine (48000, 180, 0.1), "keep-cell.wav");
        setParam (*live,"grain_position",0.712f);
        return live;
    };
    auto kept = [] (auto& live) {
        return live->sample() && live->sample()->name=="keep.wav" && live->cellSample(0)
            && live->cellSample(0)->name=="keep-cell.wav" && std::abs (paramValue(*live,"grain_position")-0.712f)<0.002f;
    };
    {
        auto restored = fresh();
        restored->setStateInformation (state.getData(), (int) state.getSize());
        check (restored->sample() && restored->sample()->name == "first.wav" && restored->cellSample (0)
               && restored->cellSample (0)->name == "kick.wav" && paramValue (*restored, "sample_mode") == 2.0f,
               "integrity: an intact DAW project replaces all audio together");
        check (restored->openFlip (file).isEmpty() && restored->openKit (kit).isEmpty(),
               "integrity: an intact flip and kit open again");
    }
    // The DAW wraps the same controls in FLPR. An intact sample and kit must not hide a broken parameter list.
    for (int scenario : { 0, 1, 2 })
    {
        const auto bad = rewriteState (state, [scenario] (juce::XmlElement& xml) {
            if (scenario == 0)
                xml.deleteAllChildElementsWithTagName ("PARAM");
            else if (auto* param = xml.getChildByName ("PARAM"))
                param->removeAttribute (scenario == 1 ? "id" : "value");
        });
        auto live = fresh();
        const auto original = live->sample();
        const auto originalPad = live->cellSample (0);
        live->setStateInformation (bad.getData(), (int) bad.getSize());
        check (! bad.isEmpty() && kept (live) && original == live->sample() && originalPad == live->cellSample (0),
               "integrity: missing DAW controls leave the live sample, kit and settings intact", juce::String (scenario));
    }
    {
        const auto old = withoutControls (state, { "limit_mode" });
        auto live = fresh();
        live->setStateInformation (old.getData(), (int) old.getSize());
        check (! old.isEmpty() && live->sample() && live->sample()->name == "first.wav" && live->cellSample (0)
               && live->cellSample (0)->name == "kick.wav" && paramValue (*live, "sample_mode") == 2.0f,
               "integrity: a project with fewer controls still recalls both sample and kit");
    }
    auto bytes = static_cast<const char*>(state.getData());
    const auto xmlEnd = (size_t)12 + (size_t)juce::ByteOrder::littleEndianInt(bytes+8);
    for (auto n : {xmlEnd,xmlEnd+7,xmlEnd+8+saved->find ("SMPL")->data.getSize()/2,xmlEnd+8+saved->find ("SMPL")->data.getSize(),state.getSize()-1}) {
        auto live=fresh();
        live->setStateInformation(bytes,(int)n);
        check (kept(live), "integrity: truncated project leaves current sample and kit untouched", juce::String((int)n));
    }
    for (int scenario=0;scenario<3;++scenario) {
        auto broken=state;
        auto* data=static_cast<char*>(broken.getData());
        if(scenario==0) data[4]=99;
        if(scenario==1) std::memset(data+xmlEnd,0xff,8);
        if(scenario==2) std::memcpy(data+xmlEnd+8,"gone",4);
        auto live=fresh();
        live->setStateInformation(data,(int)broken.getSize());
        check (kept(live), "integrity: bad version, negative size, unreadable audio rejected before applying state", juce::String(scenario));
    }
    for(int scenario=0;scenario<7;++scenario) {
        auto broken=*saved;
        auto audio=broken.find("SMPL")->data;
        if(scenario==0) broken.setText("FX  ","not xml",fp::FlipFile::needed);
        if(scenario==1) { broken.set("SMPL",{}); broken.set("KIT ",{}); }
        if(scenario==2) {
            auto raw=broken.find("KIT ")->data;
            raw.setSize(raw.getSize()-1);
            broken.set("KIT ", raw);
        }
        if(scenario==3) { audio.setSize(audio.getSize()/2); broken.set("SMPL",audio); }
        if(scenario==4) { static_cast<char*>(audio.getData())[audio.getSize()-5]^=15; broken.set("SMPL",audio); }
        if (scenario == 5) broken.setText ("FX  ", "<FX version='99'/>");
        if (scenario == 6) { static_cast<char*> (audio.getData())[25] ^= 1; broken.set ("SMPL", audio); }
        const auto bad=dir.getChildFile("damaged.flip");
        auto live=fresh();
        check (broken.write (bad) && live->openFlip(bad).isNotEmpty() && kept(live),
               "integrity: refused broken FX, empty or partial kit, cut or corrupted FLAC, preserved current session", juce::String(scenario));
    }
    {
        auto broken=*drums;
        broken.setText("CELS","<bad/>");
        auto live=fresh();
        check (broken.write(kit) && live->openKit(kit).isNotEmpty() && kept(live),
               "integrity: bad kit settings do not replace working pads");
    }
    // Losing a complete final section used to look identical to an old file without that section.
    for (const int scenario : { 0, 1, 2, 3, 4, 5, 6 })
    {
        const bool isKit = scenario == 2 || scenario == 3;
        auto broken = isKit ? *drums : *saved;
        if (scenario == 0 || scenario == 1 || scenario == 2)
        {
            const juce::String id = isKit ? "CELS" : scenario == 0 ? "FX  " : "KIT ";
            std::erase_if (broken.sections, [&] (const auto& s) { return s.id == id; });
            if (scenario == 1)
                std::erase_if (broken.sections, [] (const auto& s) { return s.id == "FX  "; });
        }
        if (scenario == 3) broken.setText ("CELS", "<CELLS><PARAM id='cell1_pan'/></CELLS>");
        if (scenario == 4) broken.setText ("FX  ", "<FX><PARAM id='bad' value='1'/></FX>");
        if (scenario == 5) broken.set ("SMPL", {});
        if (scenario == 6) broken.setText ("STAT", "<flipper><PARAM/></flipper>");
        auto live = fresh();
        const auto bad = dir.getChildFile (isKit ? "partial.flipkit" : "partial.flip");
        const auto original = live->sample();
        const auto originalPad = live->cellSample (0);
        const bool savedOK = broken.write (bad);
        const auto error = isKit ? live->openKit (bad) : live->openFlip (bad);
        check (savedOK && error.isNotEmpty() && kept (live) && original == live->sample() && originalPad == live->cellSample (0),
               "integrity: missing section or malformed settings leave the active song intact", juce::String (scenario));
    }
    {
        auto live = fresh();
        juce::WavAudioFormat wav;
        const auto folder = dir.getChildFile ("drums");
        const auto a = folder.getChildFile ("01 drop.wav");
        const auto b = dir.getChildFile ("later.wav");
        folder.createDirectory();
        const bool ready = writeFile (a, wav, makeSine (44100, 150, 0.09), 24)
                        && writeFile (b, wav, makeSine (48000, 366, 0.11), 24);
        const auto drained = [&] {
            for (int k = 0; live->cellLoadsBusy() && k < 1600; ++k)
                pump (4);
            return ! live->cellLoadsBusy() && ! live->cellLoading (0);
        };
        live->loadCellsAsync ({ a.getFullPathName() }, 0, {}, {});
        live->loadCellsAsync ({ b.getFullPathName() }, 0, {}, {});
        check (ready && drained() && live->cellSample (0) && live->cellSample (0)->name == "later.wav",
               "integrity: the last file dropped on a busy pad wins");
        auto done = std::make_shared<int> (0);
        live->importKitAsync (folder, [done] (const auto&, const auto&) { ++*done; });
        live->setStateInformation (state.getData(), (int) state.getSize());
        check (drained() && *done == 1 && live->cellSample (0) && live->cellSample (0)->name == "kick.wav"
               && live->isCellReverse (0) && live->isCellE16 (0),
               "integrity: a pending folder cannot replace a newly restored DAW project");
        live->setCellMuted (0, true);
        live->setCellSolo (15, true);
        live->setCellReverse (0, true);
        live->setCellE16 (0, true);
        live->importKitAsync (folder, [done] (const auto&, const auto&) { ++*done; });
        check (drained() && *done == 2 && live->cellSample (0) && live->cellSample (0)->name == "01 drop.wav"
               && live->isCellAudible (0) && live->kitMuteBits() == 0 && live->kitSoloBits() == 0
               && ! live->isCellReverse (0) && ! live->isCellE16 (0),
               "integrity: a new folder starts without a previous kit's solo, mute, reverse or e16 overrides");
    }
    dir.deleteRecursively();
}
