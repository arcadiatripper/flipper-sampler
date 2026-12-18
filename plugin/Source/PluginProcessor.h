// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The plugin: one sample, chopped by markers into up to 64 slices (slice 1 = C3 by default, set in the settings).
// The sound is flipper::Engine (engine/); this class maps parameters, MIDI, the chop and the plugin state onto it.
//
// Parameters are the whole sample's: tempo, loop / one-shot, drum switch, and how every slice plays it (engine
// stretch / classic, key, cents, speed, sync, mono / poly, hold / trigger), plus keys mode (one slice across the
// keyboard, chromatic or along a scale). The chop (markers, range, each slice's tune, reverse, level, attack and
// release) is plugin state, not parameters: it is saved with the project and undone like a knob move. The sample
// itself is stored in the state as FLAC.
//   hold     a slice plays while the note is held, up to the next marker
//   trigger  a slice plays to the next marker, whatever the note length
// Skip: a part of the sample (from a skipped marker to the next marker) that is not a slice; the pads after it move
// up. The sample is never changed.
// Lazy chop: arm a session, then start it from pad 1. The range plays from its start and cuts use the scan position.
// MIDI notes and screen pads support cutting, auditioning slices, and returning to the last cut.
// Previously, every hit (a MIDI note, a pad on the
// screen) drops a marker where the playback is (snapped to the hit it most likely meant when snap is on). The taps
// setting (this computer's): any pad or key, or only the lit pad, the next slice's, as on a hardware sampler (pads
// mode; melody mode takes any key).
// Start and end (0.5.0): each slice's start and end move by ms from where the chop put them (Chop.h); the voices play
// the moved part (hold stops at the new end, a whole slice runs to it, the fades sit on the new edges).
// MIDI learn (0.5.0, MidiMap.h, PluginMidi.cpp): a CC or note bound to a control moves it on the audio thread at the
// message's own sample (the sound's parameters and the selected slice's settings), so a bounce is what was played at
// any block size; the screen and the host see the moves a moment later (one undo step per move), and the screen's
// own actions (skip, re-chop, the pages...) run on the message thread.
// Key detection (0.5.0, flipper/KeyDetect.h, KeyAnalyser.h): the work range's key and tuning are found in the background
// when a sample comes and again 300 ms after the range last moved; a key set by hand (saved with the project and in a
// flip) wins until "detect again". Nothing of it touches the audio thread.
// The effect rack and the fx pads (0.5.0, flipper/Rack.h): one rack after the engine, before the volume. Its big knobs,
// lamps and detail knobs are parameters (fx_*), so the host automates them and MIDI learn moves them at the message's
// own sample; the fx pads are 16 notes (C1 up, settings) or the screen's pills, at the note's own sample too. The rack
// follows the host's beat while it plays, else a beat of its own, so stutters and echoes sit on the grid in a bounce.
// The record (0.5.0 step 6, flipper/Record.h): the work range as a record the engine plays at the platter's speed, in the
// sound's mode and engine, into the rack like the pads. Play, its start and stop times, the hand on it and where the
// hand is, the fader and its curve are parameters (rec_*): the host records and plays them back, and a bounce is what
// was played. "With DAW" (on by default): the record turns while the DAW plays (play on), and each DAW start takes the
// needle back to its cue (a needle drop, or where the hand let go, while the DAW was stopped); play pressed while the
// DAW is stopped plays it on its own until the DAW starts or stops. MIDI moves the platter (an endless knob, a touch
// strip, the pitch wheel, a pad: MidiMap.h) at the message's own sample. The record's parameters and state (the
// needle, the cue, with DAW, the fader's cut-in and reverse) are this track's, saved with the project, not in a flip,
// as the MIDI map.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <bitset>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <flipper/ChopMidi.h>
#include <flipper/Engine.h>
#include <flipper/Keys.h>
#include <flipper/Published.h>
#include <flipper/Rack.h>
#include <flipper/Limiter.h>
#include <flipper/Scratch.h>
#include "Chop.h"
#include "KeyAnalyser.h"
#include "MidiMap.h"
#include "SampleData.h"
#include <flipper/Texture.h>
#include "tripper_History.h"
#include "FlipFile.h"
#include "Recorder.h"
#include "EventLog.h"
#include "FxSlots.h"
#include "DrumKit.h"
#include <map>

namespace flipperplug { class StallWatch; }

