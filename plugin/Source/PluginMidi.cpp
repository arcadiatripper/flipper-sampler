// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The processor's MIDI learn and the start · end knobs (0.5.0).
//
// On the audio thread a bound CC or note moves its control at the message's own sample: the block is rendered in
// parts, split where a move lands, so a bounce sounds as it was played at any block size and sample rate.
//   parameters  the new value is kept beside the parameter (paramNow) until the message thread has set the
//               parameter itself (a gesture, so the host records it and undo has one step per move), then the
//               parameter is read again: the same value, snapped to the parameter's grid both ways
//   slices      the selected slices' settings, start and end change in the audio thread's copy of the slice table
//               (Rt::work) and the moves are handed to the message thread, which writes them into the chop (one
//               undo step per move) and publishes the table again, saying how far it got (midiAck); moves newer
//               than that stay on top of the new table. A table from another edit (the screen, undo, a new chop)
//               drops the moves still waiting: the slices may be other slices now.
// "The selected slice" on the audio thread is the screen's selection, or the slice the last note played (while the
// host is not playing, as the screen follows it).
// Learning: the audio thread hands every CC and note-on to the message thread while learning (they play nothing),
// which binds the first source after a moment (up to four of its messages, 0.6 s) and tells a relative knob from an
// absolute one by them (MidiMap.h).
#include "PlaybackMode.h"
#include <bit>
#include "PluginProcessor.h"
#include "UserSettings.h"

namespace midi = flipperplug::midi;
using midi::Kind;
using midi::Target;
using midi::Where;

namespace
{
constexpr double gesturePause = 0.4;  // s without a message: a MIDI move's undo step closes, a slice knob's move ends
constexpr double learnWindow = 0.6;   // s: a learned CC's first messages say absolute or relative
constexpr std::array<double, 5> divisionBeats { 0.25, 0.5, 1.0, 2.0, 4.0 };  // the chop bar's grid (PluginEditor.cpp)

double nowSeconds() { return juce::Time::getMillisecondCounterHiRes() / 1000.0; }

int paramIndexOf (Target t)
{
    const int i = (int) t - (int) midi::firstParam;
    return t >= midi::firstParam && t <= midi::lastParam ? i : -1;
}

constexpr Target fields[] { Target::sliceStart, Target::sliceEnd, Target::slicePitch, Target::sliceVolume,
                            Target::fadeIn, Target::fadeOut, Target::reverse, Target::sliceFilter };
Target targetOfField (int f) { return fields[f]; }

int fieldOf (Target t)
{
    for (int f = 0; f < (int) std::size (fields); ++f)
        if (targetOfField (f) == t)
            return f;
    return -1;
}

int64_t zeroNear (const flipperplug::SampleData* s, int64_t frames, int64_t pos)
{
    if (s == nullptr || s->audio.frames() != frames || s->audio.channels() <= 0)
        return pos;
    const float* ch[2] { s->audio.channel (0), s->audio.channel (1) };
    return flipperplug::trim::zeroCrossing (ch, std::min (2, s->audio.channels()), frames, pos, (int64_t) (0.01 * s->audio.sampleRate));
}
} // namespace

// --- start and end (message thread) ----------------------------------------------------------------------------

double FlipperProcessor::sliceStartMs (int slice) const
{
    const auto& c = chopModel;
    const int m = c.markerOfSlice (slice);
    if (m < 0 || c.sampleRate <= 0.0)
        return 0.0;
    const auto& mk = c.markers[(size_t) m];
    return (double) (mk.pos - mk.origin) * 1000.0 / c.sampleRate;
}

double FlipperProcessor::sliceEndMs (int slice) const
{
    const auto& c = chopModel;
    const int m = c.markerOfSlice (slice);
    if (m < 0 || c.sampleRate <= 0.0)
        return 0.0;
    int64_t nextOrigin = c.rangeEnd;
    for (size_t j = (size_t) m + 1; j < c.markers.size(); ++j)
        if (c.markers[j].pos >= c.rangeStart && c.markers[j].pos < c.rangeEnd)
        {
            nextOrigin = c.markers[j].origin;
            break;
        }
    return (double) (c.sliceStop (slice) - nextOrigin) * 1000.0 / c.sampleRate;
}

int64_t FlipperProcessor::snapToZero (int64_t pos) const
{
    const auto s = sample();
    return s != nullptr ? zeroNear (s.get(), s->audio.frames(), pos) : pos;
}

namespace
{
// to the right the last slice first, to the left the first: each move leaves room for the next
template <typename Moves>
void orderMoves (Moves& moves)
{
    std::stable_sort (moves.begin(), moves.end(), [] (const auto& a, const auto& b) {
        const bool ra = a.right, rb = b.right;
        if (ra != rb)
            return ra;
        return ra ? a.slice > b.slice : a.slice < b.slice;
    });
}
struct Move
{
    int slice = 0;
    int64_t to = 0;
    bool right = false;
};
} // namespace

void FlipperProcessor::setSliceStartMs (const std::vector<std::pair<int, double>>& wanted)
{
    if (sample() == nullptr || wanted.empty() || chopModel.sampleRate <= 0.0)
        return;
    const double rate = chopModel.sampleRate;
    const bool snap = getSnap();
    editChop ([&] (flipperplug::Chop& c) {
        auto t = flipperplug::makeTable (c);
        std::vector<Move> moves;
        for (auto [k, ms] : wanted)
            if (k >= 0 && k < t.count && std::isfinite (ms))
            {
                const auto& s = t.slices[(size_t) k];
                int64_t to = s.origin + (int64_t) std::llround (ms * rate / 1000.0);
                if (snap && ! juce::exactlyEqual (ms, 0.0))  // 0 (a double-click) is where the chop put it
                    to = snapToZero (to);
                moves.push_back ({ k, to, to > s.start });
            }
        orderMoves (moves);
        for (auto& m : moves)
            flipperplug::trim::moveStart (t, m.slice, m.to);
        flipperplug::applyTable (c, t);
    });
}

void FlipperProcessor::setSliceEndMs (const std::vector<std::pair<int, double>>& wanted)
{
    if (sample() == nullptr || wanted.empty() || chopModel.sampleRate <= 0.0)
        return;
    const double rate = chopModel.sampleRate;
    const bool snap = getSnap(), linked = getEndLinked();
    editChop ([&] (flipperplug::Chop& c) {
        auto t = flipperplug::makeTable (c);
        std::vector<Move> moves;
        for (auto [k, ms] : wanted)
            if (k >= 0 && k < t.count && std::isfinite (ms))
            {
                const auto& s = t.slices[(size_t) k];
                int64_t to = s.nextOrigin + (int64_t) std::llround (ms * rate / 1000.0);
                if (snap && ! juce::exactlyEqual (ms, 0.0))
                    to = snapToZero (to);
                moves.push_back ({ k, to, to > s.end });
            }
        orderMoves (moves);
        for (auto& m : moves)
        {
            auto& s = t.slices[(size_t) m.slice];
            const bool link = linked && s.nextIsSlice != 0 && m.slice + 1 < t.count;
            if (link && m.to == s.nextOrigin)
            {
                // back to 0 while linked: the next slice's start back where the chop put it, and this end on it
                flipperplug::trim::moveStart (t, m.slice + 1, s.nextOrigin);
                s.end = flipperplug::trim::clampEnd (t, m.slice, s.next);
            }
            else
                flipperplug::trim::moveEnd (t, m.slice, m.to, link);
        }
        flipperplug::applyTable (c, t);
    });
}

int64_t FlipperProcessor::sliceStartFrame (int slice) const
{
    return chopModel.markerOfSlice (slice) < 0 ? -1 : chopModel.sliceStart (slice);
}

int64_t FlipperProcessor::sliceStopFrame (int slice) const
{
    return chopModel.markerOfSlice (slice) < 0 ? -1 : chopModel.sliceStop (slice);
}

void FlipperProcessor::setSliceStartFrames (const std::vector<std::pair<int, int64_t>>& wanted)
{
    if (sample() == nullptr || wanted.empty() || chopModel.sampleRate <= 0.0)
        return;
    editChop ([&] (flipperplug::Chop& c) {
        auto t = flipperplug::makeTable (c);
        std::vector<Move> moves;
        for (auto [k, to] : wanted)
            if (k >= 0 && k < t.count)
                moves.push_back ({ k, to, to > t.slices[(size_t) k].start });
        orderMoves (moves);
        for (auto& m : moves)
            flipperplug::trim::moveStart (t, m.slice, m.to);
        flipperplug::applyTable (c, t);
        // past the offset's reach (the knob range MIDI moves, ±2000 ms): the marker's place goes along
        const auto reach = (int64_t) std::llround (2.0 * c.sampleRate);
        for (auto& m : moves)
            if (const int mi = c.markerOfSlice (m.slice); mi >= 0)
                if (auto& mk = c.markers[(size_t) mi]; std::abs (mk.pos - mk.origin) > reach)
                    mk.origin = mk.pos;
    });
}

void FlipperProcessor::setSliceStopFrames (const std::vector<std::pair<int, int64_t>>& wanted)
{
    if (sample() == nullptr || wanted.empty() || chopModel.sampleRate <= 0.0)
        return;
    const bool linked = getEndLinked();
    editChop ([&] (flipperplug::Chop& c) {
        auto t = flipperplug::makeTable (c);
        std::vector<Move> moves;
        for (auto [k, to] : wanted)
            if (k >= 0 && k < t.count)
                moves.push_back ({ k, to, to > t.slices[(size_t) k].end });
        orderMoves (moves);
        for (auto& m : moves)
        {
            const auto& s = t.slices[(size_t) m.slice];
            flipperplug::trim::moveEnd (t, m.slice, m.to, linked && s.nextIsSlice != 0 && m.slice + 1 < t.count);
        }
        flipperplug::applyTable (c, t);
    });
}

void FlipperProcessor::setEndLinked (bool on)
{
    endLinked = on;
    flipperplug::UserSettings::setInt ("endLinked", on ? 1 : 0);
}

// --- the map (message thread) -----------------------------------------------------------------------------------

void FlipperProcessor::setMidiMap (const midi::Map& m)
{
    midiModel = m;
    midi::makeTable (midiModel, midiTables.back());
    midiTables.publish();
    apvts.state.setProperty ("midiMap", midiModel.toString(), nullptr);
    sendChangeMessage();
}

void FlipperProcessor::learn (Target t)
{
    collect.on = false;
    rowSources.clear();
    learnRowMode = false;
    learnStep = 0;
    {
        const auto dropped = learnFifo.read (learnFifo.getNumReady());  // what came in before belongs to nothing
    }
    learnTarget = t;
    learnArmed = t != Target::none;
    sendChangeMessage();
}

void FlipperProcessor::learnRow()
{
    learn (Target::none);
    learnOrder = rowOrder();
    learnRowMode = true;
    learnStep = 0;
    learnTarget = learnOrder[0];
    learnArmed = true;
    sendChangeMessage();
}

void FlipperProcessor::forget (Target t)
{
    auto m = midiModel;
    m.forget (t);
    setMidiMap (m);
}

