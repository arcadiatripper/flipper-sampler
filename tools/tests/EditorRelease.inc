// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT

static void answerEditorSheet (SheetDialog* d, int code)
{
    if (d == nullptr)
        return;
    juce::Component::SafePointer<SheetDialog> open (d);
    d->answerForTests (code);
    for (int i = 0; i < 60 && open != nullptr; ++i)
        pump (5);
    check (open == nullptr, "editorrelease: the sheet completes on the message queue");
}

// Exercise the chooser completion without opening a native dialog. The selected
// path may differ from the final .mid path that will actually be written.
static void testEditorMidiSave()
{
    auto p = makeProcessor (48000.0, 512, false);
    p->loadAudio (makeLoop (48000.0), "keys.wav");
    std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
    auto& v = ed->view;
    const auto before = flipperplug::UserSettings::getString ("chopMidiFolder", {});
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("flipper-midi-" + juce::Uuid().toString());
    const auto file = dir.getChildFile ("session.mid");
    const auto bytes = p->chopMidi();
    const bool prepared = dir.createDirectory().wasOk() && file.replaceWithText ("preserve") && ! bytes.isEmpty();
    p->loadAudio (makeLoop (48000.0, 17), "other.wav");  // a different clip by the time the chooser returns
    auto choose = [&] (const juce::String& name) {
        v.saveChosenChopMidi (dir.getChildFile (name), bytes);
        return SheetDialog::showingForTests();
    };
    auto* d = choose ("session");
    const bool prompted = d != nullptr && d->specForTests().message.contains ("session.mid")
                          && file.loadFileAsString() == "preserve";
    answerEditorSheet (d, 0);
    check (prepared && prompted && file.loadFileAsString() == "preserve"
               && flipperplug::UserSettings::getString ("chopMidiFolder", {}) == before,
           "editorrelease: a final .mid name collision asks first and cancel preserves the file and folder choice");
    d = choose ("session.wav");
    const bool asked = d != nullptr && file.loadFileAsString() == "preserve";
    answerEditorSheet (d, 1);
    juce::MemoryBlock saved;
    check (asked && file.loadFileAsData (saved) && saved == bytes && bytes != p->chopMidi()
               && ! dir.getChildFile ("session.wav").exists(),
           "editorrelease: approval saves the original clip at the confirmed MIDI path");
    saved.reset();
    d = choose ("new.midi");
    check (d == nullptr && dir.getChildFile ("new.midi").loadFileAsData (saved) && saved == bytes,
           "editorrelease: a chosen .midi extension is preserved");
    answerEditorSheet (d, 0);
    flipperplug::UserSettings::setString ("chopMidiFolder", before);
    dir.deleteRecursively();
}