class FlipperProcessor final : public juce::AudioProcessor,
                               public juce::ChangeBroadcaster,
                               private juce::AsyncUpdater,
                               private juce::Timer
{
public:
    static constexpr int maxSlices = flipper::Engine::numPads;
    static constexpr int defaultBaseNote = 60;  // C3: slice 1, and the slice as it is in keys mode

    FlipperProcessor();
    ~FlipperProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override { streamReleased = true; lastHostPlaying.store (false, std::memory_order_relaxed); }
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    static BusesProperties outputBuses();
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }
    void setNonRealtime (bool isNonRealtime) noexcept override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return FLIPPER_PRODUCT_NAME; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // (0.7.0 outside review) how long it rings on after its last note: the voices' release, the rack's echo and space,
    // the cells' inserts and the kit's returns (worked out on the message thread, 30 times a second; at most 30 s). A
    // freeze or a render in place keeps that much after the last note (it said 0: a long echo could be cut)
    double getTailLengthSeconds() const override { return tailNow.load (std::memory_order_relaxed); }
    double tailFromSettings() const;  // (message thread; tests)
    // (0.7.5) the cells' release and send values, found once (the tail looked them up by name 30 times a second)
    struct CellTailParams
    {
        std::atomic<float>* release = nullptr;
        std::atomic<float>* send[2] {};
    };
    mutable std::array<CellTailParams, 16> cellTailParams {};
    mutable bool cellTailParamsFound = false;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;
    // undo / redo (gesture based; the chop too). Playing the record is no undo step: play, the hand and the fader
    // (0.6.1: the hold is a press and the screen a view, neither an undo step)
    tripper::History history { *this, { "bypass", "rec_play", "rec_grab", "rec_hand", "rec_fader", "rec_hold", "view", "strip_repeat",
                                        "strip_repeat_rate", "strip_repeat_triplet", "strip_filter", "strip_filter_pos" } };
    tripper::ABCompare ab { history };
    // the flip before "new flip" (its whole state, as a project saves it) and its undo history, for that undo step
    struct BeforeNew
    {
        juce::MemoryBlock state;
        tripper::History::Stacks stacks;
        // (0.7.0 outside review) the samples those steps name (the cells', the sampler's, the kept ones): the state
        // opens as copies with new ids, and the steps before the new flip found none of theirs
        std::map<uint64_t, std::shared_ptr<const flipperplug::SampleData>> kept;
        int serial = 0;
    };
    std::map<int, BeforeNew> beforeNew;  // by serial; a few kept (new flip twice: two undo steps)
    int newFlipSerial = 0;
    void undoNewFlip (int serial);
    std::array<std::atomic<int64_t>, flipperplug::DrumKit::numCells> trimStart {}, trimEnd {};  // (end -1: the whole)
    std::array<std::atomic<float>, flipperplug::DrumKit::numCells> cellNorm {};  // normalize's gain (dB)
    std::array<flipper::fx::Settings, flipperplug::DrumKit::numCells> cellFxDetail {};  // (0.6.4) message thread
    flipper::fx::Settings kitReturnDetail;
    static juce::String fxText (const flipper::fx::Settings&);          // the inserts' and returns' own settings, as text
    static void fxFromText (flipper::fx::Settings&, const juce::String&);
    void publishKitFx();
    std::optional<tripper::History::Scope> trimGesture;
    int trimGestureDepth = 0;
    void resetTrim (int cell)
    {
        trimStart[(size_t) cell] = 0;
        trimEnd[(size_t) cell] = -1;
        cellNorm[(size_t) cell] = 0.0f;
    }
    juce::String kitExtra() const;              // the kit's cells in the undo history: sample id, start, end each
    void restoreKitExtra (const juce::String&);
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    // --- the sample (message thread) -----------------------------------------------------------------------
    void loadFile (const juce::File&);  // in the background; sendChangeMessage() when done or failed
    void loadAudio (flipper::Audio, const juce::String& name);  // generated audio (tests, snapshot), at once
    void clearSample();
    std::shared_ptr<const flipperplug::SampleData> sample() const;  // as heard (0.7.1: the channels picked): played, chopped, drawn
    // (0.7.1, 레네) the sample as stored (saved, kept, truncated), and which of its channels are heard: stereo, left,
    // right, mid or side (one per sample, the sampler's; a new sample starts stereo; projects and flips keep it)
    std::shared_ptr<const flipperplug::SampleData> originalSample() const;
    flipperplug::Channels getChannels() const { return channelsNow; }
    bool canPickChannels() const;                // a sample with two channels
    bool setChannels (flipperplug::Channels);    // message thread; false when it cannot (no sample, a mono one)
    bool isLoading() const { return loading.load(); }
    juce::String lastError() const { return error; }  // English key (i18n), empty = none

    // --- the chop (message thread) -------------------------------------------------------------------------
    const flipperplug::Chop& chop() const { return chopModel; }
    uint32_t chopRevision() const { return revision; }  // changes with every change to the chop
    int sliceCount() const { return chopModel.sliceCount(); }
    std::vector<flipper::slicer::Hit> hitsNow() const;  // the hits at the chop's sensitivity
    // every edit is one undo step; a drag is one step from beginChopGesture to endChopGesture
    void editChop (const std::function<void (flipperplug::Chop&)>&);
    void beginChopGesture();
    void endChopGesture();
    void chopAtHits (double sensitivity);  // markers on the hits (the range's start always gets one)
    void chopEqualParts (int count);
    void reChopGrid();
    void chopAtBeats (double beats);       // a marker every `beats` beats from the range's start (needs a tempo)
    // the dice chop (0.5.0): a roll puts the slices where flipper::dice::choose says, from the sample's hits, the
    // chaos and a seed (none: a new one), keeping the slice count, the locked markers and the skipped parts, every new
    // marker on a zero crossing. One undo step; the chop's method becomes dice (the chop bar's tab stays). False when
    // it cannot roll (canRollDice)
    bool rollDice (std::optional<uint32_t> seed = {});
    bool canRollDice() const;  // a sample, no lazy chop running, at least one slice
    // how wild a roll is, 0..1 (the die's pips: 1 = 0 %, 6 = 100 %); saved with the project and in a flip (a flip from
    // before 0.5.0: 0 %); not an undo step (as the magnet)
    double getChaos() const;
    void setChaos (double, bool undoable = true);
    // chop to MIDI (0.5.0, flipper/ChopMidi.h): the chop as a MIDI clip for a DAW track, slice n on pad 1's note + n - 1,
    // timed as the loop plays now (the sound's mode, speed or key, at the host's tempo); skipped parts stay empty
    bool canChopToMidi() const;  // a sample with slices, no lazy chop running
    flipper::chopmidi::Clip chopClip() const;
    juce::MemoryBlock chopMidi() const;  // the .mid file (empty: nothing to write)
    juce::String chopMidiName() const;   // "<the sample's name> chop", fit for a file name
    juce::File writeChopMidi (const juce::File& folder) const;  // "<name>.mid" in that folder (none: it failed)
    double tempoNow() const;  // the tempo the host (the standalone app: its own) plays at; 0 = none told

    // --- key detection (0.5.0): the range's key, found in the background (KeyAnalyser) ---------------------
    static constexpr int keyDebounceMs = 300;  // a range being moved: analysed this long after its last move
    struct KeyInfo
    {
        enum class Status { none, analysing, known, unknown };  // none: no sample
        Status status = Status::none;
        flipper::keydetect::Result result;  // the detection's last answer (known: its three candidates)
        int pick = -1;                      // a key set by hand: tonic + 12 for minor (-1: none)
        // the key in use: the hand's, else the detection's best (-1: none)
        int key() const { return pick >= 0 ? pick : (result.known ? result.top[0].tonic + (result.top[0].minor ? 12 : 0) : -1); }
    };
    KeyInfo keyInfo() const;     // message thread (a copy of the background's answer)
    uint32_t keySerial() const;  // changes with every new answer, state of the analysis or pick
    // a key set by hand (tonic + 12 for minor; -1: none): saved with the project and in a flip, it wins over the detection
    // until detectKeyAgain (a project or flip from before 0.5.0: none); a new sample clears it. Not an undo step
    int getKeyPick() const;
    void setKeyPick (int key);
    void detectKeyAgain();  // the hand's key goes, the range is analysed afresh at once
    const flipperplug::KeyAnalyser& keyAnalyserForTests() const { return keyAnalyser; }
    void askKeyForTests (int delayMs);  // the range asked again, this long from now (pictures of "…")
    int addMarker (int64_t pos, bool snap);  // returns the marker index (-1 = none added)
    int64_t snapToHit (int64_t pos, int64_t before, int64_t after) const;  // the nearest hit in the window, or pos
    int64_t tapToHit (int64_t pos) const;  // a lazy chop tap: the hit it most likely meant, or pos
    void setSliceSettings (const std::vector<int>& slices, const std::function<void (flipperplug::SliceSettings&)>&);
    void setSliceSettings (const std::vector<int>& slices, const std::function<void (int slice, flipperplug::SliceSettings&)>&);
    flipperplug::SliceSettings sliceSettings (int slice) const;

    // skip (one undo step each). The selection and the keys slice stay on the same parts; a shown (or keys) slice
    // that is skipped keeps its index (the part after it moves up into it, clamped to the slice count).
    void skipSlices (const std::vector<int>& slices);  // these slices become skipped parts
    // a skipped part (by any of its markers) becomes slices again, each marker inside it a slice boundary; returns
    // the first of them (-1 = none)
    int keepPart (int marker);
    bool isSkippedAt (int64_t pos) const { return chopModel.skippedAt (pos); }  // a frame of the sample inside a skipped part

    // brightness 0..1 of each slice (flipperplug::sliceBrightness: low = dark, high = bright; the pad colours),
    // worked out again only when the sample or a slice's frames change
    const std::vector<float>& brightness() const;
    float sliceBrightness (int slice) const;  // 0.5 for none
    // where a slice sits in the range: its middle, 0 (the range's start) .. 1 (its end); 0.5 for none (the pond)
    float slicePlace (int slice) const;

    // lazy chop: plays the range; hits drop markers (one undo step for all of it)
    void startLazyChop();
    void stopLazyChop();
    bool isLazyChopping() const { return lazy.has_value(); }
    double lazyPosition() const;  // sample frames
    enum class LazyMode { oneKey, classic };
    LazyMode getLazyMode() const { return lazyMode; }
    void setLazyMode (LazyMode);
    int lazyNextSlice() const;
    bool lazyPadEnabled (int pad) const;
    int lazyPadOfNote (int note) const;
    int lazyNoteOfPad (int pad) const;

    // --- playing from the UI (message thread) -------------------------------------------------------------
    void padDown (int slice, float velocity);  // the slice as it is (in either mode); a tap while lazy chopping
    void padUp (int slice);
    void noteDown (int note, float velocity);  // a note, played like MIDI (keys mode: a key)
    void noteUp (int note);
    void panic();  // every sound off (5 ms fade)
    flipper::Engine::PadStatus sliceStatus (int slice) const { return engine.status (slice); }
    bool isNoteSounding (int note) const { return engine.isNoteSounding (note); }
    bool isHostPlaying() const { return lastHostPlaying.load (std::memory_order_relaxed); }
    double hostBpm() const { return lastHostBpm.load (std::memory_order_relaxed); }
    flipper::SampleInfo sampleInfo() const;
    bool melodyExact() const { return engine.melodyExact(); }  // black's melody notes at their exact pitch (0.5.0)
    // how black pitches melody notes now (the melody pitch choice, 0.5.0; the grid when the engine's flag is off)
    flipper::machine::Melody melodyPitch() const
    {
        return engine.melodyExact() ? sampleInfo().machine.melody : flipper::machine::Melody::machine;
    }
    bool holdMode() const { return rawPlay->load() < 0.5f; }  // hold (default) or trigger
    bool isStandalone() const { return wrapperType == wrapperType_Standalone; }
    // the last slice a note started while the host was not playing (the screen follows it); the count changes
    // with each one
    uint32_t lastPlayed (int& slice) const;
    // note-ons per slice (the header's pond): counts every voice started on a slice by MIDI, a screen pad or keys
    // mode (the keys slice), not lazy chop taps; any thread, wraps around (compare for a change)
    uint32_t sliceHits (int slice) const;
    float sliceVelocity (int slice) const;  // the velocity of the slice's last note-on (0..1), for the pond

    // --- keys mode ----------------------------------------------------------------------------------------
    // play as: pads, melody (keys mode) or scratch (0.5.0 step 7: scratch mode wins over the keys switch)
    // play mode (0.5.1): one parameter (play_mode) the audio thread reads; the keys and scratch switches from before
    // still set it when they move (a project, automation or MIDI map from before 0.5.1)
    enum PlayMode { padsMode = 0, melodyMode = 1, scratchPlayMode = 2, fxKeysMode = 3 };
    static constexpr int numPlayModes = 4;
    int playMode() const;
    void setPlayMode (int);  // the screen: one undo step, the old switches kept in step
    bool isKeysMode() const { return playMode() == melodyMode; }
    bool isScratchMode() const { return playMode() == scratchPlayMode; }
    bool isFxKeysMode() const { return playMode() == fxKeysMode; }
    bool isFxMode() const { return getFxView(); }  // the fx screen (0.6.1: the screen's own parameter)
    // MIDI's zones (0.6.1): always the same notes, whatever the screen shows
    //   C-2, C#-2   keyswitches: pads, melody (they play nothing; settings: off)
    //   C-1 .. D#0  the scratch zone: note n puts slice n + 1 on the record and scratches it with the pattern picked
    //               while held (settings: off)
    //   C1 .. D#2   the 16 fx pads
    //   C3 and up   the sampler's pads (melody mode: any note not in a zone; settings: "give the zones to melody", then
    //               every note plays melody and the fx pads take channel 16 only)
    static constexpr int numKeyswitches = 2, defaultKeyswitch = 0;
    static constexpr int scratchZoneNote = 12, zoneNotes = 16;
    int getKeyswitchNote() const { return keyswitchNote.load(); }  // 0 (C-2), or -1: off
    void setKeyswitchNote (int);  // 0 and up: on (always at C-2), -1: off
    int keyswitchOf (int note) const;  // the play mode a note switches to (-1: none)
    bool getScratchZone() const { return scratchZone.load(); }
    void setScratchZone (bool);
    bool getMelodyYields() const { return melodyYields.load(); }  // melody mode: the scratch zone plays melody too
    void setMelodyYields (bool);
    // (Flipper 2.0) Melody mode portamento glide time (0..500 ms, saved in project state)
    float getMelodyGlideMs() const { return melodyGlideMs.load (std::memory_order_relaxed); }
    void setMelodyGlideMs (float ms);
    static constexpr const char* melodyEnvelopeEnabledId = "melody_env_on";
    static constexpr std::array<const char*, 4> melodyEnvelopeIds { "melody_env_attack", "melody_env_decay", "melody_env_sustain", "melody_env_release" };
    bool melodyEnvelopeEnabled() const { return rawMelodyEnvOn->load (std::memory_order_relaxed) >= 0.5f; }
    // (Flipper 2.0) Folder hot-swap: step to previous/next sibling audio file in the same folder
    bool canStepSampleInFolder() const;
    bool stepSampleInFolder (int dir);
    bool canStepCellInFolder (int cell) const;
    bool stepCellInFolder (int cell, int dir, std::function<void (const juce::String&)> onError = {}, std::function<void()> onDone = {});
    int scratchSliceOf (int note) const;  // the slice a note of the scratch zone puts on the record (-1: not one)
    // (0.6.1) the pads from C3 on every key (default) or on the white keys only (C3 D3 E3 F3 …: a computer keyboard's
    // keys play them without the black keys between); this track's, saved with the project
    bool getPadWhiteKeys() const { return ! getExtendedChop() && padWhiteKeys.load(); }
    void setPadWhiteKeys (bool);
    int padOfNote (int note) const;  // the pad a note plays in pads mode (-1: none)
    int noteOfPad (int pad) const;   // the note of a pad (slice index)
    // the next note-on received becomes the keyswitches' first note (and plays nothing) (0.5.2)
    void listenKeyswitch (bool);
    bool isListeningKeyswitch() const { return ksListenArmed.load(); }
    int keysSlice() const { return juce::jlimit (0, sliceCapacity() - 1, (int) std::lround (rawKeysPad->load()) - 1); }
    flipper::keys::Scale keysScale() const
    {
        return (flipper::keys::Scale) juce::jlimit (0, flipper::keys::numScales - 1, (int) std::lround (rawScale->load()));
    }
    flipper::keys::Layout keysLayout() const
    {
        return rawLayout->load() >= 0.5f ? flipper::keys::Layout::everyKey : flipper::keys::Layout::whiteKeys;
    }
    // what a note plays: pads mode = the slice (base note + slice index), keys mode = the keys slice at a transpose
    bool mapNote (int note, int& slice, double& transpose) const;
    int keysNoteForStep (int step) const;  // keys mode: the note that plays a step of the scale (the screen keys)

    // --- UI settings stored in the state (not parameters) -------------------------------------------------
    juce::String getLanguage() const;
    void setLanguage (const juce::String&);
    bool getNight() const;
    void setNight (bool);
    float getUiScale() const;  // 0.75 / 1 / 1.25 / 1.5
    void setUiScale (float);
    // how hard a hit plays (settings): always full, soft, as played (the default), hard. Before 0.2.6 velocity was
    // on (as played) or off (always full)
    flipper::VelocityCurve getVelocityCurve() const;
    void setVelocityCurve (flipper::VelocityCurve);
    double getStandaloneBpm() const;  // the tempo sync follows in the standalone app (no host)
    void setStandaloneBpm (double);
    int getBaseNote() const { return getExtendedChop() ? 0 : defaultBaseNote; }
    bool getExtendedChop() const { return extendedChop.load (std::memory_order_relaxed); }
    void setExtendedChop (bool);
    int sliceCapacity() const { return getExtendedChop() ? maxSlices : flipperplug::Chop::standardSlices; }
    void setBaseNote (int);  // (0.6.1: kept for old callers; slice 1 stays on C3)
    int getKeysRoot() const { return keysRoot.load(); }  // melody mode: the key that plays the slice as it is (C3)
    void setKeysRoot (int);
    int getPadsPerPage() const;  // 32 (8 x 4) or 16 (4 x 4)
    void setPadsPerPage (int);
    bool getSnap() const;  // markers snap to hits
    void setSnap (bool);
    bool getDrawerOpen() const;  // 0.2.1's slice settings fold (0.2.2 always shows the drawer; kept for old projects)
    void setDrawerOpen (bool);
    int getPadColours() const;  // 0 = by sound (the slice's brightness, default), 1 = 16 colours
    void setPadColours (int);
    bool getAnimation() const;  // the pond in the header moves (default on)
    void setAnimation (bool);

    // --- flips: the whole flip in one .flip file (FlipFile.h): the sample inside, its chop, every setting of the
    // sound; not the bypass nor this window's settings (language, night, size, pad colours, animation, snap, the
    // base note, the keys' octave, the standalone tempo), which stay with the plugin (message thread) ------------
    // an error is an English key for the screen (i18n); "" = done
    juce::String saveFlip (const juce::File&);
    juce::String openFlip (const juce::File&);  // the undo history starts afresh, as with a project
    // (0.6.4, 레네) a new flip: what a flip holds (the sample, the chop, the slices' and the sound's settings, the effect
    // rack) back to a new flipper's, the start card on screen; this plugin's own settings, the MIDI map and the record
    // stay, as when a flip opens. One undo step: undo brings the flip before back whole, with its own undo history
    void newFlip();

    // --- recording (0.6.4, Recorder.h): a take from the side-chain input or flipper's own output; the take a WAV in
    // Music/flipper/recorded when it ends (finishRecording, message thread), loaded by whoever asked ----------------
    // false: an offline render, busy, or the input asked for and off. where: the take's place, kept from now (0.7.0:
    // -1 the sampler, else that drum cell; switching screens or cells while it records no longer moves it)
    bool armRecording (const flipperplug::Recorder::Setup&, int where = -1);
    int takeGoesTo() const { return takeWhere; }
    flipperplug::Recorder& recorder() { return rec; }
    bool hasSidechain() const;  // the side-chain input is on (the DAW turned it on and sends to it)
    // a finished take written out ("" none, or nothing in it); (0.7.0 sweep) one that could not be written: "", the
    // partial file deleted, error set ("the take could not be saved") and the take's sound in unsaved
    juce::File finishRecording (juce::String* error = nullptr, flipper::Audio* unsaved = nullptr);
    // (0.7.0 outside review) a take that ended: the one written while no window was open (midiTick), or the recorder's
    // now; false when there is none (message thread)
    bool collectTake (juce::File& file, juce::String& error, flipper::Audio& unsaved);
    static juce::File recordFolder();
    void setRecordFolder (const juce::File& f) { recordFolderOverride = f; }  // tests
    juce::String renameFlip (const juce::String& newName);  // the current flip's file; another flip of that name is an error
    bool deleteFlip();  // moves the current flip's file to the Trash; the flip on screen stays, unsaved
    juce::File currentFlip() const { return flipFile; }  // none = not saved as a flip yet
    bool isFlipChanged() const;  // the sound, the chop or the sample differ from the flip as saved or opened
    juce::File flipFolder() const;  // Music/flipper/flips
    void setFlipFolder (const juce::File& f) { flipFolderOverride = f; }  // tests
    juce::File kitFolderForTests() const { return kitFolder(); }
    std::vector<juce::File> flips() const;  // the flips in the folder, A-Z
    static juce::String flipName (const juce::String& typed);  // a name made safe for a file ("" = none left)
    // another flip in the folder with this name, ignoring case (as the disks on macOS and Windows do), not `except`
    juce::File otherFlipNamed (const juce::String& name, const juce::File& except) const;

    // the chop bar's method tab last shown (0 auto, 1 grid, 2 lazy; -1 = none yet, or a new sample since): a reopened
    // editor shows it after hand edits, which leave the chop's own method as manual (UI state, not saved)
    int getChopTab() const { return chopTabShown; }
    void setChopTab (int tab) { chopTabShown = tab; }

    // selection: the slice the panel shows, plus more for editing many at once (UI state)
    int getSelectedSlice() const { return selected; }
    void setSelectedSlice (int slice, bool addToSelection = false);  // add: add it, or take it out when it is in
    void selectRange (int slice);  // every slice from the last one picked on its own (or added) to this one
    void selectAll();
    std::vector<int> selection() const;  // the selected slices (the shown one included), in order
    bool isSelected (int slice) const { return slice >= 0 && slice < maxSlices && selectedSet[(size_t) slice]; }

    // --- a slice's start and end (0.5.0: the drawer's start · end knobs) ---------------------------------------
    // ms from where the chop put the slice's marker, and from where it put the next one (where the slice ended then):
    // + plays on past it, - trims the tail
    double sliceStartMs (int slice) const;
    double sliceEndMs (int slice) const;
    // knob values (ms) for these slices: one undo step (inside a chop gesture: part of it). With the magnet on each
    // lands on the nearest zero crossing; each stays inside its limits (no slice shorter than 5 ms, nothing past the
    // range); the moves go in the order that leaves each one room (to the right: the last slice first). An end at
    // exactly 0 while linked puts the next slice's start back too (a double-click resets both)
    void setSliceStartMs (const std::vector<std::pair<int, double>>&);
    void setSliceEndMs (const std::vector<std::pair<int, double>>&);
    // (0.6.4, 레네: MPC style) the drawer's numbers: where a slice starts and where it stops, in whole frames of the
    // sample's own rate (-1: no such slice). Set exactly (no magnet), each inside its limits as above; one undo step
    // (inside a chop gesture: part of it). The ms offsets stay what is stored and what MIDI moves; a start set further
    // than they reach (±2 s from where the chop put it) moves that place along, as a marker dragged by hand does
    int64_t sliceStartFrame (int slice) const;
    int64_t sliceStopFrame (int slice) const;
    void setSliceStartFrames (const std::vector<std::pair<int, int64_t>>&);
    void setSliceStopFrames (const std::vector<std::pair<int, int64_t>>&);
    // the end knob moves the next slice's start with it (settings, per computer; off by default: this slice only)
    bool getEndLinked() const { return endLinked.load(); }
    void setEndLinked (bool);
    int64_t snapToZero (int64_t pos) const;  // the nearest zero crossing within 10 ms (the magnet), or pos

    // --- MIDI learn (0.5.0, MidiMap.h) ---------------------------------------------------------------------------
    using MidiTarget = flipperplug::midi::Target;
    const flipperplug::midi::Map& midiMap() const { return midiModel; }
    void setMidiMap (const flipperplug::midi::Map&);  // the map in use (saved with the project, not an undo step)
    void learn (MidiTarget);  // the next CC or note binds to it (none: stop learning)
    void learnRow();          // 8 knobs in a row: the next eight knobs turned bind in rowOrder()
    MidiTarget learning() const { return learnTarget; }  // what waits for a message (none: not learning)
    int learningRowStep() const { return learnRowMode ? learnStep : -1; }  // 0..7 while learning a row
    void forget (MidiTarget);
    void setEncoding (MidiTarget, flipperplug::midi::Encoding);  // picked by hand in the list
    void setBindingPickup (MidiTarget, flipperplug::midi::Pickup);
    void setLatch (MidiTarget, bool);  // (0.7.1) a held control's bindings: toggle, else while held
    bool getPickupCatch() const { return pickupCatch.load(); }  // settings (per computer): catch when passing | jump
    void setPickupCatch (bool);
    flipperplug::midi::Row rowOrder() const;  // per computer
    void setRowOrder (const flipperplug::midi::Row&);
    void saveMidiDefault();  // this map is what a new flipper starts with (per computer)
    // the settings' "listen": the next note-on received becomes pad 1's note (and plays nothing)
    void listenBaseNote (bool);
    bool isListeningBaseNote() const { return listenArmed.load(); }
    // a bound note a pad plays too (pads mode: slice 1's note and one up for each slice; the note goes to its control)
    bool noteCollides (int note) const;
    bool anyNoteCollides() const;
    // the screen's own actions a MIDI control asks for (op: Command::Op; value: an index, steps or 0..1); the editor
    // sets it and returns true when it took the action (pages, help, chop by need a screen)
    std::function<bool (MidiTarget, int op, float value)> onMidiCommand;
    void midiTick();  // the message thread's side of MIDI (30 times a second; tests call it)
    void undo();      // the MIDI moves still open close first (one step each)
    void redo();

    // --- the effect rack and the fx pads (0.5.0) ---------------------------------------------------------------
    static constexpr int fxPads = flipper::fx::numPads;  // 16
    static constexpr int defaultFxNote = 36;              // C1: cut, then one note up for each pad
    // the rack's settings as the parameters say now (message thread: the screen; the audio thread uses its own)
    flipper::fx::Settings rackSettings() const;
    // a pad on the screen pressed or let go (message thread; latch: the rack decides what a press does). (0.6.2) pad =
    // its place (FxSlots.h): C1 + pad is its note
    void fxPadDown (int pad);
    void fxPadUp (int pad);
    // (레네, after 0.7.2: "듣기 키") the scratch pattern heard while held: the slice on the platter scratched with the
    // pattern picked (rec_pattern), as a scratch-zone note at a medium velocity would (its 16th, the DAW's tempo)
    void hearPattern (bool down);
    static constexpr float hearVelocity = 0.75f;
    static constexpr int hearId = 2000;  // (the engine's id for it: no MIDI note's)
    static constexpr int hearCode = 100;  // (its code in the screen's fx queue: the pads are 1 .. 16)
    bool isHearing() const { return hearing.load (std::memory_order_relaxed); }
    // bit n: the pad in place n is engaged (held or latched; any thread)
    uint32_t fxPadsLit() const { return fxslots::slotsOfRackBits (rack.padsLit()) | scratchPadsLit.load (std::memory_order_relaxed); }
    // (0.6.3) the touch strips as they play now (their parameters, a note over them): the screen draws this
    struct Strips
    {
        bool repeat = false, triplet = false, filter = false;
        int step = 3;
        float pos = 0.0f;
        bool byNote = false;  // a note holds one of them (the screen lights it at the note's place)
        bool operator== (const Strips&) const = default;
    };
    Strips stripsNow() const;
    bool rackSlotRunning (int slot) const { return rack.slotRunning ((flipper::fx::Slot) slot); }  // the screen's lamps
    // the fx pads' settings (this plugin on this track, saved with the project, not in a flip)
    int getFxNote() const { return fxNote.load(); }  // the zone's first note (repeat 1/2's, after 0.7.3); the 16 pads take it and the 15 above (FxSlots.h)
    void setFxNote (int);  // (0.6.1: kept for old callers; the fx pads stay on C1 .. D#2)
    enum FxKeys { autoKeys, keysOn, keysOff };
    int getFxKeys() const { return fxKeyboard.load (std::memory_order_relaxed); }
    void setFxKeys (int mode);
    int fxKeyboardChannel (bool melody) const
    {
        if (getExtendedChop() || getDrumView() || getFxKeys() == keysOff) return -1;
        return melody && getFxKeys() == autoKeys ? 16 : getFxChannel();
    }
    int getFxChannel() const { return fxChannel.load(); }  // 0 = every channel, 1..16 (melody with the zones given to it: 16)
    void setFxChannel (int);
    bool getFxTwoRows() const;  // the screen: a top row of 16 (false) or two big rows
    void setFxTwoRows (bool);
    bool getFxLatch() const { return fxLatch.load(); }  // a press latches (a second press lets go)
    void setFxLatch (bool);
    int getFxKicksIn() const { return fxKicksIn.load(); }  // a stutter or tape pad starts: 0 at once, 1 on a 16th, 2 on a beat
    void setFxKicksIn (int);
    // the next note-on received becomes the fx pads' first note (and plays nothing)
    void listenFxNote (bool);
    bool isListeningFxNote() const { return fxListenArmed.load(); }
    // the fx pads' notes and the slices' notes overlap (the settings' red mark; a slice's note plays the slice)
    bool fxNotesCollide() const;
    int fxPadOfNote (int note) const;  // the fx pad a note is (-1: none), by note alone
    // the screen's view (this plugin on this track): sound or FX, and the rack slot picked on the FX screen
    bool getFxView() const;
    void setFxView (bool);
    // --- the drum kit (the drum branch: DrumKit.h) ------------------------------------------------------------------
    bool getDrumView() const;  // the third screen (its own parameter, drum_view; the sampler | fx switch stays view)
    void setDrumView (bool);
    flipperplug::DrumKit::Cell cellSettings (int cell) const;  // its parameters now
    void kitPadDown (int cell);  // the screen's cell pressed (message thread)
    void kitPadUp (int cell);
    juce::String loadCell (int cell, const juce::File&);  // "" or an English error key
    // (0.7.0) files into the cells from firstCell on, decoded on a worker thread (a long file froze the window for
    // seconds): each one that reads goes into the next cell on the message thread, one that does not says why
    // (onError) and leaves its cell for the next; onDone after the last
    void loadCellsAsync (const juce::StringArray& files, int firstCell, std::function<void (const juce::String&)> onError,
                         std::function<void()> onDone);
    bool cellLoadsBusy() const { return cellJobs.load() > 0; }  // (tests)
    // (kits) a kit from elsewhere (KitImport: a folder of samples, one WAV of 16 slices, an SFZ) as the cells: read and
    // decoded on the worker, put in on the message thread as one undo step (every cell: the ones it has no sample for
    // empty, the cells' settings at their defaults but for its volume, pan, pitch, choke, start and end). When none of
    // it reads, nothing changes and onDone has the error; notes say what was left out ("name<tab>reason")
    // (entry: a program inside an expansion file, .xpn: taken out into the kits folder's "from expansions" first)
    void importKitAsync (const juce::File&, std::function<void (const juce::String& error, const juce::StringArray& notes)> onDone,
                         const juce::String& entry = {});
    // (kits) the kit for other apps, in a new folder in `into`: "01 kick.wav" ... (24-bit, the cells that hold a sample,
    // numbered by cell) and "16 slices/<name> 16 slices.wav" (16 equal slots, a cue marker at each, empty cells silent;
    // the cells' own files at full velocity). asHeard:
    // each cell rendered alone as it plays (volume, pan, pitch, engine, inserts, fades; the sends only withSends; not
    // the master), else its sample as it is from its start to its end. Rendered on the worker; onDone on the message
    // thread with the folder made, or an error
    bool exportingWavKit() const { return wavKitJobs > 0; }  // message thread, across editor reopens
    void exportKitAsync (const juce::File& into, const juce::String& name, bool asHeard, bool withSends,
                         std::function<void (const juce::String& error, const juce::File& made)> onDone);
    // (0.7.0) a file on its way into this cell (dropped or picked, still being read): the screen says so (message thread)
    bool cellLoading (int cell) const { return cell >= 0 && cell < flipperplug::DrumKit::numCells && cellLoads[(size_t) cell] > 0; }
    // (0.7.0) whether the DAW has this output on (0 = output 1, always); a cell on one that is off plays on output 1
    bool outputOn (int output) const;
    bool kitSoundingForTests() const { return kit.sounding(); }  // (0.7.1) a tail, a voice or the returns still running
    // (0.7.1) an AU: every output looks on (AU knows no off bus: JUCE turns them all on), so a stereo insert in Logic
    // never hears outputs 2 - 16 and flipper cannot tell; the panel says so
    bool outputsUnknown() const { return auForTests || wrapperType == wrapperType_AudioUnit; }
    bool auForTests = false;
    // (0.7.1, 레네's pick) an AU only: whether the user inserted flipper as a multi-output instrument. Off (a new one):
    // every cell plays on output 1 (a stereo insert hears nothing on 2 - 16); on: each cell on its output. This
    // plugin's own (kept in its state, not in a flip); a project from before it with a cell on 2 - 16 opens on
    bool getMultiOut() const { return multiOutNow.load (std::memory_order_relaxed); }
    void setMultiOut (bool on);
    // (0.7.1, 레네) hold to hear: a sample's whole file as it is (from its start, its own speed and pitch, no engine, no fx)
    // while a key is held, on output 1 after the master volume; a short fade at each end; never in an offline render,
    // never into a take. Message thread
    void startPreview (std::shared_ptr<const flipperplug::SampleData>);
    void stopPreview();
    bool previewSounding() const { return previewAudible.load (std::memory_order_relaxed); }  // (tests)
    // (0.7.1) where the preview is in this sample (its frames; the next one it plays), -1 when it does not sound it
    double previewFrame (const flipperplug::SampleData* of) const
    {
        return of != nullptr && previewOutOf.load (std::memory_order_acquire) == of ? previewFrameOut.load (std::memory_order_relaxed) : -1.0;
    }
    // (0.7.1, 레네) high-quality time stretch: a stretched pad's bake made with R3 (on, the default: an old project too)
    // or with the lighter, sooner Signalsmith bake (off). Either way the pad plays live until its bake, then the bake (a
    // bounce: the bake). This plugin's own (kept in its state, not in a flip); a change makes the pads anew
    bool getHighQualityStretch() const { return hqStretchNow.load (std::memory_order_relaxed); }
    // (0.7.1, 레네: the bug report)
    const flipperplug::EventLog& eventsLog() const { return eventLog; }
    flipperplug::EventLog& eventsLog() { return eventLog; }
    // (0.7.1) the open window's stall watch (message thread; nullptr with no window): the places that may take long
    // say where they are (StallWatch::Scope)
    flipperplug::StallWatch* stallWatch = nullptr;
    float cpuPeak() const { return std::max (cpuNow.load (std::memory_order_relaxed), cpuBefore.load (std::memory_order_relaxed)); }
    float engineIndexForReport() const
    {
        if (rawEngineE16 != nullptr && rawEngineE16->load() >= 0.5f)
            return 4.0f;
        return rawEngine != nullptr ? rawEngine->load() : 0.0f;
    }
    juce::ThreadPool& reportJobs() { return reportPool; }
    void setHighQualityStretch (bool on);
    // a cell load's error ("name<tab>reason") in the window's words: "name: reason"
    static juce::String cellErrorText (const juce::String& error, const std::function<juce::String (const juce::String&)>& words)
    {
        return error.containsChar ('\t') ? error.upToFirstOccurrenceOf ("\t", false, false) + ": " + words (error.fromFirstOccurrenceOf ("\t", false, false))
                                          : words (error);
    }
    void loadCellAudio (int cell, flipper::Audio, const juce::String& name);  // (tests)
    void clearCell (int cell);
    // (Flipper 2.0) Per-pad Mute / Solo & 1-click import from current sampler chops
    void setCellMuted (int cell, bool on) { kit.setMuted (cell, on); }
    void setCellSolo (int cell, bool on) { kit.setSolo (cell, on); }
    bool isCellMuted (int cell) const { return kit.isMuted (cell); }
    bool isCellSolo (int cell) const { return kit.isSolo (cell); }
    bool isCellAudible (int cell) const { return kit.isAudible (cell); }
    uint16_t kitMuteBits() const { return kit.muteBits(); }
    uint16_t kitSoloBits() const { return kit.soloBits(); }
    // (Flipper 2.0) Per-cell reverse playback (saved in project state)
    void setCellReverse (int cell, bool on);
    bool isCellReverse (int cell) const { return cell >= 0 && cell < flipperplug::DrumKit::numCells && (cellReverseBits.load (std::memory_order_relaxed) & (1u << cell)) != 0; }
    uint16_t kitReverseBits() const { return cellReverseBits.load (std::memory_order_relaxed); }
    // (0.8.0) Per-cell e16 engine bitmask (keeps cell*_engine at exact 4-choice v0.7.2 host automation spacing)
    void setCellE16 (int cell, bool on);
    bool isCellE16 (int cell) const { return cell >= 0 && cell < flipperplug::DrumKit::numCells && (cellE16Bits.load (std::memory_order_relaxed) & (1u << cell)) != 0; }
    uint16_t kitE16Bits() const { return cellE16Bits.load (std::memory_order_relaxed); }
    int copySamplerChopsToKit();  // copies up to 16 visible sampler chops into drum cells (one undo step)
    // (레네, after 0.7.2: "1번에서 2번으로 드래그해서 옮기려고 하니까 그게 안되네") a cell onto another: its sample and all that
    // is the cell's (start, end, normalize, every cell parameter, its inserts' settings) go there, the two swapped
    // (an empty one: moved); copy: the other gets the same and this one stays. The notes stay with the places. One
    // undo step; false: nothing to do
    bool moveCell (int from, int to, bool copy);
    static constexpr const char* cellParamNames[] { "volume", "pan", "pitch", "engine", "attack", "release", "choke", "output",
                                                    "fx_filter", "fx_punch", "fx_distort", "fx_crush", "fx_tape", "send_echo", "send_space" };
    // (0.6.4, 레네) a cell's start and end: frames of its sample, [start, end), the whole sample when never set. Kept in
    // the kit (project, flip, .flipkit); the sample stays whole. Message thread; a set inside a trim gesture is part of
    // its undo step, else one of its own. A new sample in the cell: the whole of it
    std::pair<int64_t, int64_t> cellTrim (int cell) const;
    void setCellTrim (int cell, int64_t start, int64_t end);
    void beginCellTrimGesture();
    void endCellTrimGesture();
    // truncate: the cell's sample becomes start..end alone (in memory and in what is saved; never the file on disk),
    // start and end its edges again; normalize: the cell's volume so the loudest point from start to end reaches
    // 0 dBFS (the sampler's rule). One undo step each; false: nothing to do
    bool truncateCell (int cell);
    // (0.7.1) the drum screen's picked cells, for MIDI learn's cell controls (the screen says, every tick; message thread)
    void setDrumSelection (uint32_t cells, int shown)
    {
        drumShown = juce::jlimit (0, flipperplug::DrumKit::numCells - 1, shown);
        drumCells = cells | (1u << drumShown.load());
    }
    bool normalizeCell (int cell);
    // (0.6.4, 레네) a cell's inserts' own settings (the slots' types and knobs: the first five slots of a rack's
    // settings; their big knobs are parameters, cell<n>_fx_*), and the kit's echo and space (its returns: echo and
    // space of a rack's settings; the sends are parameters, cell<n>_send_*). Kept in the kit; one undo step a change
    const flipper::fx::Settings& cellFx (int cell) const { return cellFxDetail[(size_t) juce::jlimit (0, flipperplug::DrumKit::numCells - 1, cell)]; }
    void setCellFx (const std::vector<int>& cells, const std::function<void (flipper::fx::Settings&)>&);
    const flipper::fx::Settings& kitReturns() const { return kitReturnDetail; }
    void setKitReturns (const std::function<void (flipper::fx::Settings&)>&);
    static constexpr const char* cellInsertIds[5] { "fx_filter", "fx_punch", "fx_distort", "fx_crush", "fx_tape" };
    float cellNormDb (int cell) const { return cell >= 0 && cell < flipperplug::DrumKit::numCells ? cellNorm[(size_t) cell].load() : 0.0f; }
    static constexpr int64_t minCellFrames = 32;
    std::shared_ptr<const flipperplug::SampleData> cellSample (int cell) const;
    uint32_t cellHits (int cell) const;
    bool kitReady (double seconds) { return kit.waitUntilReady (seconds); }
    flipperplug::DrumKit& kitForTests() { return kit; }
    static juce::String cellParamId (int cell, const char* what);  // "cell3_pan"
    int kitCellOf (int note) const;  // audio thread too
    bool kitHasSample() const;
    size_t keptForTests() const { return keptSamples.size(); }  // (round 2)
    bool kitRanForTests() const { return kitOn; }
    int kitBakesForTests() const { return kit.bakesDoneForTests(); }               // (round 2) the kit rendered the last block
    // Fixed note ranges for the two instruments, plus the configurable Chop shortcuts.
    enum class Zone { keyswitch, scratch, fx, drum, sampler };
    static constexpr int defaultDrumNote = defaultBaseNote;  // C3 in Drum mode
    int getZoneStart (Zone) const;
    void setZoneStart (Zone, int note);
    std::pair<int, int> zoneSpan (Zone) const;
    bool zoneOverlaps (Zone) const;
    // (레네, after 0.7.2: the scratch zone's start on the deck) the zone that a scratch zone from `start` would share
    // notes with (-1: none; the keyswitches, the fx pads, the drum cells, the pads), and the next start from `from`
    // in `dir` (an octave with octave) that shares none (from itself when there is none)
    int scratchZoneBlocker (int start) const;
    int scratchZoneStep (int from, int dir) const;
    int getFxSlot() const;
    void setFxSlot (int);
    // the rack's order (0.6.0): the slots before the master as they run, dragged on the screen (this project's; in a flip's
    // FX section too). One undo step
    std::array<int, flipper::fx::numSlots - 1> getFxOrder() const;
    void setFxOrder (const std::array<int, flipper::fx::numSlots - 1>&);
    // (Flipper 2.0) Dedicated FX Rack Presets (separate from Flip & Drum Kit presets!)
    static juce::File fxPresetsFolder();
    static juce::Array<juce::File> listFxPresets();
    static constexpr int numFactoryFxPresets = 6;
    static const char* factoryFxPresetName (int index);
    bool saveFxPreset (const juce::String& name);
    bool loadFxPreset (const juce::File& file);
    void applyFactoryFxPreset (int index);
    struct FxCategoryPreset
    {
        int id;
        const char* category;
        const char* name;
    };
    static const std::vector<FxCategoryPreset>& fxCategoryPresets();
    void applyFxCategoryPreset (int id);
    bool stepFxPreset (int delta);  // quick prev/next browsing across factory + category + user FX presets
    void resetFxRackToDefault();
    juce::String getFxPresetName() const;
    uint64_t fxParamsHash() const;
    // Shared pure XY FX X-axis -> LP/HP filter position (-1..+1 with symmetric 5% center dead zone)
    static float xyFilterPosFromX (float nx) noexcept
    {
        const float p = (juce::jlimit (0.0f, 1.0f, nx) - 0.5f) * 2.0f;
        const float a = std::abs (p);
        return a < 0.05f ? 0.0f : juce::jlimit (-1.0f, 1.0f, (p < 0.0f ? -1.0f : 1.0f) * (a - 0.05f) / 0.95f);
    }
    // (Flipper 2.0) Processor-resident XY FX latch state so closing/reopening the editor keeps held FX alive
    struct XyFxState
    {
        int macro = 0;
        bool hold = false;
        float x = 0.5f, y = 0.5f;
        std::map<juce::String, float> savedParams;
        uint64_t invalidationRev = 0;
    };
    XyFxState& xyFxState() { return xyState; }
    const XyFxState& xyFxState() const { return xyState; }
    bool isXyFxHeld() const { return xyState.hold; }
    void invalidateXyFxHold()
    {
        xyState.hold = false;
        xyState.savedParams.clear();
        ++xyState.invalidationRev;
    }

    // --- the record (0.5.0 step 6) ------------------------------------------------------------------------------------
    static constexpr double handTurns = 32.0;  // rec_hand 0..1: -16 .. +16 turns (only its moves count)
    static constexpr double spinDownSeconds = 0.45;  // cue mode: the DAW stops, the record slows to a stop over this (0.5.1)
    static constexpr double spinUpSeconds = 0.45;    // (레네, after 0.7.2) and the DAW starts: up to speed over this (rec_spinup)
    static constexpr int recStarts = 6, recStops = 8;
    static double recordStartBeats (int index);  // rec_start's items: at once, 1/16 .. 1 beat
    static double recordStopBeats (int index);   // rec_stop's: at once, 1/16 .. 4 beats
    // scratch patterns (0.5.0 step 7): the record row's pick (rec_pattern) and a cycle's length (rec_length's item)
    int recordPattern() const;
    int recordPatternLength() const;
    // a pad's own pattern (-1: the record row's pick), one undo step
    void setPadPattern (int slice, int shape);
    flipper::Engine::RecordStatus recordStatus() const { return engine.recordStatus(); }
    // the needle and its cue in the sample's frames (the waveform's)
    double needleFrame() const;
    double framesPerTurn() const;  // the sample's frames one turn of the platter moves the needle (1.8 s of it)
    double cueFrame() const;
    bool isRecordPlaying() const;  // play is on: the platter turns (0.6.1: always, the DAW stopped or not)
    void setRecordPlay (bool on);  // ▶ and ■ (a gesture: the host records it)
    // the hold (0.6.1, "판 잡기"): while on, the record and the pads slow to a stop over the stop time, let go they spin
    // back up over the start time (and back on the song). The rec_hold parameter, a press (a gesture while held)
    void setRecordHold (bool on);
    // the sample's gain (0.6.1): normalize sets it so the work range's loudest sample is at 0 dBFS (one undo step)
    bool normalizeGain();
    // truncate (0.6.1): the sample cut to the range S..E (destructive: saved that way), one undo step; false: nothing to cut
    bool truncateToRange();
    bool printSample (flipper::Texture kind, int depth);
    bool isRecordHeld() const;
    // the mouse's hand: grab (the hand's place starts afresh), move by turns (+ = forward), let go. The host records
    // it as rec_grab and rec_hand
    void handGrab();
    void handMove (double turns);
    void handLetGo();
    bool isHandOn() const;
    void dropNeedle (int64_t sampleFrame);  // a double-click on the waveform: the needle goes there
    // the fx screen's deck (0.6.0): the cue where the needle is, the needle back to the cue, a slice put on the record
    // (the needle and the cue at its start)
    void cueHere();
    void backToCue();
    void putSliceOnRecord (int slice);
    int getPlatterSlice() const { return platterSlice.load(); }  // the slice last put on the record (its label)
    // (0.6.2) where the tonearm sits (this track's setting): 0 on the cue's groove (the slice on the platter), 1 fixed
    // at 35 % into the grooves. It is only a picture: the sound never asks
    int getNeedleMode() const { return (int) apvts.state.getProperty ("needleMode", 0) == 1 ? 1 : 0; }
    void setNeedleMode (int m) { apvts.state.setProperty ("needleMode", m == 1 ? 1 : 0, nullptr); }
    float getFader() const;
    void setFader (float position);  // 0 closed .. 1 open (the screen's slider)
    // settings (this track's, saved with the project): the record follows the DAW; where the fader's sound starts
    // (cut-in, 0.5 .. 8 % of its travel); reverse (the "hamster" switch: open and closed swapped)
    bool getRecordWithDaw() const { return recWithDaw.load(); }
    void setRecordWithDaw (bool);
    static constexpr std::array<float, 5> cutIns { 0.005f, 0.01f, 0.02f, 0.04f, 0.08f };
    float getFaderCutIn() const { return recCutIn.load(); }
    void setFaderCutIn (float);
    bool getFaderReverse() const { return recReverse.load(); }
    void setFaderReverse (bool);
    // the platter's MIDI: one binding's sensitivity, forget or how its knob counts (several sources per control)
    void setBindingSensitivity (const flipperplug::midi::Binding&, float);
    void forgetBinding (const flipperplug::midi::Binding&);
    void setBindingEncoding (const flipperplug::midi::Binding&, flipperplug::midi::Encoding);

    // tests: render bakes in the background (default) or play every stretched slice live
    flipper::Engine& engineForTests() { return engine; }

    // a MIDI command for the message thread (from the audio thread)
    struct Command
    {
        enum Op : uint8_t { set, step, flip, press, reset };
        MidiTarget target = MidiTarget::none;
        uint8_t op = set;
        float value = 0.0f;  // set: 0..1 (a knob), an index (a seg) or 0 / 1 (a switch); step: steps
    };

    // the safety limiter (0.6.1): its mode (the limit_mode parameter: protect, machine, off)
    flipper::fx::LimitMode limitMode() const;
    // the header's meter (0.6.1): what left the plugin since the last call (each channel's peak, after the volume) and
    // the limiter's lowest gain over that time (1 = it did nothing); taking it clears it (message thread)
    struct OutputMeter
    {
        float left = 0.0f, right = 0.0f, gain = 1.0f;
    };
    OutputMeter takeOutputMeter();

    // One consumer (the editor) and one producer (the audio thread). No editor pointers on the audio thread.
    struct DisplayFrame
    {
        static constexpr int size = 2048;
        std::array<float, size> left {}, right {};
        double rate = 0.0;
        uint64_t serial = 0;
    };
    const DisplayFrame& requestDisplayFrame()
    {
        displayRequest.store (true, std::memory_order_release);
        return displayBuffers.read();
    }

