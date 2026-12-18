// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The 0.2.2 controls (design language A, "cute"), drawn from the theme tokens and the "flipper ui" fonts at the
// sizes of the design mock. Values that are parameters go through ParameterAttachment gestures (undo and host
// automation see them); values that are not bring get / set callbacks and their own undo gestures.
//   Knob        dial + caption, value and an optional line under it; parameter, custom value or pitch (st + ct)
//   Seg         a choice in a well (choice / bool parameter or callbacks), per-item enabled
//   Toggle      an LED switch (bool parameter or callbacks)
//   Key         an action: text (a ▶ or ■ before it), small or pixel-icon key, "on" state, pressed moves it 3,3
//   Field       a value to type (Enter or a click elsewhere applies, Escape cancels), placeholder, optional ▾ or ‹ ›
//               areas, a value too long for it ends in "…" (the whole of it as a tooltip)
//   Dropdown    a key with a caret that opens a list (name + description, separators, "soon" items)
//   Dice        the chop bar's die (0.5.0): its pips show the chaos; a click rolls it, a drag sets the chaos
//   ClipKey     the play row's chop to MIDI key (0.5.0): a drag hands the chop out as a MIDI file, a click asks
//   KeyChip     the sample row's key (0.5.0): "detected" over "Fm → D#m  −22 c", a click opens its menu
//   StepCircle, Tab, SoonSlot
//   Caption, RowLayout, TipLayer   captions above controls, bottom-aligned rows, help tips
// Labels are shown as given: the editor passes translated text (i18n::tr) and sets it again on a language change.
// Disabled controls draw at 40 % (component alpha). Shadows are drawn outside the bounds (the bounds are the
// control's box, as in the mock's layout), so keys and dropdowns paint unclipped and repaint that outside strip
// themselves when they move, hide, fade or change.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <bit>
#include <optional>
#include "Theme.h"

namespace widgets
{
// (0.7.5, 레네: "heavy in Logic") A component's alpha (a dimmed control): JUCE 9 paints a child whose alpha is under 1
// without clipping it to its bounds, so every repaint of its parent anywhere (a pad's flash, the meter) opened a
// transparency layer as large as the whole area repainted, for every dimmed control, near or not: on the Mac a third of
// the message thread while pads played. This sets the alpha and, while it is under 1, has the component painted in a
// clip of its own bounds (with room for what it paints past them: unclipped controls hang 3 px over) and not at all when
// the repaint misses it. The same layer, the same alpha, over the same pixels: the look is the same to the bit.
void setAlphaClipped (juce::Component&, float alpha);
// (0.6.4, tests) every line of text a widget draws through its line helper: the text, its font, its box (in the
// coordinates of the component painting) and whether it may end in "…"; empty in the plugin
inline std::function<void (const juce::String&, const juce::Font&, juce::Rectangle<float>, bool ellipsis)> textSpy;
// (0.7.1) text that may end in "…" when it does not fit, drawn as g.drawText does, and told to textSpy (the fit sweep
// finds every cut: a label never is, a file's or a flip's name may be)
inline void drawSpied (juce::Graphics& g, const juce::String& s, juce::Rectangle<float> box, juce::Justification j)
{
    g.drawText (s, box, j, true);
    if (textSpy)
        textSpy (s, g.getCurrentFont(), box, true);
}
inline void drawSpied (juce::Graphics& g, const juce::String& s, juce::Rectangle<int> box, juce::Justification j) { drawSpied (g, s, box.toFloat(), j); }
inline void drawSpied (juce::Graphics& g, const juce::String& s, int x, int y, int w, int h, juce::Justification j)
{
    drawSpied (g, s, juce::Rectangle<int> (x, y, w, h), j);
}

// sizes from the mock, px at 100 %
namespace size
{
constexpr int control = 34;                // keys, fields, toggles, dropdowns
constexpr int compact = 30;                // keys and toggles in the chop bar
constexpr int seg = 36, segCompact = 32;   // seg wells (items 30 / 26 + 3 padding)
constexpr int iconKey = 36, smallIconKey = 33;
constexpr int knob = 38, knobSmall = 30;   // the dial
constexpr int knobWithUnderLine = 41;      // a normal knob with a line under its value
constexpr int caption = (int) theme::text::caption + theme::text::captionGap + 1;  // a caption's box above its control: 14 (10.5 px text + 3 px gap)
constexpr int step = 26, stepCompact = 22;
constexpr int shadow = 3;                  // hard shadow, drawn outside the bounds
constexpr int listWidth = 268;             // the dropdown list
} // namespace size

// A control's ideal width, measured again only when what it is measured from changed: the editor lays out from these
// widths and checks them every tick, and shaping text is slow. The key is a digest of everything the measure reads.
class WidthMemo
{
public:
    template <typename Measure>
    int get (uint64_t key, Measure&& measure) const
    {
        key = mix (key, (uint64_t) theme::skin + 1);  // each skin measures in its own fonts
        if (width < 0 || key != seen)
        {
            seen = key;
            width = measure();
        }
        return width;
    }

    static constexpr uint64_t seed = 0xcbf29ce484222325ull;
    static uint64_t mix (uint64_t h, uint64_t v) { return (h ^ v) * 0x100000001b3ull; }
    static uint64_t mix (uint64_t h, const juce::String& s) { return mix (h, (uint64_t) s.hashCode64()); }
    static uint64_t mix (uint64_t h, float v) { return mix (h, (uint64_t) std::bit_cast<uint32_t> (v)); }
    static uint64_t key (std::initializer_list<juce::String> texts, std::initializer_list<uint64_t> numbers = {})
    {
        uint64_t h = seed;
        for (const auto& t : texts)
            h = mix (h, t);
        for (auto n : numbers)
            h = mix (h, n);
        return h;
    }

private:
    mutable uint64_t seen = 0;
    mutable int width = -1;
};

// Mouse wheel → whole steps. A wheel notch is one step. A trackpad sends many small smooth events, and zero-delta
// ones when a swipe ends: they are added up, one step per `notch` of travel, and the momentum after the fingers
// lift is ignored, so one swipe moves a value a few steps instead of racing across its range.
class WheelSteps
{
public:
    int next (const juce::MouseEvent&, const juce::MouseWheelDetails&);  // signed steps for this event (often 0)
    static constexpr float notch = 0.12f;  // smooth travel per step: about 60 px of a Mac trackpad, half a Windows notch

private:
    float sum = 0.0f;
    juce::int64 lastMs = 0;
};

// --- Knob -----------------------------------------------------------------------------------------------------

// While a typed value's editor is up (0.5.1): a press anywhere outside it puts the value in and lets the keyboard go
// (a press on a part of the window that takes no keyboard left it open and typing went on into it)
class ClickAway final : public juce::MouseListener
{
public:
    ClickAway (juce::Component& editorToWatch, std::function<void()> whenAway);
    ~ClickAway() override;
    void arm (bool);  // listens to the whole desktop while armed
    void mouseDown (const juce::MouseEvent&) override;

private:
    juce::Component& inside;
    std::function<void()> away;
    bool armed = false;
};

class Knob final : public juce::Component, public juce::SettableTooltipClient
{
public:
    juce::Rectangle<float> dialArea() const { return dialBounds(); }
    juce::String getPitchText() const { return pitchParamsText(); }  // (0.7.2, #52) a key's two parameters as written ("+24 st +50 ct")  // (0.7.2, #72) where the dial is drawn: the learn ring's circle
    // a value that is not a parameter
    struct Custom
    {
        juce::NormalisableRange<float> range;
        float defaultValue = 0.0f;
        std::function<float()> get;
        std::function<void (float)> set;
        std::function<void()> begin, end;  // one undo step from begin to end
        // optional: a value typed or a double-click back to the default goes here instead of set (the drawer: a
        // drag moves several slices by the same amount, an exact value sets them all to it)
        std::function<void (float)> setExact;
    };