void FlipperProcessor::setEncoding (Target t, midi::Encoding e)
{
    auto m = midiModel;
    for (auto& b : m.binds)
        if (b.target == t && b.source == midi::Source::cc)
        {
            b.encoding = e;
            b.encodingByHand = true;
        }
    setMidiMap (m);
}

void FlipperProcessor::setBindingPickup (Target t, midi::Pickup p)
{
    auto m = midiModel;
    for (auto& b : m.binds)
        if (b.target == t)
            b.pickup = p;
    setMidiMap (m);
}

void FlipperProcessor::setLatch (Target t, bool on)
{
    auto m = midiModel;
    for (auto& b : m.binds)
        if (b.target == t)
            b.latch = on && midi::isHeld (t);
    setMidiMap (m);
}

void FlipperProcessor::setPickupCatch (bool on)
{
    pickupCatch = on;
    flipperplug::UserSettings::setInt ("midiPickup", on ? 1 : 0);
}

midi::Row FlipperProcessor::rowOrder() const
{
    return midi::rowFromString (flipperplug::UserSettings::getString ("midiRow", {}));
}

void FlipperProcessor::setRowOrder (const midi::Row& r) { flipperplug::UserSettings::setString ("midiRow", midi::rowToString (r)); }

void FlipperProcessor::saveMidiDefault() { flipperplug::UserSettings::setString ("midiMapDefault", midiModel.toString()); }

void FlipperProcessor::listenKeyswitch (bool on)
{
    if (on)
        listenArmed = fxListenArmed = false;  // one listen at a time
    ksListenedNote = -1;
    ksListenArmed = on;
    sendChangeMessage();
}

void FlipperProcessor::listenBaseNote (bool on)
{
    listenedNote = -1;
    listenArmed = on;
    sendChangeMessage();
}

bool FlipperProcessor::noteCollides (int note) const
{
    const bool drum = getDrumView();
    if (! drum && getExtendedChop())
        return false;
    const bool bound = std::any_of (midiModel.binds.begin(), midiModel.binds.end(), [note] (const midi::Binding& b) {
        return b.source == midi::Source::note && (int) b.number == note;
    });
    const int pad = padOfNote (note);
    return bound && (drum ? kitCellOf (note) >= 0 : pad >= 0 && pad < std::max (1, sliceCount()));
}

bool FlipperProcessor::anyNoteCollides() const
{
    for (auto& b : midiModel.binds)
        if (b.source == midi::Source::note && noteCollides ((int) b.number))
            return true;
    return false;
}

void FlipperProcessor::undo()
{
    stopLazyChop();
    closeMidiGestures();
    invalidateXyFxHold();
    history.undo();
}

void FlipperProcessor::redo()
{
    stopLazyChop();
    closeMidiGestures();
    invalidateXyFxHold();
    history.redo();
}

void FlipperProcessor::publishSelection()
{
    selectionSnapshots.back() = { selected, ++selectionRevision, selectedSet };
    selectionSnapshots.publish();
}

void FlipperProcessor::retireSamples()
{
    const auto* held = rtHeld.load();
    const auto* now = rtSample.load();
    std::lock_guard lk (sampleMutex);
    retired.erase (std::remove_if (retired.begin(), retired.end(), [&] (const auto& s) { return s.get() != held && s.get() != now; }),
                   retired.end());
}

// --- the message thread's side -------------------------------------------------------------------------------------

void FlipperProcessor::midiTick()
{
    tailNow.store (tailFromSettings(), std::memory_order_relaxed);  // (0.7.0: the host asks getTailLengthSeconds)
    // (0.7.0 outside review) a take that ended with no window open: to its file now (the window takes it when it opens)
    if (getActiveEditor() == nullptr && ! takeWaiting.has_value() && rec.state() == flipperplug::Recorder::State::finished)
    {
        WaitingTake w;
        w.file = finishRecording (&w.error, &w.unsaved);
        takeWaiting = std::move (w);
    }
    // (0.7.0 safety net) a block that held a NaN or an infinity went out silent and the voices let go; here, on the
    // message thread, the fx rack and the cells' inserts are built afresh (their models may still hold it)
    if (rebuildWanted.exchange (false) && engineRate > 0.0)
    {
        suspendProcessing (true);
        rack.prepare (engineRate, std::max (1, getBlockSize()));
        rack.set (rackSettings());
        kit.prepare (engineRate, std::max (1, getBlockSize()), true);  // (0.7.0 outside review: its returns and inserts anew too)
        publishKitFx();
        panicFlushPending.store (false, std::memory_order_release);  // tails already freshly rebuilt above; never re-mute on next block
        suspendProcessing (false);
    }
    if (inMidiTick)
        return;  // an action run from here (undo closes the MIDI moves first) is already inside it
    const juce::ScopedValueSetter<bool> inside (inMidiTick, true);
    const double now = nowSeconds();
    retireSamples();
    retirePreviews();

    // the parameters MIDI moved: set as a gesture (the host records it, one undo step per move)
    for (int i = 0; i < numParamTargets; ++i)
    {
        auto* p = paramObj[(size_t) i];
        const auto stamp = paramOutStamp[(size_t) i].load (std::memory_order_acquire);
        if (p != nullptr && stamp > paramAckSent[(size_t) i])
        {
            const float norm = paramOut[(size_t) i].load (std::memory_order_relaxed);
            if (! paramGestureOpen[(size_t) i])
            {
                p->beginChangeGesture();
                paramGestureOpen[(size_t) i] = true;
            }
            if (std::abs (p->getValue() - norm) > 1.0e-7f)
                p->setValueNotifyingHost (norm);
            paramAckSent[(size_t) i] = stamp;
            paramAck[(size_t) i].store (stamp, std::memory_order_release);
            paramMoveAt[(size_t) i] = now;
        }
        else if (paramGestureOpen[(size_t) i] && now - paramMoveAt[(size_t) i] > gesturePause)
        {
            p->endChangeGesture();
            paramGestureOpen[(size_t) i] = false;
        }
    }

    mirrorPlayMode();  // (0.5.1) the old keys and scratch switches follow play mode

    // the slices MIDI moved: into the chop (one undo step per move), the table published again with the ack
    {
        const auto& snap = workSnaps.read();
        if (snap.editSeq > midiAckSent && snap.base >= foreignRevision && snap.work.count == chopModel.sliceCount()
            && snap.work.frames == chopModel.frames)
        {
            if (! sliceGestureOpen)
            {
                beginChopGesture();
                sliceGestureOpen = true;
            }
            flipperplug::applyTable (chopModel, snap.work);
            midiAckSent = snap.editSeq;
            publishChop (true);
            sliceMoveAt = now;
            sendChangeMessage();
        }
        else if (sliceGestureOpen && now - sliceMoveAt > gesturePause)
        {
            endChopGesture();
            sliceGestureOpen = false;
        }
    }
    if (slicesKnobGesture && now - slicesKnobAt > gesturePause)
    {
        endChopGesture();
        slicesKnobGesture = false;
    }

    // the screen's own actions (taken out of the queue first, then run)
    {
        std::array<Command, queueSize> taken;
        int count = 0;
        {
            const auto scope = commandFifo.read (commandFifo.getNumReady());
            for (int i = 0; i < scope.blockSize1; ++i)
                taken[(size_t) count++] = commandQueue[(size_t) (scope.startIndex1 + i)];
            for (int i = 0; i < scope.blockSize2; ++i)
                taken[(size_t) count++] = commandQueue[(size_t) (scope.startIndex2 + i)];
        }
        for (int i = 0; i < count; ++i)
            handleCommand (taken[(size_t) i]);
    }

    // learning
    {
        const auto scope = learnFifo.read (learnFifo.getNumReady());
        auto take = [&] (const LearnMessage& m) {
            if (learnTarget == Target::none)
                return;
            midi::Binding b;
            b.target = learnTarget;
            b.channel = (uint8_t) (m.status & 15);
            const int type = m.status & 0xf0;
            b.source = type == 0x90 ? midi::Source::note : (type == 0xe0 ? midi::Source::bend : midi::Source::cc);
            b.number = type == 0xe0 ? (uint8_t) 0 : (uint8_t) (m.data1 & 127);
            if (collect.on)
            {
                if (collect.b.sameSource (b) && b.source == midi::Source::cc && collect.count < (int) collect.values.size())
                    collect.values[(size_t) collect.count++] = m.data2;
                else if (collect.b.source == midi::Source::cc && b.source == midi::Source::cc && b.channel == collect.b.channel
                         && collect.b.number < 32 && (int) b.number == (int) collect.b.number + 32)
                    collect.fine = true;  // a 14-bit pair: its fine CC comes right after the coarse one
                return;
            }
            // the pitch wheel moves a knob or the platter (not a switch, a key or the platter's hold)
            const auto& in = midi::info (learnTarget);
            if (b.source == midi::Source::bend && (in.kind != midi::Kind::knob || learnTarget == Target::platterHold))
                return;
            // a row takes knobs, each once (the knob just bound keeps sending as it turns)
            if (learnRowMode
                && (b.source != midi::Source::cc
                    || std::any_of (rowSources.begin(), rowSources.end(), [&] (const midi::Binding& o) { return o.sameSource (b); })))
                return;
            collect.on = true;
            collect.b = b;
            collect.values[0] = m.data2;
            collect.count = 1;
            collect.fine = false;
            collect.since = now;
            if (b.source == midi::Source::note || b.source == midi::Source::bend)
                finishLearn();
        };
        for (int i = 0; i < scope.blockSize1; ++i)
            take (learnQueue[(size_t) (scope.startIndex1 + i)]);
        for (int i = 0; i < scope.blockSize2; ++i)
            take (learnQueue[(size_t) (scope.startIndex2 + i)]);
    }
    if (collect.on && (collect.count >= 4 || now - collect.since >= learnWindow))
        finishLearn();

    // pad 1's note, heard
    if (const int n = listenedNote.exchange (-1); n >= 0)
    {
        setBaseNote (n);
        sendChangeMessage();
    }
    // the fx pads' first note, heard (0.5.0)
    if (const int n = fxListenedNote.exchange (-1); n >= 0)
    {
        setFxNote (n);
        sendChangeMessage();
    }
    // the keyswitches' first note, heard (0.5.2)
    if (const int n = ksListenedNote.exchange (-1); n >= 0)
    {
        setKeyswitchNote (n);
        sendChangeMessage();
    }

    // the selection follows the slice the last note played (as the screen does), also with no screen open: a
    // MIDI skip acts on it
    int played = 0;
    if (const auto c = lastPlayed (played); c != playedFollowed)
    {
        playedFollowed = c;
        // (레네, after 0.7.2) several picked stay picked (a click changes them, a note does not)
        if (! isKeysMode() && played < sliceCount() && ! isLazyChopping() && selection().size() <= 1 && selected != played)
        {
            setSelectedSlice (played);
            sendChangeMessage();
        }
    }
}

