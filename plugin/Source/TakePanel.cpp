// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "TakePanel.h"

#include "I18n.h"
#include "Theme.h"

using i18n::tr;
using Rec = flipperplug::Recorder;

namespace
{
constexpr int barsOf[] { 0, 1, 2, 4, 8 };
}

TakePanel::TakePanel (FlipperProcessor& p, Rec::Setup& s) : proc (p), setup (s)
{
    setSize (width, height);
    for (auto* s : { &source, &start, &length })
    {
        s->setCompact (true);
        addAndMakeVisible (*s);
    }
    source.setLabels ({ tr ("side-chain input"), tr ("resample output 1") });
    start.setLabels ({ tr ("now"), tr ("next bar") });
    start.setItemEnabled (1, ! proc.isStandalone());  // a bar boundary requires the host transport
    length.setLabels ({ tr ("until stopped"), "1", "2", "4", "8" });
    source.setName ("take source");
    start.setName ("take start");
    length.setName ("take length");
    auto& w = lastSetup();
    if (proc.recorder().state() != Rec::State::idle)
        w = proc.recorder().setup();
    source.bind ([this] { return lastSetup().source == Rec::Source::input ? 0 : 1; },
                 [this] (int i) {
                     lastSetup().source = i == 0 ? Rec::Source::input : Rec::Source::output;
                     sync();
                 });
    start.bind ([this] { return lastSetup().nextBar ? 1 : 0; },
                [this] (int i) {
                    lastSetup().nextBar = i == 1;
                    sync();
                });
    length.bind ([this] {
                     for (int k = 0; k < 5; ++k)
                         if (barsOf[k] == lastSetup().bars)
                             return k;
                     return 0;
                 },
                 [this] (int i) {
                     lastSetup().bars = barsOf[juce::jlimit (0, 4, i)];
                     sync();
                 });
    goKey.setName ("take record");
    goKey.setGlyph (widgets::Key::Glyph::record);
    goKey.onClick = [this] {
        auto& r = proc.recorder();
        if (r.state() == Rec::State::idle)
            proc.armRecording (lastSetup(), whereNow ? whereNow() : -1);
        else
            r.stop();
        sync();
    };
    addAndMakeVisible (goKey);
    sync();
    startTimerHz (20);
}

TakePanel::~TakePanel() = default;

void TakePanel::sync()
{
    const auto st = proc.recorder().state();
    const bool busy = st == Rec::State::armed || st == Rec::State::recording;
    if (! busy && proc.isStandalone())
    {
        // The standalone app normally has no input bus. Respect one if enabled,
        // and never leave a remembered setup waiting for a DAW that isn't there.
        const bool input = proc.hasSidechain();
        source.setItemEnabled (0, input);
        if (! input)
            lastSetup().source = Rec::Source::output;
        lastSetup().nextBar = false;
    }
    const auto words = busy ? tr ("stop recording") : tr ("start recording");
    if (goWords != words)
    {
        goWords = words;
        goKey.setText (words);
        resized();  // (the key as wide as its words)
    }
    goKey.setOn (busy);
    for (auto* s : { &source, &start, &length })
        s->setEnabled (! busy);
    juce::String t;
    if (st == Rec::State::armed)
        t = lastSetup().nextBar && ! proc.recorder().hostPlays() ? tr ("waiting for the DAW to play, then the next bar")
                                                                  : tr ("waiting for the next bar");
    else if (st == Rec::State::recording)
        t = tr ("recording %s s").replace ("%s", juce::String (proc.recorder().seconds(), 1));
    else if (lastSetup().source == Rec::Source::input && ! proc.hasSidechain())
        t = tr ("turn on flipper's side-chain input in the DAW and send a track to it");
    else if (proc.recorder().filledUp())
        t = tr ("the last take stopped at 2 minutes, the most a take holds");
    else
        t = tr ("the take becomes the sample when it stops (up to 2 minutes)");
    // (0.7.0) where it goes: fixed when it starts (the screen or the cell picked then)
    const int where = busy ? proc.takeGoesTo() : (whereNow ? whereNow() : -1);
    t = (where < 0 ? tr ("the take goes to the sampler") : tr ("the take goes to cell %d").replace ("%d", juce::String (where + 1))) + "\n" + t;
    bool dirty = false;
    if (t != status)
    {
        status = t;
        dirty = true;
    }
    goKey.setEnabled (busy || ! (lastSetup().source == Rec::Source::input && ! proc.hasSidechain()));
    const int lv = juce::roundToInt (juce::jlimit (0.0f, 1.0f, level) * 100.0f);
    if (lv != levelSeen)
    {
        levelSeen = lv;
        dirty = true;
    }
    if (dirty)
        repaint();
}

void TakePanel::timerCallback()
{
    if (! isShowing())
    {
        stopTimer();
        return;  // (0.7.0 sweep) its box closed by a click elsewhere: stop polling until shown again
    }
    level = std::max (proc.recorder().takePeak(), level * 0.85f);
    sync();
}

void TakePanel::visibilityChanged()
{
    if (isShowing())
    {
        if (! isTimerRunning())
            startTimerHz (30);
    }
    else
        stopTimer();
}

void TakePanel::resized()
{
    // one choice a row, the key and the level under them, then what it is doing
    auto r = getLocalBounds().reduced (12);
    r.removeFromTop (18);  // (its title)
    for (auto* s : { &source, &start, &length })
    {
        s->setBounds (r.removeFromTop (widgets::size::compact));
        r.removeFromTop (6);
    }
    r.removeFromTop (4);
    auto go = r.removeFromTop (widgets::size::compact);
    goKey.setBounds (go.removeFromLeft (std::min (go.getWidth() - 60, goKey.getIdealWidth())));
}

void TakePanel::paint (juce::Graphics& g)
{
    g.fillAll (theme::card);
    auto r = getLocalBounds().reduced (12);
    g.setColour (theme::ink);
    g.setFont (theme::font (theme::text::blockTitle, theme::Weight::bold));  // (0.7.2, #47: a block's title)
    g.drawText (tr ("record a take"), r.removeFromTop (16), juce::Justification::centredLeft, false);
    // the source's level beside the key, and what it is doing under them
    const auto meter = juce::Rectangle<float> ((float) goKey.getRight() + 10.0f, (float) goKey.getY() + 9.0f, (float) (getWidth() - 12 - goKey.getRight() - 10), 8.0f);
    g.setColour (theme::well);
    theme::fillFace (g, meter, 3.0f);
    const float db = juce::Decibels::gainToDecibels (level, -60.0f);
    g.setColour (level >= 0.99f ? theme::overload : theme::play);
    theme::fillFace (g, meter.withWidth (meter.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f)), 3.0f);
    g.setColour (theme::soft);
    g.setFont (theme::font (theme::text::small, theme::Weight::medium));
    g.drawFittedText (status, juce::Rectangle<int> (12, goKey.getBottom() + 8, getWidth() - 24, getHeight() - goKey.getBottom() - 14), juce::Justification::topLeft, 3, 0.9f);
}