static void testEditorFxSaves()
{
    namespace folders = flipperplug::folder;
    const auto previous = folders::chosen();
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("flipper-fx-" + juce::Uuid().toString());
    if (root.createDirectory().failed())
    {
        check (false, "editorrelease: create an isolated FX library");
        return;
    }
    folders::choose (root);
    {
        auto p = makeProcessor (48000.0, 512, false);
        p->setFxView (true);
        setParam (*p, "fx_echo", 0.53f);
        std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
        auto& v = ed->view;
        auto* menu = childNamed (v, "fx preset menu");
        auto* prev = childNamed (v, "fx preset previous");
        auto choose = [&] (int id) {
            v.menuCaptureForTests = [id] (juce::PopupMenu&, std::function<void (int)> done) { done (id); };
            if (menu != nullptr)
                clickOn (*menu);
            v.menuCaptureForTests = nullptr;
            return SheetDialog::showingForTests();
        };
        const auto fx = root.getChildFile ("fx");
        const auto file = fx.getChildFile ("mix_01.flipfx");
        const auto sentinel = juce::String ("not a valid preset");
        const bool ready = fx.createDirectory().wasOk() && file.replaceWithText (sentinel);
        const auto rack = p->fxParamsHash();
        auto* error = choose (1000);
        check (ready && error != nullptr && error->specForTests().keys.size() == 1 && p->fxParamsHash() == rack,
               "editorrelease: a broken FX preset reports failure and leaves the rack intact");
        answerEditorSheet (error, 1);
        if (prev != nullptr)
            clickOn (*prev);
        error = SheetDialog::showingForTests();
        check (error != nullptr && error->specForTests().keys.size() == 1 && p->fxParamsHash() == rack,
               "editorrelease: previous preset also reports a broken file");
        answerEditorSheet (error, 1);

        auto save = [&] (const juce::String& text) {
            auto* ask = choose (1);
            if (ask == nullptr || ask->fieldForTests() == nullptr || ! ask->specForTests().message.contains (fx.getFullPathName()))
            {
                answerEditorSheet (ask, 0);
                return false;
            }
            ask->fieldForTests()->setText (text, false);
            answerEditorSheet (ask, 1);
            return true;
        };
        const bool asked = save ("mix/01.flipfx");
        auto* confirm = SheetDialog::showingForTests();
        const bool collision = asked && confirm != nullptr && confirm->specForTests().message.contains ("mix_01.flipfx");
        answerEditorSheet (confirm, 0);
        check (collision && file.loadFileAsString() == sentinel,
               "editorrelease: the actual FX library and normalized collision are shown, cancel preserves the file");
        save ("mix/01");
        answerEditorSheet (SheetDialog::showingForTests(), 1);
        check (file.loadFileAsString().startsWith ("# flipper fx preset") && p->loadFxPreset (file),
               "editorrelease: confirmed replacement produces a readable FX preset");

        save ("  ");
        error = SheetDialog::showingForTests();
        check (error != nullptr && ! fx.getChildFile ("untitled.flipfx").exists(),
               "editorrelease: a blank preset name is rejected");
        answerEditorSheet (error, 1);
        auto blocked = fx.getChildFile ("blocked.flipfx");
        const bool blockedTarget = blocked.createDirectory().wasOk();
        save ("blocked");
        error = SheetDialog::showingForTests();
        check (blockedTarget && error != nullptr && error->specForTests().message.contains (blocked.getFullPathName()) && blocked.isDirectory(),
               "editorrelease: a failed write shows the FX destination and preserves its contents");
        answerEditorSheet (error, 1);

        save ("mix_01");
        confirm = SheetDialog::showingForTests();
        const auto alternate = root.getChildFile ("alternative");
        const bool changed = alternate.createDirectory().wasOk();
        folders::choose (alternate);
        answerEditorSheet (confirm, 1);
        error = SheetDialog::showingForTests();
        check (changed && error != nullptr && ! alternate.getChildFile ("fx/mix_01.flipfx").exists(),
               "editorrelease: changing the library during confirmation cannot redirect a write");
        answerEditorSheet (error, 1);

        folders::choose (root.getChildFile ("missing drive"));
        auto* fallback = choose (1);
        check (fallback != nullptr && fallback->fieldForTests() != nullptr
                   && fallback->specForTests().message.contains (folders::defaultFolder().getChildFile ("fx").getFullPathName())
                   && fallback->fitProblemForTests().isEmpty(),
               "editorrelease: unavailable library shows the actual fallback before asking for a name");
        answerEditorSheet (fallback, 0);
    }
    folders::choose (previous);
    root.deleteRecursively();
}

static void testEditorXyLearn()
{
    using T = flipperplug::midi::Target;
    auto p = makeProcessor (48000.0, 512, false);
    p->setFxView (true);
    std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
    auto& v = ed->view;
    auto& xy = v.platterForTests();
    const auto at = xy.recordBounds().getCentre();
    const auto right = mouseAt (xy, at, at, false, juce::ModifierKeys (juce::ModifierKeys::popupMenuClickModifier));
    constexpr T targets[] { T::xyX, T::xyY, T::xyActive, T::xyProgram };
    bool ok = true;
    for (int i = 0; i < 4; ++i)
    {
        int menus = 0;
        v.menuCaptureForTests = [&] (juce::PopupMenu& m, std::function<void (int)> done) {
            if (++menus == 1)
            {
                int index = 0;
                for (juce::PopupMenu::MenuItemIterator it (m); it.next();)
                    if (! it.getItem().isSectionHeader)
                    {
                        ++index;
                        ok = ok && it.getItem().itemID == index;
                    }
                ok = ok && index == 4;
                done (i + 1);
            }
            else
                done (1);  // MIDI learn
        };
        xy.mouseDown (right);
        v.menuCaptureForTests = nullptr;
        ok = ok && menus == 2 && p->learning() == targets[i] && paramValue (*p, "xy_active") == 0.0f;
        p->learn (T::none);
    }
    std::function<void (int)> pending;
    v.menuCaptureForTests = [&] (juce::PopupMenu&, std::function<void (int)> done) { pending = std::move (done); };
    xy.mouseDown (right);
    ed.reset();
    if (pending)
        pending (1);
    check (ok && pending && p->learning() == T::none,
           "editorrelease: all four XY targets use the editor's menus, and a late selection is harmless");
}