    // semitones and cents in one value (cents): drag = semitones (keeps the cents), shift-drag = cents
    struct Pitch
    {
        std::function<int()> get;
        std::function<void (int)> set;
        std::function<void()> begin, end;
        int minCents = -2400, maxCents = 2400, defaultCents = 0;
        std::function<void (int)> setExact;  // as Custom::setExact
    };

    explicit Knob (juce::String caption = {});
    ~Knob() override;

    // Binding anew while the knob is pressed ends that press's gesture and ignores the rest of it (a drawer knob
    // that follows the selected slice); binding the same parameters again changes nothing.
    void bind (juce::RangedAudioParameter*);  // nullptr = unbound (drawn empty, "–")
    void bind (Custom);
    void bindPitch (Pitch);
    void bindPitch (juce::RangedAudioParameter* semitones, juce::RangedAudioParameter* cents);  // sample_key + sample_cents
    void unbind();

    void setCaption (const juce::String&);
    void setBipolar (bool);         // the value arc starts at 12 o'clock (key, pitch)
    void setSmall (bool);           // 30 px dial (header volume, chop bar)
    void setDialOnly (bool);        // the dial alone, no words, as big as its box (a rack tile prints the value itself, 0.5.0)
    // (레네, after 0.7.2: the whole sample's gain in the chop bar "숫자만") the value alone, no dial, no caption: dragged up and
    // down as a knob, the wheel, a double-click its default, a click types; as wide as its widest value (fitRange)
    void setValueOnly (bool);
    bool isValueOnly() const { return valueOnly; }
    bool isDialOnly() const { return dialOnly; }
    void setMinTextWidth (int);     // keeps the width steady while the value text changes
    // Keeps the width steady over the whole range: a row is laid out from its controls' ideal widths, so a knob that
    // grew with its value text would move itself (and the controls after it) under the mouse mid-drag. Makes room
    // for the widest value text the bound range can show (call it after bind and format) and, while an under-line
    // shows, for the widest of these under-lines.
    void fitRange (const juce::StringArray& underLines = {});
    std::function<juce::String (float value)> format;   // value text (pitch: value = cents); default: the parameter's
    juce::String formatKey;  // (0.7.5) names a format whose texts depend on nothing else (its widest is kept: measureFit)
    std::function<juce::String()> underLine;            // e.g. "→ 67.5 BPM"; empty = no line
    // typed text → value; default: the parameter's, or (custom) the number in it, so a format whose unit scales
    // ("1.50 s" for 1500 ms, "50 %" for 0.5) needs its own
    std::function<std::optional<float> (const juce::String&)> parse;
    std::function<void()> onPress;                      // a pointer press on the control
    std::function<void()> onChange;                     // after a change made here
    std::function<void()> onFineChange;                 // after a change made with shift held (a drag or the wheel)

    float getValue() const;          // real value (pitch: cents)
    void turnForTests (float real) { beginEdit(); setValue (real); endEdit(); }  // as a drag would (0.5.1 tests)
    juce::String getValueText() const { return valueText(); }  // as drawn ("+3 st", "0.0 dB", "–" when unbound)
    float getNormalised() const;     // 0..1
    int getIdealWidth() const;       // dial + 7 + the widest text line
    int getIdealHeight() const;      // 38 / 30, 41 with an under-line (small too: the drawer's pitch, 0.5.0)
    int getDialSize() const { return small ? size::knobSmall : size::knob; }
    juce::Rectangle<int> getValueTextBounds() const;  // where a click starts typing