private:
    void handleAsyncUpdate() override;
    void timerCallback() override;  // lazy chop: taps -> markers
    void install (std::shared_ptr<const flipperplug::SampleData>, std::shared_ptr<const flipper::Source>, bool fresh, bool retainChop = false,
                  std::shared_ptr<const flipperplug::SampleData> preparedChannels = {});
    void setParam (const juce::String& id, float realValue);
    void publishChop (bool midiWriteBack = false);
    void publishSelection();  // the shown slice and the selection, for MIDI on the audio thread
    void restoreChop (const juce::String&);
    void finishLazyChop();
    void setSkip (const std::vector<int>& markers, bool skip);  // one undo step; the selection follows its parts
    // the selection by marker (the shown slice first), and back to slices after an edit that keeps every marker
    // where it was: parts no longer slices drop out; when the shown part is not a slice (now or before), the
    // slice `show` is shown, or else the same index (clamped)
    std::vector<int> selectedMarkers() const;
    void selectMarkers (const std::vector<int>& marks, int show = -1);
    void drainLazyKeys (bool stopping = false);
    void seekLazy (int64_t from, int64_t until = -1);
    void loaderThread();
    void pushUi (const flipper::Event&);
    juce::ValueTree stateTree() const;  // parameters, settings, the chop and the sample's name (not the sample)
    // (0.7.0 sweep) decoded: the flac already decoded (openFlip checks it before anything changes)
    bool restoreState (juce::ValueTree, const flipperplug::LoadResult&, bool fromFlip);

    // what the flip was when saved or opened: "changed" compares the parameters (not bypass), the chop, the
    // sample and the flip's settings with it
    struct FlipMark
    {
        std::map<juce::String, float> params;
        juce::String chop;
        std::weak_ptr<const flipperplug::SampleData> sample;
        bool hadSample = false;
        int padsPerPage = 0;
        int velocity = 2;
        double chaos = 0.0;
        int keyPick = -1;
        int channels = 0;      // (0.7.1) the channels heard
        bool changed = false;  // a project saved while the flip was changed opens changed
        std::array<std::weak_ptr<const flipperplug::SampleData>, flipperplug::DrumKit::numCells> cells;  // (drum) the kit's
        std::array<bool, flipperplug::DrumKit::numCells> hadCell {};
        std::array<std::pair<int64_t, int64_t>, flipperplug::DrumKit::numCells> trims {};  // (0.6.4) start, end (raw)
        std::array<float, flipperplug::DrumKit::numCells> norms {};
        uint16_t cellReverse = 0;
        uint16_t cellE16 = 0;
        juce::String fx;  // (0.6.4) the inserts' and the returns' own settings
    };
    FlipMark markNow() const;
    juce::File flipFile, flipFolderOverride;
    FlipMark flipMark;

    std::atomic<float>* rawGrainPos = nullptr, * rawGrainSize = nullptr, * rawGrainDensity = nullptr;
    std::atomic<float>* rawGrainRate = nullptr, * rawGrainDepth = nullptr;
    std::atomic<float>* rawVolume = nullptr, * rawBpm = nullptr, * rawLoop = nullptr, * rawDrums = nullptr, * rawMode = nullptr,
                      * rawKey = nullptr, * rawCents = nullptr, * rawSpeed = nullptr, * rawSync = nullptr, * rawVoices = nullptr,
                      * rawPlay = nullptr, * rawKeys = nullptr, * rawKeysPad = nullptr, * rawScale = nullptr, * rawLayout = nullptr,
                      * rawEngine = nullptr, * rawEngineE16 = nullptr, * rawE16Rate = nullptr, * rawE16Filter = nullptr,
                      * rawFilter = nullptr, * rawFilterStep = nullptr, * rawDrive = nullptr, * rawClarity = nullptr,
                      * rawRecordSpeed = nullptr, * rawMelody = nullptr, * rawRecGrab = nullptr, * rawRecHand = nullptr,
                      * rawScratch = nullptr, * rawPlayMode = nullptr, * rawView = nullptr, * rawSampleGain = nullptr;
    std::atomic<float>* rawMelodyEnvOn = nullptr;
    std::array<std::atomic<float>*, 4> rawMelodyEnv {};
    // play mode's old switches (keys bit 0, scratch bit 1) as last seen: a change to them sets play mode (0.5.1)
    std::atomic<int> legacySeen { 0 };
    int playModeMirrored = 0;  // message thread: play mode the old switches were last put in step with
    int legacyBits() const;
    static bool legacyFits (int legacy, int mode);
    void mirrorPlayMode();  // message thread (the MIDI tick): the old switches follow play mode
    std::atomic<int> keyswitchNote { defaultKeyswitch };
    void putInCell (int cell, std::shared_ptr<const flipperplug::SampleData>, std::shared_ptr<const flipper::Source> made = nullptr);
    void keepCellSample (int cell);
    void pruneKept();
    juce::ThreadPool cellPool { 1 };                     // (0.7.0) the cells' file loads
    std::atomic<int> cellJobs { 0 };
    std::unique_ptr<juce::ThreadPool> wavKitPool;  // only while rendering or writing a kit
    int wavKitJobs = 0;  // queued and completed on the message thread
    // (0.7.0 outside review) each cell's edits counted (a load, a clear, a truncate, an undo that changes its sample, a
    // kit put in): a file still loading for a cell lands only if the cell was not changed since it was dropped
    // (message thread)
    std::array<uint64_t, flipperplug::DrumKit::numCells> cellEdits {};
    std::array<int, flipperplug::DrumKit::numCells> cellLoads {};  // cellLoading (message thread)
