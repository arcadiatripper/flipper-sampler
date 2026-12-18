// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
// Dev tool: loads a generated loop and sets it up as the design mock shows it (16 slices and a skipped part, slice 5
// selected at +3 st -3 dB, slice 2 at -5 st, slice 7 reversed, keep tempo at key -2 and speed x0.750), then renders
// the editor to PNG: the mock's pictures (32_keep_en, 32_repitch_en, 16_repitch_en, 16_repitch_kr, 16_keep_kr,
// 32_keep_help, 32_sixteen_colours; compare with spec/ref), day / night, English / 한국어, help with a tip open, the
// engine list open, melody, a lazy chop running, a grid chop, several slices selected, zoomed in, a one-shot, empty,
// the pond mid-flip (a fixed clock), 150 %, every knob at a long value, a value being typed, a long flip name,
// every part skipped, the standalone app's header, the real settings / flips / tempo / scale menus (with a
// display: run under xvfb-run on Linux); and a gallery of the 0.2.2 controls in their states.
//   flipper_snapshot <output folder> [scale]
//   flipper_snapshot <output folder> 1 parts    only the pads, the waveform and the pond, alone (<out>/parts)
//   flipper_snapshot <output folder> 1 layout [standalone] [ko] [grey | black | purple]   prints every control's bounds
//                                                               in the first picture
//   flipper_snapshot <output folder> [scale] skins [part of a name]   every skin (or the pictures named so)
//   flipper_snapshot <output folder> [scale] options   the engine list on each machine and each of its choices
//   flipper_snapshot <output folder> [scale] dice [part of a name]   the die (0.5.0) in every skin: at rest, dragged,
//                                                               tumbling, six pips, its learn menu, its chaos learned
//   flipper_snapshot <output folder> [scale] chopmidi [part of a name]   the chop to MIDI key (0.5.0) in every skin:
//                                                               day / night, en / ko, held, off, its tip and its menu
//   flipper_snapshot <output folder> [scale] key [part]        the key chip (0.5.0) in each skin, day / night, en / ko,
//                                                               by hand, being found, no sample, its menu and its tip
//   flipper_snapshot <output folder> [scale] speed             the record speed (0.5.0) under each machine at each
//                                                               speed, day / night, en / ko, 75 and 150 %, its tip,
//                                                               the "always clean" look
//   flipper_snapshot <output folder> [scale] melody            black's melody pitch (0.5.0) beside the record speed:
//                                                               each choice, day / night, en / ko, 75 and 150 %, its
//                                                               tip, the "always clean" look, grey's and purple's lists
//   flipper_snapshot <output folder> [scale] fx [part of a name]   the FX screen (0.5.0) in every skin: day / night,
//                                                               en / ko, the fx pads in two rows, each slot's row,
//                                                               help tips, MIDI badges, red marks, the settings
//   flipper_snapshot <output folder> [scale] record [part of a name]   the record row (0.5.0 step 6) in every skin:
//                                                               at rest and playing (day / night, en / ko), held, the
//                                                               fader reversed, MIDI badges, learning, tips, the
//                                                               settings, standalone, 75 and 150 %, both pad places
//   flipper_snapshot <output folder> 1 pond | pondskins [paper | strings | koi | ink]   the pond lab's contact sheet
//                                                               of a look (or all), alone or on the skins' displays
#include <juce_gui_basics/juce_gui_basics.h>
#include <optional>
#include "../plugin/Source/PluginEditor.h"
#include "../plugin/Source/I18n.h"
#include "../plugin/Source/Theme.h"
#include "../plugin/Source/Widgets.h"
#include "../plugin/Source/UserSettings.h"

namespace
{
// two bars at 90 BPM: kick, snare, hats and a minor chord (generated, nothing from a sample pack); the chord `cents`
// off A = 440 Hz (the key chip's pictures)
flipper::Audio makeLoop (double sr, double cents = 0.0)
{
    const double tune = std::pow (2.0, cents / 1200.0);
    const double bpm = 90.0, beat = 60.0 / bpm;
    const auto n = (int64_t) std::llround (8.0 * beat * sr);
    flipper::Audio a (2, n, sr);
    juce::Random rng (11);
    for (int64_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const double inBeat = std::fmod (t, beat), inEighth = std::fmod (t, beat / 2.0);
        const int beatIndex = (int) (t / beat);
        double x = 0.0;
        if (beatIndex % 2 == 0)  // kick on 1 and 3
            x += 0.8 * std::sin (2.0 * juce::MathConstants<double>::pi * (50.0 + 90.0 * std::exp (-inBeat * 30.0)) * inBeat) * std::exp (-inBeat * 9.0);
        else  // snare on 2 and 4
            x += 0.5 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-inBeat * 22.0);
        x += 0.12 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-inEighth * 90.0);  // hats
        for (double f : { 220.0, 261.63, 329.63 })
            x += 0.06 * std::sin (2.0 * juce::MathConstants<double>::pi * f * tune * t);
        a.data[0][(size_t) i] = (float) x;
        a.data[1][(size_t) i] = (float) (0.9 * x);
    }
    return a;
}

void process (FlipperProcessor& p, int blocks)
{
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    for (int b = 0; b < blocks; ++b)
        p.processBlock (buf, midi);
}

// exactly this many frames (blocks of 512, the last one shorter)
void processFrames (FlipperProcessor& p, int64_t frames)
{
    juce::MidiBuffer midi;
    while (frames > 0)
    {
        const int n = (int) std::min<int64_t> (512, frames);
        juce::AudioBuffer<float> buf (2, n);
        p.processBlock (buf, midi);
        frames -= n;
    }
}

void set (FlipperProcessor& p, const juce::String& id, float v)
{
    auto* q = p.apvts.getParameter (id);
    q->setValueNotifyingHost (q->convertTo0to1 (v));
}

enum class Scene { normal, keys, lazy, grid16, many, zoomed };

void tune (FlipperProcessor& p, int slice, int cents, bool reverse = false)
{
    p.setSliceSettings ({ slice }, [=] (flipperplug::SliceSettings& s) {
        s.tune = cents;
        s.reverse = reverse;
    });
}

// one picture: the design mock's state (16 slices and a skipped part between slices 9 and 10, slice 5 selected at
// +3 st -3 dB, slice 2 at -5 st, slice 7 reversed, keep tempo at key -2 and speed x0.750) and what differs from it
struct Shot
{
    bool night = false, korean = false, sample = true;
    Scene scene = Scene::normal;
    bool grain = false, repitch = false, oneShot = false, sixteenColours = false;
    int pads = 32;
    bool help = false;
    std::optional<FlipperView::Tip> tip;  // shown with help on
    bool engineList = false;              // the engine dropdown open
    int engine = 0, filter = 0;           // the engine (1 grey, 2 black, 3 purple) and black's filter (0.3.0)
    int clarity = 1;                      // purple's clarity (clear, normal, muffled)
    int recordSpeed = 0;                  // the record speed (normal, 45, 78; 0.5.0)
    bool speedHelp = false;               // help on, the mouse over the picked machine's record speed (the list open)
    int melody = 0;                       // black's melody pitch (exact, machine, machine range; 0.5.0)
    bool melodyHelp = false;              // help on, the mouse over black's melody pitch (the list open)
    float drive = 0.0f;
    bool pondFlip = false;                // the pond 330 ms after a kick on slice 1 and 160 ms after a hat on slice 12
    std::optional<FlipperView::Menu> menu;  // a real menu window open (JUCE lays it out, the editor's look draws it)
    bool standalone = false;              // the standalone app (a tempo field in the header)
    int key = -2, cents = 0;              // the sample's key
    bool longValues = false;              // every knob at one of its longest values (the rows stay where they were)
    juce::String typing;                  // the knob of this name with its value editor open ("key", "fade in")
    juce::StringArray flips;              // flips saved in a folder of the tool's own; the last one is the current one
    bool allSkipped = false;              // every slice skipped (as an old project could have it): no slices
    bool settings = false;                // the settings window open (0.2.6)
    int monitor = -1;
    bool classicLazy = false, extended = false;
    float keysZoom = 1.0f;                // the melody keyboard zoomed in around the root
    int keysRoot = -1;                    // melody mode's root (-1: C3)
    float uiScale = 1.0f, scale = 1.0f;
    double landMs = -1.0;                 // the sample screen this long into switching on (0.4.0 skins)
    // 0.5.0: slice 5's start 12 ms later and its end 80 ms earlier (the trimmed tail hatched), slice 4 ending 40 ms
    // past its marker; a MIDI map (badges, the settings' list); a control being learned (its mark on); the learn
    // menu of a control open; the settings scrolled to the end (the MIDI list)
    bool trims = false, midi = false, settingsEnd = false, settingsMidi = false;  // settingsMidi: scrolled to the MIDI rows
    bool settingsKeys = false;  // (0.6.4) scrolled to the mouse and keys
    std::optional<flipperplug::midi::Target> learning, learnMenu;
    // 0.5.0, the die: the chaos (-1: as it is), a roll before the picture (its chop on the screen), the die being
    // dragged (its chaos tip), the die this far into its tumble with the pads' sweep (-1: at rest)
    double chaos = -1.0;
    bool rolled = false, diceDrag = false;
    int rollMs = -1;
    // 0.5.0, chop to MIDI: its key held down, its help tip (help on, the mouse over it)
    bool clipPressed = false, clipHelp = false;
    // 0.5.0, the key: the chord this far off A = 440 Hz, a key set by hand (-1: none), the range being analysed ("…"),
    // the chip's help tip, a help tip in place of the chip's (keyTip: any of the others)
    double loopCents = 0.0;
    int keyPick = -1;
    bool keyWaiting = false, keyHelp = false;
    // 0.5.0, the FX screen: shown, the slot picked, the fx pads in two rows, the rack as the mock has it (filter LP
    // 2.4k, punch 40 %, distort clip 35 %, tape 15 %, chorus 20 %, noise 30 %, space 18 %; crush and echo at 0),
    // these fx pads drawn pressed (bit n: pad n), the help tip of the control of this name (help on), rack knobs on CCs
    bool fx = false, fxTwoRows = false, fxRack = true, fxMidi = false;
    int fxSlot = 2, crushMode = 0, medium = 0, echoMode = -1;
    int fxNote = -1;               // the fx pads' first note (-1: C1)
    uint32_t fxPressed = 1u << 1;  // (0.6.2) 1/8, as the deck page shows it pressed
    juce::String fxTip;
    // 0.5.0 step 6, the record row: the needle dropped here (a fraction of the sample; -1: where it is), the record
    // played this many blocks (0: at rest; the DAW stopped, so it plays alone), the platter's line at this turn (-1: as
    // it turned), the hand on it, the fader and its curve (-1: as they are), the platter, its hold and the fader on
    // MIDI (badges), the scratch hint shown (the first look) or gone
    double recNeedle = 0.1;
    int recPlayBlocks = 0;
    double recTurns = -1.0;
    bool recHeld = false, recMidi = false, recHint = true, recReverse = false;
    bool recHold = false;  // (0.6.2) the hold (판 잡기) on while the record plays
    float recFader = -1.0f, recCurve = -1.0f;
    int recStart = -1, recStop = -1;
    bool settingsRecord = false;  // the settings scrolled to the record's rows
    // 0.5.0 step 7, scratch patterns: play as scratch; the record row's pattern and length (-1: as they are); pad 2's
    // own pattern (-1: none); pad 3 hit (velocity 1) and the picture this many frames into its pattern (-1: no hit;
    // the DAW stopped, so it starts at once, 120 BPM: a beat is 24000 frames)
    bool scratch = false;
    int pattern = -1, patternLength = -1, padPattern = -1;
    int64_t scratchFrames = -1;
    // 0.6.1, the header's volume meter: levels fed as audio would (left -4, right -9 dBFS, held peaks above, the
    // limiter taking 6 dB), clip: the LED lit too
    bool meterLevels = false, meterClip = false;
    // 0.6.3, the touch strips: held at this place (0..1 along the bar; -1: not), the picture this long after the press;
    // let go this long before the picture (-1: still held); the gesture's drawer open
    float stripRepeat = -1.0f, stripFilter = -1.0f;
    double stripAge = 0.3, stripReleased = -1.0;
    bool gestureDrawer = false;
    // (drum) the drum screen with this many cells loaded (cell 5 picked, cell 2 lit, a few cells on other engines,
    // outputs and choke groups)
    int drumCells = -1;
};

// the pond's clock while a picture is taken (milliseconds)
double pondNow = 0.0;
// "layout": print where every control of the next picture sits (to hold against spec/mock_layout.json)
bool dumpLayout = false;