    static juce::String pitchText (int cents);                    // "+3 st", "-4 st +20 ct", "0 st"
    static std::optional<int> parsePitch (const juce::String&);   // "+3", "-4 st +20 ct", "-4.2", "-5 20"

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }  // (0.7.2, #49: its hover ring)
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseMove (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void enablementChanged() override;
    void focusOfChildComponentChanged (FocusChangeType) override;

private:
    enum class Mode { none, param, custom, pitch, pitchParams };
    bool bound() const { return mode != Mode::none; }
    juce::NormalisableRange<float> range() const;
    float defaultValue() const;
    void beginEdit();
    void endEdit();
    void setValue (float real);
    float wholeSemitones (float from, int semitones) const;  // pitch: a move by semitones that keeps the cents
    juce::String pitchParamsText() const;
    juce::String valueText() const;
    juce::String textFor (float value) const;  // as valueText() shows a value (pitch parameters: split again)
    juce::Point<float> dragPosition (const juce::MouseEvent&) const;
    void showEditor();
    void closeEditor (bool apply);  // apply = what was typed goes in (Enter, a click elsewhere)
    void applyTyped (const juce::String&);
    juce::Font valueFont() const;
    static juce::Font underFont() { return theme::valueFont (theme::text::knobCaption, theme::Weight::medium); }  // .kt em
    juce::Rectangle<float> dialBounds() const;
    float valueShift() const;  // (0.6.4) the value's line moved up when both lines' glyphs need the room
    juce::Rectangle<float> textBlock() const;

    juce::String caption;
    bool bipolar = false, small = false, dialOnly = false;
    int minTextWidth = 0;
    // fitRange(): measured again for each skin (their fonts differ), from the lines it was given
    void measureFit() const;
    mutable float rangeTextWidth = 0.0f, underLineWidth = 0.0f;
    mutable int fitSkin = -1;
    bool fitted = false;
    juce::StringArray fitLines;
    WidthMemo widthMemo;  // getIdealWidth
    Mode mode = Mode::none;
    juce::RangedAudioParameter *param = nullptr, *centsParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment, centsAttachment;
    std::optional<Custom> custom;
    std::optional<Pitch> pitch;
    float paramValue = 0.0f, centsValue = 0.0f;  // real values from the attachments
    float dragStartValue = 0.0f;
    juce::Point<float> dragAnchor;  // in the parent's coordinates (dragPosition)
    bool dragged = false, inGesture = false, clickOnValue = false, fineDrag = false;
    bool exact = false;  // setValue: a typed value or a double-click (Custom / Pitch setExact)
    bool pressed = false, dragCancelled = false;  // rebound while pressed: the rest of that press is ignored
public:
    bool hoverForTests = false;  // (after 0.7.2) drawn as under the mouse (the state sweep)
private:
    bool valueOnly = false;
public:
private:
    WheelSteps wheel;
    juce::TextEditor editor;
    juce::String editStart;  // the text typing started with
    ClickAway clickAway { editor, [this] { closeEditor (true); } };
};

// --- SampleField ----------------------------------------------------------------------------------------------

// (0.6.4, 레네: MPC style) a place in the sample as a number: whole frames of the file's own rate ("1422"), the number
// itself the control (no dial). Hovered, small up/down arrows show beside it. Drag up = later, down = earlier, one
// screen pixel = one pixel of the waveform at its zoom (framesPerPixel); shift = one frame a pixel. The wheel steps the
// same way. A click on the number (or a double-click) types one. The tip says where that is in seconds. 8 digits fit.
class SampleField final : public juce::Component, public juce::TooltipClient
{
public:
    struct Binding
    {
        std::function<int64_t()> get;            // < 0: nothing to show ("–")
        std::function<void (int64_t)> set;       // a drag or the wheel (one gesture from begin to end)
        std::function<void (int64_t)> setExact;  // typed (optional: set)
        std::function<void()> begin, end;
        std::function<double()> framesPerPixel;  // the waveform's zoom (1 when not given)
        std::function<double()> sampleRate;      // for the tip
    };

    explicit SampleField (juce::String caption = {});
    ~SampleField() override;
    void bind (Binding);
    void setUnitWord (const juce::String& w) { unitWord = w; }  // (0.7.0) the tooltip: "12000 samples · 0.2500 s"
    void setCaption (const juce::String&);
    int getIdealWidth() const;
    int getIdealHeight() const;
    juce::String getValueText() const;
    int64_t getValue() const;
    juce::Rectangle<int> getValueTextBounds() const;
    juce::Rectangle<int> arrowBounds (bool up) const;  // where the hover arrows are (tests)
    bool showsArrows() const { return hover && bound(); }
    void typeForTests (const juce::String& typed) { applyTyped (typed); }
    void dragForTests (float pixelsUp, bool shift);

    juce::String getTooltip() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void enablementChanged() override;
    void focusOfChildComponentChanged (FocusChangeType) override;

private:
    juce::String unitWord;
    bool bound() const { return binding.get != nullptr && binding.get() >= 0; }
    double fpp() const;
    void step (int64_t from, double frames);  // set from + frames (rounded), inside a gesture
    void showEditor();
    void closeEditor (bool apply);
    void applyTyped (const juce::String&);
    juce::Font valueFont() const;
    juce::Rectangle<float> textBlock() const;

    juce::String caption;
    Binding binding;
    bool hover = false, dragged = false, inGesture = false, clickOnValue = false, pressed = false, fine = false;
    float anchorY = 0.0f;
    int64_t dragFrom = 0;
    WheelSteps wheel;
    juce::TextEditor editor;
    juce::String editStart;
    ClickAway clickAway { editor, [this] { closeEditor (true); } };
};

// --- Seg ------------------------------------------------------------------------------------------------------

class Seg final : public juce::Component, public juce::SettableTooltipClient
{
    bool stagePair = false;
public:
    explicit Seg (juce::StringArray labels = {});
    ~Seg() override;
    // Two combinable stages backed by a single host choice (0, 1, or 2 for the chain).
    void setStagePair() { stagePair = true; setEven (true); }

    void setLabels (juce::StringArray);
    // the words each item may show (the drawer's "slice 1" … "slice 64"): an item is as wide as the widest of them,
    // so a new label moves nothing (0.4.1: the drawer's row jumped as the shown slice went from 8 to 10)
    void setSizingLabels (std::vector<juce::StringArray>);
    // choice or bool parameter: item i = value i, or value valueOfItem[i] when the items show the values in
    // another order (the mode: repitch | keep tempo over the parameter's stretch, classic)
    void bind (juce::RangedAudioParameter*, std::vector<int> valueOfItem = {});
    void bind (std::function<int()> get, std::function<void (int)> set);  // -1 = nothing picked
    void setItemEnabled (int index, bool);
    void setCompact (bool);           // chop bar: items 26 px tall
    // a crowded row (0.5.0 step 7: the play row, where play as's words leave chop to MIDI too little room): 7 px (9 before 0.5.1)
    // each side of an item's words instead of 13
    void setTight (bool);
    void setEven (bool);  // (0.6.4) every item as wide, filling the seg (the drum panel's choke group)
    void setFill (bool f) { if (fill != f) { fill = f; repaint(); } }  // fill fixed-width track across items (zero right gutter)
    // (0.7.2, 레네 "두 줄로") an item of two words on two lines, in the small size (the top row's "keep / tempo")
    void setStacked (bool);
    bool isStacked() const { return stacked; }
    // (0.7.2, #46) the picked item shown as where you are, not as on: an ink ring on the well, the words in ink (the
    // pads' pages: their lit page read as a toggle that is on)
    void setMarkPick (bool b) { markPick = b; repaint(); }
    bool isMarkPick() const { return markPick; }
    bool isTight() const { return tight; }
    // (0.6.2) drawn as the fx deck's switch (Deck.h): the items share the width (curve: the fader's small toggle)
    void setDeck (bool curve);
    bool isDeck() const { return deckStyle; }
    int getSelected() const;
    juce::Rectangle<float> itemArea (int index) const;  // an item's box (0.5.1: a word under one, the record speed's)
    const juce::StringArray& getLabels() const { return labels; }
    int getIdealWidth() const;
    int getIdealHeight() const { return deckStyle ? (deckCurve ? 20 : 28) : (slim ? size::compact : (compact ? size::segCompact : size::seg)); }
    void setSlim (bool b) { slim = b; repaint(); }  // (0.7.2) the chop bar's: as tall as its keys (30), its items 24
    std::function<void (int)> onChange;  // after a pick made here
    // (0.7.0) a click on the item already picked (black's filter: bright and dark have a second step); unset: nothing
    std::function<void (int)> onReclick;
    std::function<void (int)> onHover;  // (0.7.2, #70) the item under the mouse changed (-1: none)
    // (0.7.0) two small dots inside an item (count 2), the lit one the step it is on (0 or 1); count 0: none
    void setItemDots (int index, int count, int lit);
    std::pair<int, int> getItemDots (int index) const { return index >= 0 && (size_t) index < dots.size() ? dots[(size_t) index] : std::pair<int, int> {}; }