public:
    size_t keptCapBytes = (size_t) 1 << 30;  // (0.7.0) the samples undo keeps, at most this (1 GiB; tests set less)
    size_t keptUndoBytes() const;            // what they take now (not the sample nor the cells' own)
private:
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    std::map<uint64_t, std::shared_ptr<const flipperplug::SampleData>> keptSamples;
    // (0.7.1) and the source each played from in its cell (the sample at the kit's rate): an undo puts it back as it
    // was, not made again on the message thread (a long one froze the window for a second)
    std::map<uint64_t, std::shared_ptr<const flipper::Source>> keptSources;  // a truncate's samples, for undo (message thread)
    std::atomic<bool> scratchZone { true }, melodyYields { true }, padWhiteKeys { false };
    std::atomic<float> melodyGlideMs { 0.0f };
    std::atomic<uint16_t> cellReverseBits { 0 };
    std::atomic<uint16_t> cellE16Bits { 0 };
    juce::String fxPresetName;
    uint64_t fxPresetHash = 0;
    XyFxState xyState;
    juce::String metaExtra() const;
    void restoreMetaExtra (const juce::String&);
    // (0.6.2) the scratch pads (chirp, baby): which are held or latched (bit = the pad's place; the audio thread writes)
    std::atomic<uint32_t> scratchPadsLit { 0 };
    void scratchPad (int slot, bool down, int offset);  // audio thread: a scratch gesture on the slice on the platter
    void hearPatternAt (bool down, int offset);         // audio thread: the hear key (hearPattern) or its MIDI
    std::atomic<bool> hearing { false };
    void fxSlot (int slot, bool down, int offset);      // audio thread: the pad in this place pressed or let go
    void stripNote (int slot, bool down);               // (0.6.3) audio thread: a stutter or filter note drives its strip
    float faderFromPlace (float place) const;           // (0.6.3) the fader's place along the slot as how open it is
    void holdFilterStrip (float norm, int offset);      // (0.6.3) a CC on the filter strip's place holds it off the centre
    // (0.6.3) the strips' notes: the repeat step a note holds (-1: none) and the filter side (-1 low-pass, 1 high-pass)
    std::atomic<int> stripNoteRepeat { -1 }, stripNoteFilter { 0 };
    int stripNoteSlot = -1;  // audio thread: the place of the note holding the repeat strip
    // (0.6.4) the sustain pedal (CC 64) in melody mode: a melody note's channel + 1 while its key is down, and while
    // the pedal holds it after its key came up (0: none); the pedal per channel. Audio thread
    std::array<uint8_t, 128> melodyKeyCh {}, sustainedCh {};
    std::array<bool, 16> pedalDown {};
    int sustainedCount = 0;
    std::array<std::array<uint8_t, 128>, 16> fxKeysHeld {};  // audio thread: per-channel fx pad held + 1 (0: none), prevents cross-channel note-off collision
    std::atomic<bool> extendedChop { false };
    std::atomic<int> keysRoot { defaultBaseNote };
    juce::AudioParameterBool* bypassParam = nullptr;

    flipper::Engine engine;
    flipperplug::Recorder rec;          // (0.6.4)
    juce::File recordFolderOverride;
    juce::File takeFolder;  // (after 0.7.3) the flipper folder's recorded/ when the take was armed (message thread)
    flipper::fx::Rack rack;  // after the engine (renderTo); prepared in prepareToPlay
    // (drum) the kit, its cells' parameters, the screen's presses, output 1's mix of the block and outputs 2 - 16's buses
    flipperplug::DrumKit kit;
    std::atomic<float>* rawDrumView = nullptr;
    std::array<std::array<std::atomic<float>*, 15>, flipperplug::DrumKit::numCells> rawCell {};  // (0.6.4: + 5 inserts, 2 sends)
    static constexpr int kitCapacity = 8192;
    std::vector<float> kitMainL, kitMainR;
    std::vector<float> auxGain, auxVolume;  // (0.7.0 sweep) output 1's volume and bypass gain, frame by frame, for outputs 2 - 16 (and the volume alone, the limiter's post)
    bool kitOn = false, hasAuxOutput = false;
    std::atomic<bool> streamReleased { false };
    std::array<float*, flipperplug::DrumKit::numOutputs - 1> auxL {}, auxR {};
    juce::AbstractFifo kitFifo { 256 };
    std::array<int8_t, 256> kitQueue {};
    std::array<uint8_t, 128> kitKeysHeld {}, kitKeysChannel {};  // the cell + 1 a note holds, and its channel
    std::atomic<int> scratchNote { scratchZoneNote };
    // (0.7.0 sweep) the binding a held note's note-on went to (+ its channel + 1), so its note-off lets go of that even
    // when the map changed in between
    std::array<std::array<flipperplug::midi::Binding, 128>, 16> heldBinding {};  // (round 2: per channel and note)
    std::array<std::bitset<128>, 16> heldBindingOn {};
    std::array<std::array<int, 128>, 16> heldBindingSlot {};
    juce::MemoryBlock kitBlock() const;