void FlipperProcessor::finishLearn()
{
    if (! collect.on)
        return;
    collect.on = false;
    auto b = collect.b;
    b.target = learnTarget;
    // a switch or a key counts its CC as pressed or not (a button sending 127 at each press is no endless knob)
    const auto kind = midi::info (b.target).kind;
    const bool counts = b.source == midi::Source::cc && kind != midi::Kind::toggle && kind != midi::Kind::key;
    b.encoding = counts ? midi::detect (collect.values.data(), collect.count) : midi::Encoding::absolute;
    b.encodingByHand = false;
    // a 14-bit pair (a fine fader, a touch strip): one source, read as 0..16383 (a knob, the platter)
    if (collect.fine && b.source == midi::Source::cc && b.number < 32 && kind == midi::Kind::knob && b.target != Target::platterHold)
    {
        b.source = midi::Source::cc14;
        b.encoding = midi::Encoding::absolute;
    }
    if (const auto* old = midiModel.find (b.target))
        b.pickup = old->pickup;
    auto m = midiModel;
    m.bind (b);
    setMidiMap (m);
    if (learnRowMode)
    {
        rowSources.push_back (b);
        if (++learnStep < (int) learnOrder.size())
        {
            learnTarget = learnOrder[(size_t) learnStep];
            sendChangeMessage();
            return;
        }
    }
    learnTarget = Target::none;
    learnRowMode = false;
    learnStep = 0;
    rowSources.clear();
    learnArmed = false;
    sendChangeMessage();
}

void FlipperProcessor::closeMidiGestures()
{
    midiTick();  // what MIDI moved goes in first
    for (int i = 0; i < numParamTargets; ++i)
        if (paramGestureOpen[(size_t) i])
        {
            paramObj[(size_t) i]->endChangeGesture();
            paramGestureOpen[(size_t) i] = false;
        }
    if (sliceGestureOpen)
    {
        endChopGesture();
        sliceGestureOpen = false;
    }
    if (slicesKnobGesture)
    {
        endChopGesture();
        slicesKnobGesture = false;
    }
}

// a knob the message thread moves (slices, chaos): where a command takes it from `cur` (both 0..1 of its range),
// with the binding's pickup; false = an absolute knob that has not caught the value yet
bool FlipperProcessor::messageKnob (const Command& c, float cur, float& next)
{
    auto& pk = messagePick[(size_t) c.target];
    next = cur;
    if (c.op == Command::reset || c.op == Command::press)
    {
        const auto range = midi::knobRange (c.target);
        next = range.convertTo0to1 (midi::knobDefault (c.target));
        return true;
    }
    if (c.op == Command::step)
    {
        next = juce::jlimit (0.0f, 1.0f, cur + c.value * 0.01f);
        return true;
    }
    const float want = juce::jlimit (0.0f, 1.0f, c.value);
    const auto* b = midiModel.find (c.target);
    const bool catchUp = b != nullptr && (b->pickup == midi::Pickup::catchUp || (b->pickup == midi::Pickup::setting && getPickupCatch()));
    const int value = juce::roundToInt (want * 127.0f);
    if (catchUp)
    {
        if (pk.applied && std::abs (cur - pk.appliedNorm) > 1.0e-4f)
            pk.caught = false;  // moved elsewhere since (the screen, undo): catch it again
        if (! pk.caught)
        {
            const bool near = std::abs (want - cur) <= 1.0f / 127.0f + 1.0e-6f;
            const bool crossed = pk.lastValue >= 0 && ((float) pk.lastValue / 127.0f - cur) * (want - cur) <= 0.0f;
            pk.lastValue = value;
            if (! near && ! crossed)
                return false;
            pk.caught = true;
        }
    }
    pk.lastValue = value;
    next = want;
    return true;
}

// the panel's knobs and the engine as the screen moves them: the shown cell to the value, the other picked cells by as
// much (each from where it was); a note: the knob's default, the engine's next
void FlipperProcessor::midiCells (const Command& c, const char* what)
{
    const int shown = drumShown.load();
    auto* q0 = apvts.getParameter (cellParamId (shown, what));
    if (q0 == nullptr)
        return;
    const float cur = q0->getValue();
    float next = cur;
    if (midi::info (c.target).kind == midi::Kind::seg)
    {
        const int items = std::max (2, midi::info (c.target).items), last = items - 1;
        const int now = juce::roundToInt (cur * (float) last);
        const int to = c.op == Command::set    ? juce::roundToInt (juce::jlimit (0.0f, 1.0f, c.value) * (float) last)
                       : c.op == Command::step ? juce::jlimit (0, last, now + (c.value > 0.0f ? 1 : -1))
                                               : (now + 1) % items;
        next = (float) to / (float) last;
    }
    else if (c.op == Command::reset || c.op == Command::press)
        next = q0->getDefaultValue();
    else if (! messageKnob (c, cur, next))
        return;  // not caught yet
    const float by = next - cur;
    const auto cells = drumCells.load();
    for (int cell = 0; cell < flipperplug::DrumKit::numCells; ++cell)
        if ((cells >> cell) & 1u)
            if (auto* q = apvts.getParameter (cellParamId (cell, what)))
            {
                const float v = cell == shown || midi::info (c.target).kind == midi::Kind::seg ? next : juce::jlimit (0.0f, 1.0f, q->getValue() + by);
                if (std::abs (v - q->getValue()) > 1.0e-7f)
                {
                    q->beginChangeGesture();
                    q->setValueNotifyingHost (v);
                    q->endChangeGesture();
                }
            }
    auto& pk = messagePick[(size_t) c.target];
    pk.applied = true;
    pk.appliedNorm = next;
}

void FlipperProcessor::handleCommand (const Command& c)
{
    if (onMidiCommand && onMidiCommand (c.target, (int) c.op, c.value))
        return;
    const auto sign = [] (float v) { return v > 0.0f ? 1 : (v < 0.0f ? -1 : 0); };
    switch (c.target)
    {
        case Target::skip:
        {
            const bool on = c.op == Command::flip || c.op == Command::press || (c.op == Command::set && c.value >= 0.5f)
                            || (c.op == Command::step && c.value > 0.0f);
            const int count = sliceCount();
            const auto sel = selection();
            const bool every = std::count_if (sel.begin(), sel.end(), [count] (int k) { return k < count; }) >= count;
            if (on && count > 0 && ! every)
                skipSlices (sel);
            break;
        }
        case Target::applyTo:
        {
            const int count = sliceCount();
            const int cur = count > 1 && (int) selection().size() >= count ? 1 : 0;
            const int next = c.op == Command::set    ? (c.value >= 0.5f ? 1 : 0)
                             : c.op == Command::step ? juce::jlimit (0, 1, cur + sign (c.value))
                                                     : 1 - cur;
            if (next != cur)
            {
                if (next == 1)
                    selectAll();
                else
                    setSelectedSlice (getSelectedSlice());
            }
            break;
        }
        case Target::slices:
        {
            if (sample() == nullptr)
                break;
            const auto range = midi::knobRange (Target::slices);
            float next = 0.0f;
            if (! messageKnob (c, range.convertTo0to1 ((float) chopModel.sensitivity), next))
                break;  // not caught yet
            const float v = range.snapToLegalValue (range.convertFrom0to1 (next));
            if (std::abs (v - (float) chopModel.sensitivity) > 1.0e-6f)
            {
                if (! slicesKnobGesture)
                {
                    beginChopGesture();
                    slicesKnobGesture = true;
                }
                chopAtHits ((double) v);
                slicesKnobAt = nowSeconds();
            }
            auto& pk = messagePick[(size_t) Target::slices];
            pk.applied = true;
            pk.appliedNorm = range.convertTo0to1 ((float) chopModel.sensitivity);
            break;
        }
        case Target::chaos:
        {
            // the die's pips: not an undo step (as the magnet); catch when passing, as every absolute knob
            const auto range = midi::knobRange (Target::chaos);
            float next = 0.0f;
            if (! messageKnob (c, range.convertTo0to1 ((float) getChaos()), next))
                break;
            setChaos ((double) range.snapToLegalValue (range.convertFrom0to1 (next)), false);
            auto& pk = messagePick[(size_t) Target::chaos];
            pk.applied = true;
            pk.appliedNorm = range.convertTo0to1 ((float) getChaos());
            break;
        }
        case Target::dice:
            rollDice();  // (the screen, when open, rolls it with its animation instead)
            break;
        case Target::division:
        {
            if (sample() == nullptr || isLazyChopping())
                break;
            const bool split = chopModel.splitGrid;
            const auto& counts = flipperplug::Chop::splitCounts;
            int cur = -1;
            if (split)
            {
                const auto i = std::find (counts.begin(), counts.end(), std::min (chopModel.splitCount, sliceCapacity()));
                if (i != counts.end())
                    cur = (int) (i - counts.begin());
            }
            else if (chopModel.method == flipperplug::ChopMethod::beats)
                for (int i = 0; i < (int) divisionBeats.size(); ++i)
                    if (std::abs (chopModel.beats - divisionBeats[(size_t) i]) < 1.0e-6)
                        cur = i;
            const int last = split ? (int) counts.size() - (getExtendedChop() ? 1 : 2) : (int) divisionBeats.size() - 1;
            const int next = c.op == Command::set    ? juce::roundToInt (juce::jlimit (0.0f, 1.0f, c.value) * (float) last)
                             : c.op == Command::step ? juce::jlimit (0, last, (cur < 0 ? 2 : cur) + sign (c.value))
                                                     : (cur + 1) % (last + 1);
            if (next != cur)
            {
                if (split)
                    chopEqualParts (counts[(size_t) next]);
                else
                    chopAtBeats (divisionBeats[(size_t) next]);
            }
            break;
        }
        case Target::reChop:
            if (sample() != nullptr)
            {
                // the method showing: the chop's own; after hand edits or a roll of the die, the tab shown last
                const auto m = chopModel.method;
                // (0.7.1) the lazy chop's tab has no re-chop (the window shows none): nothing, its markers stay
                if (chopTabShown == 2 || (chopTabShown < 0 && m == flipperplug::ChopMethod::tap))
                    break;
                if (chopTabShown == 1 || (chopTabShown < 0 && m == flipperplug::ChopMethod::beats))
                    reChopGrid();
                else
                    chopAtHits (chopModel.sensitivity);
            }
            break;
        case Target::lazy:
            if (isLazyChopping())
                stopLazyChop();
            else
                startLazyChop();
            break;
        case Target::magnet:
            setSnap (c.op == Command::set ? c.value >= 0.5f : (c.op == Command::step ? c.value > 0.0f : ! getSnap()));
            break;
        case Target::scratchZone:
            setScratchZone (c.op == Command::set ? c.value >= 0.5f : (c.op == Command::step ? c.value > 0.0f : ! getScratchZone()));
            break;
        case Target::undo: undo(); break;
        case Target::redo: redo(); break;
        // (0.7.1) the drum screen's panel: every picked cell
        case Target::samplePrevious: case Target::sampleNext:
            if (! isLoading()) stepSampleInFolder (c.target == Target::samplePrevious ? -1 : 1);
            break;
        case Target::cellPrevious: case Target::cellNext:
            stepCellInFolder (drumShown.load(), c.target == Target::cellPrevious ? -1 : 1, {}, [] {});
            break;
        case Target::cellReverse:
        {
            const bool next = c.op == Command::set ? c.value >= 0.5f : ! isCellReverse (drumShown.load());
            tripper::History::Scope one (history);
            const auto cells = drumCells.load();
            for (int k = 0; k < flipperplug::DrumKit::numCells; ++k)
                if ((cells >> k) & 1u) setCellReverse (k, next);
            break;
        }
        case Target::glide:
        {
            juce::NormalisableRange<float> range (0, flipper::Engine::maxMelodyGlideMs, 1.0f);
            range.setSkewForCentre (150.0f);
            float norm = 0;
            if (! messageKnob (c, range.convertTo0to1 (getMelodyGlideMs()), norm)) break;
            setMelodyGlideMs (range.snapToLegalValue (range.convertFrom0to1 (norm)));
            auto& pick = messagePick[(size_t) Target::glide];
            pick.applied = true;
            pick.appliedNorm = range.convertTo0to1 (getMelodyGlideMs());
            break;
        }
        case Target::cellChoke:
        case Target::cellVolume: case Target::cellPan: case Target::cellPitch: case Target::cellAttack: case Target::cellRelease:
        case Target::cellEngine: case Target::cellFilter: case Target::cellPunch: case Target::cellDistort: case Target::cellCrush:
        case Target::cellTape: case Target::cellEcho: case Target::cellSpace:
            midiCells (c, midi::cellParamOf (c.target));
            break;
        case Target::cellPreview:
            if (const auto s = cellSample (drumShown.load()); c.value >= 0.5f && s != nullptr)
                startPreview (s);
            else
                stopPreview();
            break;
        case Target::cellNormalize:
        case Target::cellTruncate:
        {
            tripper::History::Scope one (history);  // (one undo step, as the key's)
            const auto cells = drumCells.load();
            for (int cell = 0; cell < flipperplug::DrumKit::numCells; ++cell)
                if ((cells >> cell) & 1u)
                    c.target == Target::cellNormalize ? (void) normalizeCell (cell) : (void) truncateCell (cell);
            break;
        }
        // (0.7.1) the whole sample's keys, preview while held, the channels heard
        case Target::truncate: truncateToRange(); break;
        case Target::normalize: normalizeGain(); break;
        case Target::preview:
            if (c.value >= 0.5f && sample() != nullptr)
                startPreview (sample());
            else
                stopPreview();
            break;
        case Target::channels:
        {
            const int cur = (int) getChannels(), last = flipperplug::numChannelModes - 1;
            const int next = c.op == Command::set    ? juce::roundToInt (juce::jlimit (0.0f, 1.0f, c.value) * (float) last)
                             : c.op == Command::step ? juce::jlimit (0, last, cur + sign (c.value))
                                                     : (cur + 1) % (last + 1);
            setChannels ((flipperplug::Channels) next);
            break;
        }
        // pages, help, chop by: the screen's (no screen open: nothing); the parameters and the slices never come here
        default: break;
    }
    sendChangeMessage();
}