juce::Image shoot (const Shot& s)
{
    const bool keys = s.scene == Scene::keys;
    juce::AudioProcessor::setTypeOfNextNewPlugin (s.standalone ? juce::AudioProcessor::wrapperType_Standalone
                                                              : juce::AudioProcessor::wrapperType_VST3);
    FlipperProcessor p;
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
    p.setPlayConfigDetails (0, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    p.setNight (s.night);
    p.setLanguage (s.korean ? "ko" : "en");
    p.setExtendedChop (s.extended);
    p.setPadsPerPage (s.pads);
    p.setPadColours (s.sixteenColours ? 1 : 0);
    p.setUiScale (s.uiScale);
    if (s.engine == 4)
        set (p, "engine_e16", 1.0f);
    else
        set (p, "sample_engine", (float) s.engine);  // also without a sample: the window wears its skin
    if (s.drumCells >= 0)
    {
        static const char* names[] { "kick 808.wav", "snare tight.wav", "hat closed.wav", "hat open.wav", "clap.wav", "rim.wav", "tom low.wav",
                                     "tom hi.wav", "crash.wav", "ride.wav", "shaker.wav", "cowbell.wav", "conga.wav", "perc 1.wav", "vox chop.wav", "fx riser.wav" };
        for (int c = 0; c < s.drumCells && c < 16; ++c)
        {
            flipper::Audio a (1, 12000, 48000.0);
            for (int i = 0; i < 12000; ++i)
                a.data[0][(size_t) i] = 0.5f * (float) std::exp (-i / 2000.0) * (float) std::sin (0.02 * (c + 2) * i);
            p.loadCellAudio (c, std::move (a), names[c]);
        }
        set (p, FlipperProcessor::cellParamId (1, "engine"), 2.0f);
        set (p, FlipperProcessor::cellParamId (2, "choke"), 1.0f);
        set (p, FlipperProcessor::cellParamId (3, "choke"), 1.0f);
        set (p, FlipperProcessor::cellParamId (4, "engine"), 3.0f);
        set (p, FlipperProcessor::cellParamId (4, "output"), 2.0f);
        set (p, FlipperProcessor::cellParamId (4, "pitch"), -3.0f);
        set (p, FlipperProcessor::cellParamId (6, "engine"), 1.0f);
        p.setDrumView (true);
    }
    if (s.sample)
    {
        p.loadAudio (makeLoop (48000.0, s.loopCents), "dusty keys loop 90 bpm.wav");
        set (p, "sample_bpm", 90.0f);
        set (p, "sample_loop", s.oneShot ? 0.0f : 1.0f);
        set (p, "sample_mode", s.grain ? 2.0f : s.repitch ? 1.0f : 0.0f);
        if (s.grain) { set (p, "grain_rate", 0.25f); set (p, "grain_depth", 0.10f); }
        set (p, "sample_speed", s.longValues ? 2.222f : 0.75f);
        set (p, "sample_key", s.longValues ? 24.0f : (float) s.key);
        set (p, "sample_cents", s.longValues ? 50.0f : (float) s.cents);
        set (p, "sample_sync", 0.0f);
        set (p, "sample_voices", 1.0f);  // poly
        set (p, "black_filter", (float) s.filter);
        set (p, "engine_drive", s.drive);
        set (p, "purple_clarity", (float) s.clarity);
        set (p, "record_speed", (float) s.recordSpeed);
        set (p, "black_melody", (float) s.melody);
        // 17 equal parts; the 10th is skipped, so the pads count 16 slices
        p.editChop ([] (flipperplug::Chop& c) {
            std::vector<int64_t> at;
            for (int i = 0; i < 17; ++i)
                at.push_back (c.rangeStart + (c.rangeEnd - c.rangeStart) * i / 17);
            c.replaceUnlocked (at);
        });
        p.skipSlices ({ 9 });
        if (s.scene == Scene::grid16)
            p.chopAtBeats (0.5);  // every 1/8 (the skipped part stays)
        tune (p, 1, -500);        // slice 2 -5 st
        tune (p, 4, 300);         // slice 5 +3 st
        tune (p, 6, 0, true);     // slice 7 reversed
        p.setSliceSettings ({ 4 }, [] (flipperplug::SliceSettings& x) { x.level = -3.0f; });
        if (s.longValues)
        {
            set (p, "volume", -22.2f);
            p.setSliceSettings ({ 4 }, [] (flipperplug::SliceSettings& x) {
                x.tune = -2350;  // "-24 st +50 ct"
                x.level = -22.2f;
                x.attack = 222.0f;
                x.release = 5000.0f;
            });
        }
        if (s.trims)
        {
            const bool snap = p.getSnap();
            p.setSnap (false);
            p.setSliceStartMs ({ { 4, 12.0 } });
            p.setSliceEndMs ({ { 4, -80.0 } });
            p.setSliceEndMs ({ { 3, 40.0 } });
            p.setSnap (snap);
        }
        if (s.chaos >= 0.0)
            p.setChaos (s.chaos);
        if (s.rolled)
        {
            p.rollDice (20251016u);  // a fixed seed: the same picture every time
            p.setSliceSettings ({ 4 }, [] (flipperplug::SliceSettings& x) { x.tune = 300, x.level = -3.0f; });
        }
        p.setSelectedSlice (4);
        if (s.allSkipped)
        {
            std::vector<int> every;
            for (int k = 0; k < p.sliceCount(); ++k)
                every.push_back (k);
            p.skipSlices (every);
        }
        if (s.scene == Scene::zoomed)
        {
            // a shorter range, and markers 20 and 40 ms after slice 6's: their flags take the second row, then none
            p.editChop ([] (flipperplug::Chop& c) {
                c.setRange (c.frames / 10, c.frames * 17 / 20);
                const auto m = c.markers[5].pos;
                c.add (m + 960);
                c.add (m + 1920);
            });
        }
        if (s.scene == Scene::many)
        {
            p.setSelectedSlice (2, true);
            p.setSelectedSlice (6, true);
        }
        if (keys)
        {
            set (p, "keys", 1.0f);
            if (s.keysRoot >= 0)
                p.setKeysRoot (s.keysRoot);
            set (p, "keys_pad", 5.0f);
            if (s.monitor >= 0) set (p, "melody_env_on", 1.0f);
            set (p, "keys_scale", 2.0f);  // minor
        }
        process (p, 8);
        p.engineForTests().waitUntilBaked (20.0);
        if (keys)
        {
            p.noteDown (60, 1.0f);
            p.noteDown (64, 1.0f);  // E3: the minor third on the white keys
        }
        else if (s.scene != Scene::lazy)
            p.padDown (1, 1.0f);  // slice 2 sounding
        process (p, 30);
        if (s.scene == Scene::lazy)
        {
            // a lazy chop half way: a few taps landed, the range still playing
            p.setLazyMode (s.classicLazy ? FlipperProcessor::LazyMode::classic : FlipperProcessor::LazyMode::oneKey);
            p.startLazyChop();
            for (int k = 0; k < 6; ++k)
            {
                process (p, 30);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
                p.padDown (s.classicLazy ? p.lazyNextSlice() : 0, 1.0f);
            }
            process (p, 20);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (120);
        }
    }
    // flips, in a folder of the tool's own (the user's flips stay as they are, and the menu lists these)
    const auto flipDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("flipper_snapshot_flips");
    flipDir.deleteRecursively();
    flipDir.createDirectory();
    p.setFlipFolder (flipDir);
    for (auto& name : s.flips)
        p.saveFlip (flipDir.getChildFile (name + ".flip"));
    if (s.midi)
    {
        // knobs, switches and keys on CCs and notes; help on D#3, a note pad 4 plays too (the settings mark it red)
        namespace fm = flipperplug::midi;
        using T = fm::Target;
        fm::Map m;
        auto bind = [&m] (T t, bool note, int number, fm::Encoding e = fm::Encoding::absolute) {
            fm::Binding b;
            b.target = t;
            b.source = note ? fm::Source::note : fm::Source::cc;
            b.number = (uint8_t) number;
            b.encoding = e;
            m.bind (b);
        };
        bind (T::volume, false, 7);
        bind (T::key, false, 20);
        bind (T::sliceStart, false, 21, fm::Encoding::twos);
        bind (T::sliceEnd, false, 22, fm::Encoding::twos);
        bind (T::slicePitch, false, 23);
        bind (T::sliceVolume, false, 24);
        bind (T::fadeIn, false, 25);
        bind (T::fadeOut, false, 26);
        bind (T::chaos, false, 27);
        bind (T::filter, false, 28);
        bind (T::dice, true, 50);
        bind (T::reverse, true, 36);
        bind (T::skip, true, 37);
        bind (T::pages, true, 38);
        bind (T::undo, true, 40);
        bind (T::help, true, 63);
        bind (T::mode, true, 48);
        p.setMidiMap (m);
    }
    if (s.fx)
    {
        p.setFxView (true);
        p.setFxSlot (s.fxSlot);
        if (s.fxSlot == 7 && s.echoMode >= 0)
        {
            set (p, "fx_echo_on", 1.0f);
            set (p, "fx_echo_mode", (float) std::min (2, s.echoMode));
            set (p, "fx_echo_chip", s.echoMode == 3 ? 1.0f : 0.0f);
        }
        if (s.fxSlot == 3)
        {
            set (p, "fx_crush_mode", (float) s.crushMode);
            set (p, "fx_crush_on", 1.0f);
            set (p, "fx_crush", 0.72f);
        }
        p.setFxTwoRows (s.fxTwoRows);
        if (s.fxNote >= 0)
            p.setFxNote (s.fxNote);
        if (s.fxRack)
        {
            set (p, "fx_filter", 0.341f);  // LP 2.4k
            set (p, "fx_punch", 0.4f);
            set (p, "fx_distort", 0.35f);
            set (p, "fx_distort_type", 3.0f);  // clip
            set (p, "fx_distort_tone", 0.1f);  // +1
            set (p, "fx_distort_focus", 0.2197f);  // 220 Hz
            set (p, "fx_distort_flux", 0.1f);
            set (p, "fx_tape", 0.15f);
            set (p, "fx_chorus", 0.2f);
            set (p, "fx_noise", s.medium ? 0.68f : 0.3f);
            set (p, "fx_noise_type", (float) s.medium);
            set (p, "fx_space", 0.18f);
        }
        if (s.fxMidi)
        {
            namespace fm = flipperplug::midi;
            fm::Map m;
            auto bind = [&m] (fm::Target t, bool note, int number) {
                fm::Binding b;
                b.target = t;
                b.source = note ? fm::Source::note : fm::Source::cc;
                b.number = (uint8_t) number;
                m.bind (b);
            };
            bind (fm::Target::filter, false, 21);
            bind (fm::Target::fxDistort, false, 22);
            bind (fm::Target::fxSpace, false, 23);
            bind (fm::Target::fxDistortOn, true, 48);
            bind (fm::Target::fxDistortTone, false, 24);
            bind (fm::Target::fxDistortType, false, 25);
            p.setMidiMap (m);
        }
        if (s.recMidi)
        {
            // the platter on an endless knob (CC 1, relative) and the pitch wheel, its hold on a pad (C1 on channel
            // 10), the fader on CC 2
            namespace fm = flipperplug::midi;
            fm::Map m = p.midiMap();
            fm::Binding jog;
            jog.target = fm::Target::platter;
            jog.number = 1;
            jog.encoding = fm::Encoding::twos;
            m.bind (jog);
            fm::Binding wheel;
            wheel.target = fm::Target::platter;
            wheel.source = fm::Source::bend;
            m.bind (wheel);
            fm::Binding hold;
            hold.target = fm::Target::platterHold;
            hold.source = fm::Source::note;
            hold.channel = 9;
            hold.number = 36;
            m.bind (hold);
            fm::Binding fader;
            fader.target = fm::Target::recFader;
            fader.number = 2;
            m.bind (fader);
            p.setMidiMap (m);
        }
        if (s.recFader >= 0.0f)
            set (p, "rec_fader", s.recFader);
        if (s.recCurve >= 0.0f)
            set (p, "rec_curve", s.recCurve);
        if (s.recStart >= 0)
            set (p, "rec_start", (float) s.recStart);
        if (s.recStop >= 0)
            set (p, "rec_stop", (float) s.recStop);
        p.setFaderReverse (s.recReverse);
        process (p, 4);
        if (s.recNeedle >= 0.0 && p.sample() != nullptr)
        {
            p.dropNeedle ((int64_t) (s.recNeedle * (double) p.sample()->audio.frames()));
            process (p, 2);
        }
        if (s.recPlayBlocks > 0)
        {
            set (p, "rec_play", 1.0f);  // pressed while the DAW is stopped: it plays alone
            process (p, s.recPlayBlocks);
        }
        if (s.recHeld)
        {
            p.handGrab();
            process (p, 4);
        }
        if (s.recHold)
        {
            p.setRecordHold (true);
            process (p, 40);
        }
    }
    if (s.sample)
    {
        if (s.pattern >= 0)
            set (p, "rec_pattern", (float) s.pattern);
        if (s.patternLength >= 0)
            set (p, "rec_length", (float) s.patternLength);
        if (s.padPattern >= 0)
            p.setPadPattern (1, s.padPattern);
        if (s.scratch)
            set (p, "scratch", 1.0f);
        if (s.scratchFrames >= 0)
        {
            p.padUp (1);  // (slice 2 was ringing)
            process (p, 20);
            p.padDown (2, 1.0f);
            processFrames (p, s.scratchFrames);
        }
    }
    if (s.learning)
        p.learn (*s.learning);
    // the key: found in the background (the range's last move waits 300 ms first)
    p.keyAnalyserForTests().waitUntilIdle (20000);
    if (s.keyPick >= 0)
        p.setKeyPick (s.keyPick);
    if (s.keyWaiting)
        p.askKeyForTests (600000);
    std::unique_ptr<FlipperEditor> ed (dynamic_cast<FlipperEditor*> (p.createEditor()));
    auto& v = ed->view;
    pondNow = 0.0;
    v.pond.setClockForTests ([] { return pondNow; });
    v.refresh();
    if (s.scene == Scene::zoomed && s.sample)
    {
        const double n = (double) p.sample()->audio.frames();
        v.waveform.showFrames (n * 0.22, n * 0.3);
    }
    if (s.pondFlip && s.sample)
    {
        // as the editor feeds it: where the slice sits, the pond colour, its brightness
        const auto mode = p.getPadColours() == 1 ? theme::PadColours::sixteen : theme::PadColours::sound;
        auto hit = [&] (int slice) {
            const float b = p.sliceBrightness (slice);
            v.pond.hit (slice, p.slicePlace (slice), theme::sliceColour (slice, b, mode), theme::pondColour (slice, b, mode), b, 0.9f,
                        p.sliceSettings (slice).reverse);
        };
        hit (0);
        pondNow = 170.0;
        hit (11);
        pondNow = 330.0;
    }
    if (keys && s.keysZoom > 1.0f)
    {
        v.pads.setView (s.keysZoom, 0.0f);
        v.pads.showKey (p.getKeysRoot());
    }
    if (s.landMs >= 0.0)
        v.waveform.landForTests (s.landMs);
    if (s.diceDrag)
    {
        auto& die = v.diceForTests();
        die.setDragForTests (true);
        if (die.onDrag)
            die.onDrag (p.getChaos());  // the tip as a drag shows it
        v.refresh();
    }
    if (s.rollMs >= 0)
    {
        v.diceForTests().rollForTests (s.rollMs);
        v.pads.sweepForTests (s.rollMs);
    }
    if (s.clipPressed)
        v.chopMidiForTests().setPressed (true);
    if (s.clipHelp)
    {
        v.setHelp (true);
        auto& key = v.chopMidiForTests();
        const auto at = key.getLocalBounds().getCentre().toFloat();
        const auto now = juce::Time::getCurrentTime();
        const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &key, &key, now, at,
                                  now, 0, false);
        v.tipLayerForTests().mouseEnter (e);  // as the mouse coming over it
    }
    if (s.keyHelp)
    {
        v.setHelp (true);
        auto& chip = v.keyChipForTests();
        const auto at = chip.getLocalBounds().getCentre().toFloat();
        const auto now = juce::Time::getCurrentTime();
        const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &chip, &chip, now, at,
                                  now, 0, false);
        v.tipLayerForTests().mouseEnter (e);  // as the mouse coming over it
    }
    if (s.fx && s.fxPressed != 0)
        v.fxPadsForTests().pressForTests (s.fxPressed);
    if (s.drumCells >= 0)
    {
        v.refresh();
        v.drumScreenForTests().pick (4);
        if (s.drumCells > 2)
            v.drumScreenForTests().flashForTests (1, 0.8f);
    }
    if (s.fx)
    {
        if (s.recTurns >= 0.0)
            v.platterForTests().showTurnsForTests (s.recTurns);
        v.waveform.setHintForTests (s.recHint);
        v.refresh();
        if (s.gestureDrawer)
            v.setGestureDrawer (true);
        for (auto [strip, at] : { std::pair { &v.repeatStripForTests(), s.stripRepeat }, std::pair { &v.filterStripForTests(), s.stripFilter } })
            if (at >= 0.0f)
            {
                strip->pressForTests (at);
                strip->advanceForTests (s.stripAge);
                if (s.stripReleased >= 0.0)
                {
                    strip->releaseForTests();
                    strip->advanceForTests (s.stripReleased);
                }
            }
    }
    if (s.fxTip.isNotEmpty())
    {
        v.setHelp (true);
        juce::Component* target = nullptr;
        std::function<void (juce::Component&)> find = [&] (juce::Component& c) {
            for (auto* k : c.getChildren())
            {
                if (target == nullptr && k->getName() == s.fxTip && k->isVisible())
                    target = k;
                find (*k);
            }
        };
        find (v);
        if (target != nullptr)
        {
            const auto at = target->getLocalBounds().getCentre().toFloat();
            const auto now = juce::Time::getCurrentTime();
            const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, target, target, now,
                                      at, now, 0, false);
            v.tipLayerForTests().mouseEnter (e);  // as the mouse coming over it
        }
    }
    if (s.learning)
    {
        auto& badges = v.badgesForTests();
        badges.set (badges.getBadges(), badges.getLearning(), true);  // the mark on (it blinks)
    }
    if (s.settings)
    {
        v.openMenu (FlipperView::Menu::settings);
        if (auto* sp = v.settingsForTests(); sp != nullptr && s.settingsEnd)
            sp->scrollToBottom();
        if (auto* sp = v.settingsForTests(); sp != nullptr && s.settingsMidi)
            if (auto* c = sp->controlFor (i18n::tr ("fx keys")))
                sp->viewport().setViewPosition (0, std::max (0, c->getY() - 50));
        if (auto* sp = v.settingsForTests(); sp != nullptr && s.settingsKeys)
            if (auto* c = sp->controlFor (i18n::tr ("update notice")))
                sp->viewport().setViewPosition (0, std::max (0, c->getY() - 330));
        if (auto* sp = v.settingsForTests(); sp != nullptr && s.settingsRecord)
            if (auto* c = sp->controlFor (i18n::tr ("fader cut-in")))
                sp->viewport().setViewPosition (0, std::max (0, c->getY() - 120));
    }
    if (s.help)
        v.setHelp (true);
    if (s.tip)
        v.showTip (*s.tip);
    if (s.engineList)
        v.openEngineList();
    if (s.speedHelp && s.engine > 0)
    {
        v.setHelp (true);
        MachineOptions& o = s.engine == 1 ? (MachineOptions&) v.greyOptionsForTests()
                                          : (s.engine == 2 ? (MachineOptions&) v.blackOptionsForTests() : (MachineOptions&) v.purpleOptionsForTests());
        const auto at = o.speed.getLocalBounds().getCentre().toFloat();
        const auto now = juce::Time::getCurrentTime();
        const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &o.speed, &o.speed, now, at,
                                  now, 0, false);
        v.tipLayerForTests().mouseEnter (e);  // as the mouse coming over it
    }
    if (s.melodyHelp && s.engine == 2)
    {
        v.setHelp (true);
        auto& o = v.blackOptionsForTests();
        const auto at = o.melody.getLocalBounds().getCentre().toFloat();
        const auto now = juce::Time::getCurrentTime();
        const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &o.melody, &o.melody, now,
                                  at, now, 0, false);
        v.tipLayerForTests().mouseEnter (e);
    }
    if (s.typing.isNotEmpty())
        for (auto* c : v.getChildren())
            if (auto* k = dynamic_cast<widgets::Knob*> (c); k != nullptr && c->getName() == s.typing)
            {
                // a click on the value: its editor opens over the value line
                const auto at = k->getValueTextBounds().getCentre().toFloat();
                const auto now = juce::Time::getCurrentTime();
                const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, k, k, now, at,
                                          now, 1, false);
                k->mouseDown (e);
                k->mouseUp (e);
            }
    if (s.menu || s.learnMenu)
    {
        // opened inside the editor (no window on a desktop), which has no look of its own: the menu must bring it.
        // JUCE still reads the display it would be on (shots() leaves these out without one)
        v.menuParentForTests = ed.get();
        // drawn at once, as JUCE adds the window: a menu left to the message loop can close itself under Xvfb (no
        // window has the keyboard there), which drew the screen without it now and then. The loop runs before it
        // instead (the pads' flashes settle as in the other shots of this scene)
        if (s.learnMenu)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
            v.showLearnMenu (*s.learnMenu);
        }
        else
            v.openMenu (*s.menu);
        // without a compositor (Xvfb) JUCE makes a menu window opaque, white around the card; drawn as a desktop
        // with one (macOS, Windows) draws it, the editor shows around the card
        for (auto* c : ed->getChildren())
            if (c != &v)
                c->setOpaque (false);
    }
    if (s.meterLevels)
        for (auto* c : v.getChildren())
            if (auto* m = dynamic_cast<widgets::VolumeMeter*> (c))
            {
                const auto g = [] (float db) { return juce::Decibels::decibelsToGain (db); };
                m->feed (g (-1.0f), g (-2.5f), 1.0f, true, 1000.0);
                m->feed (g (-4.0f), g (-9.0f), g (-6.0f), true, 1300.0);  // the bars fall back, the ticks hold
                if (s.meterClip)
                    m->feed (g (-0.3f), g (-4.0f), g (-6.0f), true, 1310.0);
            }
    if (dumpLayout)
        for (auto* c : v.getChildren())
            if (c->isVisible())
                std::printf ("%-22s %4d %4d %4d %4d\n", c->getName().toRawUTF8(), c->getX(), c->getY(), c->getWidth(), c->getHeight());
    if (s.monitor >= 0 && s.sample && ! s.settings && s.scene != Scene::lazy)
    {
        v.pond.setStyle (s.monitor);
        p.setNonRealtime (false);
        p.requestDisplayFrame();
        juce::AudioBuffer<float> out (2, 512);
        juce::MidiBuffer events;
        events.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
        for (int block = 0; block < 4; ++block)
        {
            out.clear();
            p.processBlock (out, events);
            events.clear();
        }
        const auto& frame = p.requestDisplayFrame();
        v.pond.setSamples (frame.left.data(), frame.right.data(), frame.size, frame.rate);
    }
    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, s.scale);
    if (s.menu || s.learnMenu)
    {
        juce::PopupMenu::dismissAllActiveMenus();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);  // the menu window goes before the editor
    }
    ed.reset();
    p.learn (flipperplug::midi::Target::none);
    flipDir.deleteRecursively();
    theme::apply (theme::butter);
    i18n::setKorean (false);
    return img;
}