    juce::Colour wellFill;  // the well's fill ({} = the well token; the engine list's options use card)
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void enablementChanged() override;

private:
    std::vector<juce::Rectangle<float>> itemBounds() const;
    float itemTextWidth (int) const;
    int itemAt (juce::Point<int>) const;

    juce::StringArray labels;
    std::vector<juce::StringArray> sizing;  // setSizingLabels
    std::vector<uint64_t> sizingKey;        // a digest of each item's words
    std::vector<WidthMemo> sizingMemo;      // the widest of each item's
    std::vector<bool> disabled;
    std::vector<std::pair<int, int>> dots;  // (0.7.0) each item's dots: how many, the lit one
    bool compact = false, tight = false, deckStyle = false, deckCurve = false, even = false, fill = false, slim = false, stacked = false, markPick = false;
    WidthMemo widthMemo;  // getIdealWidth
    int hover = -1, index = 0;
public:
    int hoverForTests = -1;  // (after 0.7.2) an item drawn as under the mouse (the state sweep)
private:
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    std::vector<int> order;  // value of each item (empty = item i is value i)
    std::function<int()> getIndex;
    std::function<void (int)> setIndex;
};

// --- Toggle ---------------------------------------------------------------------------------------------------

class Toggle final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit Toggle (juce::String text = {});
    ~Toggle() override;

    void setText (const juce::String&);
    void bind (juce::RangedAudioParameter*);
    void bind (std::function<bool()> get, std::function<void (bool)> set);
    const juce::String& getText() const { return text; }
    void setStacked (bool);  // (0.7.2) its two words on two lines, in the small size (the top row's "DAW / tempo")
    bool isStacked() const { return stacked; }
    void setCompact (bool);  // chop bar: 30 px tall
    // (0.7.1) an icon key (a Key::Glyph's number) lit while on, as the keys beside it; its words in its tip
    void setGlyph (int keyGlyph);
    bool iconOnly() const { return glyph != 0; }  // (0.7.1) its sign alone: its name and what it does in its tip
    void setDoes (const juce::String& words);  // (0.7.1) what it does, after its name in its tip (iconTip)
    bool isOn() const;
    int getIdealWidth() const;
    int getIdealHeight() const { return compact ? size::compact : size::control; }
    std::function<void (bool)> onChange;  // after a switch made here

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaintAll(); }
    void mouseExit (const juce::MouseEvent&) override { repaintAll(); }
    void enablementChanged() override;
    void moved() override { repaintAll(); }
    void resized() override { repaintAll(); }
    void visibilityChanged() override { repaintAll(); }
    void alphaChanged() override { repaintAll(); }
    void parentHierarchyChanged() override;

private:
    void repaintAll();  // with the drop under it, in the parent
    juce::String text;
    juce::Rectangle<int> painted;  // the area (in the parent) it and its drop were last drawn in
    bool compact = false, on = false, stacked = false;
    int glyph = 0;
    juce::String does;
    WidthMemo widthMemo;  // getIdealWidth
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    std::function<bool()> getOn;
    std::function<void (bool)> setOn;
};

// --- Key ------------------------------------------------------------------------------------------------------

class Key final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit Key (juce::String text = {});

    void setText (const juce::String&);
    const juce::String& getKeyText() const { return text; }
    void setIcon (theme::Icon, bool ledColour = false);  // a pixel-icon key (panic "!" in the led colour)
    void clearIcon();
    // a small sign before the words (the record's ▶ play and ■ stop, 0.5.0): drawn, not a font's glyph, so every skin
    // shows the same shape on whole pixels
    // (0.6.1) the cue's keys: set cue a dot in the led colour, back to cue a hooked arrow; the hold two bars
    enum class Glyph : uint8_t { none, play, stop, cueDot, cueBack, hold, scissors, normalize, rechop, record, magnet, reverse, skip, stereo, stepPrev, stepNext };  // (0.7.2: the stepper chevrons, theme::stepArrow)  // (0.7.1 stereo: "oo")  // (0.7.1 reverse, skip)  // (0.7.0 magnet: a horseshoe)  // (0.6.4 record: a dot)  // (0.6.3 normalize: ↕ under a ceiling; rechop: ↻)
    void setGlyph (Glyph);
    void setBare (bool b) { bare = b; repaint(); }  // (0.7.2, #58) its sign alone, no face: a stepper's ‹ › in its field's pill
    bool isBare() const { return bare; }
    bool iconOnly() const;   // (0.7.1) an icon or a sign and no words: its name and what it does in its tip
    void setSmall (bool);    // padding 9 instead of 15 (icon keys: 33 wide instead of 36)
    void setPill (bool);     // (0.7.1) drawn as a switch's pill (a key beside, or instead of, a switch of the same name)
    void setCompact (bool);  // chop bar: 30 px tall
    void setHeaderIcon() { headerIcon = true; }
    void useTransportColours() { transport = true; }
    void useStatusLamp() { statusLamp = true; }
    void setOn (bool);       // pick fill (the help key while help is on)
    bool isOn() const { return on; }
    void setPressed (bool);  // draws it held down (the mouse does this itself; for pictures of the states)
    void releasePress();
    // (0.6.2) drawn as the fx deck's key (Deck.h): icon = deck::Icon, an LED (lit while on), the hold's or a cue key's look
    void setDeck (int icon, bool led, bool hold, bool cue);
    bool isDeck() const { return deckStyle; }
    int getIdealWidth() const;
    int getIdealHeight() const { return deckStyle ? 34 : (compact ? size::compact : size::control); }
    std::function<void()> onClick;
    std::function<void (bool down)> onPress;  // (0.6.1) a key held: true on the press, false when it is let go

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaintAll(); }
    void mouseExit (const juce::MouseEvent&) override { repaintAll(); }
    void enablementChanged() override;
    void moved() override { repaintAll(); }
    void resized() override { repaintAll(); }
    void visibilityChanged() override;
    void alphaChanged() override;
    void parentHierarchyChanged() override;

