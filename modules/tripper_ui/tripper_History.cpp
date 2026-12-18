// tripper ui — shared parts for tripper plugins. (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "tripper_History.h"

namespace tripper
{
History::History (juce::AudioProcessor& p, juce::StringArray excludedIds, int steps) : processor (p), maxSteps (steps)
{
    for (auto* prm : processor.getParameters())
    {
        const auto* r = dynamic_cast<juce::RangedAudioParameter*> (prm);
        excluded.push_back (r != nullptr && excludedIds.contains (r->getParameterID()));
        counted.push_back (false);
        prm->addListener (this);
    }
}

History::~History()
{
    for (auto* prm : processor.getParameters())
        prm->removeListener (this);
}

History::Values History::snapshot() const
{
    Values v;
    for (auto* prm : processor.getParameters())
        v.params.push_back (prm->getValue());
    if (captureExtra)
        v.extra = captureExtra();
    return v;
}

void History::restore (const Values& v)
{
    ++suppress;
    const auto& params = processor.getParameters();
    for (int i = 0; i < params.size() && i < (int) v.params.size(); ++i)
        if (! excluded[(size_t) i] && std::abs (params[i]->getValue() - v.params[(size_t) i]) > 1e-7f)
        {
            params[i]->beginChangeGesture();
            params[i]->setValueNotifyingHost (v.params[(size_t) i]);
            params[i]->endChangeGesture();
        }
    if (restoreExtra && captureExtra && captureExtra() != v.extra)
        restoreExtra (v.extra);
    --suppress;
}

void History::push (Values v)
{
    undoStack.push_back (std::move (v));
    pending = {};
    if ((int) undoStack.size() > maxSteps)
    {
        pending.oldest = std::move (undoStack.front());
        pending.hadOldest = true;
        undoStack.erase (undoStack.begin());
    }
    // (0.7.0 sweep) the redo steps are kept aside until the step is known to change something: a Scope or a click
    // that changes nothing gives them back
    pending.redo = std::move (redoStack);
    pending.valid = true;
    redoStack.clear();
    changed();
}

void History::dropUnchanged()
{
    undoStack.pop_back();
    if (pending.valid)
    {
        if (pending.hadOldest)
            undoStack.insert (undoStack.begin(), std::move (pending.oldest));
        redoStack = std::move (pending.redo);
    }
    pending = {};
    changed();
}

void History::parameterGestureChanged (int index, bool starting)
{
    // non-UI threads (some hosts' control surfaces) and excluded parameters don't count
    if (! juce::MessageManager::existsAndIsCurrentThread() || index < 0 || index >= (int) excluded.size() || excluded[(size_t) index])
        return;
    if (starting)
    {
        // our own restores and what a Scope groups don't count, nor a second start on the same parameter
        if (suppress > 0 || counted[(size_t) index])
            return;
        counted[(size_t) index] = true;
        if (activeGestures++ == 0)
            push (snapshot());  // the state *before* this gesture
    }
    else if (counted[(size_t) index])
    {
        // the end of a gesture that counted, also inside a Scope opened since it started (MIDI moves a knob while
        // a drag runs): otherwise the count never comes back to 0 and no later gesture is a step
        counted[(size_t) index] = false;
        if (--activeGestures == 0 && suppress == 0 && ! undoStack.empty() && undoStack.back() == snapshot())
        {
            dropUnchanged();  // a click that changed nothing is not an undo step (nor does it forget the redo steps)
        }
    }
}

void History::undo()
{
    if (undoStack.empty())
        return;
    pending = {};
    redoStack.push_back (snapshot());
    auto v = std::move (undoStack.back());
    undoStack.pop_back();
    restore (v);
    changed();
}

void History::redo()
{
    if (redoStack.empty())
        return;
    pending = {};
    undoStack.push_back (snapshot());
    auto v = std::move (redoStack.back());
    redoStack.pop_back();
    restore (v);
    changed();
}

History::Stacks History::swapStacks (Stacks other)
{
    pending = {};
    Stacks mine { std::move (undoStack), std::move (redoStack) };
    undoStack = std::move (other.undo);
    redoStack = std::move (other.redo);
    changed();
    return mine;
}

void History::clear()
{
    pending = {};
    undoStack.clear();
    redoStack.clear();
    changed();
}

void History::forEachState (const std::function<void (const Values&)>& f) const
{
    for (const auto* stack : { &undoStack, &redoStack, &pending.redo })
        for (const auto& v : *stack)
            f (v);
    if (pending.valid && pending.hadOldest)
        f (pending.oldest);
}

bool History::dropOldest()
{
    if (undoStack.empty())
        return false;
    undoStack.erase (undoStack.begin());
    pending = {};
    changed();
    return true;
}

bool History::joinNewest (const Mark& before)
{
    if (before.steps == 0 || undoStack.size() != before.steps + 1 || ! (undoStack[undoStack.size() - 2] == before.newest))
        return false;
    undoStack.pop_back();  // (what it was before the group stays the step: undo takes the whole group back)
    pending = {};
    changed();
    return true;
}

History::Scope::Scope (History& history) : h (history)
{
    if (h.suppress++ == 0)
        h.push (h.snapshot());
}

History::Scope::~Scope()
{
    if (--h.suppress == 0 && ! h.undoStack.empty() && h.undoStack.back() == h.snapshot())
    {
        h.dropUnchanged();  // nothing changed (0.7.0 sweep: the redo steps stay)
    }
}

void ABCompare::select (int newSlot)
{
    newSlot = juce::jlimit (0, 1, newSlot);
    if (newSlot == slot)
        return;
    slots[(size_t) slot] = history.snapshot();
    filled[(size_t) slot] = true;
    if (! filled[(size_t) newSlot])
    {
        slots[(size_t) newSlot] = slots[(size_t) slot];
        filled[(size_t) newSlot] = true;
    }
    stacks[(size_t) slot] = history.swapStacks (std::move (stacks[(size_t) newSlot]));
    history.restore (slots[(size_t) newSlot]);  // restore() is never recorded
    slot = newSlot;
}

void ABCompare::copyToOther()
{
    slots[(size_t) (1 - slot)] = history.snapshot();
    filled[(size_t) (1 - slot)] = true;
    // (0.7.0) a fresh history there: an undo in it went back to before the copy (another state all at once)
    stacks[(size_t) (1 - slot)] = {};
}

void ABCompare::reset()
{
    slot = 0;
    filled = { false, false };
    slots = {};
    stacks = {};
}
void ABCompare::forEachOtherState (const std::function<void (const History::Values&)>& f) const
{
    const auto other = (size_t) (1 - slot);
    if (filled[other])
        f (slots[other]);
    for (const auto* stack : { &stacks[other].undo, &stacks[other].redo })
        for (const auto& v : *stack)
            f (v);
}
} // namespace tripper