// the pictures of 0.2.1's tool, now the mock's state
juce::Image render (bool night, bool korean, bool withSample, float scale, Scene scene = Scene::normal)
{
    Shot s;
    s.night = night;
    s.korean = korean;
    s.sample = withSample;
    s.scale = scale;
    s.scene = scene;
    if (scene == Scene::grid16)
        s.pads = 16;
    return shoot (s);
}

// --- the controls gallery ---------------------------------------------------------------------------------------

juce::String u8 (const char* s) { return juce::String::fromUTF8 (s); }

// the words the gallery shows (the mock's W, DESC and TIPS tables)
struct Words
{
    juce::String reChop, dawTempo, help, oneShot, loop, keepTempo, repitch, mono, poly, hold, trigger, autoChop, grid,
        lazy, follow, magnet, reverse, skip, key, speed, slices, volume, pitch, fadeIn, fadeOut, sampleIs, originalTempo,
        mode, engine, matchTempo, chopBy, thisPart, pages, voices, padPlays, playAs, pads, melody, edit, slice5, allSlices, noSlices,
        soon, random, dragMidi, fx, detected, sound, standard, drumBreaks, clean, descStandard, descDrums, descClean,
        descGrey, descBlack, descPurple, tipMode, tipSkip, tipEngine, menuSave, menuSaveAs, menuLanguage, menuSize, menuNight,
        menuDelete, title;
};

Words words (bool ko)
{
    Words w;
    auto t = [ko] (const char* en, const char* kr) { return u8 (ko ? kr : en); };
    w.reChop = t ("re-chop", "다시 자르기");
    w.dawTempo = t ("DAW tempo", "DAW 템포");
    w.help = t ("help", "도움말");
    w.oneShot = t ("one-shot", "원샷");
    w.loop = t ("loop", "루프");
    w.keepTempo = t ("keep tempo", "템포 유지");
    w.repitch = t ("repitch", "리피치");
    w.mono = t ("mono", "모노");
    w.poly = t ("poly", "폴리");
    w.hold = t ("hold", "홀드");
    w.trigger = t ("trigger", "트리거");
    w.autoChop = t ("auto", "자동");
    w.grid = t ("grid", "박자");
    w.lazy = t ("lazy", "레이지");
    w.follow = t ("follow DAW tempo", "DAW 템포 따라가기");
    w.magnet = t ("magnet", "자석");
    w.reverse = t ("reverse", "거꾸로");
    w.skip = t ("skip", "건너뛰기");
    w.key = t ("key", "키");
    w.speed = t ("speed", "속도");
    w.slices = t ("slices", "조각 수");
    w.volume = t ("volume", "볼륨");
    w.pitch = t ("pitch", "음높이");
    w.fadeIn = t ("fade in", "페이드 인");
    w.fadeOut = t ("fade out", "페이드 아웃");
    w.sampleIs = t ("sample is", "샘플 종류");
    w.originalTempo = t ("original tempo", "원래 템포");
    w.mode = t ("mode", "모드");
    w.engine = t ("engine", "엔진");
    w.matchTempo = t ("match a tempo", "템포에 맞추기");
    w.chopBy = t ("chop by", "자르는 방법");
    w.thisPart = t ("this slice", "이 조각");
    w.pages = t ("pages", "페이지");
    w.voices = t ("voices", "소리 겹침");
    w.padPlays = t ("playback", "재생");
    w.playAs = t ("play as", "연주 방법");
    w.pads = t ("pads", "패드");
    w.melody = t ("melody", "멜로디");
    w.edit = t ("apply to", "적용");
    w.slice5 = t ("slice 5", "조각 5");
    w.allSlices = t ("all slices", "모든 조각");
    w.noSlices = t ("no slices", "조각 없음");
    w.soon = t ("soon", "곧");
    w.random = t ("random", "랜덤");
    w.dragMidi = t ("chop to MIDI", "찹을 MIDI로");
    w.fx = t ("FX", "이펙트");
    w.detected = t ("detected", "감지된 키");
    w.sound = t ("sound", "소리");
    w.standard = t ("standard", "기본");
    w.drumBreaks = t ("drum breaks", "드럼 브레이크");
    w.clean = t ("clean", "깨끗하게");
    w.descStandard = t ("for most sounds", "대부분의 소리에");
    w.descDrums = t ("keeps every hit sharp", "드럼 타격을 또렷하게");
    w.descClean = t ("the sample as it is", "샘플 그대로");
    w.descGrey = t ("tight and warm \xc2\xb7 late-80s \xc2\xb7 12-bit \xc2\xb7 40 kHz", "단단하고 따뜻하게 \xc2\xb7 80년대 후반 \xc2\xb7 12비트 \xc2\xb7 40 kHz");
    w.descBlack = t ("gritty and dark \xc2\xb7 late-80s \xc2\xb7 12-bit \xc2\xb7 26 kHz", "거칠고 어둡게 \xc2\xb7 80년대 후반 \xc2\xb7 12비트 \xc2\xb7 26 kHz");
    w.descPurple = t ("soft and muffled \xc2\xb7 early-90s console \xc2\xb7 4-bit", "부드럽고 먹먹하게 \xc2\xb7 90년대 초 게임기 \xc2\xb7 4비트");
    w.tipMode = t ("<b>repitch</b> speed moves the pitch too, like an old sampler<br><b>keep tempo</b> key and speed move apart. <b>drums</b> keeps every hit sharp",
                   "<b>리피치</b> 속도를 바꾸면 음정도 같이, 옛 샘플러처럼<br><b>템포 유지</b> 키와 속도가 따로 움직여요. <b>드럼</b>은 타격음을 또렷하게 지켜요");
    w.tipSkip = t ("<b>skip</b> this slice never plays and leaves the pads; the pads after it move up. Right-click on the waveform does the same.",
                   "<b>건너뛰기</b> 이 조각은 소리가 안 나고 패드에서 빠져요. 뒤 패드가 앞으로 당겨져요. 파형에서 오른쪽 클릭도 같아요.");
    w.tipEngine = t ("the machine the sound plays through, in either mode. <b>grey</b> and <b>black</b> bring the grit of two late-80s 12-bit samplers, <b>purple</b> the soft blur of an early-90s game console.",
                     "소리가 지나가는 기계예요. 두 모드 모두에서 골라요. <b>grey</b>와 <b>black</b>은 80년대 후반 12비트 샘플러 두 대의, <b>purple</b>은 90년대 초 게임기의 질감을 내요.");
    w.menuSave = t ("save", "저장");
    w.menuSaveAs = t ("save as...", "다른 이름으로 저장...");
    w.menuLanguage = t ("language", "언어");
    w.menuSize = t ("window size", "창 크기");
    w.menuNight = t ("night", "밤");
    w.menuDelete = t ("delete", "지우기");
    w.title = t ("flipper 0.2.2 controls", "flipper 0.2.2 컨트롤");
    return w;
}

class Gallery final : public juce::Component
{
public:
    static constexpr int width = 960, height = 1370;

    explicit Gallery (bool ko) : w (words (ko))
    {
        using namespace widgets;
        setSize (width, height);

        // keys: text, pressed, small, on, disabled; icon keys
        keyText.setText (w.reChop);
        keyPressed.setText (w.dawTempo);
        keyPressed.setPressed (true);
        keySmall.setText (w.reChop);
        keySmall.setSmall (true);
        keyOn.setText (w.help);
        keyOn.setOn (true);
        keyOff.setText (w.dawTempo);
        keyOff.setEnabled (false);
        const theme::Icon icons[] = { theme::Icon::undo, theme::Icon::redo, theme::Icon::folder, theme::Icon::bang, theme::Icon::ask,
                                      theme::Icon::gear, theme::Icon::moon, theme::Icon::sun };
        for (int i = 0; i < 8; ++i)
        {
            iconKeys[i].setIcon (icons[i], icons[i] == theme::Icon::bang);
            iconKeys[i].setSmall (i < 2);
        }
        iconKeys[4].setOn (true);
        widgets::RowLayout keysRow ({ 18, 40, 924, 40 });
        for (auto* k : { &keyText, &keyPressed, &keySmall, &keyOn, &keyOff })
            keysRow.add (*k, k->getIdealWidth(), k->getIdealHeight());
        keysRow.space (10);
        for (auto& k : iconKeys)
            keysRow.add (k, k.getIdealWidth(), k.getIdealHeight());
        keysRow.apply();
        for (auto* k : { &keyText, &keyPressed, &keySmall, &keyOn, &keyOff })
            addAndMakeVisible (*k);
        for (auto& k : iconKeys)
            addAndMakeVisible (k);

        // choices with captions above, bottom-aligned
        segLoop.setLabels ({ w.oneShot, w.loop });
        segLoop.bind ([] { return 1; }, [] (int) {});
        segMode.setLabels ({ w.keepTempo, w.repitch });
        segMode.bind ([] { return 0; }, [] (int) {});
        segPages.setLabels ({ "1", "2", "3", "4" });
        segPages.bind ([] { return 0; }, [] (int) {});
        segPages.setItemEnabled (2, false);
        segPages.setItemEnabled (3, false);
        segVoices.setLabels ({ w.mono, w.poly });
        segVoices.bind ([] { return 1; }, [] (int) {});
        segVoices.setEnabled (false);
        segPlay.setLabels ({ w.hold, w.trigger });
        segPlay.bind ([] { return 0; }, [] (int) {});
        segNone.setLabels ({ w.noSlices, w.allSlices });
        segNone.bind ([] { return -1; }, [] (int) {});
        capLoop.setText (w.sampleIs);
        capMode.setText (w.mode);
        capPages.setText (w.pages);
        capVoices.setText (w.voices);
        capPlay.setText (w.padPlays);
        capNone.setText (w.edit);
        widgets::RowLayout segRow ({ 18, 100, 924, 50 });
        segRow.add (capLoop, segLoop, segLoop.getIdealWidth(), segLoop.getIdealHeight())
            .add (capMode, segMode, segMode.getIdealWidth(), segMode.getIdealHeight())
            .add (capPages, segPages, segPages.getIdealWidth(), segPages.getIdealHeight())
            .spacer()
            .add (capVoices, segVoices, segVoices.getIdealWidth(), segVoices.getIdealHeight())
            .add (capPlay, segPlay, segPlay.getIdealWidth(), segPlay.getIdealHeight())
            .apply();
        for (auto* c : std::initializer_list<juce::Component*> { &segLoop, &segMode, &segPages, &segVoices, &segPlay, &segNone, &capLoop,
                                                                  &capMode, &capPages, &capVoices, &capPlay, &capNone })
            addAndMakeVisible (c);

        // the waveform box with its chop bar (compact controls, centred)
        stepChop.setText ("2");
        capChop.setText (w.chopBy);
        capChop.setInline (true);
        segChop.setLabels ({ w.autoChop, w.grid, w.lazy });
        segChop.setCompact (true);
        segChop.bind ([] { return 0; }, [] (int) {});
        knobSlices.setCaption (w.slices);
        knobSlices.setSmall (true);
        knobSlices.bind (widgets::Knob::Custom { { 0.0f, 1.0f }, 0.5f, [] { return 0.5f; }, [] (float) {}, {}, {} });
        knobSlices.format = [] (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + " %"; };
        keyReChop.setText (w.reChop);
        keyReChop.setSmall (true);
        keyReChop.setCompact (true);
        togMagnet.setText (w.magnet);
        togMagnet.setCompact (true);
        togMagnet.bind ([] { return true; }, [] (bool) {});
        soonRandom.setText (w.random);
        soonRandom.setSoonText (w.soon);
        soonRandom.setSmall (true);
        soonRandom.setCompact (true);
        widgets::RowLayout chop ({ boxArea.getX() + 12, boxArea.getY() + 2, boxArea.getWidth() - 24, 40 }, 10, true);
        chop.add (stepChop, widgets::size::stepCompact, widgets::size::stepCompact)
            .add (capChop, segChop, segChop.getIdealWidth(), segChop.getIdealHeight())
            .add (knobSlices, knobSlices.getIdealWidth(), knobSlices.getIdealHeight())
            .add (keyReChop, keyReChop.getIdealWidth(), keyReChop.getIdealHeight())
            .add (togMagnet, togMagnet.getIdealWidth(), togMagnet.getIdealHeight())
            .add (soonRandom, soonRandom.getIdealWidth(), soonRandom.getIdealHeight())
            .apply();
        for (auto* c : std::initializer_list<juce::Component*> { &stepChop, &capChop, &segChop, &knobSlices, &keyReChop, &togMagnet, &soonRandom })
            addAndMakeVisible (c);

        // switches and knobs
        togFollow.setText (w.follow);
        togFollow.bind ([] { return false; }, [] (bool) {});
        togReverse.setText (w.reverse);
        togReverse.bind ([] { return true; }, [] (bool) {});
        togSkip.setText (w.skip);
        togSkip.bind ([] { return false; }, [] (bool) {});
        togSkip.setEnabled (false);
        auto pitchKnob = [] (widgets::Knob& k, const juce::String& caption, int cents) {
            k.setCaption (caption);
            k.setBipolar (true);
            k.bindPitch (widgets::Knob::Pitch { [cents] { return cents; }, [] (int) {}, {}, {}, -2400, 2400, 0 });
        };
        auto plainKnob = [] (widgets::Knob& k, const juce::String& caption, float norm, const juce::String& text) {
            k.setCaption (caption);
            k.bind (widgets::Knob::Custom { { 0.0f, 1.0f }, 0.0f, [norm] { return norm; }, [] (float) {}, {}, {} });
            k.format = [text] (float) { return text; };
        };
        pitchKnob (knobKey, w.key, -200);
        plainKnob (knobSpeed, w.speed, 0.4f, u8 ("\xc3\x97" "0.750"));
        knobSpeed.underLine = [] { return u8 ("\xe2\x86\x92 67.5 BPM"); };
        pitchKnob (knobKeyUnder, w.key, -200);
        knobKeyUnder.underLine = [] { return u8 ("\xe2\x86\x92 80.2 BPM"); };
        pitchKnob (knobPitch, w.pitch, 300);
        pitchKnob (knobCents, w.pitch, -480);
        plainKnob (knobLevel, w.volume, 0.7f, "-3.0 dB");
        plainKnob (knobAttack, w.fadeIn, 0.05f, "2 ms");
        plainKnob (knobRelease, w.fadeOut, 0.55f, "300 ms");
        plainKnob (knobMin, w.volume, 0.0f, "-60 dB");
        plainKnob (knobMax, w.volume, 1.0f, "+12 dB");
        plainKnob (knobOff, w.fadeOut, 0.2f, "30 ms");
        knobOff.setEnabled (false);
        plainKnob (knobSmallVol, w.volume, 0.83f, "0.0 dB");
        knobSmallVol.setSmall (true);
        widgets::RowLayout togRow ({ 18, 300, 924, 41 }, 12);
        for (auto* t : { &togFollow, &togReverse, &togSkip })
            togRow.add (*t, t->getIdealWidth(), t->getIdealHeight());
        for (auto* k : { &knobKey, &knobSpeed, &knobKeyUnder, &knobSmallVol })
            togRow.add (*k, k->getIdealWidth(), k->getIdealHeight());
        togRow.apply();
        widgets::RowLayout knobRow ({ 18, 354, 924, 41 }, 12);
        for (auto* k : { &knobPitch, &knobCents, &knobLevel, &knobAttack, &knobRelease, &knobMin, &knobMax, &knobOff })
            knobRow.add (*k, k->getIdealWidth(), k->getIdealHeight());
        knobRow.apply();
        for (auto* c : std::initializer_list<juce::Component*> { &togFollow, &togReverse, &togSkip, &knobKey, &knobSpeed, &knobKeyUnder,
                                                                  &knobPitch, &knobCents, &knobLevel, &knobAttack, &knobRelease, &knobMin,
                                                                  &knobMax, &knobOff, &knobSmallVol })
            addAndMakeVisible (c);

        // fields, small pieces
        fieldTempo.setText ("90 BPM");
        fieldTarget.setPlaceholder ("BPM");
        fieldPreset.setText ("default");
        fieldPreset.setArrows (true);
        fieldPreset.setEditable (false);
        fieldCaret.setText ("90 BPM");
        fieldCaret.setCaret (true);
        fieldDim.setText (u8 ("\xe2\x80\x94"));
        fieldDim.setDimmed (true);
        capTempo.setText (w.originalTempo);
        capTarget.setText (w.matchTempo);
        stepOne.setText ("1");
        stepNote.setText (u8 ("\xe2\x99\xaa"));
        stepThree.setText ("3");
        tabSound.setText (w.sound);
        tabSound.setOn (true);
        soonFx.setText (w.fx);
        soonFx.setSoonText (w.soon);
        soonChip.setText (w.detected);
        soonChip.setValue ("C minor");
        soonChip.setSoonText (w.soon);
        clipMidi.setText (w.dragMidi);
        widgets::RowLayout fieldRow ({ 18, 412, 924, 50 });
        fieldRow.add (capTempo, fieldTempo, fieldTempo.getIdealWidth(), 34)
            .add (capTarget, fieldTarget, std::max (78, fieldTarget.getIdealWidth()), 34)
            .add (fieldPreset, 140, 34)
            .add (fieldCaret, fieldCaret.getIdealWidth(), 34)
            .add (fieldDim, fieldDim.getIdealWidth() + 12, 34)
            .add (stepOne, 26, 26, 4)
            .add (stepNote, 26, 26, 4)
            .add (stepThree, 26, 26, 4)
            .add (tabSound, tabSound.getIdealWidth(), 30, 2)
            .add (soonFx, soonFx.getIdealWidth(), soonFx.getIdealHeight(), 2)
            .add (soonChip, soonChip.getIdealWidth(), soonChip.getIdealHeight())
            .add (clipMidi, clipMidi.getIdealWidth(), clipMidi.getIdealHeight())
            .apply();
        for (auto* c : std::initializer_list<juce::Component*> { &fieldTempo, &fieldTarget, &fieldPreset, &fieldCaret, &fieldDim, &capTempo,
                                                                  &capTarget, &stepOne, &stepNote, &stepThree, &tabSound, &soonFx, &soonChip,
                                                                  &clipMidi })
            addAndMakeVisible (c);

        // dropdowns, both lists open
        ddKeep.setItems ({ { w.standard, w.descStandard }, { w.drumBreaks, w.descDrums } });
        ddKeep.setSelected (0);
        ddKeep.setSoonText (w.soon);
        ddRepitch.setItems ({ { w.clean, w.descClean },
                              { "grey", w.descGrey, false, true, true },
                              { "black", w.descBlack },
                              { "purple", w.descPurple, false, true } });
        ddRepitch.setSelected (0);
        ddRepitch.setSoonText (w.soon);
        capEngine.setText (w.engine);
        capEngine2.setText (w.engine);
        widgets::RowLayout ddRow ({ 18, 480, 924, 48 });
        ddRow.add (capEngine, ddKeep, ddKeep.getIdealWidth(), 34)
            .space (190)
            .add (capEngine2, ddRepitch, ddRepitch.getIdealWidth(), 34)
            .add (capNone, segNone, segNone.getIdealWidth(), segNone.getIdealHeight())
            .apply();
        for (auto* c : std::initializer_list<juce::Component*> { &ddKeep, &ddRepitch, &capEngine, &capEngine2 })
            addAndMakeVisible (c);

        // help tips: two caption groups at the right, help on, one tip open
        segTipMode.setLabels ({ w.keepTempo, w.repitch });
        segTipMode.bind ([] { return 0; }, [] (int) {});
        capTipMode.setText (w.mode);
        capTipMode.setTip (w.tipMode);
        togTipSkip.setText (w.skip);
        togTipSkip.bind ([] { return false; }, [] (bool) {});
        capTipSkip.setText (w.thisPart);
        capTipSkip.setTip (w.tipSkip);
        capTipSkip.setTipAlignRight (true);
        widgets::RowLayout tipRow ({ 640, 690, 302, 50 });
        tipRow.add (capTipMode, segTipMode, segTipMode.getIdealWidth(), segTipMode.getIdealHeight())
            .spacer()
            .add (capTipSkip, togTipSkip, togTipSkip.getIdealWidth(), togTipSkip.getIdealHeight())
            .apply();
        for (auto* c : std::initializer_list<juce::Component*> { &segTipMode, &capTipMode, &togTipSkip, &capTipSkip })
            addAndMakeVisible (c);
        tips.setBounds (getLocalBounds());
        addAndMakeVisible (tips);
        tips.watch (capTipMode);
        tips.watch (capTipSkip);
        tips.setHelp (true);
    }