static void testEditorLengthLearn()
{
    using T = flipperplug::midi::Target;
    auto p = makeProcessor (48000, 512, false);
    p->setFxView (true);
    std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
    auto& v = ed->view;
    for (bool drawer : { false, true })
    {
        v.setGestureDrawer (drawer);
        v.refresh();
        auto* length = childNamed (v, drawer ? "gesture length" : "pattern length");
        int headers = 0;
        v.menuCaptureForTests = [&] (juce::PopupMenu& menu, std::function<void (int)> done) {
            for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
                if (it.getItem().isSectionHeader)
                    ++headers;
            done (1);
        };
        if (length != nullptr && length->isVisible())
            v.rightClickForTests (*length, length->getLocalBounds().getCentre().toFloat());
        v.menuCaptureForTests = nullptr;
        v.refresh();
        check (length != nullptr && headers == 1 && p->learning() == T::recLength
                   && v.badgesForTests().getLearning() == length->getBounds(),
               "editorrelease: right-click length learns the length and marks the clicked row",
               juce::String (drawer ? "drawer" : "card") + ", sections " + juce::String (headers));
        p->learn (T::none);
    }
}

static void testEditorXyRestore()
{
    auto saved = makeProcessor (48000, 512, false);
    saved->setFxView (true);
    setParam (*saved, "xy_active", 1.0f);
    setParam (*saved, "xy_x", 0.125f);
    setParam (*saved, "xy_y", 0.875f);
    juce::MemoryBlock state;
    saved->getStateInformation (state);
    for (int when = 0; when < 3; ++when)
    {
        auto p = makeProcessor (48000, 512, false);
        p->setFxView (true);
        std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
        auto& xy = ed->view.platterForTests();
        const auto at = xy.recordBounds().getCentre();
        xy.mouseDown (mouseAt (xy, at, at));
        const bool pressed = paramValue (*p, "xy_active") > 0.5f;
        p->setStateInformation (state.getData(), (int) state.getSize());
        auto intact = [&] {
            return paramValue (*p, "xy_active") > 0.5f && std::abs (paramValue (*p, "xy_x") - 0.125f) < 0.001f
                && std::abs (paramValue (*p, "xy_y") - 0.875f) < 0.001f;
        };
        const bool loaded = intact();
        if (when == 1)
            ed->view.refresh();
        if (when == 2)
        {
            const auto next = at.translated (60.0f, -40.0f);
            xy.mouseDrag (mouseAt (xy, next, at, true));
            xy.mouseUp (mouseAt (xy, next, at, true));
        }
        ed.reset();
        check (pressed && loaded && intact(), "editorrelease: an older XY drag cannot change a restored project",
               juce::String (when == 0 ? "immediate close" : when == 1 ? "close after refresh" : "late mouse up")
               + (loaded ? "" : ", load failed") + ", active " + juce::String (paramValue (*p, "xy_active")));
    }

    auto p = makeProcessor (48000, 512, false);
    p->setFxView (true);
    std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
    auto& xy = ed->view.platterForTests();
    const auto at = xy.recordBounds().getCentre();
    const auto end = xy.recordBounds().getTopRight().translated (8.0f, -8.0f);
    auto cursorAt = [&] (juce::Point<float> where, juce::MouseCursor::StandardCursorType type) {
        xy.mouseMove (mouseAt (xy, where, where));
        return xy.getMouseCursor() == juce::MouseCursor (type);
    };
    const juce::Point<float> reset (320.0f, (float) xy.getHeight() - 20.0f);
    const bool idle = cursorAt ({ 3, 3 }, juce::MouseCursor::NormalCursor)
                      && cursorAt (reset, juce::MouseCursor::NormalCursor)
                      && cursorAt (at, juce::MouseCursor::CrosshairCursor)
                      && cursorAt ({ 44, 22 }, juce::MouseCursor::PointingHandCursor);
    xy.mouseDown (mouseAt (xy, at, at));
    xy.mouseDrag (mouseAt (xy, end, at, true));
    xy.mouseUp (mouseAt (xy, end, at, true));
    ed->view.refresh();
    const bool exact = paramValue (*p, "xy_x") == 1.0f && paramValue (*p, "xy_y") == 1.0f
                       && paramValue (*p, "xy_active") == 0.0f;
    const bool enabled = cursorAt (reset, juce::MouseCursor::PointingHandCursor);
    clickOn (xy, reset);
    check (exact && paramValue (*p, "xy_x") == 0.5f && paramValue (*p, "xy_y") == 0.5f,
           "editorrelease: even a short XY drag keeps the last clamped host coordinates until reset");
    check (idle && enabled && cursorAt (reset, juce::MouseCursor::NormalCursor),
           "editorrelease: XY pad, program, empty space and reset use the right cursor for each state");
}