private:
    void repaintAll();  // the box and its shadow, and where they were drawn last
    juce::String text;
    std::optional<theme::Icon> icon;
    Glyph glyph = Glyph::none;
    bool bare = false;
    bool led = false, small = false, compact = false, on = false, down = false, pill = false;
    bool statusLamp = false, transport = false, headerIcon = false;
    bool deckStyle = false, deckLed = false, deckHold = false, deckCue = false;
    int deckIcon = 0;
    WidthMemo widthMemo;  // getIdealWidth
    juce::Rectangle<int> painted;  // the area (in the parent) the box and its shadow were last drawn in
};

// --- Dice -----------------------------------------------------------------------------------------------------

// The die key of the chop bar (0.5.0): a key with a die and its word; the die's pips show the chaos (1 pip = 0 %,
// 6 = 100 %). A click rolls it; a drag sets the chaos by how far it goes (dragRange px = 100 %, in 1 % steps),
// live, and letting go rolls with it. A roll tumbles the die for rollMs (its own timer; the skin draws it: clean's
// die spins and hops, the machines' flicker and shake), then onLanded. Painted unclipped like a key (its shadow).
class Dice final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    static constexpr int dragRange = 120;  // px of drag for 100 %
    static constexpr int rollMs = 600;     // the tumble
    static int pipsFor (double chaos);     // 1..6

    explicit Dice (juce::String text = {});
    ~Dice() override;
    void setText (const juce::String&);
    bool iconOnly() const { return text.isEmpty(); }  // (0.7.1) the die alone: its name and what it does in its tip
    void setChaos (double);  // what the pips show, 0..1 (repaints when the pips change)
    double getChaos() const { return chaos; }
    int getIdealWidth() const;
    int getIdealHeight() const { return size::compact; }
    void roll();                    // the tumble (rolling already: nothing); onLanded at its end
    bool isRolling() const { return rolling; }
    void landNow();                 // a tumble ends now (onLanded); not rolling: nothing
    void rollForTests (int msAgo);  // the tumble this far in, held there (no timer; landNow ends it)
    void setDragForTests (bool);    // the look of a drag (held down), for pictures
    bool isDragging() const { return dragging; }
    juce::Rectangle<int> getDieBounds() const;  // the die inside the key (this component's coordinates)
    std::function<void()> onClick;              // a click: roll
    std::function<void (double)> onDrag;        // a drag's chaos as it moves (0..1, 1 % steps)
    std::function<void (double)> onDragEnd;     // the drag let go, with its chaos: roll
    std::function<void()> onLanded;             // a tumble is over

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaintAll(); }
    void mouseExit (const juce::MouseEvent&) override { repaintAll(); }
    void enablementChanged() override;
    void moved() override { repaintAll(); }
    void resized() override { repaintAll(); }
    void visibilityChanged() override { repaintAll(); }
    void alphaChanged() override { repaintAll(); }
    void parentHierarchyChanged() override;

private:
    void timerCallback() override;
    void repaintAll();
    double elapsedMs() const;
    juce::String text;
    double chaos = 0.0, rollStart = 0.0;
    bool down = false, dragging = false, rolling = false, held = false;
    WidthMemo widthMemo;
    juce::Rectangle<int> painted;
};

// --- ClipKey --------------------------------------------------------------------------------------------------

// The play row's "chop to MIDI" key (0.5.0): a key with a little clip (notes climbing as the chop's slices do in a
// piano roll, each skin its own: theme::clip) and its word. Pressed and moved dragStart px, it hands the drag out
// (onDragOut, called inside mouseDrag: the editor starts the operating system's file drag there) and stands up again;
// a press let go without that is a click (onClick). An open hand over it says it can be picked up. Painted unclipped
// like a key (its shadow). Compact (0.5.0 step 7: the play row in melody mode, where play as's third word took the
// room): the clip alone, its word at the head of its tooltip.
class ClipKey final : public juce::Component, public juce::SettableTooltipClient
{
public:
    static constexpr int dragStart = 4;  // px
    static constexpr int compactWidth = 42;  // border 2, padding 9, clip 20, padding 9, border 2

    explicit ClipKey (juce::String text = {});
    void setText (const juce::String&);
    void setCompact (bool);
    bool isCompact() const { return compact; }
    int getFullWidth() const;  // with its word
    int getIdealWidth() const { return compact ? compactWidth : getFullWidth(); }
    juce::String getTooltip() override;
    int getIdealHeight() const { return size::compact; }  // as tall as ADSR, with room for the shadow above the pads
    juce::Rectangle<int> getClipBounds() const;  // the clip inside the key (this component's coordinates)
    void setPressed (bool);                      // the look of a press, for pictures
    std::function<void()> onClick;    // a press let go without a drag
    std::function<void()> onDragOut;  // a drag began: once a press (from inside mouseDrag, as a file drag needs)

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaintAll(); }
    void mouseExit (const juce::MouseEvent&) override { repaintAll(); }
    void enablementChanged() override;
    void moved() override { repaintAll(); }
    void resized() override { repaintAll(); }
    void visibilityChanged() override { repaintAll(); }
    void alphaChanged() override { repaintAll(); }
    void parentHierarchyChanged() override;

private:
    void repaintAll();
    juce::String text;
    bool down = false, compact = false;
    WidthMemo widthMemo;
    juce::Rectangle<int> painted;
};

// --- KeyChip --------------------------------------------------------------------------------------------------

// The sample row's key (0.5.0): a key with a small line ("detected", or "by hand" for a key set by hand) over its
// value ("Fm", or "Fm → D#m" with the key knob turned; "…" while the work range is analysed, "—" with no key), the
// cents small after the value ("−22 c") and a chevron at its right. A click opens its menu (onClick); it is drawn
// pressed while the menu is open (setOpen). Its width is steady: the widest any two key names, the cents and the
// small lines it can show make it, so nothing in the row moves when the key changes. The value and the cents keep
// their case in every skin ("Fm" is not "FM"). Painted unclipped like a key (its shadow).
class KeyChip final : public juce::Component, public juce::SettableTooltipClient
{
public:
    KeyChip();
    // the small line, the value, the cents ("" = none); soft: the value in the softer print ("…", "—")
    void set (const juce::String& line, const juce::String& value, const juce::String& cents = {}, bool soft = false);
    const juce::String& getLine() const { return line; }
    const juce::String& getValue() const { return value; }
    const juce::String& getCents() const { return cents; }
    bool isSoft() const { return soft; }
    void setSizingLines (const juce::StringArray&);  // every small line it can show (translated)
    // (0.6.1) without the cents on its face (the chop bar has no room for them): they go into the tooltip
    void setCentsShown (bool);
    void setOpen (bool);                             // its menu is open
    bool isOpen() const { return open; }
    int getIdealWidth() const;
    int getIdealHeight() const { return compact ? size::compact : size::control; }
    void setCompact (bool c) { compact = c; repaint(); }  // (0.7.1) the chop bar's height: its two lines closer
    // where the parts sit (this component's coordinates, for tests): the small line, the value, the cents, the chevron
    juce::Rectangle<float> lineArea() const;
    juce::Rectangle<float> valueArea() const;
    juce::Rectangle<float> centsArea() const;
    juce::Rectangle<float> chevronArea() const;
    std::function<void()> onClick;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaintAll(); }
    void mouseExit (const juce::MouseEvent&) override { repaintAll(); }
    void enablementChanged() override;
    void moved() override { repaintAll(); }
    void resized() override { repaintAll(); }
    void visibilityChanged() override { repaintAll(); }
    void alphaChanged() override { repaintAll(); }
    void parentHierarchyChanged() override;