    // after it has a top-level parent of its own (the lists open in it)
    void open()
    {
        ddKeep.showList();
        ddRepitch.showList();
        tips.showFor (capTipMode);
    }

    void close()
    {
        ddKeep.hideList();
        ddRepitch.hideList();
    }

    void paint (juce::Graphics& g) override
    {
        theme::paintBackground (g, getLocalBounds());
        g.setColour (theme::soft);
        g.setFont (theme::font (theme::text::small, theme::Weight::medium));
        g.drawText (w.title + (theme::night ? "  \xc2\xb7  night" : "  \xc2\xb7  day"), 18, 8, 600, 18, juce::Justification::centredLeft, false);
        auto label = [&g] (const juce::String& s, int x, int y) {
            g.setColour (theme::soft);
            g.setFont (theme::font (theme::text::caption, theme::Weight::medium));
            g.drawText (s, x, y, 400, 12, juce::Justification::centredLeft, false);
        };

        // the waveform box: a sticker card with the chop bar (well 45 % over card) and a body with skipped parts
        const auto box = boxArea.toFloat();
        theme::sticker (g, box, theme::card, 14.0f, 2.0f, 3.0f);
        {
            juce::Graphics::ScopedSaveState s (g);
            juce::Path clip;
            clip.addRoundedRectangle (box.reduced (2.0f), 12.0f);
            g.reduceClipRegion (clip);
            g.setColour (theme::mix (theme::well, theme::card, 0.45f));
            g.fillRect (box.reduced (2.0f).withHeight (40.0f));
            g.setColour (theme::ink.withAlpha (0.14f));
            g.fillRect (box.getX() + 2.0f, box.getY() + 42.0f, box.getWidth() - 4.0f, 2.0f);
            // a skipped part (hatched, its "skip" label) and the slice band under it
            const juce::Rectangle<float> zone (box.getX() + 420.0f, box.getY() + 46.0f, 70.0f, 46.0f);
            theme::hatch (g, zone, theme::ink.withAlpha (0.17f), 3.0f, 5.0f);
            float x = box.getX() + 6.0f;
            for (int k = 0; k < 16; ++k)
            {
                const juce::Rectangle<float> slot (x, box.getY() + 96.0f, 52.0f, 18.0f);
                if (k == 7)
                    theme::hatch (g, slot, theme::ink.withAlpha (0.2f), 3.0f, 4.0f, 6.0f);
                else
                {
                    g.setColour (theme::sliceColour (k, (float) k / 15.0f, theme::PadColours::sound));
                    g.fillRoundedRectangle (slot, 6.0f);
                    g.setColour (theme::ink);
                    g.setFont (theme::font (10.5f, theme::Weight::semibold));
                    g.drawText (juce::String (k < 7 ? k + 1 : k), slot, juce::Justification::centred, false);
                }
                x += 54.0f + 2.0f;
            }
        }

        // pads: the sound colours by brightness 0 .. 1, the states, and the 16-colour set (17-32 deeper)
        label (u8 ("pads by brightness 0 \xe2\x80\xa6 1 \xc2\xb7 sounding \xc2\xb7 selected \xc2\xb7 empty"), 18, 758);
        const char* notes[] = { "C3", "C#3", "D3", "D#3", "E3", "F3", "F#3", "G3", "G#3", "A3", "A#3", "B3", "C4", "C#4", "D4", "D#4" };
        for (int i = 0; i < 14; ++i)
        {
            const float b = juce::jmin (1.0f, (float) i / 10.0f);
            theme::PadLook look;
            look.sounding = i == 11;
            look.selected = i == 12;
            look.empty = i == 13;
            const auto colour = theme::sliceColour (i, b, theme::PadColours::sound);
            const auto face = theme::padSticker (g, { 18.0f + (float) i * 58.0f, 775.0f, 52.0f, 38.0f }, colour, look);
            padText (g, face, i + 1, notes[i % 16], look.empty, i == 2);
        }
        // 16 per page: wide pads with the settings summary
        const juce::String summaries[] = { "", "-5 st", "", "", "+3 st -3 dB", "", "rev", "" };
        for (int i = 0; i < 8; ++i)
        {
            theme::PadLook look;
            look.sounding = i == 1;
            look.selected = i == 4;
            const auto colour = theme::sliceColour (i, (float) i / 7.0f, theme::PadColours::sound);
            const auto face = theme::padSticker (g, { 18.0f + (float) i * 117.0f, 827.0f, 109.0f, 38.0f }, colour, look);
            widePadText (g, face, i + 1, notes[i], summaries[i]);
        }
        label (u8 ("16 colours (pads 17\xe2\x80\x93" "32 deeper) \xc2\xb7 pond colours"), 18, 876);
        for (int i = 0; i < 32; ++i)
        {
            const int row = i / 16, col = i % 16;
            const auto colour = theme::sliceColour (i, 0.0f, theme::PadColours::sixteen);
            const auto face = theme::padSticker (g, { 18.0f + (float) col * 58.0f, 941.0f - (float) row * 48.0f, 52.0f, 38.0f }, colour, {});
            padText (g, face, i + 1, notes[i % 16], false, false);
        }
        for (int i = 0; i < 16; ++i)
        {
            g.setColour (theme::pondColour (i, (float) i / 15.0f, theme::PadColours::sound));
            g.fillRect (18.0f + (float) i * 58.0f, 986.0f, 52.0f, 10.0f);
            g.setColour (theme::pondColour (i, 0.0f, theme::PadColours::sixteen));
            g.fillRect (18.0f + (float) i * 58.0f, 996.0f, 52.0f, 10.0f);
        }

        // a well (the drawer), a sticker card, a hatched card, the soon badge alone
        theme::drawWell (g, { 640.0f, 480.0f, 90.0f, 46.0f }, 14.0f);
        theme::sticker (g, { 742.0f, 480.0f, 90.0f, 46.0f }, theme::card, 14.0f, 2.0f, 3.0f);
        theme::hatch (g, { 846.0f, 480.0f, 96.0f, 46.0f }, theme::ink.withAlpha (0.17f), 3.0f, 5.0f, 10.0f);
        theme::soonBadge (g, theme::soonBadgeBox (w.soon, 640.0f, 548.0f), w.soon);
        theme::stepCircle (g, { 700.0f, 535.0f, 26.0f, 26.0f }, "2");

        // a menu as FlipperLook draws it (settings-like)
        drawMenu (g, { 18, 1030, 260, 0 });
        // pixel icons at 2x, to check the 2 px grid
        float ix = 330.0f;
        for (auto icon : { theme::Icon::moon, theme::Icon::sun, theme::Icon::gear, theme::Icon::folder, theme::Icon::bang, theme::Icon::ask,
                           theme::Icon::undo, theme::Icon::redo })
        {
            theme::pixelIcon (g, icon, { ix, 1030.0f, 28.0f, 28.0f }, icon == theme::Icon::bang ? theme::led : theme::ink);
            ix += 40.0f;
        }
        // the logo
        g.setColour (theme::ink);
        g.setFont (theme::logoFont());
        g.drawText ("flipper", 330, 1080, 120, 48, juce::Justification::centredLeft, false);
        g.setColour (theme::led);
        g.drawText (".", 330 + (int) theme::textWidth (theme::logoFont(), "flipper"), 1080, 20, 48, juce::Justification::centredLeft, false);
        // the type scale, both scripts
        g.setColour (theme::ink);
        float ty = 1140.0f;
        for (auto [px, weight, name] : { std::tuple { 13.5f, theme::Weight::semibold, "13.5 semibold" }, { 10.5f, theme::Weight::medium, "10.5 medium" },
                                         { 11.5f, theme::Weight::medium, "11.5 medium" }, { 14.0f, theme::Weight::bold, "14 bold" },
                                         { 26.0f, theme::Weight::semibold, "26 semibold" } })
        {
            g.setFont (theme::font (px, weight));
            g.drawText (juce::String (name) + u8 ("  lazy chop \xeb\xa0\x88\xec\x9d\xb4\xec\xa7\x80 \xec\xb0\xb9 \xc2\xb7 \xed\x85\x9c\xed\x8f\xac \xec\x9c\xa0\xec\xa7\x80 -2 st \xc2\xb7 \xeb\x88\x84\xeb\xa5\xb4\xeb\x8a\x94 \xeb\x8f\x99\xec\x95\x88 \xe2\x99\xaa \xe2\x86\x92 \xc3\x97 \xe2\x80\xb9 \xe2\x80\xba"),
                        330, (int) ty, 620, (int) (px * 1.6f), juce::Justification::centredLeft, false);
            ty += px * 1.6f + 4.0f;
        }
    }

private:
    static void padText (juce::Graphics& g, juce::Rectangle<float> face, int number, const char* note, bool empty, bool hasSettings)
    {
        // 32 per page: the number (13.5 bold) over the note (9.5), a dot top-right when the slice has settings
        const auto ink = empty ? theme::ink.withAlpha (0.32f) : theme::ink;
        auto t = face.withTrimmedLeft (7.0f).withTrimmedTop (4.0f);
        const float h = 13.5f + 2.0f + 9.5f;
        t = t.withSizeKeepingCentre (t.getWidth(), h);
        g.setColour (ink);
        g.setFont (theme::font (13.5f, theme::Weight::bold));
        g.drawText (juce::String (number), t.removeFromTop (13.5f), juce::Justification::centredLeft, false);
        t.removeFromTop (2.0f);
        g.setColour (empty ? ink : theme::soft);
        g.setFont (theme::font (9.5f, theme::Weight::medium));
        g.drawText (note, t, juce::Justification::centredLeft, false);
        if (hasSettings)
        {
            g.setColour (theme::ink);
            g.fillEllipse (face.getRight() - 12.0f, face.getY() + 11.0f, 6.0f, 6.0f);
        }
    }

    static void widePadText (juce::Graphics& g, juce::Rectangle<float> face, int number, const char* note, const juce::String& summary)
    {
        // 16 per page: number (15 bold) and note (10.5) inline, the settings summary at the right (10 semibold)
        auto t = face.reduced (9.0f, 0.0f).withTrimmedTop (2.0f);
        const auto numberFont = theme::font (15.0f, theme::Weight::bold);
        g.setColour (theme::ink);
        g.setFont (numberFont);
        const float nw = theme::textWidth (numberFont, juce::String (number));
        g.drawText (juce::String (number), t, juce::Justification::centredLeft, false);
        g.setColour (theme::soft);
        g.setFont (theme::font (10.5f, theme::Weight::medium));
        g.drawText (note, t.withTrimmedLeft (nw + 5.0f), juce::Justification::centredLeft, false);
        g.setColour (theme::ink);
        g.setFont (theme::font (10.0f, theme::Weight::semibold));
        g.drawText (summary, t, juce::Justification::centredRight, false);
    }

    void drawMenu (juce::Graphics& g, juce::Rectangle<int> at)
    {
        FlipperLook look;
        struct Row
        {
            juce::String text;
            bool separator = false, active = true, highlighted = false, ticked = false, sub = false;
        };
        const Row rows[] = { { w.menuSave }, { w.menuSaveAs, false, true, true }, { {}, true }, { w.menuLanguage, false, true, false, false, true },
                             { w.menuNight, false, true, false, true }, { w.menuSize, false, true, false, false, true },
                             { w.standard + "\n" + w.descStandard }, { w.menuDelete, false, false } };
        const int border = look.getPopupMenuBorderSize();
        int h = 2 * border, wMax = 0;
        for (auto& r : rows)
        {
            int iw = 0, ih = 0;
            look.getIdealPopupMenuItemSize (r.text, r.separator, 24, iw, ih);
            h += ih;
            wMax = std::max (wMax, iw);
        }
        const int width = std::max (at.getWidth(), wMax + 2 * border);
        juce::Graphics::ScopedSaveState s (g);
        g.setOrigin (at.getPosition());
        look.drawPopupMenuBackground (g, width, h);
        int y = border;
        for (auto& r : rows)
        {
            int iw = 0, ih = 0;
            look.getIdealPopupMenuItemSize (r.text, r.separator, 24, iw, ih);
            // what JUCE passes: x 0 and the window's whole width (the look keeps inside the card itself)
            look.drawPopupMenuItem (g, { 0, y, width, ih }, r.separator, r.active, r.highlighted, r.ticked, r.sub, r.text, {}, nullptr,
                                    nullptr);
            y += ih;
        }
    }

    Words w;
    juce::Rectangle<int> boxArea { 18, 166, 924, 116 };
    widgets::Key keyText, keyPressed, keySmall, keyOn, keyOff;
    std::array<widgets::Key, 8> iconKeys;
    widgets::Seg segLoop, segMode, segPages, segVoices, segPlay, segNone, segChop, segTipMode;
    widgets::Caption capLoop, capMode, capPages, capVoices, capPlay, capNone, capChop, capTempo, capTarget, capEngine, capEngine2,
        capTipMode, capTipSkip;
    widgets::StepCircle stepChop, stepOne, stepNote, stepThree;
    widgets::Knob knobSlices, knobKey, knobSpeed, knobKeyUnder, knobPitch, knobCents, knobLevel, knobAttack, knobRelease, knobMin, knobMax,
        knobOff, knobSmallVol;
    widgets::Key keyReChop;
    widgets::Toggle togMagnet, togFollow, togReverse, togSkip, togTipSkip;
    widgets::SoonSlot soonRandom { {}, widgets::SoonSlot::Shape::key }, soonFx { {}, widgets::SoonSlot::Shape::tab },
        soonChip { {}, widgets::SoonSlot::Shape::chip };
    widgets::ClipKey clipMidi;
    widgets::Field fieldTempo, fieldTarget, fieldPreset, fieldCaret, fieldDim;
    widgets::Tab tabSound;
    widgets::Dropdown ddKeep, ddRepitch;
    widgets::TipLayer tips;
};

juce::Image renderGallery (bool night, bool korean, float scale)
{
    theme::apply (night ? theme::butterNight : theme::butter);
    i18n::setKorean (korean);
    juce::Image img;
    {
        Gallery gallery (korean);
        gallery.open();
        img = gallery.createComponentSnapshot (gallery.getLocalBounds(), true, scale);
        gallery.close();
    }
    theme::apply (theme::butter);
    i18n::setKorean (false);
    return img;
}

void save (const juce::Image& img, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (img, out);
    std::printf ("%s\n", file.getFullPathName().toRawUTF8());
}