public:
    // (drum, 0.6.91) the kit alone in a file of its own (".flipkit": the cells' samples and their settings), to use in
    // another project; message thread. Errors are English keys (i18n), empty = done
    static constexpr const char* kitExtension = ".flipkit";
    juce::String saveKit (const juce::File&) const;
    juce::String openKit (const juce::File&);
    // (0.6.4, 레네) a new kit: every cell empty and its settings at their defaults. One undo step brings the kit before
    // back (its samples too)
    void newKit();
    juce::File kitFolder() const;
private:
    struct KitRead
    {
        std::array<std::shared_ptr<const flipperplug::SampleData>, flipperplug::DrumKit::numCells> samples;
        std::array<int64_t, flipperplug::DrumKit::numCells> starts {}, ends {};
        std::array<float, flipperplug::DrumKit::numCells> norms {};
        std::array<flipper::fx::Settings, flipperplug::DrumKit::numCells> fx {};
        flipper::fx::Settings returns {};
        uint16_t reverseBits = 0;
        uint16_t e16Bits = 0;
        bool trims = false, damaged = false, broken = false;
    };
    KitRead readKit (const void* data, size_t size);
    void installKit (const KitRead&);
    void restoreKit (const void* data, size_t size);
    std::atomic<double> engineRate { 0.0 };  // 0 = not prepared yet (0.7.1: atomic, a host may prepare on another thread than its timers)
    std::atomic<int> velocityNow { (int) flipper::VelocityCurve::linear };  // (0.7.1) getVelocityCurve for prepareToPlay (any thread)
    std::atomic<double> loaderRate { 0.0 };  // the same, for the loader thread
    std::atomic<int64_t> sourceFrames { 0 };  // the engine source's length

    mutable std::mutex sampleMutex;
    std::shared_ptr<const flipperplug::SampleData> current;
    std::shared_ptr<const flipperplug::SampleData> heard;  // (0.7.1) current as heard (nullptr: current itself)
    flipperplug::Channels channelsNow = flipperplug::Channels::stereo;

    // the chop: the model (message thread), its text for the state (any thread), the table (audio thread)
    flipperplug::Chop chopModel;
    mutable std::mutex chopTextMutex;
    juce::String chopText;
    std::mutex tableWriteMutex;
    flipperplug::midi::TripleBuffer<flipperplug::SliceTable> table;
    std::optional<tripper::History::Scope> chopGesture;
    int chopGestureDepth = 0;
    uint32_t revision = 0;

    struct Lazy
    {
        explicit Lazy (tripper::History& h) : scope (h) {}
        tripper::History::Scope scope;
        bool started = false;
        uint32_t pass = 0;
        std::vector<int64_t> cuts;  // the One-Key undo stack
        int classicAssigned = 0;
    };
    std::optional<Lazy> lazy;
    std::atomic<bool> lazyActive { false };
    LazyMode lazyMode = LazyMode::oneKey;
    uint32_t lazySession = 0;

    int selected = 0, anchor = 0;  // anchor: where a range starts
    std::bitset<maxSlices> selectedSet;
    int chopTabShown = -1;
    juce::Random diceRandom;  // new seeds for the die

    // background loading: the newest request wins
    std::thread loader;
    std::mutex loaderMutex;
    std::condition_variable loaderCv;
    juce::File loadRequest;
    struct PrintRequest
    {
        std::shared_ptr<const flipperplug::SampleData> input;
        flipper::Texture kind;
        int depth;
    };
    std::optional<PrintRequest> printRequest;
    bool loadPending = false, quitting = false;
    std::atomic<uint64_t> generation { 0 };  // bumped by every load and state restore; stale results are dropped
    struct Loaded
    {
        flipperplug::LoadResult result;
        std::shared_ptr<const flipper::Source> source;
        double rate = 0.0;
        uint64_t generation = 0;
        std::optional<PrintRequest> print;
    };
    std::optional<Loaded> loaded;
    std::atomic<bool> loading { false };
    juce::String error;

    // key detection: what was asked last (the sample and its range), so a chop edit that keeps them asks nothing
    flipperplug::KeyAnalyser keyAnalyser;
    struct KeyAsked
    {
        std::shared_ptr<const flipperplug::SampleData> sample;
        int64_t start = -1, end = -1;
    } keyAsked;
    std::atomic<uint32_t> keyPickSerial { 0 };
    void askKey (bool now);  // after a change to the sample or the range (now: at once, even if they are the same)

    // UI pad hits and notes → audio thread (single producer: the message thread). A note is mapped on the audio
    // thread (pad = -1 until then), like MIDI
    static constexpr int uiQueueSize = 256;
    std::array<flipper::Event, uiQueueSize> uiQueue {};
    juce::AbstractFifo uiFifo { uiQueueSize };

    // the screen's fx pills → audio thread (single producer: the message thread): pad + 1, negative = let go
    std::array<int8_t, uiQueueSize> fxQueue {};
    juce::AbstractFifo fxFifo { uiQueueSize };
    std::atomic<int> fxNote { defaultFxNote }, fxChannel { 0 }, fxKeyboard { autoKeys }, fxKicksIn { 0 };
    std::atomic<bool> fxLatch { false }, fxListenArmed { false };
    std::atomic<int> fxListenedNote { -1 };
    std::array<std::atomic<uint8_t>, flipper::fx::numSlots - 1> fxOrder { 0, 1, 2, 3, 4, 5, 6, 7, 8 };  // the rack's order (0.6.0)
    std::atomic<int> platterSlice { 0 };
    int lastSamplerMode = padsMode;  // the sampler screen's play mode, when the fx screen is left (message thread)
    std::atomic<bool> ksListenArmed { false };  // the keyswitches' first note, heard (0.5.2)
    std::atomic<int> ksListenedNote { -1 };
    double freeBeat = 0.0;  // the rack's beat while the host is not playing (audio thread)
    // the record: its settings (this track's), the audio thread's view of the DAW and play
    std::atomic<bool> recWithDaw { true }, recReverse { false };
    std::atomic<float> recCutIn { (float) flipper::record::defaultCutIn };
    bool recHostWas = false, recPlayWas = false, blockHostPlaying = false, recGrabWas = false;
    // (0.6.1) play last moved by the DAW (following the song: its start and stop): the start at once, the stop as the
    // spin-down says; any other move of play uses the record's start and stop times
    bool recByDaw = false, recPlayByDaw = false;
    bool holdGesture = false;  // the screen's hold key is down (message thread)
    std::atomic<bool> recRelease { false };  // stop all: every hand off the record (at the next block)
    std::atomic<bool> recPlaySync { true };   // play as a state set it: taken as it is, not as a press
    bool handGesture = false;  // the mouse holds the record (message thread)
    double handNorm = 0.5;
    void configureRecord();
    void restoreRecord (const juce::ValueTree&, bool fromFlip);
    double blockBeat = 0.0, blockBeatsPerFrame = 0.0;  // where the block starts, for renderTo's parts
    void restoreFxPads();  // the fx pads' settings from the state into the atomics

    static constexpr int maxEvents = 2048;
    std::array<flipper::Event, maxEvents> events {};
    std::atomic<bool> resetPending { false };
    std::atomic<bool> panicFlushPending { false };  // Panic (!): flush echo/space delay/reverb tails immediately on audio thread
    std::atomic<bool> fxResetPending { false };     // UI FX reset: audio thread releases rack pads, strips & scratch LEDs safely
    bool nonFinite = false;                      // (0.7.0 safety net) audio thread: this block's outputs held a NaN or inf
    std::atomic<bool> rebuildWanted { false };   // the message thread builds the rack and the inserts afresh
    // (0.7.0 round 4) a new sample's gain waits for the engine to play it (the old one fading took it at once, +12 dB)
    std::atomic<const flipper::Source*> gainWaitsFor { nullptr };
    std::atomic<float> gainHeldDb { 0.0f }, gainPlayedDb { 0.0f };
    std::atomic<int64_t> gainWaitFrames { 0 };  // how long it has waited (it gives up past 0.2 s: the old voices are gone by then)