// --- the audio thread's side ----------------------------------------------------------------------------------------

void FlipperProcessor::holdSample()
{
    const flipperplug::SampleData* p = nullptr;
    do
    {
        p = rtSample.load();
        rtHeld.store (p);
    } while (p != rtSample.load());
    rt->sample = p;
}

float FlipperProcessor::paramNow (int i) const
{
    const auto& r = *rt;
    if (r.paramStamp[(size_t) i] > paramAck[(size_t) i].load (std::memory_order_acquire))
        return paramObj[(size_t) i]->convertFrom0to1 (r.paramNorm[(size_t) i]);
    return paramRaw[(size_t) i]->load (std::memory_order_relaxed);
}

void FlipperProcessor::syncWork()
{
    auto& r = *rt;
    const auto& t = table.read();
    if (t.revision == r.workRevision)
        return;
    // moves made on another table (the screen, undo, a new chop) may belong to other slices now: dropped
    const bool stale = t.foreign > r.workRevision || t.count != r.work.count || t.frames != r.work.frames;
    bool any = false;
    for (auto& s : r.stamp)
        for (auto& f : s)
        {
            if (stale || f <= t.midiAck)
                f = 0;
            any = any || f != 0;
        }
    r.old = r.work;
    r.work = t;
    r.workRevision = t.revision;
    if (! any)
        return;
    // the moves not written back yet, on top of the new table (starts first: an end is where it was, after them)
    for (int k = 0; k < r.work.count; ++k)
        if (r.stamp[(size_t) k][fStart] != 0)
            flipperplug::trim::moveStart (r.work, k, r.old.slices[(size_t) k].start);
    for (int k = 0; k < r.work.count; ++k)
    {
        auto& s = r.work.slices[(size_t) k];
        const auto& o = r.old.slices[(size_t) k];
        const auto& st = r.stamp[(size_t) k];
        if (st[fEnd] != 0)
            s.end = flipperplug::trim::clampEnd (r.work, k, o.end);
        if (st[fTune] != 0)
            s.tune = o.tune;
        if (st[fLevel] != 0)
            s.level = o.level;
        if (st[fAttack] != 0)
            s.attack = o.attack;
        if (st[fRelease] != 0)
            s.release = o.release;
        if (st[fFilter] != 0) s.filter = o.filter;
        if (st[fReverse] != 0)
            s.reverse = o.reverse;
    }
}

bool FlipperProcessor::pushEvent (const flipper::Event& e)
{
    if (numEvents >= maxEvents)
        return false;
    events[(size_t) numEvents++] = e;
    return true;
}

void FlipperProcessor::configureEngine()
{
    const auto& t = rt->work;
    const double scale = t.frames > 0 ? (double) sourceFrames.load() / (double) t.frames : 0.0;
    const auto at = [scale] (int64_t f) { return (int64_t) std::llround ((double) f * scale); };
    const bool hold = paramNow (paramIndexOf (Target::padPlays)) < 0.5f;
    // (0.7.4) each slice's region and settings go to the engine only when what they are made from changed (all 64
    // were made and sent every block: an llround, a pow, two seq_cst stores and the settings each)
    auto& sent = rt->sent;
    const bool sameScale = sent.valid && std::bit_cast<uint64_t> (scale) == std::bit_cast<uint64_t> (sent.scale) && hold == sent.hold;
    if (! sameScale || t.rangeStart != sent.rangeStart || t.rangeEnd != sent.rangeEnd)
        engine.setRange (at (t.rangeStart), at (t.rangeEnd));
    sent.rangeStart = t.rangeStart;
    sent.rangeEnd = t.rangeEnd;
    for (int k = 0; k < maxSlices; ++k)
    {
        auto& was = sent.slices[(size_t) k];
        if (k >= t.count)
        {
            if (! sent.valid || was.used)
                engine.setRegion (k, 0, 0);
            was.used = false;
            continue;
        }
        const auto& sl = t.slices[(size_t) k];
        if (sameScale && was.used && was.start == sl.start && was.end == sl.end && was.tune == sl.tune && was.reverse == sl.reverse
            && was.scratch == sl.scratch && std::bit_cast<uint32_t> (was.level) == std::bit_cast<uint32_t> (sl.level)
            && std::bit_cast<uint32_t> (was.attack) == std::bit_cast<uint32_t> (sl.attack)
            && std::bit_cast<uint32_t> (was.release) == std::bit_cast<uint32_t> (sl.release)
            && std::bit_cast<uint32_t> (was.filter) == std::bit_cast<uint32_t> (sl.filter))
            continue;
        was = { true, sl.start, sl.end, sl.tune, sl.reverse, sl.scratch, sl.level, sl.attack, sl.release, sl.filter };
        flipper::PadParams p;
        p.tune = (double) sl.tune / 100.0;
        p.reverse = sl.reverse != 0;
        p.play = hold ? flipper::Play::hold : flipper::Play::oneShot;
        p.attack = (double) sl.attack / 1000.0;
        p.release = (double) sl.release / 1000.0;
        p.gain = (double) (sl.level <= -59.95f ? 0.0f : juce::Decibels::decibelsToGain (std::round (sl.level * 10.0f) / 10.0f));
        p.scratch = sl.scratch;  // its own scratch pattern (0.5.0 step 7)
        p.filter = sl.filter;    // per-slice 1-knob DJ filter (Flipper 2.0)
        // the slice plays from its start to its end (its next marker, trimmed or extended: 0.5.0)
        engine.setRegion (k, at (sl.start), at (sl.end));
        engine.setPadParams (k, p);
    }
    sent.scale = scale;
    sent.hold = hold;
    sent.valid = true;
    const auto env = [this] (Target t) { return (double) paramNow (paramIndexOf (t)); };
    engine.setMelodyEnvelope ({ env (Target::envOn) >= 0.5, env (Target::envAttack) / 1000.0, env (Target::envDecay) / 1000.0,
                                env (Target::envSustain) / 100.0, env (Target::envRelease) / 1000.0 });
    engine.setSampleInfo (sampleInfoNow());
    rack.set (rackSettingsNow());
    configureRecord();
}

// --- the record (0.5.0 step 6) --------------------------------------------------------------------------------------

void FlipperProcessor::configureRecord()
{
    const auto now = [this] (Target t) { return paramNow (paramIndexOf (t)); };
    // (0.6.1) ▶ turns the record, always: the DAW stopped too (a preview). Following the song only adds that the DAW's
    // start and stop press ▶ and ■ (processBlock), and that while the DAW plays the record is locked to the song from
    // its cue. Play moved by the DAW starts at once (on the grid) and stops as the spin-down says; moved by a person,
    // MIDI or automation it starts and stops over the record's start and stop times
    const bool play = ! rtDrumMode && now (Target::recPlay) >= 0.5f;
    const bool follow = now (Target::recCue) >= 0.5f && ! isStandalone();
    if (recPlaySync.exchange (false, std::memory_order_relaxed))
    {
        recPlayWas = play;  // (a state: as it is)
        recByDaw = false;
    }
    else if (play != recPlayWas)
    {
        recPlayWas = play;
        recByDaw = recPlayByDaw;
    }
    flipper::record::Settings s;
    s.motor = play;
    const double secondsPerBeat = 60.0 / (blockBpm > 0.0 ? blockBpm : 120.0);
    const double startTime = recordStartBeats ((int) std::lround (now (Target::recStart))) * secondsPerBeat;
    const double stopTime = recordStopBeats ((int) std::lround (now (Target::recStop))) * secondsPerBeat;
    s.startSeconds = startTime;
    s.stopSeconds = stopTime;
    if (follow && recByDaw)
    {
        s.startSeconds = 0.0;
        s.stopSeconds = now (Target::recSpin) >= 0.5f ? spinDownSeconds : 0.0;
        s.startSeconds = now (Target::recSpinUp) >= 0.5f ? spinUpSeconds : 0.0;  // (레네, after 0.7.2: its mirror)
    }
    s.sync = follow;
    // the hold (0.6.1, "판 잡기"): over the record's stop time, back over its start time; the pads with it
    s.brake = now (Target::recHold) >= 0.5f;
    s.brakeStartSeconds = startTime;
    s.brakeStopSeconds = stopTime;
    s.push = (double) now (Target::recPush);
    s.grab = rawRecGrab->load (std::memory_order_relaxed) >= 0.5f;
    s.hand = ((double) rawRecHand->load (std::memory_order_relaxed) - 0.5) * handTurns;
    // the hand grabs at the centre (handGrab puts it there): a move made before the grab reached the audio thread
    // counts from there a block later, never lost
    if (s.grab && ! recGrabWas)
        s.hand = 0.0;
    recGrabWas = s.grab;
    s.fader = (double) now (Target::recFader);
    s.curve = (double) now (Target::recCurve);
    s.cutIn = (double) recCutIn.load (std::memory_order_relaxed);
    // (0.6.3) rec_fader is how open the fader is (1 open); "reversed" only says which end of the slot is open, on the
    // screen and for MIDI (applyBinding): the sound never swaps
    s.reverse = false;
    // scratch patterns (0.5.0 step 7): the record row's pick and a cycle's length
    s.pattern = juce::jlimit (0, flipper::scratch::numShapes - 1, (int) std::lround (now (Target::recPattern)));
    s.patternBeats = flipper::scratch::lengthBeats ((int) std::lround (now (Target::recLength)));
    engine.setRecord (s);
}