// the screen as the design mock's pictures show it (spec/ref: <pads>_<mode>_<language>), and the states around it
void shots (const juce::File& dir, float scale)
{
    using Tip = FlipperView::Tip;
    auto shot = [scale] (auto&& change) {
        Shot s;
        s.scale = scale;
        change (s);
        return shoot (s);
    };
    // the mock's pictures (a sound just played: the pond mid-flip, as in them)
    save (shot ([] (Shot& s) { s.pondFlip = true; }), dir.getChildFile ("32_keep_en.png"));
    save (shot ([] (Shot& s) { s.pondFlip = true, s.repitch = true; }), dir.getChildFile ("32_repitch_en.png"));
    save (shot ([] (Shot& s) { s.pondFlip = true, s.pads = 16, s.repitch = true; }), dir.getChildFile ("16_repitch_en.png"));
    save (shot ([] (Shot& s) { s.pondFlip = true, s.pads = 16, s.repitch = true, s.korean = true; }), dir.getChildFile ("16_repitch_kr.png"));
    save (shot ([] (Shot& s) { s.pondFlip = true, s.pads = 16, s.korean = true; }), dir.getChildFile ("16_keep_kr.png"));
    save (shot ([] (Shot& s) { s.pondFlip = true, s.help = true; }), dir.getChildFile ("32_keep_help.png"));
    save (shot ([] (Shot& s) { s.pondFlip = true, s.sixteenColours = true; }), dir.getChildFile ("32_sixteen_colours.png"));
    save (shot ([] (Shot& s) { s.help = true, s.korean = true; }), dir.getChildFile ("32_keep_help_kr.png"));
    save (shot ([] (Shot& s) { s.help = true, s.tip = Tip::engine; }), dir.getChildFile ("help_tip_engine_en.png"));
    save (shot ([] (Shot& s) { s.help = true, s.tip = Tip::skip, s.korean = true; }), dir.getChildFile ("help_tip_skip_ko.png"));
    save (shot ([] (Shot& s) { s.help = true, s.tip = Tip::padPlays, s.pads = 16; }), dir.getChildFile ("help_tip_padplays_16_en.png"));
    save (shot ([] (Shot& s) { s.help = true, s.tip = Tip::drums, s.korean = true; }), dir.getChildFile ("help_tip_drums_ko.png"));
    save (shot ([] (Shot& s) { s.help = true, s.tip = Tip::chop, s.night = true, s.korean = true; }),
          dir.getChildFile ("help_tip_chop_night_ko.png"));
    save (shot ([] (Shot& s) { s.help = true, s.scene = Scene::lazy; }), dir.getChildFile ("help_lazy_en.png"));
    save (shot ([] (Shot& s) { s.help = true, s.scene = Scene::keys, s.korean = true; }), dir.getChildFile ("help_melody_ko.png"));
    save (shot ([] (Shot& s) { s.engineList = true; }), dir.getChildFile ("engine_list_keep_en.png"));
    save (shot ([] (Shot& s) { s.engineList = true, s.repitch = true, s.korean = true; }), dir.getChildFile ("engine_list_repitch_ko.png"));
    // black picked: its filter and drive under it in the list (0.3.0)
    save (shot ([] (Shot& s) { s.engineList = true, s.engine = 2, s.filter = 2, s.drive = 6.0f; }), dir.getChildFile ("engine_black_en.png"));
    save (shot ([] (Shot& s) { s.engineList = true, s.engine = 2, s.filter = 3, s.drive = -12.5f, s.korean = true, s.night = true; }),
          dir.getChildFile ("engine_black_night_ko.png"));
    save (shot ([] (Shot& s) { s.engine = 2, s.repitch = true; }), dir.getChildFile ("black_repitch_en.png"));
    // grey and purple picked: the drive, and purple's clarity, under them
    save (shot ([] (Shot& s) { s.engineList = true, s.engine = 1, s.drive = 3.5f; }), dir.getChildFile ("engine_grey_en.png"));
    save (shot ([] (Shot& s) { s.engineList = true, s.engine = 1, s.korean = true, s.night = true; }), dir.getChildFile ("engine_grey_night_ko.png"));
    save (shot ([] (Shot& s) { s.engineList = true, s.engine = 3, s.clarity = 2, s.drive = -6.0f; }), dir.getChildFile ("engine_purple_en.png"));
    save (shot ([] (Shot& s) { s.engineList = true, s.engine = 3, s.clarity = 0, s.korean = true, s.repitch = true; }),
          dir.getChildFile ("engine_purple_ko.png"));
    save (shot ([] (Shot& s) { s.night = true; }), dir.getChildFile ("32_keep_night_en.png"));
    save (shot ([] (Shot& s) { s.night = true, s.korean = true, s.repitch = true, s.pads = 16; }), dir.getChildFile ("16_repitch_night_ko.png"));
    save (shot ([] (Shot& s) { s.scene = Scene::keys, s.pads = 16; }), dir.getChildFile ("melody_16_en.png"));
    save (shot ([] (Shot& s) { s.oneShot = true; }), dir.getChildFile ("one_shot_en.png"));
    save (shot ([] (Shot& s) { s.pondFlip = true; }), dir.getChildFile ("pond_mid_flip.png"));
    save (shot ([] (Shot& s) { s.pondFlip = true, s.night = true; }), dir.getChildFile ("pond_mid_flip_night.png"));
    save (shot ([] (Shot& s) { s.sample = false, s.night = true, s.korean = true; }), dir.getChildFile ("empty_night_ko.png"));
    save (shot ([] (Shot& s) { s.sample = false, s.help = true; }), dir.getChildFile ("empty_help_en.png"));
    save (shot ([] (Shot& s) { s.uiScale = 1.5f; }), dir.getChildFile ("32_keep_en_150.png"));
    // the rows hold still at long values (compare with 32_keep_en), a value being typed, a long flip name, nothing left
    save (shot ([] (Shot& s) { s.longValues = true; }), dir.getChildFile ("long_values_en.png"));
    save (shot ([] (Shot& s) { s.longValues = true, s.repitch = true, s.korean = true; }), dir.getChildFile ("long_values_repitch_ko.png"));
    save (shot ([] (Shot& s) { s.key = 14, s.typing = "key"; }), dir.getChildFile ("typing_key_en.png"));
    save (shot ([] (Shot& s) { s.typing = "fade in", s.korean = true; }), dir.getChildFile ("typing_fade_ko.png"));
    save (shot ([] (Shot& s) { s.flips = { "my favourite dusty break chops" }; }), dir.getChildFile ("flip_long_en.png"));
    save (shot ([] (Shot& s) { s.allSkipped = true, s.help = true; }), dir.getChildFile ("all_skipped_help_en.png"));
    // 0.2.6: the settings window, the lit pad, the keyboard zoomed in with the root moved
    save (shot ([] (Shot& s) { s.settings = true; }), dir.getChildFile ("settings_en.png"));
    save (shot ([] (Shot& s) { s.settings = true, s.korean = true, s.night = true; }), dir.getChildFile ("settings_night_ko.png"));
    save (shot ([] (Shot& s) { s.settings = true, s.uiScale = 0.75f; }), dir.getChildFile ("settings_75_en.png"));
    save (shot ([] (Shot& s) { s.scene = Scene::lazy, s.classicLazy = true; }), dir.getChildFile ("lazy_lit_en.png"));
    save (shot ([] (Shot& s) { s.scene = Scene::lazy, s.classicLazy = true, s.korean = true, s.night = true; }), dir.getChildFile ("lazy_lit_night_ko.png"));
    save (shot ([] (Shot& s) { s.scene = Scene::keys, s.keysZoom = 4.0f, s.keysRoot = 57; }), dir.getChildFile ("keys_zoomed_en.png"));
    save (shot ([] (Shot& s) { s.scene = Scene::keys, s.keysZoom = 4.0f, s.keysRoot = 57, s.night = true, s.korean = true; }),
          dir.getChildFile ("keys_zoomed_night_ko.png"));
    if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr)
    {
        // the real menu windows (run under xvfb-run on Linux)
        save (shot ([] (Shot& s) { s.menu = FlipperView::Menu::flips, s.korean = true, s.flips = { "dusty soul", "lofi keys", "boom bap" }; }),
              dir.getChildFile ("menu_flips_ko.png"));
        save (shot ([] (Shot& s) { s.menu = FlipperView::Menu::tempo, s.night = true; }), dir.getChildFile ("menu_tempo_night_en.png"));
        save (shot ([] (Shot& s) { s.menu = FlipperView::Menu::scale, s.scene = Scene::keys, s.korean = true; }),
              dir.getChildFile ("menu_scale_ko.png"));
    }
    else
        std::printf ("no display: the menu pictures are left out (run under xvfb-run)\n");
    save (shot ([] (Shot& s) { s.standalone = true; }), dir.getChildFile ("standalone_en.png"));
    save (shot ([] (Shot& s) { s.standalone = true, s.korean = true, s.night = true; }), dir.getChildFile ("standalone_night_ko.png"));
}
} // namespace

// --- the parts track's previews: pads, waveform, pond (self-contained) ------------------------------------------
// flipper_snapshot <out> [scale] parts   renders only these, into <out>/parts/
#include "../plugin/Source/PadGrid.h"
#include "../plugin/Source/Pond.h"
#include "../plugin/Source/WaveformView.h"

namespace partsPreview
{
// the design page's slice brightness (BRIGHT), so the pictures sit next to its screenshots
constexpr float mockBright[16] { 0.12f, 0.82f, 0.55f, 0.74f, 0.18f, 0.88f, 0.5f, 0.7f, 0.24f, 0.8f, 0.62f, 0.93f, 0.1f, 0.68f, 0.47f, 0.97f };

juce::Colour padColour (int slice) { return theme::sliceColour (slice, mockBright[(slice % 16 + 16) % 16], theme::PadColours::sound); }
juce::Colour pondColour (int slice) { return theme::pondColour (slice, mockBright[(slice % 16 + 16) % 16], theme::PadColours::sound); }

// eight beats at 90 BPM: kick, snare, hats (generated)
flipper::Audio beat (double sr)
{
    const double spb = 60.0 / 90.0;
    const auto n = (int64_t) std::llround (8.0 * spb * sr);
    flipper::Audio a (2, n, sr);
    juce::Random rng (5);
    for (int64_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr, inBeat = std::fmod (t, spb), inEighth = std::fmod (t, spb / 2.0);
        double x = (int) (t / spb) % 2 == 0
                       ? 0.85 * std::sin (2.0 * juce::MathConstants<double>::pi * (50.0 + 90.0 * std::exp (-inBeat * 30.0)) * inBeat) * std::exp (-inBeat * 8.0)
                       : 0.55 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-inBeat * 20.0);
        x += 0.15 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-inEighth * 80.0);
        a.data[0][(size_t) i] = (float) x;
        a.data[1][(size_t) i] = (float) (0.9 * x);
    }
    return a;
}

void run (FlipperProcessor& p, int blocks)
{
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    for (int b = 0; b < blocks; ++b)
        p.processBlock (buf, midi);
}

void param (FlipperProcessor& p, const juce::String& id, float v)
{
    auto* q = p.apvts.getParameter (id);
    q->setValueNotifyingHost (q->convertTo0to1 (v));
}

// a sample in 16 slices (a marker every 1/8), slices 2, 5 and 7 changed, slice 5 selected
std::unique_ptr<FlipperProcessor> chopped()
{
    auto p = std::make_unique<FlipperProcessor>();
    p->setPlayConfigDetails (0, 2, 48000.0, 512);
    p->prepareToPlay (48000.0, 512);
    p->loadAudio (beat (48000.0), "beat.wav");
    param (*p, "sample_bpm", 90.0f);
    param (*p, "sample_mode", 1.0f);  // repitch: nothing to bake
    p->chopAtBeats (0.5);
    p->setSliceSettings ({ 1 }, [] (flipperplug::SliceSettings& s) { s.tune = -500; });
    p->setSliceSettings ({ 4 }, [] (flipperplug::SliceSettings& s) { s.tune = 300; s.level = -3.0f; });
    p->setSliceSettings ({ 6 }, [] (flipperplug::SliceSettings& s) { s.reverse = true; });
    p->setSelectedSlice (4);
    run (*p, 4);
    return p;
}

// a piece of the window: paper with the dot grid, one part on it
struct Stage final : public juce::Component
{
    std::function<void (juce::Graphics&)> under;
    void paint (juce::Graphics& g) override
    {
        theme::paintBackground (g, getLocalBounds());
        if (under)
            under (g);
    }
};

juce::Image shoot (juce::Component& c, float scale) { return c.createComponentSnapshot (c.getLocalBounds(), true, scale); }

void save (const juce::Image& img, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (img, out);
    std::printf ("%s\n", file.getFullPathName().toRawUTF8());
}

// pads: 16 and 32 per page (pad 2 sounding, 5 selected), melody keys, and 64 slices on 32 per page
void pads (const juce::File& dir, float scale, bool night)
{
    const juce::String suffix = night ? "_night" : "_day";
    for (int per : { 16, 32 })
        for (int keys = 0; keys < 2; ++keys)
        {
            auto p = chopped();
            p->setPadsPerPage (per);
            if (keys == 1)
            {
                param (*p, "keys", 1.0f);
                param (*p, "keys_pad", 5.0f);
                param (*p, "keys_scale", per == 16 ? 2.0f : 0.0f);  // minor on the white keys, or chromatic
            }
            Stage stage;
            stage.setSize (960, 106);
            PadGrid grid (*p);
            if (keys == 1)
                p->noteDown (grid.keyNote (per == 16 ? 2 : 13), 1.0f);  // D2 sounds, or C#3 (a black key)
            else
                p->padDown (1, 1.0f);  // pad 2 sounds
            run (*p, 6);
            grid.colourOf = padColour;
            grid.setBounds (18, 9, 924, 83);
            stage.addAndMakeVisible (grid);
            save (shoot (stage, scale), dir.getChildFile ("pads" + juce::String (per) + (keys == 1 ? "_melody" : "") + suffix + ".png"));
        }
    // a lazy chop tap flashing pad 3, with 64 slices on the second page (pads 33-64)
    auto p = chopped();
    p->setPadsPerPage (32);
    p->editChop ([] (flipperplug::Chop& c) {
        std::vector<int64_t> at;
        for (int k = 0; k < 64; ++k)
            at.push_back (c.rangeStart + (c.rangeEnd - c.rangeStart) * k / 64);
        c.replaceUnlocked (at);
    });
    Stage stage;
    stage.setSize (960, 106);
    p->setPadColours (1);
    PadGrid grid (*p);
    grid.colourOf = [] (int s) { return theme::sliceColour (s, 0.0f, theme::PadColours::sixteen); };
    grid.setPage (1);
    grid.flash (2);
    grid.setBounds (18, 9, 924, 83);
    stage.addAndMakeVisible (grid);
    save (shoot (stage, scale), dir.getChildFile ("pads32_page2_sixteen" + suffix + ".png"));
}

// the waveform box as the editor draws it (card, border, shadow, the chop bar's band), the body inside it
void waveforms (const juce::File& dir, float scale, bool night)
{
    const juce::String suffix = night ? "_night" : "_day";
    for (int shot = 0; shot < 4; ++shot)
    {
        i18n::setKorean (shot == 3);
        auto p = chopped();
        if (shot != 2)
        {
            // slice 10 skipped (the mock's), and slice 13 with a marker added inside it after (one part of two)
            p->skipSlices ({ 9 });
            p->skipSlices ({ 12 });
            const auto& c = p->chop();
            const int m = c.markerOfSlice (11);
            const auto mid = (c.markers[(size_t) m + 1].pos + c.markers[(size_t) m + 2].pos) / 2;
            p->editChop ([mid] (flipperplug::Chop& ch) { ch.add (mid); });
            p->editChop ([] (flipperplug::Chop& ch) { ch.markers[3].locked = true; });
            p->setSelectedSlice (4);
            p->padDown (6, 1.0f);
            run (*p, 20);
        }
        Stage stage;
        stage.setSize (960, 222);
        const juce::Rectangle<float> box (18.0f, 9.0f, 924.0f, 204.0f);
        stage.under = [box] (juce::Graphics& g) {
            theme::sticker (g, box, theme::card, 14.0f, 2.0f, 3.0f);
            juce::Path top;
            const auto bar = box.reduced (2.0f).withHeight (38.0f);
            top.addRoundedRectangle (bar.getX(), bar.getY(), bar.getWidth(), bar.getHeight(), 12.0f, 12.0f, true, true, false, false);
            g.setColour (theme::mix (theme::well, theme::card, 0.45f));
            g.fillPath (top);
            g.setColour (theme::ink.withAlpha (0.14f));
            g.fillRect (bar.getX(), bar.getBottom(), bar.getWidth(), 2.0f);
        };
        WaveformView wave (*p);
        wave.colourOf = padColour;
        wave.setBounds (20, 51, 920, 160);
        if (shot != 2)
            wave.setSample (p->sample());
        else
            wave.setMessage (i18n::tr ("drop a sample here, or click load"));
        stage.addAndMakeVisible (wave);
        if (shot == 1)
        {
            const double n = (double) p->sample()->audio.frames();
            wave.showFrames (n * 0.5, n * 0.35);
        }
        const char* names[] { "wave_skip", "wave_skip_zoomed", "wave_empty", "wave_skip_ko" };
        save (shoot (stage, scale), dir.getChildFile (juce::String (names[shot]) + suffix + ".png"));
    }
    i18n::setKorean (false);
}

} // namespace partsPreview