public:
    std::atomic<uint32_t> safetyTrips { 0 };     // (tests) how often the safety net silenced a block
    // (0.7.1, 레네: the bug report) the recent events, and the audio thread's busiest block lately (its time over the
    // block's length: this window of about 5 s and the one before); the report's sends, waited for when flipper goes
    flipperplug::EventLog eventLog;
    std::atomic<float> cpuNow { 0.0f }, cpuBefore { 0.0f };
    int64_t cpuFrames = 0;
    juce::ThreadPool reportPool { 1 };
    std::atomic<bool> poisonForTests { false };  // (tests) the next block's first frame a NaN
private:
    std::atomic<bool> lastHostPlaying { false };
    std::atomic<double> lastHostBpm { 0.0 }, standaloneBpm { 120.0 };
    std::atomic<double> tailNow { 0.0 };  // getTailLengthSeconds (midiTick)
    std::atomic<bool> multiOutNow { false };  // getMultiOut (the audio thread reads it)
    std::atomic<bool> hqStretchNow { true };  // getHighQualityStretch
    // the preview: the sample the message thread holds (and the ones it let go, until the audio thread has too), the one
    // the audio thread plays and where
    std::shared_ptr<const flipperplug::SampleData> previewHeld;
    std::vector<std::shared_ptr<const flipperplug::SampleData>> previewRetired;
    std::atomic<const flipperplug::SampleData*> previewNow { nullptr }, previewHeldRt { nullptr }, previewPlayed { nullptr };
    void retirePreviews();
    std::atomic<bool> previewOn { false }, previewAudible { false };
    const flipperplug::SampleData* previewPlaying = nullptr;  // (audio thread)
    double previewPos = 0.0;
    bool previewWanted = false;  // (audio thread) held at the last block: a press after a full stop starts from the top
    std::atomic<double> previewFrameOut { -1.0 };  // (0.7.1) where it plays, as the last block left it
    std::atomic<const flipperplug::SampleData*> previewOutOf { nullptr };
    float previewGain = 0.0f;
    void renderPreview (juce::AudioBuffer<float>&, int frames);
    std::atomic<uint32_t> playedCount { 0 };
    std::atomic<int> playedSlice { 0 };
    std::array<std::atomic<uint32_t>, maxSlices> hitCounts {};
    std::array<std::atomic<float>, maxSlices> hitVelocities {};

    // brightness, kept per sample and slice frames (message thread)
    mutable std::vector<float> brightnessCache;
    mutable std::vector<int64_t> brightnessKey;
    mutable uint32_t brightnessRevision = 0;

    juce::SmoothedValue<float> volume, sampleGain;  // (0.6.1: the sample's gain, before the effects)
    // (레네, after 0.7.2: "재생버튼을 눌러서 샘플 원본 체크할때 소리가 좀 크다고 느껴질때") the sampler's ▶ preview at the sample's
    // gain too (a cell's preview: not; its own gain is its cell's), smoothed as it is; a new sample's from its first frame
    juce::SmoothedValue<float> previewSampleGain;
    std::atomic<bool> previewIsSampler { false };
    float bypassMix = 0.0f;  // 0 = playing, 1 = bypassed (silent)
    // the safety limiter (0.6.1): after the rack, before the volume (renderTo); its mode read at each part's start
    flipper::fx::Limiter limiter;
    // (0.7.0 loudness) outputs 2 - 16 each through the protect limiter while the limiter is on (they had none: 16 cells
    // on one output reached +24 dBFS); nothing changes under its ceiling
    std::array<flipper::fx::Limiter, flipperplug::DrumKit::numOutputs - 1> auxLimiters;
    std::atomic<float>* rawLimitMode = nullptr;
    flipperplug::midi::TripleBuffer<DisplayFrame> displayBuffers;
    std::atomic<bool> displayRequest { false };
    int displayPos = 0;
    bool displayWriting = false;
    uint64_t displaySerial = 0;
    std::atomic<float> meterLeft { 0.0f }, meterRight { 0.0f }, meterGain { 1.0f };  // audio → screen (takeOutputMeter)

    // --- MIDI (PluginMidi.cpp) -----------------------------------------------------------------------------------
    static constexpr int numParamTargets = (int) flipperplug::midi::lastParam - (int) flipperplug::midi::firstParam + 1;
    flipper::fx::Settings rackSettingsNow() const;  // the audio thread's: paramNow (MIDI moves not mirrored yet)
    template <typename Get>
    flipper::fx::Settings rackSettingsFrom (Get&&) const;
    enum SliceField { fStart, fEnd, fTune, fLevel, fAttack, fRelease, fReverse, fFilter, numSliceFields };
    struct WorkSnapshot
    {
        flipperplug::SliceTable work;
        uint32_t editSeq = 0, base = 0;  // the newest MIDI move in it; the table revision it was made on
    };
    // the audio thread's (made once, never resized there)
    struct Rt
    {
        flipperplug::SliceTable work, old;  // the published table plus the MIDI moves not written back yet
        uint32_t workRevision = 0, editSeq = 0;
        // (0.7.4) what configureEngine last sent the engine for each slice (it sends a slice again only when this changed)
        struct SentSlice
        {
            bool used = false;
            int64_t start = 0, end = 0;
            int32_t tune = 0;
            uint8_t reverse = 0;
            int8_t scratch = -1;
            float level = 0.0f, attack = 0.0f, release = 0.0f, filter = 0.0f;
        };
        struct Sent
        {
            bool valid = false, hold = false;
            double scale = 0.0;
            int64_t rangeStart = -1, rangeEnd = -1;
            std::array<SentSlice, maxSlices> slices {};
        } sent;
        std::array<std::array<uint32_t, numSliceFields>, maxSlices> stamp {};  // the move that set each field (0: none)
        bool edited = false;  // a move this block: hand the work to the message thread
        std::array<float, numParamTargets> paramNorm {};
        std::array<uint32_t, numParamTargets> paramStamp {};
        uint32_t paramSeq = 0;
        int selSlice = 0;
        std::bitset<maxSlices> selMask { 1 };
        uint32_t selSeq = 0;
        int64_t clock = 0;  // frames rendered so far (a gesture's pause, the same at any block size)
        struct Pick
        {
            int lastValue = -1;  // the last CC value (catch: what it passed; a key: its rising edge)
            bool caught = false, applied = false;
            float appliedNorm = 0.0f;
        };
        std::array<Pick, flipperplug::midi::numTargets> pick {};
        struct Gesture  // a slice knob's move: every selected slice by the same amount from where it was
        {
            int64_t last = std::numeric_limits<int64_t>::min() / 2;
            int slice = -1;
            std::bitset<maxSlices> mask;
            uint32_t foreign = 0;
            double shown = 0.0, acc = 0.0;
            std::array<double, maxSlices> from {};
        };
        std::array<Gesture, numSliceFields> gesture {};
        const flipperplug::SampleData* sample = nullptr;  // held this block (zero crossings)
    };
    std::unique_ptr<Rt> rt;
    // the block being rendered in parts (a MIDI move splits it at its sample)
    float* blockLeft = nullptr, * blockRight = nullptr;
    double blockBpm = 0.0;
    int segStart = 0, segFirst = 0, numEvents = 0;
    bool pushEvent (const flipper::Event&);
    void renderTo (int end);
    void renderSegment (int end);
    void configureEngine();
    float paramNow (int index) const;  // a parameter as the audio thread plays it (a MIDI move not mirrored yet)
    template <bool live> flipper::SampleInfo readSampleInfo() const;
    flipper::SampleInfo sampleInfoNow() const;
    void syncWork();
    void holdSample();
    void applyBinding (const flipperplug::midi::Binding&, bool note, int value, int offset);
    // a finer source (the pitch wheel, a 14-bit pair): value 0..16383
    void applyFine (const flipperplug::midi::Binding&, int slot, int value, int offset);
    // the platter and its hold: a note on or off, a CC (value 0..127) or a finer value (0..1); source: its slot
    void applyRecord (const flipperplug::midi::Binding&, int slot, bool note, bool on, int value, double fine, int offset);
    // (0.7.1) a control that acts while held (midi::isHeld): pressed or let go (a toggle binding: each press on, then
    // off); audio thread, at the message's sample
    void applyHeld (const flipperplug::midi::Binding&, int slot, bool down, int offset);
    void releaseHeld (const flipperplug::midi::Binding&, int slot, bool on, int offset);  // (set on or off, no latch)
    std::array<bool, flipperplug::midi::Table::maxBinds> heldLatched {};  // a toggle binding's state (audio thread)
    std::array<bool, flipperplug::midi::Table::maxBinds> heldDown {};     // pressed now (audio thread)
    std::array<flipperplug::midi::Binding, flipperplug::midi::Table::maxBinds> heldLatchedBind {};  // what turned it on
    const void* heldMap = nullptr;  // the map those slots belong to (a new map: what they turned on lets go)
    void letGoLatched (int offset);
    std::array<uint8_t, flipperplug::midi::Table::maxBinds> cc14Coarse {};  // a 14-bit pair's coarse half, as it came
    void moveParam (int index, float norm, int offset);
    double sliceValue (const flipperplug::SliceTable&, SliceField, int slice) const;
    void moveSlices (SliceField, bool reset, double value, int steps, bool relative, int offset);
    void stampSlice (int slice, SliceField);
    void sendCommand (const Command&);
    bool mapNoteWith (int note, bool keys, int& slice, double& transpose) const;

    flipperplug::midi::TripleBuffer<flipperplug::midi::Table> midiTables;  // message thread → audio thread
    flipperplug::midi::TripleBuffer<WorkSnapshot> workSnaps;              // audio thread → message thread
    std::array<juce::RangedAudioParameter*, numParamTargets> paramObj {};
    std::array<std::atomic<float>*, numParamTargets> paramRaw {};
    std::array<std::atomic<float>, numParamTargets> paramOut {};
    std::array<std::atomic<uint32_t>, numParamTargets> paramOutStamp {}, paramAck {};
    struct LearnMessage { uint8_t status = 0, data1 = 0, data2 = 0; };
    static constexpr int queueSize = 512;
    std::array<LearnMessage, queueSize> learnQueue {};
    juce::AbstractFifo learnFifo { queueSize };
    std::array<Command, queueSize> commandQueue {};
    juce::AbstractFifo commandFifo { queueSize };
    std::atomic<bool> learnArmed { false }, listenArmed { false }, endLinked { false }, pickupCatch { true }, snapOn { true };
    std::atomic<int> listenedNote { -1 };
    struct SelectionSnapshot
    {
        int slice = 0;
        uint32_t revision = 0;
        std::bitset<maxSlices> mask { 1 };
    };
    flipperplug::midi::TripleBuffer<SelectionSnapshot> selectionSnapshots;
    uint32_t selectionRevision = 0;
    bool rtDrumMode = false;
    // the sample on the audio thread (the magnet's zero crossings): a hazard pointer, so an old sample is let go only
    // once the audio thread no longer holds it
    std::atomic<const flipperplug::SampleData*> rtSample { nullptr }, rtHeld { nullptr };
    std::vector<std::shared_ptr<const flipperplug::SampleData>> retired;
    void retireSamples();

    // the message thread's
    flipperplug::midi::Map midiModel;
    MidiTarget learnTarget = MidiTarget::none;
    bool learnRowMode = false;
    int learnStep = 0;
    flipperplug::midi::Row learnOrder {};
    struct Collect
    {
        bool on = false;
        flipperplug::midi::Binding b;
        std::array<int, 8> values {};
        int count = 0;
        bool fine = false;  // a 14-bit pair's fine CC came too
        double since = 0.0;
    } collect;
    std::vector<flipperplug::midi::Binding> rowSources;  // bound in this row (their messages are not the next knob)
    void finishLearn();
    void handleCommand (const Command&);
    bool messageKnob (const Command&, float cur, float& next);  // slices, chaos: a knob's move with its pickup
    void midiCells (const Command&, const char* what);  // (0.7.1) a drum cell control's move: every picked cell
    std::atomic<bool> echoToneNew { true };  // (0.7.1) this project's echo tone from the first repeat (a project from before: off)
    std::atomic<uint32_t> drumCells { 1 };  // the drum screen's picked cells (a bit each) and the one it shows
    std::atomic<int> drumShown { 0 };
    void closeMidiGestures();
    uint32_t midiAckSent = 0, foreignRevision = 0;
    bool inMidiTick = false;
    double sliceMoveAt = 0.0;
    bool sliceGestureOpen = false, slicesKnobGesture = false;
    double slicesKnobAt = 0.0;
    std::array<uint32_t, numParamTargets> paramAckSent {};
    std::array<double, numParamTargets> paramMoveAt {};
    std::array<bool, numParamTargets> paramGestureOpen {};
    struct MessagePick { int lastValue = -1; bool caught = false, applied = false; float appliedNorm = 0.0f; };
    std::array<MessagePick, flipperplug::midi::numTargets> messagePick {};
    uint32_t playedFollowed = 0;
    // a take that ended with no window open: written to its file at once (it was only in memory, gone with the plugin
    // or the project closed before the window opened again); the window takes it when it opens
    struct WaitingTake
    {
        juce::File file;
        juce::String error;
        flipper::Audio unsaved;
    };
    std::optional<WaitingTake> takeWaiting;
    int takeWhere = -1;  // armRecording's where (message thread)
    struct MidiTimer final : juce::Timer
    {
        explicit MidiTimer (FlipperProcessor& p) : owner (p) {}
        void timerCallback() override { owner.midiTick(); }
        FlipperProcessor& owner;
    };
    MidiTimer midiTimer { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FlipperProcessor)
};