private:
    void repaintAll();
    float padLeft() const;
    juce::String line, value, cents;
    juce::StringArray sizingLines;
    bool soft = false, down = false, open = false, centsShown = true, compact = false;
    WidthMemo widthMemo;
    juce::Rectangle<int> painted;
};

// --- Field ----------------------------------------------------------------------------------------------------

class Field final : public juce::Component, public juce::TooltipClient
{
public:
    // only these characters can be typed (0.5.1: a number's field takes digits, . and - only; empty: any text)
    void setNumeric (const juce::String& allowed);
    Field();

    void setText (const juce::String&);         // the value shown ("90 BPM")
    juce::String getText() const { return text; }
    void setPlaceholder (const juce::String&);  // shown while the text is empty (ink 45 %)
    void setDimmed (bool);                       // e.g. "—" for a one-shot
    void setEditable (bool);                     // click = type (default on); off = click calls onClick
    void setCentred (bool);
    void setArrows (bool);                       // "‹ name ›": ‹ / › call onPrev / onNext, the name onClick (with a caption too)
    void setSteps (bool);                        // (0.7.1) and a drag on the name or the wheel steps it (a value, not a flip to open)
    void setCaret (bool);                        // a small ▾ on the right that calls onCaret (tempo suggestions)
    void setCaption (const juce::String&);       // a caption line over the text, inside the field (both centred)
    juce::String getCaption() const { return caption; }
    void setSizingText (const juce::String&);    // the widest text it will show: the ideal width makes room for it
    void setSizingCaptions (const juce::StringArray&);  // and the captions it will show (with a caption)
    void setSuffix (const juce::String&);        // drawn after the text however long it is (the preset's " *")
    juce::String getShownText() const;           // what it draws: a text too long ends in "…" before the suffix
    std::function<juce::String()> textToEdit;   // what typing starts with (default: the shown text)
    std::function<void (const juce::String&)> onSubmit;  // Enter, or a click elsewhere after a change (Escape cancels)
    std::function<void()> onClick, onPrev, onNext, onCaret;
    // Numeric fields can scrub vertically. A click opens the editor on release.
    std::function<void (int pixels, bool fine)> onScrub;
    std::function<void()> onScrubEnd;
    int getIdealWidth() const;
    int getMinimumWidth() const;  // (0.7.0 sweep) the arrows and a few letters of the text, then "…" (and the suffix)
    int getIdealHeight() const { return size::control; }
    void startEditing();
    void cancelInteraction();
    bool isEditing() const { return editor.isVisible(); }
    void setTip (const juce::String& t) { tip = t; }  // (0.7.1) shown when the text is not cut
    const juce::String& getTip() const { return tip; }
    juce::String getTooltip() override;  // the whole text when it ends in "…"

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void enablementChanged() override;
    void focusOfChildComponentChanged (FocusChangeType) override;

private:
    juce::Font textFont() const;
    void stepBy (int steps);  // (0.7.1) "‹ name ›": onNext / onPrev that many times
    WheelSteps wheelSteps;
    int dragFromY = 0, dragSteps = 0;
    bool nameDragged = false, namePressed = false, steps = false;
    enum class Part { none, text, prev, next, caret };
    void closeEditor (bool apply);  // apply = a change goes to onSubmit (a click elsewhere)
    Part partAt (juce::Point<int>) const;
    juce::Rectangle<float> caretArea() const;
    juce::Rectangle<float> textArea() const;  // where the value is drawn (a longer one ends in "…")

    juce::String tip;
    juce::String text, placeholder, caption, sizingText, sizingCaptions, suffix, editStart;
    bool dimmed = false, editable = true, centred = false, arrows = false, caret = false;
    WidthMemo widthMemo;  // getIdealWidth
    Part hover = Part::none;
    juce::TextEditor editor;
    ClickAway clickAway { editor, [this] { closeEditor (true); } };
};

// --- StepperValue -------------------------------------------------------------------------------------------

// (0.7.1, 레네: the ROOT ‹ › as the settings' note fields, 0.6.0) the value between a stepper's ‹ ›: drag up or down
// (6 px a step), the wheel (a notch a step), shift an octave (a note's: `octave` steps); a click types it when it can
// be typed (a note's name "C3", "F#-1" or its number "60"): Enter or a click elsewhere puts a valid one in and an
// invalid one goes back, Escape cancels. A value with names (a time, a length): drag and the wheel only. It lies over
// the value's text (the stepper draws it) and draws nothing until typing. A standalone drag field draws its
// value and vertical drag cue itself and uses a double-click to type.
class StepperValue final : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Style { overlay, dragField };
    explicit StepperValue (Style = Style::overlay);
    std::function<void (int steps)> onStep;              // drag, the wheel (already times `octave` with shift)
    int octave = 1;
    std::function<juce::String()> textToEdit;            // typing starts with this (none: no typing)
    std::function<bool (const juce::String&)> onSubmit;  // a typed value; false: it is not one (shown as before)
    std::function<juce::Font()> font;                    // the typing's (the value's own)
    bool isTyping() const { return editor.isVisible(); }
    void startTyping();
    void finishTyping (bool apply);
    void cancelInteraction();
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    juce::TextEditor& editorForTests() { return editor; }

    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void focusOfChildComponentChanged (FocusChangeType) override;
    static constexpr int pixelsPerStep = 6;

private:
    const Style style;
    juce::TextEditor editor;
    ClickAway clickAway { editor, [this] { finishTyping (true); } };
    WheelSteps wheel;
    int fromY = 0, stepsDone = 0;
    bool dragged = false, pressed = false;
};