void FlipperProcessor::applyFine (const midi::Binding& b, int slot, int value, int offset)
{
    const double x = (double) juce::jlimit (0, 16383, value) / 16383.0;
    if (midi::isRecordInput (b.target))
    {
        applyRecord (b, slot, false, true, 0, x, offset);
        return;
    }
    // a knob: the finer value as it is (no pickup: the sharp fader's short travel wants every step)
    if (const int pi = paramIndexOf (b.target); pi >= 0 && midi::info (b.target).kind == Kind::knob)
    {
        moveParam (pi, b.target == Target::recFader ? faderFromPlace ((float) x) : (float) x, offset);
        if (b.target == Target::stripFilterPos)
            holdFilterStrip ((float) x, offset);
        return;
    }
    applyBinding (b, false, juce::roundToInt (x * 127.0), offset);
}

void FlipperProcessor::applyRecord (const midi::Binding& b, int slot, bool note, bool on, int value, double fine, int offset)
{
    using flipper::record::Input;
    const double sens = std::isfinite (b.sensitivity) && b.sensitivity > 0.0f ? (double) b.sensitivity : 1.0;
    const int source = slot % flipper::record::maxSources;
    const auto push = [&] (Input in, double v) { pushEvent (flipper::Event::recordInput (offset, in, v, source)); };
    switch (midi::platterRole (b))
    {
        case midi::PlatterRole::hold:
            // a note or pad while held; a button's CC from 64 up
            push (Input::hold, (note ? on : (b.source == midi::Source::cc ? value >= 64 : fine >= 0.5)) ? 1.0 : 0.0);
            break;
        case midi::PlatterRole::jog:
        {
            // an endless knob: a step is 1/48 of a turn (an endless knob's 24 clicks: half a turn), times the sensitivity
            if (const int steps = midi::relativeSteps (b.encoding, value); steps != 0)
                push (Input::jog, (double) steps * sens / 48.0);
            break;
        }
        case midi::PlatterRole::touch:
        {
            // a position: its whole travel is half a turn (0.9 s of groove), times the sensitivity
            const double x = b.source == midi::Source::cc14 ? fine : (double) value / 127.0;
            push (Input::touch, x * 0.5 * sens);
            break;
        }
        case midi::PlatterRole::wheel:
        {
            // the pitch wheel: its centre (8192) plays as it is; up pushes, down pulls on to backwards
            const double v = fine * 16383.0 - 8192.0;
            push (Input::wheel, juce::jlimit (-1.0, 1.0, (v >= 0.0 ? v / 8191.0 : v / 8192.0) * sens));
            break;
        }
    }
}

void FlipperProcessor::applyHeld (const midi::Binding& b, int slot, bool down, int offset)
{
    const int pad = midi::fxPadOf (b.target);
    const bool screenLatch = pad >= 0 && getFxLatch();  // (the fx pads' own latch: the press decides, as a pad on the screen)
    const bool inSlot = slot >= 0 && slot < (int) heldDown.size();
    if (inSlot)
        heldLatchedBind[(size_t) slot] = b;
    if (! b.latch && ! screenLatch)
    {
        // while held: only the edges (a button that sends 127 again while held, or 0 again, does nothing more)
        if (inSlot)
        {
            if (heldDown[(size_t) slot] == down)
                return;
            heldDown[(size_t) slot] = down;
        }
        releaseHeld (b, slot, down, offset);
        return;
    }
    // a toggle: each press (a note-on, a CC from 64 up: a button that sends 127 only too) turns it on, then off; a
    // let-go does nothing
    if (inSlot)
        heldDown[(size_t) slot] = down;
    if (! down)
        return;
    if (screenLatch)
    {
        renderTo (offset);
        fxSlot (pad, true, offset);
        return;
    }
    if (! inSlot)
        return;
    const bool on = heldLatched[(size_t) slot] = ! heldLatched[(size_t) slot];
    releaseHeld (b, slot, on, offset);
}

void FlipperProcessor::letGoLatched (int offset)
{
    heldDown.fill (false);
    for (size_t i = 0; i < heldLatched.size(); ++i)
        if (heldLatched[i])
        {
            heldLatched[i] = false;
            releaseHeld (heldLatchedBind[i], (int) i, false, offset);
        }
}

void FlipperProcessor::releaseHeld (const midi::Binding& b, int slot, bool on, int offset)
{
    if (b.target == Target::platterHold)
        applyRecord (b, slot, true, on, 0, 0.0, offset);  // the hand on the record
    else if (const int pad = midi::fxPadOf (b.target); pad >= 0)
    {
        renderTo (offset);
        fxSlot (pad, on, offset);  // the fx pad's slot (pad 1: the fader's cut)
    }
    else if (b.target == Target::preview || b.target == Target::cellPreview)
        sendCommand ({ b.target, Command::set, on ? 1.0f : 0.0f });
    else if (b.target == Target::scratchHear)
    {
        renderTo (offset);
        hearPatternAt (on, offset);
    }
    else
        moveParam (paramIndexOf (b.target), on ? 1.0f : 0.0f, offset);  // the hold, the strips
}

// --- the effect rack's settings (0.5.0) -----------------------------------------------------------------------------