// --- the pond lab's contact sheet, drawn by the plugin's looks ---------------------------------------------------
// The same script, frames and slices as the lab's sheet (pondlab/lab.js): a 230 × 34 pond at 3× drawn on a virtual
// 60 fps clock, 16 frames, day on the left and night on the right, each frame 690 × 102 with 8 px between. The lab's
// frames.js writes the same grid from the canvas originals, so the two can be laid side by side or diffed.
namespace pondLab
{
struct LabSlice
{
    float x, b;
};
constexpr LabSlice slices[8] { { 0.04f, 0.08f }, { 0.17f, 0.92f }, { 0.29f, 0.48f }, { 0.42f, 0.88f },
                               { 0.55f, 0.12f }, { 0.67f, 0.80f }, { 0.80f, 0.50f }, { 0.93f, 0.65f } };
struct Step
{
    double at;
    int slice;
    float velocity;
    bool reversed;
};
constexpr Step script[] { { 0, 0, 1.0f, false }, { 260, 3, 0.6f, false }, { 520, 2, 0.95f, false }, { 700, 5, 0.7f, false },
                          { 780, 4, 0.9f, false }, { 1000, 1, 0.5f, false }, { 1080, 3, 0.5f, false }, { 1160, 1, 0.55f, false },
                          { 1240, 3, 0.5f, false }, { 1320, 1, 0.6f, false }, { 1400, 3, 0.55f, false }, { 1480, 1, 0.6f, false },
                          { 1560, 3, 0.65f, false }, { 1800, 6, 1.0f, false }, { 1900, 7, 0.6f, true } };
constexpr double frames[] { -10, 40, 100, 180, 280, 400, 560, 760, 900, 1100, 1400, 1700, 1950, 2400, 3000, 4500 };
constexpr int cellW = 690, cellH = 102, gap = 8, count = 16;

pond::Hit hitFor (int slice, double at, float velocity, bool reversed)
{
    const auto& s = slices[slice];
    pond::Hit h;
    h.slice = slice;
    h.x = s.x;
    h.brightness = s.b;
    h.colour = pond::util::oklch (0.84f, 0.12f, 20.0f + s.b * 290.0f);
    h.deep = pond::util::oklch (0.69f, 0.17f, 20.0f + s.b * 290.0f);
    h.velocity = velocity;
    h.reversed = reversed;
    h.t = at;
    return h;
}

// the lab's Stage.draw: the well (radius 12), the look clipped to it, the well's inset line over it
void drawFrame (juce::Image& img, pond::Look& look, const pond::Theme& t, double now, float w, float h, float dpr)
{
    img.clear (img.getBounds());
    juce::Graphics g (img);
    g.addTransform (juce::AffineTransform::scale (dpr));
    juce::Path well;
    well.addRoundedRectangle (0.0f, 0.0f, w, h, 12.0f);
    {
        juce::Graphics::ScopedSaveState keep (g);
        g.setColour (t.well);
        g.fillPath (well);
        g.reduceClipRegion (well);
        pond::Ctx ctx (g);
        look.draw (ctx, now);
    }
    juce::Graphics::ScopedSaveState keep (g);
    g.reduceClipRegion (well);
    juce::Path ring;
    ring.addRoundedRectangle (-0.75f, 0.25f, w + 1.5f, h + 1.5f, 12.5f);
    g.setColour (t.ink.withAlpha (t.night ? 0.35f : 0.18f));
    g.strokePath (ring, juce::PathStrokeType (3.0f));
}

juce::Image sheet (pond::Style style, float w = 230.0f, float h = 34.0f)
{
    const float dpr = 3.0f;
    const int fw = juce::roundToInt (w * dpr), fh = juce::roundToInt (h * dpr);
    juce::Image out (juce::Image::ARGB, fw * 2 + gap, count * fh + (count - 1) * gap, true);
    juce::Graphics og (out);
    for (bool night : { false, true })
    {
        theme::apply (night ? theme::butterNight : theme::butter);
        pond::Theme t;
        t.night = night;
        t.paper = theme::paper; t.dot = theme::dot; t.card = theme::card; t.ink = theme::ink; t.soft = theme::soft;
        t.well = theme::well; t.pick = theme::pick; t.led = theme::led; t.meter = theme::meter; t.track = theme::track;
        t.play = theme::play; t.shadow = theme::shadow;
        auto look = pond::make (style, w, h, dpr, t);
        juce::Image frame (juce::Image::ARGB, fw, fh, true);
        size_t si = 0;
        int fi = 0;
        for (double now = -20.0; fi < count; now += 1000.0 / 60.0)
        {
            while (si < std::size (script) && script[si].at <= now)
            {
                const auto& st = script[si++];
                look->hit (hitFor (st.slice, st.at, st.velocity, st.reversed));
            }
            drawFrame (frame, *look, t, now, w, h, dpr);
            while (fi < count && frames[fi] <= now)
            {
                og.drawImageAt (frame, night ? fw + gap : 0, fi * (fh + gap));
                ++fi;
            }
        }
    }
    theme::apply (theme::butter);
    return out;
}

// The pond on each skin's display (0.4.1): the lab's script through the real pond in clean, grey, black and purple,
// day | night for each, 20 frames down, to set the displays' fades beside clean's (the frames run on to 9 s, where
// the last ink has cleared)
juce::Image skinSheet (pond::Style style, float w = 160.0f, float h = 34.0f)
{
    const float dpr = 3.0f;
    constexpr double at[] { -10, 40, 100, 180, 280, 400, 560, 760, 1100, 1400, 1700, 2000, 2400, 3000, 3600, 4300, 5200, 6200, 7500, 9000 };
    constexpr int rows = (int) std::size (at);
    const theme::Skin skins[] { theme::Skin::clean, theme::Skin::grey, theme::Skin::black, theme::Skin::purple };
    const int fw = juce::roundToInt (w * dpr), fh = juce::roundToInt (h * dpr);
    juce::Image out (juce::Image::ARGB, 8 * fw + 7 * gap, rows * fh + (rows - 1) * gap, true);
    juce::Graphics og (out);
    int column = 0;
    for (auto skin : skins)
        for (bool night : { false, true })
        {
            theme::apply (skin, night);
            double now = -20.0;
            Pond p;
            p.setClockForTests ([&now] { return now; });
            p.setSize (juce::roundToInt (w), juce::roundToInt (h));
            p.setStyle ((int) style);
            juce::Image frame (juce::Image::ARGB, fw, fh, true);
            auto draw = [&] {
                frame.clear (frame.getBounds());
                juce::Graphics g (frame);
                g.addTransform (juce::AffineTransform::scale (dpr));
                p.paint (g);
            };
            draw();  // the look starts
            size_t si = 0;
            int fi = 0;
            for (; fi < rows; now += 1000.0 / 60.0)
            {
                while (si < std::size (script) && script[si].at <= now)
                {
                    const auto& st = script[si++];
                    const auto& sl = slices[st.slice];
                    p.hit (st.slice, sl.x, theme::sliceColour (st.slice, sl.b, theme::PadColours::sound),
                           theme::pondColour (st.slice, sl.b, theme::PadColours::sound), sl.b, st.velocity, st.reversed);
                }
                draw();
                while (fi < rows && at[fi] <= now)
                {
                    og.drawImageAt (frame, column * (fw + gap), fi * (fh + gap));
                    ++fi;
                }
            }
            ++column;
        }
    theme::apply (theme::butter);
    return out;
}
} // namespace pondLab

