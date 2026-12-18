// tripper ui — shared parts for tripper plugins. (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Undo / redo and A/B compare for any plugin, built on parameter *gestures*: every knob turn, click or drag
// (anything that calls begin/endChangeGesture) becomes one undo step. Host automation sends no gestures, so
// playback never floods the history. Preset loads and A/B switches are single steps too (History::Scope).
// State that is not a parameter (flipper's chop) joins through captureExtra / restoreExtra: edits to it are
// made inside a Scope. Lives in the processor, so the history survives closing the window.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace tripper
{
class History final : private juce::AudioProcessorParameter::Listener
{
public:
    History (juce::AudioProcessor&, juce::StringArray excludedIds = { "bypass" }, int maxSteps = 100);
    ~History() override;

    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }
    void undo();
    void redo();
    void clear();

    // Groups everything done inside it into one undo step (preset loads, A/B switches).
    class Scope
    {
    public:
        explicit Scope (History&);
        ~Scope();

    private:
        History& h;
        JUCE_DECLARE_NON_COPYABLE (Scope)
    };

    struct Values
    {
        std::vector<float> params;  // normalised values, one per parameter (excluded ones untouched)
        juce::String extra;         // captureExtra()
        bool operator== (const Values& o) const { return params == o.params && extra == o.extra; }
    };
    Values snapshot() const;
    void restore (const Values&);       // as gestures, so the host records it; not itself recorded

    std::function<void()> onChange;     // stacks changed (message thread)
    std::function<juce::String()> captureExtra;                 // optional: state outside the parameters
    std::function<void (const juce::String&)> restoreExtra;

    // A/B keeps a separate history per slot
    struct Stacks { std::vector<Values> undo, redo; };
    Stacks swapStacks (Stacks other);
    // every state the history holds (undo, redo, and what the last push set aside), read only: the stacks, the set
    // aside steps and the listeners as they are
    void forEachState (const std::function<void (const Values&)>&) const;
    // the newest step as it is now; joinNewest folds a step pushed since into it (one undo step for both: a drop of
    // several files that land one by one), only while nothing else came between
    struct Mark
    {
        size_t steps = 0;
        Values newest;
    };
    Mark mark() const { return { undoStack.size(), undoStack.empty() ? Values {} : undoStack.back() }; }
    bool joinNewest (const Mark& before);
    bool dropOldest();  // the oldest undo step forgotten (a memory cap); false when there is none

private:
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int index, bool starting) override;
    void push (Values);
    void dropUnchanged();  // the step just pushed changed nothing: gone, and what push set aside comes back
    void changed() { if (onChange) onChange(); }

    juce::AudioProcessor& processor;
    std::vector<bool> excluded;
    std::vector<bool> counted;  // a gesture on it is running and counts (its end counts wherever it comes)
    int maxSteps;
    std::vector<Values> undoStack, redoStack;
    int activeGestures = 0, suppress = 0;
    // (0.7.0 sweep) what the last push set aside: the redo steps and the oldest step it pushed out
    struct Pending
    {
        std::vector<Values> redo;
        Values oldest;
        bool hadOldest = false, valid = false;
    } pending;
};

// Two settings slots. Switching stores the current settings in the active slot and loads the other one
// (the first time, the other slot starts as a copy). Each slot has its own undo history; switching itself
// is not an undo step (switch back to compare).
class ABCompare
{
public:
    explicit ABCompare (History& h) : history (h) {}
    int active() const { return slot; }  // 0 = A, 1 = B
    void select (int newSlot);
    void toggle() { select (1 - slot); }
    void copyToOther();                  // A → B (or B → A): the other slot as this one, its history afresh
    // forget both slots and their histories (a new sample, a project loaded): what is set now is A, and B starts
    // as a copy of it again. A slot keeps state outside the parameters (captureExtra) that may not fit what is
    // loaded now
    void reset();
    // the other slot's states (its settings and its stacks; the active slot's are the history's own), read only
    void forEachOtherState (const std::function<void (const History::Values&)>&) const;

private:
    History& history;
    int slot = 0;
    std::array<History::Values, 2> slots;
    std::array<History::Stacks, 2> stacks;
    std::array<bool, 2> filled { false, false };
};
} // namespace tripper