template <typename Get>
flipper::fx::Settings FlipperProcessor::rackSettingsFrom (Get&& value) const
{
    namespace fx = flipper::fx;
    // a NaN or an infinity from anywhere never reaches the rack
    const auto val = [&] (Target t) {
        const float v = (float) value (t);
        return std::isfinite (v) ? v : 0.0f;
    };
    const auto on = [&] (Target t) { return val (t) >= 0.5f; };
    const auto index = [&] (Target t, int items) { return juce::jlimit (0, items - 1, (int) std::lround (val (t))); };
    const auto unit = [&] (Target t) { return juce::jlimit (0.0f, 1.0f, val (t)); };
    const auto bipolar = [&] (Target t) { return juce::jlimit (-1.0f, 1.0f, val (t)); };
    fx::Settings s;
    s.echoToneFirst = echoToneNew.load (std::memory_order_relaxed);  // (0.7.1: a project from before: as it played)
    s.on = on (Target::fxOn);
    for (int k = 0; k < fx::numSlots; ++k)
    {
        s.amount[(size_t) k] = unit (midi::fxBig (k));
        s.lamp[(size_t) k] = k == fx::numSlots - 1 ? true : on (midi::fxLamp (k));  // the all slot's lamp is fx on
    }
    s.filterType = (fx::FilterType) index (Target::fxFilterType, 3);
    s.filter24 = index (Target::fxFilterSlope, 2) == 1;
    s.filterReso = unit (Target::fxFilterReso);
    s.filterCircuit = (fx::Circuit) index (Target::fxFilterCircuit, 2);
    s.filterEnd = index (Target::fxFilterPlace, 2) == 1;
    s.punchMode = (fx::PunchMode) index (Target::fxPunchMode, 2);
    s.punchSnap = unit (Target::fxPunchSnap);
    s.punchMix = unit (Target::fxPunchMix);
    s.distortType = (fx::DistortType) index (Target::fxDistortType, fx::numDistortTypes);
    s.distortTone = bipolar (Target::fxDistortTone);
    s.distortFocus = unit (Target::fxDistortFocus);
    s.distortMix = unit (Target::fxDistortMix);
    s.distortFlux = unit (Target::fxDistortFlux);
    s.crushMode = (fx::Settings::CrushMode) index (Target::fxCrushMode, 3);
    s.crushDelta = index (Target::fxCrushOutput, 2) == 1;
    s.crushRate = unit (Target::fxCrushRate);
    s.crushSmooth = index (Target::fxCrushSmooth, 2) == 1;
    s.crushBits = juce::jlimit (1.0f, 16.0f, std::round (val (Target::fxCrushBits)));
    s.crushMix = unit (Target::fxCrushMix);
    s.crushFlux = unit (Target::fxCrushFlux);
    s.tapeFlux = unit (Target::fxTapeFlux);
    s.tapeWow = unit (Target::fxTapeWow);
    s.tapeFlutter = unit (Target::fxTapeFlutter);
    s.chorusSpeed = unit (Target::fxChorusSpeed);
    s.chorusRange = unit (Target::fxChorusRange);
    s.chorusMix = unit (Target::fxChorusMix);
    s.noiseType = (fx::NoiseType) index (Target::fxNoiseType, fx::numNoiseTypes);
    s.noiseTone = bipolar (Target::fxNoiseTone);
    s.noiseFlux = unit (Target::fxNoiseFlux);
    s.echoMode = on (Target::fxEchoChip) ? fx::EchoMode::chip : (fx::EchoMode) index (Target::fxEchoMode, 3);
    s.echoTime = index (Target::fxEchoTime, fx::numEchoTimes);
    s.echoRepeats = unit (Target::fxEchoRepeats);
    s.echoTone = bipolar (Target::fxEchoTone);
    s.echoGrainPitch = juce::jlimit (-24.0f, 24.0f, std::round (val (Target::fxEchoGrainPitch)));
    s.echoGrainReverse = index (Target::fxEchoGrainRev, 2) == 1;
    s.echoSync = index (Target::fxEchoSync, 2) == 0;
    s.echoMs = juce::jlimit (fx::echoMsMin, fx::echoMsMax, std::round (val (Target::fxEchoMs)));
    s.echoPingPong = val (Target::fxEchoPingPong) >= 0.5f;
    s.spaceModel = (fx::SpaceModel) index (Target::fxSpaceModel, fx::numSpaceModels);
    s.spaceDecay = unit (Target::fxSpaceDecay);
    s.spacePredelay = juce::jlimit (0.0f, 250.0f, std::round (val (Target::fxSpacePredelay)));
    s.spaceTone = bipolar (Target::fxSpaceTone);
    s.spaceStereo = juce::jlimit (0.0f, 2.0f, val (Target::fxSpaceStereo));
    s.spaceFlux = unit (Target::fxSpaceFlux);
    s.allInput = unit (Target::fxAllInput);
    s.allWidth = juce::jlimit (0.0f, 2.0f, val (Target::fxAllWidth));
    s.allTone = bipolar (Target::fxAllTone);
    s.allOutput = juce::jlimit (-24.0f, 12.0f, std::round (val (Target::fxAllOutput) * 10.0f) / 10.0f);
    for (size_t k = 0; k < s.order.size(); ++k)
        s.order[k] = fxOrder[k].load (std::memory_order_relaxed);  // (0.6.0: dragged on the screen)
    s.padLatch = fxLatch.load (std::memory_order_relaxed);
    s.padKicksIn = fxKicksIn.load (std::memory_order_relaxed);
    // (0.6.3) the strips: their parameters, a note over them
    s.repeatHeld = on (Target::stripRepeat);
    s.repeatStep = index (Target::stripRepeatRate, fx::numRepeatSteps);
    s.repeatTriplet = on (Target::stripRepeatTriplet);
    s.filterHeld = on (Target::stripFilter);
    s.filterPos = std::round (bipolar (Target::stripFilterPos) * 1000.0f) / 1000.0f;  // (its 0.001 grid: the centre is exactly 0, not 4.7e-8)
    if (const int step = stripNoteRepeat.load (std::memory_order_relaxed); step >= 0)
    {
        s.repeatHeld = true;
        s.repeatStep = juce::jlimit (0, fx::numRepeatSteps - 1, step);
    }
    if (const int side = stripNoteFilter.load (std::memory_order_relaxed); side != 0)
    {
        s.filterHeld = true;
        s.filterPos = 0.5f * (float) side;
    }
    // Dedicated Studio XY FX Pad non-destructive overlay (sample-accurate for live play, MIDI CC, DAW automation & bounce)
    if (on (Target::xyActive))
    {
        const int prog = index (Target::xyProgram, 6);
        const float nx = unit (Target::xyX);
        const float yAmt = unit (Target::xyY);  // 0 = bottom (dry), 1 = top (full intensity)
        const float yCurve = yAmt * yAmt * 0.45f + yAmt * 0.55f;
        const float fp = FlipperProcessor::xyFilterPosFromX (nx);
        s.on = true;
        if (s.amount[(size_t) fx::Slot::all] <= 0.001f)
            s.amount[(size_t) fx::Slot::all] = 1.0f;
        auto setSlot = [&] (fx::Slot sl, float amt) {
            s.lamp[(size_t) sl] = true;
            s.amount[(size_t) sl] = juce::jlimit (0.0f, 1.0f, amt);
        };
        switch (prog)
        {
            case 0:  // dub throw: X = LP/HP filter + soft drive; Y = synced Tape Echo + Room space
                s.filterHeld = true;
                s.filterPos = fp;
                setSlot (fx::Slot::distort, 0.14f + 0.24f * std::abs (fp));
                s.distortType = fx::DistortType::soft;
                setSlot (fx::Slot::echo, yCurve * 0.88f);
                s.echoMode = fx::EchoMode::tape;
                s.echoSync = true;
                s.echoTime = 5;  // 1/8.
                s.echoRepeats = 0.30f + yCurve * 0.56f;
                setSlot (fx::Slot::space, yCurve * 0.42f);
                s.spaceModel = fx::SpaceModel::room;
                break;
            case 1:  // stutter: X = BPM-synced Repeat Strip (1/4 -> 1/64); Y = resonant LP/BP filter + Punch
                s.repeatHeld = true;
                s.repeatStep = juce::jlimit (2, 6, 2 + (int) std::floor (nx * 4.99f));
                setSlot (fx::Slot::filter, yCurve * 0.62f);
                s.filterType = yAmt > 0.55f ? fx::FilterType::bp : fx::FilterType::lp;
                s.filterReso = 0.25f + yCurve * 0.40f;
                setSlot (fx::Slot::punch, 0.25f + yCurve * 0.60f);
                s.punchMode = fx::PunchMode::feedback;
                break;
            case 2:  // lo-fi: X = bitcrush + sample-rate decimation; Y = tape drive + flutter + vinyl dust
                s.crushMode = fx::Settings::CrushMode::bit;
                setSlot (fx::Slot::crush, 0.18f + nx * 0.78f);
                s.crushBits = std::round (15.0f - nx * 11.0f);
                s.crushRate = 0.15f + nx * 0.75f;
                setSlot (fx::Slot::tape, 0.15f + yCurve * 0.78f);
                s.tapeFlux = yCurve * 0.80f;
                setSlot (fx::Slot::noise, yCurve * 0.45f);
                s.noiseType = fx::NoiseType::dust;
                break;
            case 3:  // shimmer: X = stereo width + air tone + chorus; Y = Galaxy Reverb + Octave-Up Grain Echo
                s.allWidth = 0.85f + nx * 1.05f;
                s.allTone = juce::jlimit (-1.0f, 1.0f, -0.25f + nx * 0.75f);
                setSlot (fx::Slot::chorus, 0.15f + nx * 0.65f);
                setSlot (fx::Slot::space, yCurve * 0.86f);
                s.spaceModel = fx::SpaceModel::galaxy;
                s.spaceDecay = 0.45f + yCurve * 0.48f;
                setSlot (fx::Slot::echo, yCurve * 0.62f);
                s.echoMode = fx::EchoMode::grain;
                s.echoGrainPitch = 12.0f;
                s.echoRepeats = 0.35f + yCurve * 0.45f;
                break;
            case 4:  // acid: X = 24dB Ladder LP sweep; Y = screaming resonance + tube saturation
                setSlot (fx::Slot::filter, 1.0f - nx * 0.92f);
                s.filterType = fx::FilterType::lp;
                s.filter24 = true;
                s.filterCircuit = fx::Circuit::ladder;
                s.filterReso = 0.25f + yCurve * 0.72f;
                setSlot (fx::Slot::distort, yCurve * 0.78f);
                s.distortType = fx::DistortType::tube;
                break;
            case 5:  // chip dub: X = resonant LP/HP filter + 11-bit crunch; Y = Chip Echo + Light Space
                s.filterHeld = true;
                s.filterPos = fp;
                s.crushMode = fx::Settings::CrushMode::bit;
                setSlot (fx::Slot::crush, 0.12f + std::abs (fp) * 0.32f);
                s.crushBits = 11.0f;
                setSlot (fx::Slot::echo, yCurve * 0.88f);
                s.echoMode = fx::EchoMode::chip;
                s.echoSync = true;
                s.echoTime = 3;  // 1/8
                s.echoRepeats = 0.35f + yCurve * 0.52f;
                s.echoTone = juce::jlimit (-1.0f, 1.0f, -0.25f + (nx - 0.5f) * 0.6f);
                setSlot (fx::Slot::space, yCurve * 0.36f);
                s.spaceModel = fx::SpaceModel::light;
                break;
        }
    }
    return s;
}

flipper::fx::Settings FlipperProcessor::rackSettingsNow() const
{
    return rackSettingsFrom ([this] (Target t) { return paramNow (paramIndexOf (t)); });
}

FlipperProcessor::Strips FlipperProcessor::stripsNow() const
{
    const auto s = rackSettings();
    Strips out;
    out.repeat = s.repeatHeld;
    out.step = s.repeatStep;
    out.triplet = s.repeatTriplet;
    out.filter = s.filterHeld;
    out.pos = s.filterHeld ? s.filterPos : 0.0f;
    out.byNote = stripNoteRepeat.load (std::memory_order_relaxed) >= 0 || stripNoteFilter.load (std::memory_order_relaxed) != 0;
    return out;
}

flipper::fx::Settings FlipperProcessor::rackSettings() const
{
    return rackSettingsFrom ([this] (Target t) { return paramRaw[(size_t) paramIndexOf (t)]->load (std::memory_order_relaxed); });
}

void FlipperProcessor::renderTo (int end)
{
    // Keep event offsets in host frames. Only the scratch and gain envelopes
    // are local to a segment. The kit sees the whole event list exactly once.
    while (rtDrumMode && end - segStart > kitCapacity)
        renderSegment (segStart + kitCapacity);
    renderSegment (end);
}