// (0.7.1) a typed note: its name as the screen writes it (60 = C3, C-2 = 0, sharps or flats) or its number; "off" /
// 끔 = -1; nothing else (empty: not a note)
std::optional<int> parseNote (const juce::String& typed);

// --- Dropdown -------------------------------------------------------------------------------------------------

class Dropdown final : public juce::Component, public juce::SettableTooltipClient
{
public:
    struct Item
    {
        juce::String name, description;
        bool enabled = true;
        bool soon = false;              // a "soon" badge after the name (not built yet; also set enabled = false)
        bool separatorBefore = false;   // a dashed line above it
        // its own controls (sized by their owner), shown at the bottom of the list, under every item, while it is
        // the picked one: picking it keeps the list open so they show (black: its filter and drive)
        juce::Component* options = nullptr;
    };

    // the open list, modal (a click outside or Escape closes it). It opens at the key's scale: in the nearest
    // ancestor with a transform or marked with setListHost (the editor's view), else in the top-level component.
    class List final : public juce::Component
    {
    public:
        explicit List (Dropdown&);
        ~List() override;
        int getIdealWidth() const;
        int getIdealHeight() const;
        juce::Rectangle<float> optionsArea() const;         // where the picked item's options sit (empty: none)
        juce::Rectangle<float> optionsHeadingArea() const;  // the machine's name over them (empty: none)
        std::vector<juce::Rectangle<float>> rows() const;   // each item's row
        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void inputAttemptWhenModal() override;

    private:
        juce::Component* pickedOptions() const;
        void showOptions();  // the picked item's options in place (or none)
        int rowAt (juce::Point<int>) const;
        void pick (int);
        void closeSoon();  // after the event that is being handled (never deletes itself inside it)
        // (0.5.1) not modal: a press anywhere else closes it, except on what plays (the pads, the keys), so the sound
        // can be tried with the list open; MIDI plays as always
        struct Outside final : public juce::MouseListener
        {
            explicit Outside (List& l) : list (l) {}
            void mouseDown (const juce::MouseEvent&) override;
            List& list;
        };
        Outside outside { *this };
        friend class Dropdown;
        Dropdown& owner;
        int hover = -1;
        juce::Component* shown = nullptr;  // the options in it now
    };
    juce::Component* listForTests() const;            // the open list (null: closed)
    void pressedForTests (const juce::MouseEvent&);  // (as the desktop's listener hears a press while the list is open)
    static bool anyListShowing();  // (0.7.1) a dropdown's list is open (the tooltips wait)

    Dropdown();
    ~Dropdown() override;

    void setItems (std::vector<Item>);
    void setMixedText (const juce::String& t) { mixedText = t; repaint(); }
    const std::vector<Item>& getItems() const { return items; }
    void bind (std::function<int()> get, std::function<void (int)> set);  // the picked index (-1 = none)
    void setSelected (int index);  // without callbacks
    int getSelected() const;
    void setSoonText (const juce::String&);  // the badge (default: i18n::tr ("soon"))
    int getIdealWidth() const;   // for the name showing (the mock: the key grows and shrinks with it)
    int getWidestWidth() const;  // for the longest name (a steady layout)
    void setTight (bool);        // (0.7.1) a full row's: 9 px before the name, 5 after it, the caret 6 from the edge
    bool isTight() const { return tight; }
    int getListRoom() const;     // how wide the open list lets an item's options be without widening for them
    int getIdealHeight() const { return size::control; }
    // (0.6.1) the header's engine chip: a dot in the picked item's colour before its name, the name as written (never
    // in capitals), a small caret; the same list opens under it
    void setChip (std::function<juce::Colour (int item)> dotColour);
    bool isChip() const { return (bool) chipDot; }
    std::function<void (int)> onPick;  // after a pick from the list
    std::function<void()> onOpen;      // set: a click calls it instead of opening the list (a menu of its own)

    // the list opens in this component (or below it): the editor's view marks itself, so a list never lands in
    // a plugin wrapper's components above the editor, which may delete their children themselves
    static void setListHost (juce::Component&);
    void showList();
    void hideList();
    bool isListShowing() const { return list != nullptr; }
    List* getList() const { return list.get(); }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaintAll(); }
    void mouseExit (const juce::MouseEvent&) override { repaintAll(); }
    void enablementChanged() override;
    void moved() override { repaintAll(); }
    void resized() override { repaintAll(); }
    void visibilityChanged() override;
    void alphaChanged() override;
    void parentHierarchyChanged() override;

private:
    juce::String mixedText;
    bool tight = false;  // (0.7.1) setTight
    friend class List;
    void repaintAll();
    juce::String nameShown (const juce::String&) const;  // an item's name as drawn
    juce::Component* listHost() const;
    void placeList();  // under the key (or over it when there is no room below), as big as it wants to be
    juce::String soon() const;
    int listWords() const;  // a list row's width for the widest name or description

    std::vector<Item> items;
    int index = 0;
    std::function<juce::Colour (int)> chipDot;  // setChip
    WidthMemo widthMemo, wordsMemo;  // getIdealWidth, listWords
    std::function<int()> getIndex;
    std::function<void (int)> setIndex;
    juce::String soonText;
    bool down = false;
    std::unique_ptr<List> list;
    juce::Rectangle<int> painted;  // the area (in the parent) the key and its shadow were last drawn in
};

// --- small pieces ---------------------------------------------------------------------------------------------

// the numbered step: ink disc, paper text ("1", "♪", "2", "3"); 26 px, or 22 px in the chop bar
class StepCircle final : public juce::Component
{
public:
    explicit StepCircle (juce::String text = {});
    void setText (const juce::String&);
    void paint (juce::Graphics&) override;

private:
    juce::String text;
};

// a header tab: "sound" (on: ink fill, paper text, radius 10, 30 px tall, padding 0 12)
class Tab final : public juce::Component
{
public:
    explicit Tab (juce::String text = {});
    void setText (const juce::String&);
    void setOn (bool);
    bool hasBadge() const { return badge; }
    void setBadge (bool b)
    {
        if (badge != b)
        {
            badge = b;
            repaint();
        }
    }
    // (0.6.1) a cell of a two-cell segment (the header's sampler | fx): 0 the left cell, 1 the right one (-1: a lone
    // tab). Both cells are framed, the one that is on filled, so the off side reads as a switch too
    void setSegment (int side);
    int getSegment() const { return segment; }
    int getIdealWidth() const;
    std::function<void()> onClick;
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::String text;
    bool on = false, badge = false;
    int segment = -1;
    WidthMemo widthMemo;  // getIdealWidth
};