namespace partsPreview
{
void render (const juce::File& dir, float scale)
{
    for (bool night : { false, true })
    {
        theme::apply (night ? theme::butterNight : theme::butter);
        pads (dir, scale, night);
        waveforms (dir, scale, night);
    }
    theme::apply (theme::butter);
    // the pond's looks: the lab's contact sheet (day | night, 16 frames at 3×)
    for (int i = 0; i < pond::numStyles; ++i)
        save (pondLab::sheet ((pond::Style) i), dir.getChildFile (juce::String ("pond_") + pond::styleName ((pond::Style) i) + ".png"));
}
} // namespace partsPreview

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    flipperplug::UserSettings::useFolderForTests (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("flipper_snapshot_settings"));
    const juce::File outDir = argc > 1 ? juce::File (juce::String (argv[1])) : juce::File::getCurrentWorkingDirectory();
    const float scale = argc > 2 ? (float) juce::String (argv[2]).getDoubleValue() : 1.0f;
    // Two bars at 90 bpm, 2048 stereo frames per PNG (375/16 fps).
    if (argc > 3 && juce::String (argv[3]) == "displays")
    {
        outDir.createDirectory();
        const auto loop = makeLoop (48000);
        juce::FileOutputStream pcm (outDir.getChildFile ("demo.f32"));
        if (! pcm.openedOk() || ! pcm.setPosition (0) || pcm.truncate().failed()) return 1;
        double now = 0;
        std::array<Pond, 18> displays;
        const theme::Skin skins[] { theme::Skin::clean, theme::Skin::grey, theme::Skin::black,
                                    theme::Skin::cyan, theme::Skin::purple, theme::Skin::purple };
        const char* names[] { "clean", "m60", "1200", "e16+", "spc US", "spc JP" };
        const char* labels[] { "SPECTRUM", "STEREO SCOPE", "KOI" };
        const int styles[] { 5, 4, 2 };
        int lastBeat = -1;
        for (int frame = 0; frame < 125; ++frame)
        {
            const int offset = frame * 2048;
            const auto* left = loop.data[0].data() + offset;
            const auto* right = loop.data[1].data() + offset;
            std::array<float, 4096> raw;
            for (int i = 0; i < 2048; ++i)
            {
                raw[2 * i] = 0.65f * left[i];
                raw[2 * i + 1] = 0.65f * right[i];
            }
            if (! pcm.write (raw.data(), sizeof (raw))) return 1;
            now = (offset + 2048) / 48.0;
            const int beat = (offset + 2047) / 16000;
            juce::Image sheet (juce::Image::RGB, 1440, 810, true, juce::SoftwareImageType());
            juce::Graphics g (sheet);
            g.addTransform (juce::AffineTransform::scale (2.0f));
            g.fillAll (juce::Colour (0xff101320));
            g.setColour (juce::Colour (0xfff0f2ff));
            g.setFont (theme::logoFont());
            g.drawText ("flipper", 24, 9, 116, 32, juce::Justification::centredLeft);
            g.setColour (juce::Colour (0xffff506f));
            g.fillEllipse (24 + juce::GlyphArrangement::getStringWidth (theme::logoFont(), "flipper"), 30, 5, 5);
            g.setColour (juce::Colour (0xffa4b0cc));
            g.setFont (theme::font (theme::Role::value, 11.0f, theme::Weight::semibold));
            g.drawText (FLIPPER_DISPLAY_VERSION, 446, 13, 250, 26, juce::Justification::centredRight);
            for (int c = 0; c < 3; ++c)
                g.drawText (labels[c], 108 + c * 202, 46, 180, 18, juce::Justification::centredLeft);
            for (int r = 0; r < 6; ++r)
            {
                theme::apply (skins[r], true, r == 5);
                const int y = 80 + r * 53;
                g.setColour (juce::Colour (0xff262c41));
                g.fillRect (24, y - 10, 672, 1);
                g.setColour (juce::Colour (0xffe4e9fc));
                g.setFont (theme::font (theme::Role::value, 16.0f, theme::Weight::bold));
                g.drawText (names[r], 24, y, 78, 34, juce::Justification::centredLeft);
                for (int c = 0; c < 3; ++c)
                {
                    auto& p = displays[(size_t) (r * 3 + c)];
                    if (frame == 0)
                    {
                        p.setClockForTests ([&now] { return now; });
                        p.setSize (184, 34);
                        p.setStyle (styles[c]);
                    }
                    if (beat != lastBeat)
                    {
                        const auto h = pondLab::hitFor (beat % 8, now, beat % 2 ? 0.5f : 0.95f, beat == 11);
                        p.hit (h.slice, h.x, h.colour, h.deep, h.brightness, h.velocity, h.reversed);
                    }
                    if (p.wantsSamples()) p.setSamples (left, right, 2048, 48000);
                    juce::Graphics::ScopedSaveState state (g);
                    g.setOrigin (108 + c * 202, y);
                    g.reduceClipRegion (0, 0, 184, 34);
                    p.paint (g);
                }
            }
            lastBeat = beat;
            save (sheet, outDir.getChildFile (juce::String (frame).paddedLeft ('0', 3) + ".png"));
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "playback")
    {
        outDir.createDirectory();
        for (bool ko : { false, true })
        {
            juce::Image echo (juce::Image::RGB, 960, 4 * 50, true);
            juce::Graphics eg (echo);
            for (int i = 0; i < 4; ++i)
            {
                Shot sh;
                sh.fx = true;
                sh.korean = ko;
                sh.scale = 1;
                sh.fxSlot = 7;
                sh.echoMode = i;
                eg.drawImage (shoot (sh), 0, i * 50, 960, 50, 0, 129, 960, 50);
            }
            save (echo, outDir.getChildFile (ko ? "echo_ko.png" : "echo_en.png"));
            juce::Image sheet (juce::Image::RGB, 960, 3 * 44, true);
            juce::Graphics g (sheet);
            for (int i = 0; i < 3; ++i)
            {
                Shot sh;
                sh.korean = ko;
                sh.scale = 1;
                sh.pads = 16;
                sh.repitch = i == 0;
                sh.grain = i == 2;
                const auto screen = shoot (sh);
                g.drawImage (screen, 0, i * 44, 960, 44, 0, 51, 960, 44);
            }
            save (sheet, outDir.getChildFile (ko ? "playback_ko.png" : "playback_en.png"));
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "release")
    {
        outDir.createDirectory();
        for (int e = 0; e < 6; ++e)
            for (bool ko : { false, true })
                for (bool night : { false, true })
                    for (auto scene : { "start", "chop", "melody", "lazy16", "lazy32", "drum", "fx", "settings" })
                    {
                        Shot sh;
                        const juce::String label (scene);
                        if (argc > 4 && ! juce::String (argv[4]).contains (juce::String (e) + (night ? "n" : "d") + (ko ? "k" : "e") + label + ";"))
                            continue;
                        sh.monitor = ko ? 5 : 4;
                        if (argc > 5)
                        {
                            const juce::String preset (argv[5]);
                            sh.monitor = preset == "koi" ? 2 : preset == "scope" ? 4 : 5;
                            if (preset == "grain") sh.grain = true;
                            if (label == "melody" && preset == "roothelp")
                            {
                                sh.grain = true;
                                sh.help = true;
                                sh.tip = FlipperView::Tip::root;
                            }
                            if (preset == "midi") sh.settingsMidi = true;
                            if (preset == "repitch") sh.repitch = true;
                            if (preset == "filter") sh.fxSlot = 0;
                            if (preset == "crush") sh.fxSlot = 3;
                            if (preset == "lossy") sh.fxSlot = 3, sh.crushMode = 1;
                            if (preset == "both") sh.fxSlot = 3, sh.crushMode = 2;
                            if (preset == "tape") sh.fxSlot = 4;
                            if (preset == "noise") sh.fxSlot = 6;
                            if (preset == "vinyl") sh.fxSlot = 6, sh.medium = 2;
                            if (preset == "cassette") sh.fxSlot = 6, sh.medium = 1;
                            sh.classicLazy = preset == "classic";
                            sh.standalone = preset == "classic";
                        }
                        sh.sample = label != "start";
                        flipperplug::UserSettings::setInt ("skinFixed", -1);
                        flipperplug::UserSettings::setBool ("sfcPalette", e == 5);
                        sh.engine = e == 5 ? 3 : e;
                        sh.scale = scale;
                        sh.korean = ko;
                        sh.night = night;
                        sh.pads = label == "lazy32" ? 32 : 16;
                        sh.extended = label == "lazy32";
                        if (label.startsWith ("lazy")) sh.scene = Scene::lazy;
                        if (label == "melody") sh.scene = Scene::keys;
                        if (label == "drum") sh.drumCells = 12;
                        sh.fx = label == "fx";
                        sh.settings = label == "settings";
                        const auto name = label + "_" + juce::String (e) + (night ? "_night" : "_day") + (ko ? "_ko" : "_en") + ".png";
                        save (shoot (sh), outDir.getChildFile (name));
                    }
        flipperplug::UserSettings::setInt ("skinFixed", -1);
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "pond")
    {
        // flipper_snapshot <folder> 1 pond [paper|strings|koi|ink]: the lab's contact sheet of one look (or all)
        outDir.createDirectory();
        for (int i = 0; i < pond::numStyles; ++i)
        {
            const juce::String name = pond::styleName ((pond::Style) i);
            if (argc > 4 && juce::String (argv[4]) != name)
                continue;
            const auto file = outDir.getChildFile ("pond_" + name + ".png");
            partsPreview::save (pondLab::sheet ((pond::Style) i), file);
            std::printf ("%s\n", file.getFullPathName().toRawUTF8());
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "pondskins")
    {
        // flipper_snapshot <folder> 1 pondskins [paper|strings|koi|ink]: each look on the skins' displays (or all)
        outDir.createDirectory();
        for (int i = 0; i < pond::numStyles; ++i)
        {
            const juce::String name = pond::styleName ((pond::Style) i);
            if (argc > 4 && juce::String (argv[4]) != name)
                continue;
            const auto file = outDir.getChildFile ("pondskins_" + name + ".png");
            partsPreview::save (pondLab::skinSheet ((pond::Style) i), file);
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "skins")
    {
        // flipper_snapshot <out> [scale] skins [part of a name]: every skin (the engine's) by day and by night, in
        // English and Korean, with the pond mid flip; the settings, the engine list, no sample, a menu and the screen
        // switching on (only the pictures whose names hold the given part, when there is one: "engines", "purple_")
        const char* names[] { "clean", "grey", "black", "purple", "cyan" };
        const juce::String only = argc > 4 ? juce::String (argv[4]) : juce::String();
        outDir.createDirectory();
        for (int e = 0; e < 5; ++e)
        {
            const juce::String n (names[e]);
            auto take = [&, e] (const juce::String& file, auto&& change) {
                if (only.isNotEmpty() && ! file.contains (only))
                    return;
                Shot s;
                s.engine = e;
                s.scale = scale;
                change (s);
                save (shoot (s), outDir.getChildFile (file));
            };
            for (bool night : { false, true })
                for (bool korean : { false, true })
                    take ("skin_" + n + (night ? "_night" : "_day") + (korean ? "_ko" : "_en") + ".png",
                          [=] (Shot& s) { s.night = night, s.korean = korean, s.pondFlip = true; });
            take ("skin_" + n + "_zoomed_repitch.png", [] (Shot& s) { s.repitch = true, s.scene = Scene::zoomed; });
            take ("skin_" + n + "_settings.png", [] (Shot& s) { s.settings = true; });
            take ("skin_" + n + "_settings_night_ko.png", [] (Shot& s) { s.settings = true, s.night = true, s.korean = true; });
            take ("skin_" + n + "_engines.png", [] (Shot& s) { s.engineList = true; });
            take ("skin_" + n + "_engines_night_ko.png", [] (Shot& s) { s.engineList = true, s.night = true, s.korean = true; });
            take ("skin_" + n + "_empty.png", [] (Shot& s) { s.sample = false; });
            // (0.6.1) the header's volume meter with levels, held peaks, the limiter's mark; the clip LED lit at night
            take ("skin_" + n + "_meter.png", [] (Shot& s) { s.meterLevels = true; });
            take ("skin_" + n + "_meter_clip_night.png", [] (Shot& s) { s.meterLevels = true, s.meterClip = true, s.night = true; });
            take ("skin_" + n + "_meter_standalone.png", [] (Shot& s) { s.meterLevels = true, s.standalone = true; });
            take ("skin_" + n + "_keys_night.png", [] (Shot& s) { s.scene = Scene::keys, s.pads = 16, s.night = true; });
            take ("skin_" + n + "_lazy.png", [] (Shot& s) { s.scene = Scene::lazy; });
            take ("skin_" + n + "_help_ko.png", [] (Shot& s) { s.help = true, s.tip = FlipperView::Tip::engine, s.korean = true; });
            for (double ms : { 90.0, 200.0, 330.0 })
                take ("skin_" + n + "_land_" + juce::String ((int) ms) + ".png", [ms] (Shot& s) { s.landMs = ms; });
            if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr)
                take ("skin_" + n + "_menu_tempo_night.png", [] (Shot& s) { s.menu = FlipperView::Menu::tempo, s.night = true; });
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "fx")
    {
        // flipper_snapshot <out> [scale] fx [part of a name] (0.5.0): the FX screen in each skin, by day and by night, in
        // English and Korean, the fx pads in the top row (1/8 stutter held); two rows; each slot's detail row; help tips
        // on a tile, a detail control and the drawer; MIDI badges on rack knobs; the settings' fx pad rows
        const char* names[] { "clean", "grey", "black", "purple", "cyan" };
        const juce::String only = argc > 4 ? juce::String (argv[4]) : juce::String();
        outDir.createDirectory();
        for (int e = 0; e < 5; ++e)
        {
            const juce::String n (names[e]);
            auto take = [&, e] (const juce::String& file, auto&& change) {
                if (only.isNotEmpty() && ! file.contains (only))
                    return;
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.fx = true;
                change (s);
                save (shoot (s), outDir.getChildFile (file));
            };
            for (bool night : { false, true })
                for (bool korean : { false, true })
                    take ("fx_" + n + (night ? "_night" : "_day") + (korean ? "_ko" : "_en") + ".png",
                          [=] (Shot& s) { s.night = night, s.korean = korean; });
            take ("fx_" + n + "_rows2.png", [] (Shot& s) { s.fxTwoRows = true; });
            // (0.6.0) the record as its speed: a 45 and a 78 on the platter
            take ("fx_" + n + "_record45.png", [] (Shot& s) { s.recordSpeed = 1; });
            take ("fx_" + n + "_record78.png", [] (Shot& s) { s.recordSpeed = 2; });
            take ("fx_" + n + "_rows2_night_ko.png", [] (Shot& s) { s.fxTwoRows = true, s.night = true, s.korean = true; });
            take ("fx_" + n + "_rows2_melody.png", [] (Shot& s) { s.fxTwoRows = true, s.scene = Scene::keys, s.pads = 16; });
            take ("fx_" + n + "_melody.png", [] (Shot& s) { s.scene = Scene::keys, s.pads = 16; });
            for (int k = 0; k < flipper::fx::numSlots; ++k)
                for (bool korean : { false, true })
                    take ("fx_" + n + "_slot" + juce::String (k) + "_" + flipper::fx::slotId ((flipper::fx::Slot) k) + (korean ? "_ko" : "_en") + ".png",
                          [=] (Shot& s) { s.fxSlot = k, s.korean = korean; });
            take ("fx_" + n + "_dry.png", [] (Shot& s) { s.fxRack = false, s.fxPressed = 0; });
            take ("fx_" + n + "_empty.png", [] (Shot& s) { s.sample = false, s.fxPressed = 0; });
            take ("fx_" + n + "_help_tile.png", [] (Shot& s) { s.fxTip = "rack chorus"; });
            take ("fx_" + n + "_help_detail_ko.png", [] (Shot& s) { s.fxTip = "fx distort type", s.korean = true; });
            take ("fx_" + n + "_help_drawer.png", [] (Shot& s) { s.fxTip = "fx kicks in caption"; });
            take ("fx_" + n + "_help_pads_ko.png", [] (Shot& s) { s.fxTip = "fx pads", s.korean = true; });
            take ("fx_" + n + "_midi.png", [] (Shot& s) { s.fxMidi = true; });
            take ("fx_" + n + "_overlap.png", [] (Shot& s) { s.fxNote = 56; });  // G#2: pads 5 on play slices too (red marks)
            take ("fx_" + n + "_overlap_rows2.png", [] (Shot& s) { s.fxNote = 56, s.fxTwoRows = true; });
            take ("fx_" + n + "_settings.png", [] (Shot& s) { s.settings = true; });
            take ("fx_" + n + "_settings_overlap.png", [] (Shot& s) { s.settings = true, s.fxNote = 56; });
            take ("fx_" + n + "_settings_night_ko.png", [] (Shot& s) { s.settings = true, s.night = true, s.korean = true; });
            take ("fx_" + n + "_sound_tab.png", [] (Shot& s) { s.fx = false; });
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "header")
    {
        // flipper_snapshot <out> [scale] header: the header row alone in each skin, the plugin and the standalone app,
        // with the meter showing levels (0.6.4: the meter, the pond and the keys at the right edge)
        const char* names[] { "clean", "grey", "black", "purple" };
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
            for (bool standalone : { false, true })
            {
                Shot sh;
                sh.engine = e;
                sh.scale = scale;
                sh.meterLevels = true;
                sh.standalone = standalone;
                const auto img = shoot (sh);
                const int h = juce::roundToInt (60.0f * scale);
                save (img.getClippedImage ({ 0, 0, img.getWidth(), std::min (h, img.getHeight()) }),
                      outDir.getChildFile (juce::String ("header_") + names[e] + (standalone ? "_standalone" : "_plugin") + ".png"));
            }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "drum")
    {
        // flipper_snapshot <out> [scale] drum (the drum branch): the drum screen in each skin, en and ko, a kit of 12 and
        // an empty one
        const char* names[] { "clean", "grey", "black", "purple" };
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
            for (bool korean : { false, true })
            {
                Shot sh;
                sh.engine = e;
                sh.scale = scale;
                sh.korean = korean;
                sh.drumCells = 12;
                save (shoot (sh), outDir.getChildFile (juce::String ("drum_") + names[e] + (korean ? "_ko" : "_en") + ".png"));
            }
        Shot empty;
        empty.scale = scale;
        empty.drumCells = 0;
        save (shoot (empty), outDir.getChildFile ("drum_clean_empty.png"));
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "start")
    {
        // flipper_snapshot <out> [scale] start (the drum branch): an empty flipper's two choices in each skin, en and ko
        const char* names[] { "clean", "grey", "black", "purple" };
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
            for (bool korean : { false, true })
            {
                Shot sh;
                sh.engine = e;
                sh.scale = scale;
                sh.korean = korean;
                sh.sample = false;
                save (shoot (sh), outDir.getChildFile (juce::String ("start_") + names[e] + (korean ? "_ko" : "_en") + ".png"));
            }
        Shot midi;  // the settings' MIDI rows: the zones, channel 10, the new flipper's placement
        midi.scale = scale;
        midi.korean = true;
        midi.settings = midi.settingsMidi = true;
        save (shoot (midi), outDir.getChildFile ("start_settings_midi_ko.png"));
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "deck")
    {
        // flipper_snapshot <out> [scale] deck (0.6.2): the fx screen's deck of the deck page round 2, each skin at 33 1/3
        // (Korean, day, 1/8 pressed), and black at 45, at 78 and held (판 잡기) while it plays
        const char* names[] { "clean", "grey", "black", "purple" };
        outDir.createDirectory();
        auto take = [&] (const juce::String& file, int e, auto&& change) {
            Shot s;
            s.engine = e;
            s.scale = scale;
            s.fx = true;
            s.korean = true;
            s.recTurns = 0.05;
            change (s);
            save (shoot (s), outDir.getChildFile (file));
        };
        for (int e = 0; e < 4; ++e)
            take (juce::String ("deck_") + names[e] + "_33.png", e, [] (Shot&) {});
        // (the clean engine plays the sample as it is: the record speeds are the machines'; black shows them)
        take ("deck_black_45.png", 2, [] (Shot& s) { s.recordSpeed = 1; });
        take ("deck_black_78.png", 2, [] (Shot& s) { s.recordSpeed = 2; });
        take ("deck_black_held.png", 2, [] (Shot& s) { s.recPlayBlocks = 40, s.recHold = true, s.recTurns = -1.0; });
        // (0.6.3) the strips held (repeat at 1/16, the filter's low-pass a third closed), let go a quarter second ago (the
        // light half faded), the gesture's drawer open; English too
        for (int e = 0; e < 4; ++e)
        {
            take (juce::String ("deck_") + names[e] + "_strips.png", e, [] (Shot& s) { s.fxPressed = 1u << 13, s.stripRepeat = 0.64f, s.stripFilter = 0.33f; });
            take (juce::String ("deck_") + names[e] + "_strips_fading.png", e, [] (Shot& s) {
                s.fxPressed = 0, s.stripRepeat = 0.36f, s.stripFilter = 0.8f, s.stripReleased = 0.25;
            });
            take (juce::String ("deck_") + names[e] + "_drawer_en.png", e, [] (Shot& s) { s.fxPressed = 0, s.gestureDrawer = true, s.korean = false; });
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "record")
    {
        // flipper_snapshot <out> [scale] record [part of a name] (0.5.0 step 6): the record row in each skin, by day and
        // by night, in English and Korean: at rest (the scratch hint), playing (the platter turned, the fader part
        // open), held (the hand's ring), its MIDI (badges: the platter's sources, its hold, the fader), being learned,
        // its learn menu, the help tips of the platter and the fader, the fader reversed, the settings' record rows and
        // MIDI list, at 75 and 150 %
        using T = flipperplug::midi::Target;
        const char* names[] { "clean", "grey", "black", "purple" };
        const juce::String only = argc > 4 ? juce::String (argv[4]) : juce::String();
        const bool display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr;
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
        {
            const juce::String n (names[e]);
            auto take = [&, e] (const juce::String& file, auto&& change) {
                if (only.isNotEmpty() && ! file.contains (only))
                    return;
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.fx = true;
                s.fxPressed = 0;
                change (s);
                save (shoot (s), outDir.getChildFile (file));
            };
            for (bool night : { false, true })
                for (bool korean : { false, true })
                {
                    const juce::String l = juce::String (night ? "_night" : "_day") + (korean ? "_ko" : "_en");
                    take ("rec_" + n + "_rest" + l + ".png", [=] (Shot& s) { s.night = night, s.korean = korean; });
                    take ("rec_" + n + "_playing" + l + ".png", [=] (Shot& s) {
                        s.night = night, s.korean = korean, s.recPlayBlocks = 60, s.recFader = 0.74f, s.recStart = 2, s.recNeedle = 0.08;
                    });
                }
            take ("rec_" + n + "_held.png", [] (Shot& s) { s.recHeld = true, s.recNeedle = 0.35, s.recTurns = 0.3; });
            take ("rec_" + n + "_smooth_reversed.png", [] (Shot& s) { s.recReverse = true, s.recFader = 0.3f, s.recCurve = 0.0f, s.recHint = false; });
            take ("rec_" + n + "_midi.png", [] (Shot& s) { s.recMidi = true, s.recHint = false; });
            take ("rec_" + n + "_midi_ko.png", [] (Shot& s) { s.recMidi = true, s.korean = true, s.recHint = false; });
            take ("rec_" + n + "_learning.png", [] (Shot& s) { s.recMidi = true, s.learning = T::platter, s.recHint = false; });
            take ("rec_" + n + "_help_platter.png", [] (Shot& s) { s.fxTip = "platter"; });
            take ("rec_" + n + "_help_fader_ko.png", [] (Shot& s) { s.fxTip = "fader", s.korean = true; });
            take ("rec_" + n + "_help_daw.png", [] (Shot& s) { s.fxTip = "record with DAW"; });
            take ("rec_" + n + "_settings.png", [] (Shot& s) { s.settings = true, s.settingsRecord = true; });
            take ("rec_" + n + "_settings_ko.png", [] (Shot& s) { s.settings = true, s.settingsRecord = true, s.korean = true; });
            take ("rec_" + n + "_settings_midi.png", [] (Shot& s) { s.recMidi = true, s.settings = true, s.settingsMidi = true; });
            take ("rec_" + n + "_settings_midi_ko_night.png", [] (Shot& s) { s.recMidi = true, s.settings = true, s.settingsMidi = true, s.korean = true, s.night = true; });
            take ("rec_" + n + "_standalone.png", [] (Shot& s) { s.standalone = true; });
            take ("rec_" + n + "_75.png", [] (Shot& s) { s.scale = 0.75f, s.recPlayBlocks = 30; });
            take ("rec_" + n + "_150_ko.png", [] (Shot& s) { s.scale = 1.5f, s.korean = true, s.recPlayBlocks = 30; });
            take ("rec_" + n + "_rows2.png", [] (Shot& s) { s.fxTwoRows = true, s.fxPressed = 1u << 9; });
            take ("rec_" + n + "_toprow_pressed.png", [] (Shot& s) { s.fxPressed = 1u << 0 | 1u << 12; });
            if (display)
                take ("rec_" + n + "_menu.png", [] (Shot& s) { s.recMidi = true, s.learnMenu = T::platter, s.recHint = false; });
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "scratch")
    {
        // flipper_snapshot <out> [scale] scratch [part of a name] (0.5.0 step 7): scratch patterns in each skin. Play as
        // scratch on the sound screen (en, ko) and its help; the FX screen by day and night, en and ko, pad 3 scratching
        // a flare; the platter and the fader through one flare (eight pictures an 8th of a cycle apart) and a
        // transformer; pad 2 on its own pattern (crab, named on the pad); the picker's help tip; its menu and a pad's
        // (with a display); the fader reversed; 75 and 150 %; pads and melody mode (the play row at its fullest)
        const char* names[] { "clean", "grey", "black", "purple" };
        const juce::String only = argc > 4 ? juce::String (argv[4]) : juce::String();
        const bool display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr;
        constexpr int flare = 5, transformer = 4, crab = 7;
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
        {
            const juce::String n (names[e]);
            auto take = [&, e] (const juce::String& file, auto&& change) {
                if (only.isNotEmpty() && ! file.contains (only))
                    return;
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.fx = true;
                s.fxPressed = 0;
                s.recHint = false;
                s.scratch = true;
                s.pads = 16;
                s.pattern = flare;
                s.padPattern = crab;
                change (s);
                save (shoot (s), outDir.getChildFile (file));
            };
            for (bool korean : { false, true })
                take ("scr_" + n + "_sound" + (korean ? "_ko" : "_en") + ".png", [=] (Shot& s) { s.fx = false, s.korean = korean; });
            take ("scr_" + n + "_help_playas_ko.png", [] (Shot& s) { s.fx = false, s.korean = true, s.help = true, s.tip = FlipperView::Tip::playAs; });
            for (bool night : { false, true })
                for (bool korean : { false, true })
                    take ("scr_" + n + (night ? "_night" : "_day") + (korean ? "_ko" : "_en") + ".png",
                          [=] (Shot& s) { s.night = night, s.korean = korean, s.scratchFrames = 4400; });
            for (int k = 0; k < 8; ++k)
                take ("scr_" + n + "_seq" + juce::String (k) + ".png", [k] (Shot& s) { s.scratchFrames = 600 + 3000 * k; });
            take ("scr_" + n + "_transformer.png", [] (Shot& s) { s.pattern = transformer, s.patternLength = 2, s.scratchFrames = 9000; });
            take ("scr_" + n + "_help_pattern.png", [] (Shot& s) { s.fxTip = "record pattern"; });
            take ("scr_" + n + "_help_pattern_ko.png", [] (Shot& s) { s.fxTip = "record pattern", s.korean = true; });
            take ("scr_" + n + "_reversed.png", [] (Shot& s) { s.recReverse = true, s.scratchFrames = 4400; });
            take ("scr_" + n + "_pads_mode.png", [] (Shot& s) { s.scratch = false, s.padPattern = -1; });
            for (bool korean : { false, true })  // the play row at its fullest: three ways to play, the scale and the root
                take ("scr_" + n + "_melody" + (korean ? "_ko" : "_en") + ".png",
                      [=] (Shot& s) { s.fx = false, s.scratch = false, s.padPattern = -1, s.scene = Scene::keys, s.korean = korean; });
            take ("scr_" + n + "_75.png", [] (Shot& s) { s.scale = 0.75f, s.scratchFrames = 4400; });
            take ("scr_" + n + "_150_ko.png", [] (Shot& s) { s.scale = 1.5f, s.korean = true, s.scratchFrames = 4400; });
            if (display)
            {
                take ("scr_" + n + "_menu_pattern.png", [] (Shot& s) { s.menu = FlipperView::Menu::pattern; });
                take ("scr_" + n + "_menu_pad_ko.png", [] (Shot& s) { s.menu = FlipperView::Menu::padPattern, s.korean = true; });
            }
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "midi")
    {
        // flipper_snapshot <out> [scale] midi [part of a name] (0.5.0): each skin by day, the drawer's start and end
        // moved (the trimmed tail hatched) with MIDI badges, a knob being learned, the learn menu, and the settings with
        // the MIDI list, in English and Korean
        using T = flipperplug::midi::Target;
        const char* names[] { "clean", "grey", "black", "purple" };
        const juce::String only = argc > 4 ? juce::String (argv[4]) : juce::String();
        const bool display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr;
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
        {
            const juce::String n (names[e]);
            auto take = [&, e] (const juce::String& file, auto&& change) {
                if (only.isNotEmpty() && ! file.contains (only))
                    return;
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.trims = true;
                s.midi = true;
                change (s);
                save (shoot (s), outDir.getChildFile (file));
            };
            for (bool korean : { false, true })
            {
                const juce::String l = korean ? "_ko" : "_en";
                take ("midi_" + n + "_screen" + l + ".png", [=] (Shot& s) { s.korean = korean; });
                take ("midi_" + n + "_learning" + l + ".png", [=] (Shot& s) { s.korean = korean, s.learning = T::fadeIn; });
                take ("midi_" + n + "_settings" + l + ".png", [=] (Shot& s) { s.korean = korean, s.settings = true; });
                take ("midi_" + n + "_settings_end" + l + ".png", [=] (Shot& s) { s.korean = korean, s.settings = true, s.settingsEnd = true; });
                take ("midi_" + n + "_settings_midi" + l + ".png", [=] (Shot& s) { s.korean = korean, s.settings = true, s.settingsMidi = true; });
                if (display)
                    take ("midi_" + n + "_menu" + l + ".png", [=] (Shot& s) { s.korean = korean, s.learnMenu = T::sliceEnd; });
            }
            take ("midi_" + n + "_learning_key.png", [] (Shot& s) { s.learning = T::panic; });
            take ("midi_" + n + "_settings_end_night.png", [] (Shot& s) { s.settings = true, s.settingsEnd = true, s.night = true; });
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "dice")
    {
        // flipper_snapshot <out> [scale] dice [part of a name] (0.5.0): the die in each skin, by day and by night, in
        // English and Korean: at rest after a roll (two pips), dragged (four pips, its chaos tip), tumbling with the
        // pads' sweep, six pips, its learn menu (the roll and the chaos) and its chaos being learned (badges on)
        using T = flipperplug::midi::Target;
        const char* names[] { "clean", "grey", "black", "purple" };
        const juce::String only = argc > 4 ? juce::String (argv[4]) : juce::String();
        const bool display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr;
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
        {
            const juce::String n (names[e]);
            auto take = [&, e] (const juce::String& file, auto&& change) {
                if (only.isNotEmpty() && ! file.contains (only))
                    return;
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.rolled = true;
                s.chaos = 0.2;
                change (s);
                save (shoot (s), outDir.getChildFile (file));
            };
            for (bool night : { false, true })
                for (bool korean : { false, true })
                {
                    const juce::String l = juce::String (night ? "_night" : "_day") + (korean ? "_ko" : "_en");
                    take ("dice_" + n + "_rest" + l + ".png", [=] (Shot& s) { s.night = night, s.korean = korean; });
                    take ("dice_" + n + "_drag" + l + ".png", [=] (Shot& s) { s.night = night, s.korean = korean, s.chaos = 0.6, s.diceDrag = true; });
                }
            for (int ms : { 140, 330 })
                take ("dice_" + n + "_roll_" + juce::String (ms) + ".png", [=] (Shot& s) { s.rollMs = ms; });
            take ("dice_" + n + "_six_night_ko.png", [] (Shot& s) { s.chaos = 1.0, s.night = true, s.korean = true; });
            for (bool korean : { false, true })
            {
                const juce::String l = korean ? "_ko" : "_en";
                take ("dice_" + n + "_learning" + l + ".png", [=] (Shot& s) { s.korean = korean, s.midi = true, s.learning = T::chaos; });
                if (display)
                    take ("dice_" + n + "_menu" + l + ".png", [=] (Shot& s) { s.korean = korean, s.midi = true, s.learnMenu = T::dice; });
            }
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "chopmidi")
    {
        // flipper_snapshot <out> [scale] chopmidi [part of a name] (0.5.0): the chop to MIDI key in the play row of
        // each skin, by day and by night, in English and Korean; held down, off (no sample), in melody mode, its help
        // tip, and the menu a click opens (the tip and the save)
        const char* names[] { "clean", "grey", "black", "purple" };
        const juce::String only = argc > 4 ? juce::String (argv[4]) : juce::String();
        const bool display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr;
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
        {
            const juce::String n (names[e]);
            auto take = [&, e] (const juce::String& file, auto&& change) {
                if (only.isNotEmpty() && ! file.contains (only))
                    return;
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.trims = true;
                change (s);
                save (shoot (s), outDir.getChildFile (file));
            };
            for (bool night : { false, true })
                for (bool korean : { false, true })
                {
                    const juce::String l = juce::String (night ? "_night" : "_day") + (korean ? "_ko" : "_en");
                    take ("chopmidi_" + n + l + ".png", [=] (Shot& s) { s.night = night, s.korean = korean; });
                    if (display)
                        take ("chopmidi_" + n + "_menu" + l + ".png",
                              [=] (Shot& s) { s.night = night, s.korean = korean, s.menu = FlipperView::Menu::chopMidi; });
                }
            take ("chopmidi_" + n + "_pressed.png", [] (Shot& s) { s.clipPressed = true; });
            take ("chopmidi_" + n + "_pressed_night.png", [] (Shot& s) { s.clipPressed = true, s.night = true; });
            take ("chopmidi_" + n + "_off.png", [] (Shot& s) { s.sample = false; });
            take ("chopmidi_" + n + "_off_night_ko.png", [] (Shot& s) { s.sample = false, s.night = true, s.korean = true; });
            take ("chopmidi_" + n + "_keys_ko.png", [] (Shot& s) { s.scene = Scene::keys, s.pads = 16, s.korean = true; });
            for (bool korean : { false, true })
                take ("chopmidi_" + n + "_help" + (korean ? "_ko" : "_en") + ".png", [=] (Shot& s) { s.korean = korean, s.clipHelp = true; });
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "key")
    {
        // flipper_snapshot <out> [scale] key [part of a name] (0.5.0): the key chip in the sample row of each skin, by day
        // and by night, in English and Korean (the chord 22 cents flat, the key knob 2 down: "Am → Gm −22 c"); the key
        // knob at 0, a key set by hand, being found, no sample; the menu a click opens; the chip's help tip and the
        // engine's (the bold words in every skin), at 75 and 150 % too
        const char* names[] { "clean", "grey", "black", "purple" };
        const juce::String only = argc > 4 ? juce::String (argv[4]) : juce::String();
        const bool display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr;
        outDir.createDirectory();
        for (int e = 0; e < 4; ++e)
        {
            const juce::String n (names[e]);
            auto take = [&, e] (const juce::String& file, auto&& change) {
                if (only.isNotEmpty() && ! file.contains (only))
                    return;
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.loopCents = -22.0;
                change (s);
                save (shoot (s), outDir.getChildFile (file));
            };
            for (bool night : { false, true })
                for (bool korean : { false, true })
                {
                    const juce::String l = juce::String (night ? "_night" : "_day") + (korean ? "_ko" : "_en");
                    take ("key_" + n + l + ".png", [=] (Shot& s) { s.night = night, s.korean = korean; });
                    take ("key_" + n + "_help" + l + ".png", [=] (Shot& s) { s.night = night, s.korean = korean, s.keyHelp = true; });
                    take ("key_" + n + "_tip" + l + ".png",
                          [=] (Shot& s) { s.night = night, s.korean = korean, s.help = true, s.tip = FlipperView::Tip::engine; });
                    if (display)
                    {
                        take ("key_" + n + "_menu" + l + ".png", [=] (Shot& s) { s.night = night, s.korean = korean, s.menu = FlipperView::Menu::key; });
                        take ("key_" + n + "_byhand" + l + ".png", [=] (Shot& s) { s.night = night, s.korean = korean, s.menu = FlipperView::Menu::keyHand, s.keyPick = 5 + 12; });
                    }
                }
            take ("key_" + n + "_zero.png", [] (Shot& s) { s.key = 0; });
            take ("key_" + n + "_hand.png", [] (Shot& s) { s.keyPick = 5 + 12; });
            take ("key_" + n + "_hand_night_ko.png", [] (Shot& s) { s.keyPick = 5 + 12, s.night = true, s.korean = true; });
            take ("key_" + n + "_waiting.png", [] (Shot& s) { s.keyWaiting = true; });
            take ("key_" + n + "_empty.png", [] (Shot& s) { s.sample = false; });
            take ("key_" + n + "_empty_night_ko.png", [] (Shot& s) { s.sample = false, s.night = true, s.korean = true; });
            take ("key_" + n + "_longest_ko.png", [] (Shot& s) { s.longValues = true, s.korean = true; });
            for (float z : { 0.75f, 1.5f })
                take ("key_" + n + "_zoom" + juce::String (juce::roundToInt (z * 100.0f)) + "_ko.png",
                      [z] (Shot& s) { s.uiScale = z, s.korean = true, s.keyPick = 1 + 12; });
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "options")
    {
        // flipper_snapshot <out> [scale] options: the engine list open on each machine with each of its choices
        // (black's four filters, purple's three clarities, grey's drive), by day and by night, in English and Korean
        const char* names[] { "clean", "grey", "black", "purple" };
        outDir.createDirectory();
        for (int e = 1; e < 4; ++e)
            for (int choice = 0; choice < (e == 2 ? 4 : e == 3 ? 3 : 1); ++choice)
                for (bool night : { false, true })
                    for (bool korean : { false, true })
                    {
                        Shot s;
                        s.engine = e;
                        s.scale = scale;
                        s.engineList = true;
                        s.night = night;
                        s.korean = korean;
                        s.filter = e == 2 ? choice : 0;
                        s.clarity = e == 3 ? choice : 1;
                        s.drive = night ? -6.5f : 3.0f;
                        save (shoot (s), outDir.getChildFile (juce::String ("options_") + names[e] + "_" + juce::String (choice)
                                                              + (night ? "_night" : "_day") + (korean ? "_ko" : "_en") + ".png"));
                    }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "speed")
    {
        // flipper_snapshot <out> [scale] speed: the record speed (0.5.0) under each machine in the engine list, at
        // each speed, by day in English and by night in Korean, at 75 and 150 %; its help tip in each machine's skin,
        // in both languages
        const char* names[] { "clean", "grey", "black", "purple" };
        outDir.createDirectory();
        for (int e = 1; e < 4; ++e)
        {
            for (int sp = 0; sp < 3; ++sp)
                for (bool nightKo : { false, true })
                {
                    Shot s;
                    s.engine = e;
                    s.scale = scale;
                    s.engineList = true;
                    s.night = s.korean = nightKo;
                    s.recordSpeed = sp;
                    s.filter = e == 2 ? 1 : 0;
                    save (shoot (s), outDir.getChildFile (juce::String ("speed_") + names[e] + "_" + juce::String (sp)
                                                          + (nightKo ? "_night_ko" : "_day_en") + ".png"));
                }
            for (bool korean : { false, true })
            {
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.engineList = true;
                s.korean = korean;
                s.recordSpeed = 1;
                s.speedHelp = true;
                save (shoot (s), outDir.getChildFile (juce::String ("speed_") + names[e] + "_help" + (korean ? "_ko" : "_en") + ".png"));
            }
            for (float z : { 0.75f, 1.5f })
            {
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.engineList = true;
                s.korean = true;
                s.recordSpeed = 2;
                s.uiScale = z;
                save (shoot (s), outDir.getChildFile (juce::String ("speed_") + names[e] + "_zoom" + juce::String (juce::roundToInt (z * 100.0f)) + "_ko.png"));
            }
            // the settings' "always clean" skin: the machine's options in the clean look
            const bool follows = flipperplug::UserSettings::getBool ("skinFollowsEngine", true);
            flipperplug::UserSettings::setBool ("skinFollowsEngine", false);
            for (bool korean : { false, true })
            {
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.engineList = true;
                s.korean = korean;
                s.recordSpeed = 1;
                save (shoot (s), outDir.getChildFile (juce::String ("speed_") + names[e] + "_clean_look" + (korean ? "_ko" : "_en") + ".png"));
            }
            flipperplug::UserSettings::setBool ("skinFollowsEngine", follows);
        }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "melody")
    {
        // flipper_snapshot <out> [scale] melody: black's melody pitch (0.5.0) beside the record speed in the engine list,
        // each choice by day in English and by night in Korean, 75 and 150 %, its help tip in both languages, the
        // "always clean" look; grey's and purple's lists at the width it gives them
        outDir.createDirectory();
        for (int m = 0; m < 3; ++m)
            for (int look = 0; look < 4; ++look)
            {
                Shot s;
                s.engine = 2;
                s.scale = scale;
                s.engineList = true;
                s.night = look & 1;
                s.korean = (look & 2) != 0;
                s.melody = m;
                s.filter = 1;
                save (shoot (s), outDir.getChildFile ("melody_black_" + juce::String (m) + (s.night ? "_night" : "_day") + (s.korean ? "_ko" : "_en") + ".png"));
            }
        for (bool korean : { false, true })
        {
            Shot s;
            s.engine = 2;
            s.scale = scale;
            s.engineList = true;
            s.korean = korean;
            s.melody = 2;
            s.melodyHelp = true;
            save (shoot (s), outDir.getChildFile (juce::String ("melody_black_help") + (korean ? "_ko" : "_en") + ".png"));
        }
        for (float z : { 0.75f, 1.5f })
            for (bool korean : { false, true })
            {
                Shot s;
                s.engine = 2;
                s.scale = scale;
                s.engineList = true;
                s.korean = korean;
                s.melody = 1;
                s.uiScale = z;
                save (shoot (s), outDir.getChildFile ("melody_black_zoom" + juce::String (juce::roundToInt (z * 100.0f)) + (korean ? "_ko" : "_en") + ".png"));
            }
        const bool follows = flipperplug::UserSettings::getBool ("skinFollowsEngine", true);
        flipperplug::UserSettings::setBool ("skinFollowsEngine", false);
        for (bool korean : { false, true })
        {
            Shot s;
            s.engine = 2;
            s.scale = scale;
            s.engineList = true;
            s.korean = korean;
            s.melody = 2;
            save (shoot (s), outDir.getChildFile (juce::String ("melody_black_clean_look") + (korean ? "_ko" : "_en") + ".png"));
        }
        flipperplug::UserSettings::setBool ("skinFollowsEngine", follows);
        for (int e : { 1, 3 })
            for (bool korean : { false, true })
            {
                Shot s;
                s.engine = e;
                s.scale = scale;
                s.engineList = true;
                s.korean = korean;
                save (shoot (s), outDir.getChildFile (juce::String ("melody_") + (e == 1 ? "grey" : "purple") + (korean ? "_ko" : "_en") + ".png"));
            }
        return 0;
    }
    if (argc > 3 && juce::String (argv[3]) == "layout")
    {
        // flipper_snapshot <out> 1 layout [standalone] [ko] [grey | black | purple]: the bounds of every control in
        // the mock's first picture (32_keep_en), or in the standalone app's, or in an engine's skin
        dumpLayout = true;
        Shot s;
        for (int i = 4; i < argc; ++i)
        {
            const juce::String a (argv[i]);
            s.standalone = s.standalone || a == "standalone";
            s.korean = s.korean || a == "ko";
            s.engine = a == "grey" ? 1 : a == "black" ? 2 : a == "purple" ? 3 : s.engine;
        }
        shoot (s);
        return 0;
    }
    partsPreview::render (outDir.getChildFile ("parts"), scale);  // the pads, the waveform and the pond, alone
    if (argc > 3 && juce::String (argv[3]) == "parts")
        return 0;
    save (render (false, false, true, scale), outDir.getChildFile ("day_en.png"));
    save (render (true, false, true, scale), outDir.getChildFile ("night_en.png"));
    save (render (false, true, true, scale), outDir.getChildFile ("day_ko.png"));
    save (render (false, false, false, scale), outDir.getChildFile ("empty.png"));
    save (render (false, false, true, scale, Scene::keys), outDir.getChildFile ("keys_en.png"));
    save (render (false, true, true, scale, Scene::keys), outDir.getChildFile ("keys_ko.png"));
    save (render (false, false, true, scale, Scene::lazy), outDir.getChildFile ("lazy_en.png"));
    save (render (false, true, true, scale, Scene::lazy), outDir.getChildFile ("lazy_ko.png"));
    save (render (false, false, true, scale, Scene::grid16), outDir.getChildFile ("grid16_en.png"));
    save (render (true, true, true, scale, Scene::many), outDir.getChildFile ("many_night_ko.png"));
    save (render (false, false, true, scale, Scene::zoomed), outDir.getChildFile ("zoomed_en.png"));
    save (render (true, false, true, scale, Scene::zoomed), outDir.getChildFile ("zoomed_night_en.png"));
    shots (outDir, scale);
    for (bool night : { false, true })
        for (bool korean : { false, true })
            save (renderGallery (night, korean, scale),
                  outDir.getChildFile (juce::String ("gallery_") + (night ? "night" : "day") + (korean ? "_ko" : "_en") + ".png"));
    save (renderGallery (false, false, 2.0f * scale), outDir.getChildFile ("gallery_day_en_2x.png"));
    save (renderGallery (false, true, 2.0f * scale), outDir.getChildFile ("gallery_day_ko_2x.png"));
    return 0;
}