void FlipperProcessor::renderSegment (int end)
{
    if (end <= segStart)
        return;
    int last = segFirst;
    while (last < numEvents && events[(size_t) last].offset < end)
    {
        events[(size_t) last].offset = juce::jlimit (0, end - segStart - 1, events[(size_t) last].offset - segStart);
        ++last;
    }
    auto* left = blockLeft + segStart;
    auto* right = blockRight + segStart;
    const int n = end - segStart;
    // the DAW's beat where this part starts (scratch patterns start on its 16ths while it plays; stopped: at once)
    engine.setBeat (blockBeat + (double) segStart * blockBeatsPerFrame, blockHostPlaying && ! isStandalone());
    engine.process (rtDrumMode ? kitMainL.data() : left, rtDrumMode ? kitMainR.data() : right,
                    n, events.data() + segFirst, last - segFirst, blockBpm);
    // the effect rack and the fx pads (0.5.0), on the beat this part starts at
    // the sample's gain (0.6.1), before the effects: untouched at 0 dB (a bounce from before sounds the same)
    {
        float gdb = std::round (rawSampleGain->load (std::memory_order_relaxed) * 10.0f) / 10.0f;
        // (0.7.0 round 4) a new sample's gain once the engine plays it
        if (const auto* waits = gainWaitsFor.load (std::memory_order_acquire); waits != nullptr)
        {
            // (then its ramp as ever, as a project opens: the old sample has faded by the time it moves)
            if (engine.sourcePlaying() == waits || (gainWaitFrames += n) > (int64_t) (0.2 * engineRate))
                gainWaitsFor.store (nullptr, std::memory_order_release);
            else
                gdb = gainHeldDb.load (std::memory_order_relaxed);
        }
        sampleGain.setTargetValue (juce::Decibels::decibelsToGain (std::isfinite (gdb) ? juce::jlimit (-24.0f, 24.0f, gdb) : 0.0f));
        gainPlayedDb.store (gdb, std::memory_order_relaxed);
        if (rtDrumMode)
            sampleGain.skip (n);
        else if (sampleGain.isSmoothing() || sampleGain.getTargetValue() != 1.0f)
            for (int i = 0; i < n; ++i)
            {
                const float g = sampleGain.getNextValue();
                left[i] *= g;
                right[i] *= g;
            }
    }
    rack.process (left, right, n, { blockBeat + (double) segStart * blockBeatsPerFrame, blockBpm });

    // the safety limiter (0.6.1), then the volume, and bypass as a 15 ms fade to silence: fx → master → limiter →
    // volume. The volume comes after the limiter, so the limiter's ceiling is -0.3 dBFS minus the volume over 0 dB (it
    // gets each frame's volume gain): what leaves stays under -0.3 dBFS in protect and machine, the volume's range
    // stays -60 .. +12 dB. Off: the 0.6.0 path, bit for bit. Its mode is read where the part starts (not a MIDI target)
    const auto limit = (flipper::fx::LimitMode) juce::jlimit (0, flipper::fx::numLimitModes - 1,
                                                               juce::roundToInt (paramNow (paramIndexOf (Target::limiter))));
    limiter.setMode (limit);
    const bool limiting = limit != flipper::fx::LimitMode::off;
    const float db = std::round (paramNow (paramIndexOf (Target::volume)) * 10.0f) / 10.0f;
    volume.setTargetValue (db <= -59.95f ? 0.0f : juce::Decibels::decibelsToGain (db));
    const float bypassTarget = bypassParam->get() ? 1.0f : 0.0f;
    const float step = 1.0f / std::max (1.0f, 0.015f * (float) engineRate);
    float peakL = 0.0f, peakR = 0.0f;
    if (n > 0 && poisonForTests.exchange (false))
        left[0] = std::numeric_limits<float>::quiet_NaN();  // (tests: the safety net)
    // (0.7.4) silence in (every sample +0), the limiter at rest, the volume and bypass settled: the loop below would
    // leave every sample +0 (a finite gain, not negative), the limiter, the meters and the bypass as they are, and give
    // outputs 2 - 16 the same gain on every frame. That is all it does then
    auto silent = [n] (const float* x) {
        for (int i = 0; i < n; ++i)
            if (std::bit_cast<uint32_t> (x[i]) != 0u)
                return false;
        return true;
    };
    int frames = n;
    if (const float v = volume.getCurrentValue(), g = v * (1.0f - bypassMix);
        (! limiting || limiter.atRest()) && ! volume.isSmoothing() && bypassMix == bypassTarget && std::isfinite (v) && std::isfinite (g) && g >= 0.0f
        && silent (left) && silent (right))
    {
        for (int i = 0; hasAuxOutput && i < n; ++i)
        {
            auxGain[(size_t) i] = g;
            auxVolume[(size_t) i] = v;
        }
        frames = 0;  // (the loop below has nothing left to do)
    }
    for (int i = 0; i < frames; ++i)
    {
        bypassMix = bypassMix < bypassTarget ? std::min (bypassTarget, bypassMix + step) : std::max (bypassTarget, bypassMix - step);
        const float v = volume.getNextValue();
        float inL = left[i], inR = right[i];
        if (! std::isfinite (inL) || ! std::isfinite (inR))
            nonFinite = true;  // (0.7.0 safety net: seen before the limiter, which would hide it)
        if (limiting)
            limiter.frame (inL, inR, v);
        const float g = v * (1.0f - bypassMix);
        if (hasAuxOutput)
        {
            auxGain[(size_t) i] = g;  // (0.7.0 sweep) outputs 2 - 16 take the same gain, frame by frame
            auxVolume[(size_t) i] = v;
        }
        float l = inL * g, r = inR * g;
        if (! std::isfinite (l) || ! std::isfinite (r))
            nonFinite = true;  // (0.7.0 safety net) the block goes silent, what made it starts afresh
        left[i] = std::isfinite (l) ? juce::jlimit (-1000.0f, 1000.0f, l) : 0.0f;
        right[i] = std::isfinite (r) ? juce::jlimit (-1000.0f, 1000.0f, r) : 0.0f;
        peakL = std::max (peakL, std::abs (left[i]));
        peakR = std::max (peakR, std::abs (right[i]));
    }
    if (hasAuxOutput)
    {
        const bool plain = std::all_of (auxGain.begin(), auxGain.begin() + n, [] (float g) { return std::isfinite (g) && g >= 0.0f; });
        for (size_t b = 0; b < auxL.size(); ++b)
        {
            if (! auxL[b]) continue;
            auto* l = auxL[b] + segStart;
            auto* r = auxR[b] + segStart;
            if (plain && (! limiting || auxLimiters[b].atRest()) && silent (l) && silent (r)) continue;
            for (int i = 0; i < n; ++i)
            {
                const float g = auxGain[(size_t) i];
                if (! std::isfinite (l[i] * g) || ! std::isfinite (r[i] * g))
                    nonFinite = true;
                if (limiting && std::isfinite (l[i]) && std::isfinite (r[i]))
                    auxLimiters[b].frame (l[i], r[i], auxVolume[(size_t) i]);
                l[i] = std::isfinite (l[i]) ? juce::jlimit (-1000.0f, 1000.0f, l[i] * g) : 0.0f;
                r[i] = std::isfinite (r[i]) ? juce::jlimit (-1000.0f, 1000.0f, r[i] * g) : 0.0f;
            }
        }
    }
    // the header's meter: the peaks that left, the limiter's lowest gain (the screen takes and clears them)
    // (a compare-exchange: the screen's take in between never brings an old peak back)
    auto raise = [] (std::atomic<float>& a, float v) {
        float was = a.load (std::memory_order_relaxed);
        while (v > was && ! a.compare_exchange_weak (was, v, std::memory_order_relaxed)) {}
    };
    auto lower = [] (std::atomic<float>& a, float v) {
        float was = a.load (std::memory_order_relaxed);
        while (v < was && ! a.compare_exchange_weak (was, v, std::memory_order_relaxed)) {}
    };
    raise (meterLeft, peakL);
    raise (meterRight, peakR);
    lower (meterGain, limiting ? limiter.takeLowestGain() : 1.0f);
    segFirst = last;
    segStart = end;
}

void FlipperProcessor::sendCommand (const Command& c)
{
    const auto scope = commandFifo.write (1);
    if (scope.blockSize1 > 0)
        commandQueue[(size_t) scope.startIndex1] = c;
}

void FlipperProcessor::moveParam (int i, float norm, int offset)
{
    auto* p = paramObj[(size_t) i];
    if (p == nullptr || ! std::isfinite (norm))
        return;
    const float value = p->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, norm));
    if (juce::exactlyEqual (value, paramNow (i)))
        return;
    renderTo (offset);
    auto& r = *rt;
    const float snapped = p->convertTo0to1 (value);
    r.paramNorm[(size_t) i] = snapped;
    r.paramStamp[(size_t) i] = ++r.paramSeq;
    paramOut[(size_t) i].store (snapped, std::memory_order_relaxed);
    paramOutStamp[(size_t) i].store (r.paramStamp[(size_t) i], std::memory_order_release);
    configureEngine();
}

// what the knob shows for a slice: start and end in ms from where the chop put them, the pitch in cents, the volume
// in dB, the fades in ms, reverse 0 / 1
double FlipperProcessor::sliceValue (const flipperplug::SliceTable& t, SliceField f, int k) const
{
    if (k < 0 || k >= t.count)
        return 0.0;
    const auto& s = t.slices[(size_t) k];
    const double toMs = t.sampleRate > 0.0 ? 1000.0 / t.sampleRate : 0.0;
    switch (f)
    {
        case fStart: return (double) (s.start - s.origin) * toMs;
        case fEnd: return (double) (s.end - s.nextOrigin) * toMs;
        case fTune: return (double) s.tune;
        case fLevel: return (double) s.level;
        case fAttack: return (double) s.attack;
        case fRelease: return (double) s.release;
        case fFilter: return s.filter;
        case fReverse: return s.reverse != 0 ? 1.0 : 0.0;
        case numSliceFields: break;
    }
    return 0.0;
}

void FlipperProcessor::stampSlice (int k, SliceField f)
{
    if (k >= 0 && k < maxSlices)
        rt->stamp[(size_t) k][(size_t) f] = rt->editSeq;
}

// A slice knob (or reverse) moved by MIDI: the shown slice to `value` (or by `steps`, or back to its default), every
// other selected slice by the same amount from where it was when the move began (the drawer's way), each inside
// its limits
void FlipperProcessor::moveSlices (SliceField f, bool reset, double value, int steps, bool relative, int offset)
{
    auto& r = *rt;
    auto& t = r.work;
    if (t.count <= 0 || (t.sampleRate <= 0.0 && (f == fStart || f == fEnd)))
        return;
    const int shown = juce::jlimit (0, t.count - 1, r.selSlice);
    auto mask = r.selMask;
    mask.set ((size_t) shown);
    auto& g = r.gesture[(size_t) f];
    const int64_t now = r.clock + offset;
    if (now - g.last > (int64_t) (gesturePause * engineRate) || g.slice != shown || g.mask != mask || g.foreign != t.foreign)
    {
        g.slice = shown;
        g.mask = mask;
        g.foreign = t.foreign;
        for (int k = 0; k < t.count; ++k)
            g.from[(size_t) k] = sliceValue (t, f, k);
        g.shown = g.acc = g.from[(size_t) shown];
    }
    g.last = now;
    const auto target = targetOfField (f);
    const auto range = midi::knobRange (target);
    double acc = g.acc;
    if (reset)
        acc = midi::knobDefault (target);
    else if (f == fReverse)
        acc = value;
    else if (relative)
    {
        if (f == fTune)
            acc = juce::jlimit (-2400.0, 2400.0, g.acc + 100.0 * steps);  // a semitone a step
        else
        {
            const float norm = range.convertTo0to1 (juce::jlimit (range.start, range.end, (float) g.acc)) + (float) steps / 127.0f;
            acc = range.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, norm));
        }
    }
    else if (f == fTune)
        acc = value + (g.acc - 100.0 * std::round (g.acc / 100.0));  // whole semitones, the cents kept (the knob's way)
    else
        acc = value;
    if (! std::isfinite (acc))
        return;
    g.acc = acc;
    const double delta = acc - g.shown;
    renderTo (offset);
    ++r.editSeq;
    r.edited = true;
    const bool snap = snapOn.load (std::memory_order_relaxed), linked = endLinked.load (std::memory_order_relaxed);
    const double toFrames = t.sampleRate / 1000.0;
    auto wanted = [&] (int k) { return reset ? acc : (f == fReverse ? acc : g.from[(size_t) k] + delta); };
    if (f == fStart || f == fEnd)
    {
        // to the right the last slice first, to the left the first (each leaves room for the next)
        const bool right = delta > 0.0;
        for (int i = 0; i < t.count; ++i)
        {
            const int k = right ? t.count - 1 - i : i;
            if (! mask.test ((size_t) k))
                continue;
            auto& s = t.slices[(size_t) k];
            const double ms = wanted (k);
            if (f == fStart)
            {
                int64_t to = s.origin + (int64_t) std::llround (ms * toFrames);
                if (snap && ! reset)
                    to = zeroNear (r.sample, t.frames, to);
                flipperplug::trim::moveStart (t, k, to);
                stampSlice (k, fStart);
            }
            else
            {
                const bool link = linked && s.nextIsSlice != 0 && k + 1 < t.count;
                int64_t to = s.nextOrigin + (int64_t) std::llround (ms * toFrames);
                if (snap && ! reset)
                    to = zeroNear (r.sample, t.frames, to);
                if (link && reset)
                {
                    flipperplug::trim::moveStart (t, k + 1, s.nextOrigin);
                    s.end = flipperplug::trim::clampEnd (t, k, s.next);
                    stampSlice (k + 1, fStart);
                    stampSlice (k, fEnd);
                }
                else if (link)
                {
                    flipperplug::trim::moveEnd (t, k, to, true);
                    stampSlice (k + 1, fStart);
                }
                else
                {
                    flipperplug::trim::moveEnd (t, k, to, false);
                    stampSlice (k, fEnd);
                }
            }
        }
    }
    else
        for (int k = 0; k < t.count; ++k)
        {
            if (! mask.test ((size_t) k))
                continue;
            auto& s = t.slices[(size_t) k];
            const double v = wanted (k);
            switch (f)
            {
                case fTune: s.tune = (int32_t) juce::jlimit (-2400, 2400, (int) std::lround (v)); break;
                case fLevel: s.level = range.snapToLegalValue (juce::jlimit (-60.0f, 12.0f, (float) v)); break;
                case fAttack: s.attack = range.snapToLegalValue (juce::jlimit (0.0f, 2000.0f, (float) v)); break;
                case fRelease: s.release = range.snapToLegalValue (juce::jlimit (0.0f, 5000.0f, (float) v)); break;
                case fFilter: s.filter = std::abs (v) < 0.009 ? 0.0f : range.snapToLegalValue (juce::jlimit (-1.0f, 1.0f, (float) v)); break;
                case fReverse: s.reverse = v >= 0.5 ? 1 : 0; break;
                case fStart: case fEnd: case numSliceFields: break;  // start and end: above
            }
            stampSlice (k, f);
        }
    configureEngine();
}