// a place kept for what comes next: dashed frame, soft text and a "soon" badge
//   key   "random", "drag MIDI": a key's size (34, compact 30; padding 15 or small 9)
//   tab   "FX": 30 px tall, radius 10, padding 0 12
//   chip  the detected key: a small line ("detected" + badge) over the value ("—")
class SoonSlot final : public juce::Component
{
public:
    enum class Shape { key, tab, chip };
    explicit SoonSlot (juce::String text = {}, Shape = Shape::key);
    void setText (const juce::String&);
    void setValue (const juce::String&);  // chip: the big line
    void setSoonText (const juce::String&);
    void setSmall (bool);
    void setCompact (bool);
    int getIdealWidth() const;
    int getIdealHeight() const;
    void paint (juce::Graphics&) override;

private:
    juce::String soon() const;
    juce::String text, value, soonText;
    Shape shape;
    bool small = false, compact = false;
    WidthMemo widthMemo;  // getIdealWidth
};

// --- captions, rows and help tips -----------------------------------------------------------------------------

// the small soft text above a control (10.5 px, 7 px in from the control's left edge). Place it right above its
// control (size::caption tall; RowLayout does it). With help on it gets a dotted underline and, through TipLayer,
// hovering it (or its control, attached now or later) shows its tip.
class Caption final : public juce::Component
{
public:
    explicit Caption (juce::String text = {});
    void setText (const juce::String&);
    const juce::String& getText() const { return text; }
    void setTip (const juce::String& markup);  // "<b>keep tempo</b> key and speed…"; empty = no tip
    const juce::String& getTip() const { return tip; }
    void setTipAlignRight (bool);              // the bubble opens to the left (groups at the right end of a row)
    bool isTipAlignedRight() const { return tipRight; }
    void setInline (bool);                     // "chop by": up to two lines, 34 px wide (or its widest word), left of its control
    bool isInlineCaption() const { return isInline; }
    void attach (juce::Component* control);    // hovering the control shows the tip too; it is the tip's anchor
    juce::Component* getControl() const { return control.getComponent(); }
    void setHelp (bool);                       // dotted underline
    void setDeck (bool d) { deckStyle = d; repaint(); }  // (0.6.2) the fx deck's caption (Deck.h)
    int getIdealWidth() const;                 // indent + text (inline: 34, or the widest word)
    juce::Rectangle<int> getGroupBounds() const;  // caption ∪ control, in the parent's coordinates
    void paint (juce::Graphics&) override;

private:
    juce::String text, tip;
    bool tipRight = false, isInline = false, help = false, deckStyle = false;
    WidthMemo widthMemo;  // getIdealWidth
    juce::Component::SafePointer<juce::Component> control;
};

// Lays out one row: items left to right with a gap, every control's bottom edge on the row's bottom (captions
// above their controls; an inline caption left of its control); items after spacer() go to the right end.
// centre = controls centred on the row instead (the chop bar). Call apply() once all items are added.
class RowLayout
{
public:
    explicit RowLayout (juce::Rectangle<int> row, int gap = 10, bool centre = false);
    RowLayout& add (juce::Component& control, int width, int height, int bottomInset = 0);
    RowLayout& add (Caption& caption, juce::Component& control, int width, int height);  // width = the control's;
                                                                                         // also caption.attach (&control)
    RowLayout& space (int extra);  // more room before the next item
    RowLayout& spacer();           // the following items are right-aligned
    int apply();                   // returns the right edge of the left-aligned items

private:
    struct Entry
    {
        juce::Component* control;
        Caption* caption;
        int width, height, bottomInset, extraBefore;
        bool right;
    };
    juce::Rectangle<int> row;
    int gap;
    bool centre;
    int pendingExtra = 0;
    bool right = false;
    std::vector<Entry> entries;
};

// The help tips. Add it last to the editor, covering it (it never takes the mouse itself: it follows the mouse
// through its parent). watch() each caption, before or after the layout attaches its control: with help on, the
// captions get their dotted underline and hovering one (or its control) shows its tip.
class TipLayer final : public juce::Component, private juce::Timer
{
public:
    TipLayer();
    ~TipLayer() override;
    void watch (Caption&);
    // a control without a caption of its own (a knob): its tip in help mode (calling it again replaces the text)
    void watch (juce::Component& target, const juce::String& markup, bool alignRight = false);
    // a hint shown outside help mode when the control has been hovered a moment, while wanted() says so; shown() is
    // called when it appears (a hint seen once: wanted() turns false)
    void setHint (juce::Component& target, const juce::String& markup, std::function<bool()> wanted, std::function<void()> shown);
    void setHelp (bool);
    bool isHelp() const { return help; }
    void show (const juce::String& markup, juce::Rectangle<int> anchor, bool alignRight);  // anchor in this layer
    // a short value over a control while it is dragged (the die's chaos): one line, the bubble as wide as it, its
    // arrow on the anchor's middle
    void showValue (const juce::String& markup, juce::Rectangle<int> anchor);
    void showFor (Caption&);  // as if hovered (the snapshot tool)
    void hide();
    bool isTipShowing() const { return showing; }
    const juce::String& getMarkup() const { return markup; }
    juce::StringArray tipsForTests() const;  // every tip and hint it holds (the Korean check, 0.5.1)
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void parentHierarchyChanged() override;

private:
    struct ControlTip
    {
        juce::Component::SafePointer<juce::Component> control;
        juce::String tip, hint;
        bool alignRight = false;
        std::function<bool()> hintWanted;
        std::function<void()> hintShown;
    };
    Caption* captionFor (juce::Component*) const;
    ControlTip* controlTipFor (juce::Component*);
    ControlTip& entryFor (juce::Component&);
    void showControlTip (const ControlTip&, const juce::String& markup);
    void timerCallback() override;  // the hint's moment
    void repaintBubble();
    juce::Component::SafePointer<juce::Component> listened;  // the parent whose mouse events it follows
    std::vector<juce::Component::SafePointer<Caption>> captions;
    std::vector<ControlTip> controls;
    juce::Component::SafePointer<juce::Component> hintPending;
    bool help = false, showing = false;
    juce::String markup;
    theme::TipPlacement placement;
};
// (0.7.1) a key, switch or die shown as its sign alone (no words): its tip names it and says what it does, and shows
// sooner (FlipperView's iconTips)
bool isIconOnly (const juce::Component&);
// (0.7.1) a key's glyph drawn anywhere (the pads' reverse mark is the slice row's): x its left, cy its middle, ~10 px wide
void drawGlyph (juce::Graphics&, Key::Glyph, float x, float cy, juce::Colour ink);

} // namespace widgets