// DAWs can destroy an editor while a mouse gesture is still in progress. In that
// case JUCE need not deliver a final mouseUp. Test with the audio still running.
static void testEditorRelease()
{
    section ("editorrelease: close the editor during a mouse hold and verify standalone recording choices");
    using Host = juce::AudioProcessor;
    using Rec = flipperplug::Recorder;
    constexpr int block = 512;
    auto render = [] (FlipperProcessor& p, int count) {
        juce::AudioBuffer<float> b (2, block);
        juce::MidiBuffer m;
        for (int i = 0; i < count; ++i)
        {
            b.clear();
            p.processBlock (b, m);
        }
        return b.getMagnitude (0, block);
    };
    enum class Hold { pad, keys, preview, cell, fx, repeat, filter, scratch, xy, wave };
    auto exercise = [&] (Hold hold, bool latch, bool hide)
    {
        auto p = makeProcessor (48000.0, block, false);
        p->loadAudio (makeLoop (48000.0), "loop.wav");
        setParam (*p, "sample_mode", 2.0f);
        setParam (*p, "sample_play", 0.0f);
        if (hold == Hold::keys)
            p->setPlayMode (FlipperProcessor::melodyMode);
        if (hold == Hold::cell)
        {
            p->loadCellAudio (0, makeLoop (48000.0), "cell.wav");
            p->setDrumView (true);
        }
        p->setFxView (hold >= Hold::fx);
        p->setFxLatch (latch);
        if (hold == Hold::xy)
            p->xyFxState().hold = latch;
        render (*p, 8);
        std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
        if (hide)
            ed->setVisible (true);
        auto& v = ed->view;
        v.refresh();
        auto& pads = v.padsForTests();
        auto& fx = v.fxPadsForTests();
        juce::Component* c = &pads;
        juce::Point<float> at;
        switch (hold)
        {
            case Hold::pad: at = pads.padBounds (0).getCentre(); break;
            case Hold::keys: at = pads.keyBounds (60).getCentre().withY (pads.keyBounds (60).getBottom() - 5.0f); break;
            case Hold::preview: c = childNamed (v, "preview"); break;
            case Hold::cell: c = childNamed (v.drumScreenForTests(), "cell preview"); break;
            case Hold::fx: c = &fx; at = fx.padBounds (0).getCentre(); break;
            case Hold::repeat: c = &v.repeatStripForTests(); break;
            case Hold::filter: c = &v.filterStripForTests(); break;
            case Hold::scratch: c = childNamed (v, "hear pattern"); break;
            case Hold::wave: c = &v.waveform; at = { v.waveform.xOf (60000.0), v.waveform.markerArea().getCentreY() }; break;
            case Hold::xy: c = &v.platterForTests(); at = v.platterForTests().recordBounds().getCentre(); break;
        }
        if (c == nullptr || ! c->isVisible() || ! c->isEnabled())
        {
            check (false, "editorrelease: missing or disabled control", juce::String ((int) hold));
            return;
        }
        const auto name = c->getName() + (hide ? " on hide" : " on close") + (hold == Hold::keys ? " (melody)" : "") + (latch ? " latch" : "");
        if (at.isOrigin())
            at = c->getLocalBounds().toFloat().getCentre();
        c->mouseDown (mouseAt (*c, at, at));
        auto active = [&] (float level) {
            switch (hold)
            {
                case Hold::repeat: return p->stripsNow().repeat;
                case Hold::filter: return p->stripsNow().filter;
                case Hold::scratch: return p->isHearing();
                case Hold::fx: return p->fxPadsLit() != 0;
                case Hold::wave: return p->isHandOn();
                case Hold::xy: return paramValue (*p, "xy_active") > 0.5f;
                default: return level > 0.0001f;
            }
        };
        const auto started = active (render (*p, 16));
        if (hide)
            ed->setVisible (false);
        else
            ed.reset();
        const auto remains = active (render (*p, 60));
        check (started && remains == latch, "editorrelease: " + name + (latch ? " stays on" : " lets go"));
    };
    for (auto hold : { Hold::pad, Hold::keys, Hold::preview, Hold::cell, Hold::fx, Hold::repeat, Hold::filter, Hold::scratch, Hold::xy, Hold::wave })
    {
        exercise (hold, false, false);
        exercise (hold, false, true);
        if (hold == Hold::fx || hold == Hold::repeat || hold == Hold::filter || hold == Hold::xy)
            exercise (hold, true, false);
    }

    // Some hosts keep both the editor and its visible flag, hiding or detaching
    // only the enclosing panel. Exercise the real JUCE peer and parent chain.
    {
        auto p = makeProcessor (48000.0, block, false);
        p->loadAudio (makeLoop (48000.0), "scratch.wav");
        p->setFxView (true);
        p->setFxLatch (false);
        juce::Component host, panel;
        host.setBounds (-24000, -24000, 1000, 800);
        host.addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresKeyPresses);
        host.addAndMakeVisible (panel);
        panel.setBounds (host.getLocalBounds());
        std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p->createEditor()));
        panel.addAndMakeVisible (*ed);
        auto& v = ed->view;
        auto& w = v.waveform;
        auto& strip = v.filterStripForTests();
        host.setVisible (true);
        v.refresh();
        render (*p, 8);
        const auto at = juce::Point<float> (w.xOf (60000.0), w.markerArea().getCentreY());
        w.mouseDown (mouseAt (w, at, at));
        render (*p, 8);
        check (v.isShowing() && v.uiTimerRunningForTests() && w.isScratching() && p->isHandOn(),
               "editorrelease: attached editor ticks while the waveform is held");
        panel.setVisible (false);
        render (*p, 8);
        check (! v.isShowing() && ed->isVisible() && ! w.isScratching() && ! p->isHandOn(),
               "editorrelease: a hidden host panel releases its waveform scratch without a mouse-up");
        check (! v.uiTimerRunningForTests(), "editorrelease: hidden parent stops the editor timer");
        const int count = v.stallWatchForTests()->stallsForTests();
        juce::Thread::sleep (80);
        panel.setVisible (true);
        v.stallWatchForTests()->beat();
        check (v.uiTimerRunningForTests() && v.stallWatchForTests()->stallsForTests() == count,
               "editorrelease: resumed timer excludes time spent hidden from the stall log");
        const auto pos = strip.barArea().getCentre();
        strip.mouseDown (mouseAt (strip, pos, pos));
        render (*p, 8);
        const bool held = p->stripsNow().filter && strip.isAnimating();
        host.removeChildComponent (&panel);
        render (*p, 8);
        check (held && ! strip.isAnimating() && ! p->stripsNow().filter && ! v.uiTimerRunningForTests(),
               "editorrelease: detaching a host panel stops strip and editor frames and releases its hold");
        host.addAndMakeVisible (panel);
        check (v.isShowing() && v.uiTimerRunningForTests(), "editorrelease: the same editor can reattach and resume");
        host.setVisible (false);
    }

    // External automation must not be mistaken for a held mouse.
    {
        auto p = makeProcessor (48000.0, block, false);
        p->setFxView (true);
        setParam (*p, "strip_repeat", 1.0f);
        setParam (*p, "strip_filter", 1.0f);
        setParam (*p, "xy_active", 1.0f);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
        ed.reset();
        check (paramValue (*p, "strip_repeat") == 1.0f && paramValue (*p, "strip_filter") == 1.0f
                   && paramValue (*p, "xy_active") == 1.0f,
               "editorrelease: host-owned repeat, filter and XY are preserved");
    }

    for (bool standalone : { false, true })
    {
        Host::setTypeOfNextNewPlugin (standalone ? Host::wrapperType_Standalone : Host::wrapperType_VST3);
        auto p = makeProcessor (48000.0, block, false);
        Host::setTypeOfNextNewPlugin (Host::wrapperType_Undefined);
        Rec::Setup setup;
        if (standalone)
        {
            setup.source = Rec::Source::input;
            setup.nextBar = true;
        }
        TakePanel panel (*p, setup);
        auto* start = dynamic_cast<widgets::Seg*> (childNamed (panel, "take start"));
        if (start == nullptr)
        {
            check (false, "editorrelease: missing start selector");
            continue;
        }
        auto& source = panel.sourceForTests();
        clickOn (source, source.itemArea (0).getCentre());
        const bool input = setup.source == Rec::Source::input;
        clickOn (source, source.itemArea (1).getCentre());
        clickOn (*start, start->itemArea (1).getCentre());
        clickOn (panel.goKeyForTests());
        render (*p, 4);
        const bool ready = p->recorder().state() == (standalone ? Rec::State::recording : Rec::State::armed);
        check (input == ! standalone && setup.nextBar == ! standalone && ready,
               standalone ? "editorrelease: standalone resamples now without an available sidechain or host transport"
                          : "editorrelease: plug-in still offers sidechain and waits for the host's next bar");
        p->recorder().stop();
        render (*p, 1);
        p->recorder().cancel();
    }
    testEditorMidiSave();
    testEditorFxSaves();
    testEditorXyLearn();
    testEditorXyRestore();
    testEditorLengthLearn();
}