// (0.6.3) the fader's place along its slot (0 the left end .. 1 the right) as how open it is: normal, the left end is
// open; reversed (the "hamster" setting), the right end
float FlipperProcessor::faderFromPlace (float place) const
{
    const float x = juce::jlimit (0.0f, 1.0f, place);
    return recReverse.load (std::memory_order_relaxed) ? x : 1.0f - x;
}

// (0.6.3) a CC on the filter strip's place holds the strip while it is away from the centre (a controller's touch strip
// has no separate touch): norm is the place's 0..1
void FlipperProcessor::holdFilterStrip (float norm, int offset)
{
    const bool away = std::abs (norm - 0.5f) > 0.01f;
    const int hi = paramIndexOf (Target::stripFilter);
    if ((paramNow (hi) >= 0.5f) != away)
        moveParam (hi, away ? 1.0f : 0.0f, offset);
}

void FlipperProcessor::applyBinding (const midi::Binding& b, bool note, int value, int offset)
{
    const auto& in = midi::info (b.target);
    if (in.where == Where::soon || b.target == Target::none)
        return;
    auto& r = *rt;
    auto& pk = r.pick[(size_t) b.target];
    const bool relative = ! note && b.encoding != midi::Encoding::absolute;
    const int steps = relative ? midi::relativeSteps (b.encoding, value) : 0;
    const int pi = paramIndexOf (b.target), field = fieldOf (b.target);
    const auto& t = r.work;
    const int shown = t.count > 0 ? juce::jlimit (0, t.count - 1, r.selSlice) : -1;

    switch (in.kind)
    {
        case Kind::key:
        {
            const bool press = note || (relative ? steps > 0 : (value >= 64 && pk.lastValue < 64));
            if (! note && ! relative)
                pk.lastValue = value;
            if (! press)
                return;
            if (b.target == Target::panic)
            {
                // stop all: every sound off, the record stopped too and every hand off it
                pushEvent ({ offset, flipper::Event::Type::allOff, 0, 0.0f });
                moveParam (paramIndexOf (Target::recPlay), 0.0f, offset);
                pushEvent (flipper::Event::recordInput (offset, flipper::record::Input::release, 0.0));
            }
            else if (b.target == Target::recStopKey)
                moveParam (paramIndexOf (Target::recPlay), 0.0f, offset);  // ■: stops like a tape over the stop time
            else if (b.target == Target::cueSetKey || b.target == Target::cueBackKey)
                // the cue's keys (0.6.1): at the message's own sample
                pushEvent (flipper::Event::recordInput (offset, b.target == Target::cueSetKey ? flipper::record::Input::cueHere
                                                                                              : flipper::record::Input::toCue, 0.0));
            else
                sendCommand ({ b.target, Command::press, 0.0f });
            return;
        }
        case Kind::toggle:
        {
            if (relative && steps == 0)
                return;
            const int want = note ? -1 : (relative ? (steps > 0 ? 1 : 0) : (value >= 64 ? 1 : 0));  // -1: flip
            if (in.where == Where::message)
            {
                sendCommand ({ b.target, want < 0 ? Command::flip : Command::set, (float) std::max (0, want) });
                return;
            }
            if (b.target == Target::scratchMode)
            {
                // scratch mode's own switch (0.5.1; an old MIDI map's): (0.6.1) the fx screen on and off, play as stays
                const int vi = paramIndexOf (Target::view);
                const bool on = paramNow (vi) >= 0.5f;
                const bool next = want < 0 ? ! on : want == 1;
                if (next != on)
                    moveParam (vi, next ? 1.0f : 0.0f, offset);
                return;
            }
            if (pi >= 0)
            {
                const bool on = paramNow (pi) >= 0.5f;
                const bool next = want < 0 ? ! on : want == 1;
                if (next != on)
                    moveParam (pi, next ? 1.0f : 0.0f, offset);
            }
            else if (field == fReverse && shown >= 0)
            {
                const bool on = t.slices[(size_t) shown].reverse != 0;
                const bool next = want < 0 ? ! on : want == 1;
                moveSlices (fReverse, false, next ? 1.0 : 0.0, 0, false, offset);
            }
            return;
        }
        case Kind::seg:
        {
            if (in.where == Where::message)
            {
                if (note)
                    sendCommand ({ b.target, Command::press, 0.0f });
                else if (relative)
                {
                    if (steps != 0)
                        sendCommand ({ b.target, Command::step, (float) steps });
                }
                else
                    sendCommand ({ b.target, Command::set, (float) value / 127.0f });
                return;
            }
            if (pi < 0)
                return;
            if (b.target == Target::playAs)
            {
                // play mode (0.5.1): one parameter (the old switches follow it); (0.6.1) MIDI picks pads · melody, the two
                // it has now (scratch and fx keys from before count as pads)
                constexpr int modes = melodyMode + 1;
                const int cur = juce::jlimit (0, modes - 1, (int) std::lround (paramNow (pi)));
                int next = cur;
                if (note)
                    next = (cur + 1) % modes;
                else if (relative)
                    next = juce::jlimit (0, modes - 1, cur + (steps > 0 ? 1 : (steps < 0 ? -1 : 0)));
                else
                    next = juce::roundToInt ((float) value / 127.0f * (float) (modes - 1));
                if (next != cur)
                    moveParam (pi, paramObj[(size_t) pi]->convertTo0to1 ((float) next), offset);
                return;
            }
            // Step through the items as the screen shows them.
            const bool mode = b.target == Target::mode;
            const int items = mode ? (int) flipperplug::playback::items.size() : std::max (2, in.items);
            const int valueNow = juce::jlimit (0, items - 1, (int) std::lround (paramNow (pi)));
            const bool echo = b.target == Target::fxEchoMode;
            const int chip = paramIndexOf (Target::fxEchoChip);
            const int cur = echo && paramNow (chip) >= 0.5f ? 3 : (mode ? flipperplug::playback::indexOf (valueNow) : valueNow);
            int next = cur;
            if (note)
                next = (cur + 1) % items;
            else if (relative)
                next = juce::jlimit (0, items - 1, cur + (steps > 0 ? 1 : (steps < 0 ? -1 : 0)));
            else
                next = juce::roundToInt ((float) value / 127.0f * (float) (items - 1));
            if (next == cur)
                return;
            // Echo is a four-way control backed by the original three-way choice and a Chip switch.
            if (echo)
            {
                if ((cur == 3) != (next == 3)) moveParam (chip, next == 3 ? 1.0f : 0.0f, offset);
                if (next == 3) return;
            }
            const int v = mode ? flipperplug::playback::items[(size_t) next] : next;
            moveParam (pi, paramObj[(size_t) pi]->convertTo0to1 ((float) v), offset);
            return;
        }
        case Kind::knob:
        {
            if (in.where == Where::message)
            {
                if (note)
                    sendCommand ({ b.target, Command::reset, 0.0f });
                else if (relative)
                {
                    if (steps != 0)
                        sendCommand ({ b.target, Command::step, (float) steps });
                }
                else
                    sendCommand ({ b.target, Command::set, (float) value / 127.0f });
                return;
            }
            if (pi < 0 && (field < 0 || shown < 0))
                return;
            const auto range = midi::knobRange (b.target);
            const auto normNow = [&]() -> float {
                if (pi >= 0)
                    return paramObj[(size_t) pi]->convertTo0to1 (paramNow (pi));
                const double v = sliceValue (r.work, (SliceField) field, juce::jlimit (0, r.work.count - 1, r.selSlice));
                return range.convertTo0to1 (juce::jlimit (range.start, range.end, (float) v));
            };
            const float cur = normNow();
            if (note)
            {
                if (pi >= 0)
                    moveParam (pi, paramObj[(size_t) pi]->getDefaultValue(), offset);
                else
                    moveSlices ((SliceField) field, true, 0.0, 0, false, offset);
            }
            else if (relative)
            {
                if (steps == 0)
                    return;
                if (pi >= 0)
                {
                    // a whole step of the parameter (a semitone of key), at least 1/127 of the range
                    const int n = paramObj[(size_t) pi]->getNumSteps();
                    const float stepNorm = n > 1 && n < 128 ? 1.0f / (float) (n - 1) : 1.0f / 127.0f;
                    // (0.6.3) the fader: clockwise moves the cap right (normal: towards closed)
                    const float dir = b.target == Target::recFader && ! recReverse.load (std::memory_order_relaxed) ? -1.0f : 1.0f;
                    moveParam (pi, juce::jlimit (0.0f, 1.0f, cur + dir * stepNorm * (float) steps), offset);
                }
                else
                    moveSlices ((SliceField) field, false, 0.0, steps, true, offset);
            }
            else
            {
                // (0.6.3) the fader: the value is the cap's place along the slot (normal: 0 the left end, open)
                const float want = b.target == Target::recFader ? faderFromPlace ((float) value / 127.0f) : (float) value / 127.0f;
                if (b.target == Target::stripFilterPos)
                    holdFilterStrip (want, offset);
                // (the record's fader always jumps: a cut must sound the moment the fader moves; so does the filter strip)
                const bool catchUp = b.target != Target::recFader && b.target != Target::stripFilterPos
                                     && (b.pickup == midi::Pickup::catchUp
                                         || (b.pickup == midi::Pickup::setting && pickupCatch.load (std::memory_order_relaxed)));
                if (catchUp)
                {
                    // moved by something else since (the screen, the host, another slice shown): catch it again
                    if (pk.applied && std::abs (cur - pk.appliedNorm) > 1.0e-4f)
                        pk.caught = false;
                    if (! pk.caught)
                    {
                        const bool near = std::abs (want - cur) <= 1.0f / 127.0f + 1.0e-6f;
                        const bool crossed = pk.lastValue >= 0 && ((float) pk.lastValue / 127.0f - cur) * (want - cur) <= 0.0f;
                        pk.lastValue = value;
                        if (! near && ! crossed)
                            return;
                        pk.caught = true;
                    }
                }
                pk.lastValue = value;
                if (pi >= 0)
                    moveParam (pi, want, offset);
                else if (field == fTune)
                    moveSlices (fTune, false, 100.0 * std::round (-24.0 + 48.0 * (double) want), 0, false, offset);
                else
                    moveSlices ((SliceField) field, false, (double) range.convertFrom0to1 (want), 0, false, offset);
            }
            pk.applied = true;
            pk.appliedNorm = normNow();
            return;
        }
    }
}
