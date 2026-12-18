// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Widgets.h"
#include "tripper_Text.h"
#include "Settings.h"
#include "Controls.h"
#include "I18n.h"
#include <optional>

using theme::Weight;

namespace
{
constexpr int pad = theme::sheet::pad, columnGap = 36, nameWidth = 140, rowHeight = 42, sectionHeight = 28, titleHeight = theme::sheet::titleHeight;
constexpr int footerHeight = 18, noteLine = 16;
// the rows scroll in a view a little wider than they are (the keys' shadows hang 3 px out) and a little taller
constexpr int viewInset = 8, bodyTop = 4, bodyBottom = 4, scrollBar = 8;
constexpr float radius = theme::sheet::radius;

juce::Font nameFont() { return theme::font (theme::text::base, Weight::medium); }
juce::Font sectionFont() { return theme::labelFont (theme::text::small, Weight::semibold); }
juce::Font noteFont() { return theme::font (theme::text::small, Weight::medium); }
} // namespace

// ‹ value ›, the value centred between the keys (and a key after them: pad 1's "listen"). The keys' shadows and
// pressed faces reach past them: the stepper is that much bigger than its keys at the right and the bottom (clipped
// to the keys, the ‹ › lost their feet, 0.4.0)
struct SettingsPanel::Stepper final : public juce::Component
{
    Stepper (std::function<juce::String()> t, std::function<void (int)> s, const juce::String& keyText, std::function<void()> onKey)
        : text (std::move (t)), step (std::move (s))
    {
        for (auto* k : { &down, &up })
        {
            k->setSmall (true);
            k->setBare (true);  // (0.7.2, #58: inside one pill, as the main window's ‹ name ›)
            addAndMakeVisible (*k);
        }
        down.setGlyph (widgets::Key::Glyph::stepPrev);  // (0.7.2, #33: the stepper's chevrons, not the font's ‹ ›)
        up.setGlyph (widgets::Key::Glyph::stepNext);
        down.onClick = [this] { move (-1); };
        up.onClick = [this] { move (1); };
        if (keyText.isNotEmpty())
        {
            extra = std::make_unique<widgets::Key> (keyText);
            extra->setName (keyText);  // tests find it by this
            extra->onClick = std::move (onKey);
            addAndMakeVisible (*extra);
        }
        setUpValue();
    }
    void move (int dir)
    {
        step (juce::ModifierKeys::currentModifiers.isShiftDown() ? 12 * dir : dir);
        repaint();
    }
    // the keys' row, without the room
    int getIdealWidth() const
    {
        return down.getIdealWidth() + valueWidth + up.getIdealWidth() + (extra != nullptr ? keyGap + extra->getIdealWidth() : 0);
    }
    void resized() override
    {
        const int h = getHeight() - room;
        down.setBounds (0, 0, down.getIdealWidth(), h);
        up.setBounds (down.getIdealWidth() + valueWidth, 0, up.getIdealWidth(), h);
        if (extra != nullptr)
            extra->setBounds (up.getRight() + keyGap, 0, extra->getIdealWidth(), h);
        placeValue();
    }
    void paint (juce::Graphics& g) override
    {
        // (0.7.2, #58) one pill, as the main window's ‹ name ›: the field's well under ‹ value ›, the keys bare on it
        theme::fieldWell (g, juce::Rectangle<int> (0, 0, up.getRight(), getHeight() - room).toFloat(), theme::track);
        g.setFont (theme::font (theme::text::base, Weight::bold));
        g.setColour (theme::ink);
        auto box = getLocalBounds().withTrimmedBottom (room).withLeft (down.getRight()).withRight (up.getX());
        if (note)
        {
            // the list's ▾ in its own small part before ›, a hairline apart (0.5.2; 0.7.2, #58: it floated by the value)
            const auto part = box.removeFromRight (caretWidth);
            g.setColour (theme::ink.withAlpha (0.18f));
            g.fillRect (juce::Rectangle<float> ((float) part.getX(), (float) part.getY() + 7.0f, 1.0f, (float) part.getHeight() - 14.0f));
            theme::listCaret (g, part.toFloat().getCentre().translated (1.0f, 0.0f), theme::ink);
            g.setColour (theme::ink);
        }
        if (! value.isTyping())
            g.drawText (text(), box, juce::Justification::centred);
    }
    static constexpr int valueWidth = 88, keyGap = 12, room = widgets::size::shadow + 1;
    std::function<juce::String()> text;
    std::function<void (int)> step;
    widgets::Key down, up;
    std::unique_ptr<widgets::Key> extra;

    // (0.7.1) the value: drag, the wheel (shift: an octave, a note's), a click types a note (widgets::StepperValue,
    // as the root's); a value with names (a time, a length, a channel) by drag and the wheel only
    widgets::StepperValue value;
    void setUpValue()
    {
        value.setName ("stepper value");
        value.setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        value.onStep = [this] (int d) {
            if (note)
                setNote (note->get() + d);
            else
                for (int i = 0; i < std::abs (d); ++i)
                    step (d > 0 ? 1 : -1);
            repaint();
        };
        addAndMakeVisible (value);
    }

    // --- a note picker (0.5.2) -----------------------------------------------------------------------------------
    std::optional<NoteSpec> note;
    static constexpr int caretWidth = 14;

    juce::Rectangle<int> valueArea() const { return getLocalBounds().withTrimmedBottom (room).withLeft (down.getRight()).withRight (up.getX()); }
    juce::Rectangle<int> caretArea() const { return valueArea().removeFromRight (caretWidth); }
    void placeValue() { value.setBounds (note ? valueArea().withTrimmedRight (caretWidth) : valueArea()); }
    void setNote (int n)
    {
        if (! note)
            return;
        note->set (juce::jlimit (note->lowest, note->highest, n));
        repaint();
    }
    void makeNotePicker()
    {
        value.octave = 12;
        value.textToEdit = text;
        value.onSubmit = [this] (const juce::String& t) {
            const auto n = widgets::parseNote (t);
            if (! n.has_value() || (*n < 0 && note->lowest >= 0))
                return false;
            setNote (*n);
            return true;
        };
        value.font = [] { return theme::font (theme::text::base, Weight::bold); };
        placeValue();
    }
    void showList()
    {
        if (! note)
            return;
        juce::PopupMenu m;
        const int now = note->get();
        if (note->lowest < 0)
            m.addItem (1, i18n::tr ("off"), true, now < 0);
        for (int oct = -2; oct <= 8; ++oct)
        {
            juce::PopupMenu sub;
            bool here = false;
            for (int pc = 0; pc < 12; ++pc)
                if (const int n = (oct + 2) * 12 + pc; n >= std::max (0, note->lowest) && n <= note->highest)
                {
                    sub.addItem (1000 + n, juce::MidiMessage::getMidiNoteName (n, true, true, 3) + " (" + juce::String (n) + ")", true, n == now);
                    here = here || n == now;
                }
            if (sub.getNumItems() > 0)
                m.addSubMenu (juce::String (oct), sub, true, nullptr, here);
        }
        juce::Component::SafePointer<Stepper> safe (this);
        // (레네, after 0.7.2: menus drawn as JUCE's own) the settings window's look (the skin's)
        if (auto* look = dynamic_cast<FlipperLook*> (&getLookAndFeel()))
            look->useCurrentTheme();
        m.setLookAndFeel (&getLookAndFeel());
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r) {
            if (safe != nullptr && r > 0)
                safe->setNote (r == 1 ? -1 : r - 1000);
        });
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (note && caretArea().contains (e.getPosition()))
            showList();
    }
};

SettingsPanel::SettingsPanel()
{
    setWantsKeyboardFocus (true);
    close.setText (i18n::tr ("close", "window"));  // (0.7.2, #32: the word key, as the bug report's; a 6 px × was hard to find)
    close.onClick = [this] {
        if (onClose)
            onClose();
    };
    addAndMakeVisible (close);
    view.setViewedComponent (&body, false);
    view.setScrollBarsShown (true, false);
    view.setScrollBarThickness (scrollBar);
    view.setSingleStepSizes (16, 28);
    addAndMakeVisible (view);
}

SettingsPanel::~SettingsPanel() = default;

void SettingsPanel::setTitle (const juce::String& t)
{
    title = t;
    repaint();
}

void SettingsPanel::setFooter (const juce::String& f)
{
    footer = f;
    repaint();
}

void SettingsPanel::add (Row r, std::unique_ptr<juce::Component> c)
{
    if (c != nullptr)
    {
        r.control = c.get();
        body.addAndMakeVisible (*c);
        owned.push_back (std::move (c));
    }
    rows.push_back (std::move (r));
    if (getWidth() > 0 && getHeight() > 0)
        layout();
}

void SettingsPanel::addSection (const juce::String& t, int column) { add ({ Row::Kind::section, t, column }, nullptr); }

widgets::Seg& SettingsPanel::addChoice (const juce::String& name, const juce::StringArray& items, std::function<int()> get,
                                        std::function<void (int)> set, int column)
{
    auto seg = std::make_unique<widgets::Seg> (items);
    seg->bind (std::move (get), std::move (set));
    auto& s = *seg;
    add ({ Row::Kind::choice, name, column }, std::move (seg));
    return s;
}

widgets::Key* SettingsPanel::addStepper (const juce::String& name, std::function<juce::String()> text, std::function<void (int)> step,
                                         int column, const juce::String& keyText, std::function<void()> onKey)
{
    auto st = std::make_unique<Stepper> (std::move (text), std::move (step), keyText, std::move (onKey));
    auto* key = st->extra.get();
    add ({ Row::Kind::stepper, name, column }, std::move (st));
    return key;
}

widgets::Key* SettingsPanel::addNotePicker (const juce::String& name, std::function<juce::String()> text, NoteSpec spec, int column,
                                            const juce::String& keyText, std::function<void()> onKey)
{
    auto set = spec.set;
    auto get = spec.get;
    const int lowest = spec.lowest, highest = spec.highest;
    // the ‹ › keys step it as before (shift: an octave)
    auto st = std::make_unique<Stepper> (std::move (text),
                                         [get, set, lowest, highest] (int d) { set (juce::jlimit (lowest, highest, get() + d)); },
                                         keyText, std::move (onKey));
    st->note = std::move (spec);
    st->makeNotePicker();
    st->value.setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    for (auto* k : { &st->down, &st->up })
        k->setMouseCursor (juce::MouseCursor::PointingHandCursor);
    auto* key = st->extra.get();
    if (key != nullptr)
        key->setMouseCursor (juce::MouseCursor::PointingHandCursor);
    add ({ Row::Kind::stepper, name, column }, std::move (st));
    return key;
}

widgets::Key& SettingsPanel::addAction (const juce::String& name, const juce::String& keyText, std::function<void()> onClick,
                                        int column)
{
    auto key = std::make_unique<widgets::Key> (keyText);
    key->onClick = std::move (onClick);
    auto& k = *key;
    add ({ Row::Kind::action, name, column }, std::move (key));
    return k;
}

void SettingsPanel::setNote (const juce::String& note, int column) { add ({ Row::Kind::note, note, column }, nullptr); }

juce::Component& SettingsPanel::addCustom (std::unique_ptr<juce::Component> c, int height, int column)
{
    auto& ref = *c;
    Row r { Row::Kind::custom, {}, column };
    r.height = height;
    add (std::move (r), std::move (c));
    return ref;
}

void SettingsPanel::setWarning (std::function<bool()> warn)
{
    if (! rows.empty())
        rows.back().warn = std::move (warn);
    body.repaint();
}

juce::Component* SettingsPanel::controlFor (const juce::String& name) const
{
    for (auto& r : rows)
        if (r.text == name && r.control != nullptr)
            return r.control;
    return nullptr;
}

bool SettingsPanel::warningShown (const juce::String& name) const
{
    for (auto& r : rows)
        if (r.text == name && r.warn)
            return r.warn();
    return false;
}

juce::StringArray SettingsPanel::textsForTests() const
{
    juce::StringArray out;
    for (auto& r : rows)
        out.add (r.text);
    return out;
}

juce::StringPairArray SettingsPanel::stepperValuesForTests() const
{
    juce::StringPairArray out;
    for (auto& r : rows)
        if (auto* st = dynamic_cast<Stepper*> (r.control))
            out.set (r.text, st->text());
    return out;
}

// what a row's control shows: its pick, its value's words, whether its key is on (0.5.1: sync repainted every row 30
// times a second, which made scrolling the window stutter; now only a row whose control shows something new)
uint64_t SettingsPanel::shownOf (const Row& r)
{
    if (auto* s = dynamic_cast<widgets::Seg*> (r.control))
        return (uint64_t) (s->getSelected() + 2) | ((uint64_t) s->isEnabled() << 40);
    if (auto* st = dynamic_cast<Stepper*> (r.control))
        return (uint64_t) st->text().hashCode64() ^ (st->extra != nullptr && st->extra->isOn() ? 0x9e3779b97f4a7c15ull : 0ull);
    if (auto* k = dynamic_cast<widgets::Key*> (r.control))
        return (uint64_t) k->isOn() + 1;
    return 0;
}

void SettingsPanel::sync()
{
    for (auto& r : rows)
        if (r.control != nullptr && r.kind != Row::Kind::custom)
            if (const auto now = shownOf (r); now != r.shown)
            {
                r.shown = now;
                r.control->repaint();
            }
    // the red marks: drawn again only when one comes or goes
    uint64_t marks = 0;
    for (size_t i = 0; i < rows.size() && i < 64; ++i)
        if (rows[i].warn && rows[i].warn())
            marks |= 1ull << i;
    if (marks != shownMarks)
    {
        shownMarks = marks;
        body.repaint();
    }
    if (onSync)
        onSync();
}

void SettingsPanel::scrollToBottom() { view.setViewPosition (0, std::max (0, body.getHeight() - view.getViewHeight())); }

void SettingsPanel::resized() { layout(); }

void SettingsPanel::layout()
{
    const int columnWidth = (cardWidth - 2 * pad - columnGap) / 2, wideWidth = 2 * columnWidth + columnGap;
    const auto widthOf = [&] (const Row& r) { return r.column == wide ? wideWidth : columnWidth; };
    const auto noteHeight = [&] (const Row& r) {
        juce::AttributedString a;
        theme::InlineMarks marks;
        theme::appendMarked (a, r.text, noteFont(), theme::soft, marks);  // (0.7.2: as drawn, its keycaps' room too)
        juce::TextLayout tl;
        tripper::layoutWholeWords (tl, a, (float) widthOf (r));  // (0.7.2, #22: Korean words never split)
        return std::max (noteLine, (int) std::ceil (tl.getHeight())) + 6;
    };
    // a control's width and height as it would like them
    const auto idealOf = [&] (const Row& r) {
        auto* c = r.control;
        if (r.kind == Row::Kind::custom)
            return juce::Point<int> (widthOf (r), r.height);
        if (auto* s = dynamic_cast<widgets::Seg*> (c))
            return juce::Point<int> (s->getIdealWidth(), s->getIdealHeight());
        if (auto* k = dynamic_cast<widgets::Key*> (c))
            return juce::Point<int> (k->getIdealWidth(), widgets::size::control);
        if (auto* st = dynamic_cast<Stepper*> (c))
            return juce::Point<int> (st->getIdealWidth(), widgets::size::control);
        return juce::Point<int> (0, widgets::size::control);
    };
    // (0.7.1, 레네: "high-quality time stretch" was cut) a name wider than its box goes on two lines there; one that
    // needs more takes the whole line and its control goes under it. Never "…"
    const auto nameLines = [&] (const Row& r, int width, juce::TextLayout* out) {
        juce::AttributedString a;
        a.append (theme::cased (theme::Role::ui, r.text), nameFont(), theme::ink);
        a.setWordWrap (juce::AttributedString::byWord);
        juce::TextLayout tl;
        tripper::layoutWholeWords (tl, a, (float) width);
        if (out != nullptr)
            *out = tl;
        return tl.getNumLines();
    };
    const auto nameFits = [&] (const Row& r) { return theme::textWidth (nameFont(), theme::cased (theme::Role::ui, r.text)) <= (float) nameWidth - 6.0f; };
    // a control too wide to sit right of its name (the pond's looks in Korean) takes the line under it
    const auto under = [&] (const Row& r) {
        return r.kind != Row::Kind::custom && r.control != nullptr
               && (idealOf (r).x > widthOf (r) - nameWidth || (! nameFits (r) && nameLines (r, nameWidth - 6, nullptr) > 2));
    };

    // the rows, in the body: the two columns side by side, then the wide rows under both
    const int x0 = pad - viewInset;
    int y[3] { bodyTop, bodyTop, bodyTop };
    bool any[3] {};
    bool wideStarted = false;
    for (auto& r : rows)
    {
        const int col = juce::jlimit (0, 2, r.column);
        if (col == wide && ! wideStarted)
        {
            wideStarted = true;
            y[wide] = std::max (y[left], y[right]);
            any[wide] = any[left] || any[right];
        }
        const int x = x0 + (col == right ? columnWidth + columnGap : 0), w = widthOf (r);
        int& at = y[col];
        switch (r.kind)
        {
            case Row::Kind::section:
                if (any[col])
                    at += 16;
                r.textBox = { x, at, w, sectionHeight };
                at += sectionHeight + 2;
                break;
            case Row::Kind::note:
            {
                const int nh = noteHeight (r);
                r.textBox = { x, at, w, nh - 6 };
                juce::AttributedString a;
                r.noteMarks = {};
                theme::appendMarked (a, r.text, noteFont(), theme::soft, r.noteMarks);  // (0.7.2, #31: Shift, Cmd as keycaps)
                a.setWordWrap (juce::AttributedString::byWord);
                tripper::layoutWholeWords (r.noteLayout, a, (float) w);
                at += nh;
                break;
            }
            case Row::Kind::custom:
                r.textBox = {};
                r.control->setBounds (x, at, w, r.height);
                at += r.height;
                break;
            case Row::Kind::choice:
            case Row::Kind::stepper:
            case Row::Kind::action:
            {
                const auto ideal = idealOf (r);
                juce::Rectangle<int> b;
                r.nameWraps = false;
                if (under (r))
                {
                    // the name the whole line (on as many lines as it needs), the control under it
                    int nh = rowHeight - 10;
                    if (theme::textWidth (nameFont(), theme::cased (theme::Role::ui, r.text)) > (float) w - 4.0f)
                    {
                        nameLines (r, w - 4, &r.nameLayout);
                        r.nameInk = theme::ink.getARGB();
                        r.nameWraps = true;
                        nh = std::max (nh, (int) std::ceil (r.nameLayout.getHeight()) + 4);
                    }
                    r.textBox = { x, at, w, nh };
                    at += nh;
                    b = { x, at + (rowHeight - 8 - ideal.y) / 2, std::min (ideal.x, w), ideal.y };
                }
                else
                {
                    r.textBox = { x, at, nameWidth, rowHeight - 8 };
                    if (! nameFits (r))
                    {
                        nameLines (r, nameWidth - 6, &r.nameLayout);  // (two lines: under() took the longer ones)
                        r.nameInk = theme::ink.getARGB();
                        r.nameWraps = true;
                    }
                    b = { x + nameWidth, at + (rowHeight - 8 - ideal.y) / 2, ideal.x, ideal.y };
                }
                if (dynamic_cast<Stepper*> (r.control) != nullptr)
                    b = b.withSize (b.getWidth() + Stepper::room, b.getHeight() + Stepper::room);  // its keys' shadows
                r.control->setBounds (b);
                at += rowHeight;
                break;
            }
        }
        any[col] = true;
    }
    const int bodyHeight = std::max ({ y[left], y[right], wideStarted ? y[wide] : 0 }) + bodyBottom;

    // the card: as tall as the rows, at most the window less 12 px around
    const int chrome = pad + titleHeight + 12 - bodyTop + 14 - bodyBottom + footerHeight + pad;
    const int w = std::min (cardWidth, getWidth() - 24);
    card = juce::Rectangle<int> (w, std::min (chrome + bodyHeight, getHeight() - 24)).withCentre (getLocalBounds().getCentre());
    titleBox = { card.getX() + pad, card.getY() + pad, card.getWidth() - 2 * pad, titleHeight };
    close.setBounds (titleBox.getRight() - close.getIdealWidth(), titleBox.getY() + (titleHeight - close.getIdealHeight()) / 2,
                     close.getIdealWidth(), close.getIdealHeight());
    footerBox = { card.getX() + pad, card.getBottom() - pad - footerHeight, card.getWidth() - 2 * pad, footerHeight };
    const int viewTop = titleBox.getBottom() + 12 - bodyTop, viewBottom = footerBox.getY() - 14 + bodyBottom;
    const auto keep = view.getViewPosition();
    view.setBounds (card.getX() + viewInset, viewTop, card.getWidth() - 2 * viewInset, std::max (0, viewBottom - viewTop));
    const bool scrolls = bodyHeight > view.getHeight();
    body.setSize (view.getWidth() - (scrolls ? scrollBar : 0), bodyHeight);
    view.setViewPosition (keep);
    body.repaint();
    repaint();
}

// (0.7.2, #59) Smooth opaque scroll-edge fades drawn inside ScrollView itself (zero parent/backdrop repaints on scroll!)
void SettingsPanel::ScrollView::paintOverChildren (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().withTrimmedRight (isVerticalScrollBarShown() ? (float) getScrollBarThickness() : 0.0f);
    if (r.isEmpty())
        return;
    const auto fill = theme::menuFill();
    constexpr float fade = 14.0f;
    const int top = getViewPositionY(), bottom = getViewedComponent() != nullptr ? getViewedComponent()->getHeight() - getViewHeight() - top : 0;
    if (top > 0)
    {
        g.setColour (fill);
        g.fillRect (r.withHeight (2.0f));
        g.setGradientFill (juce::ColourGradient (fill, 0.0f, r.getY() + 2.0f, fill.withAlpha (0.0f), 0.0f, r.getY() + fade, false));
        g.fillRect (r.withTrimmedTop (2.0f).withHeight (fade - 2.0f));
    }
    if (bottom > 0)
    {
        g.setColour (fill);
        g.fillRect (r.withTop (r.getBottom() - 2.0f));
        g.setGradientFill (juce::ColourGradient (fill.withAlpha (0.0f), 0.0f, r.getBottom() - fade, fill, 0.0f, r.getBottom() - 2.0f, false));
        g.fillRect (r.withTop (r.getBottom() - fade).withHeight (fade - 2.0f));
    }
}

void SettingsPanel::paint (juce::Graphics& g)
{
    // the screen behind, dimmed
    g.fillAll (juce::Colours::black.withAlpha (theme::scrimAlpha()));
    theme::menuCard (g, card.toFloat(), radius, 2.0f, 4.0f);
    g.setFont (theme::font (theme::sheet::titlePx, Weight::bold));
    g.setColour (theme::ink);
    g.drawText (theme::cased (theme::Role::ui, title), titleBox, juce::Justification::centredLeft);
    // Clean header & footer divider hairlines framing the scrollable content area
    g.setColour (theme::ink.withAlpha (0.10f));
    g.fillRect (card.getX() + pad, titleBox.getBottom() + 5, card.getWidth() - 2 * pad, 1);
    g.fillRect (card.getX() + pad, footerBox.getY() - 7, card.getWidth() - 2 * pad, 1);
    g.setFont (noteFont());
    g.setColour (theme::soft);
    g.drawText (footer, footerBox, juce::Justification::centred);
}

void SettingsPanel::paintRows (juce::Graphics& g)
{
    g.fillAll (theme::menuFill());
    const auto clip = g.getClipBounds();
    const auto inkArgb = theme::ink.getARGB();
    for (auto& r : rows)
    {
        if (! r.textBox.isEmpty() && ! r.textBox.expanded (0, 24).intersects (clip))
            continue;  // (the rows outside what is being drawn: scrolling draws a strip at a time)
        switch (r.kind)
        {
            case Row::Kind::section:
                g.setColour (theme::pick.withAlpha (0.85f));
                g.fillRoundedRectangle ((float) r.textBox.getX(), (float) r.textBox.getCentreY() - 5.0f, 3.0f, 10.0f, 1.5f);
                g.setFont (sectionFont());
                g.setColour (theme::soft);
                g.drawText (theme::cased (theme::Role::label, r.text), r.textBox.withTrimmedLeft (9), juce::Justification::centredLeft);
                g.setColour (theme::ink.withAlpha (0.12f));
                g.fillRect (r.textBox.getX(), r.textBox.getBottom() - 2, r.textBox.getWidth(), 1);
                break;
            case Row::Kind::note:
                theme::drawMarks (g, r.noteLayout, r.textBox.toFloat().getPosition(), r.noteMarks, theme::soft);
                r.noteLayout.draw (g, r.textBox.toFloat());  // (laid out once, in layout: shaping a note on every frame was slow)
                break;
            case Row::Kind::custom: break;
            case Row::Kind::choice:
            case Row::Kind::stepper:
            case Row::Kind::action:
            {
                const auto name = theme::cased (theme::Role::ui, r.text);
                g.setFont (nameFont());
                g.setColour (theme::ink);
                if (r.nameWraps)
                {
                    // Reuse cached TextLayout during scroll; only re-shape when Day/Night ink colour actually changes!
                    if (r.nameInk != inkArgb || r.nameLayout.getNumLines() == 0)
                    {
                        juce::AttributedString a;
                        a.append (name, nameFont(), theme::ink);
                        a.setWordWrap (juce::AttributedString::byWord);
                        r.nameLayout = {};
                        tripper::layoutWholeWords (r.nameLayout, a, (float) r.textBox.getWidth() - 6.0f);
                        r.nameInk = inkArgb;
                    }
                    auto box = r.textBox.toFloat();
                    r.nameLayout.draw (g, box.withSizeKeepingCentre (box.getWidth(), r.nameLayout.getHeight()).withX (box.getX()));
                }
                else
                    widgets::drawSpied (g, name, r.textBox, juce::Justification::centredLeft);
                if (r.warn && r.warn())
                {
                    // the warn mark after the name
                    const float x = (float) r.textBox.getX() + std::min (theme::textWidth (nameFont(), name), (float) r.textBox.getWidth() - 20.0f) + 7.0f;
                    theme::warnMark (g, { x, (float) r.textBox.getCentreY() - 7.0f, 14.0f, 14.0f });
                }
                break;
            }
        }
    }
}

void SettingsPanel::mouseDown (const juce::MouseEvent& e)
{
    if (! card.contains (e.getPosition()) && onClose)
        onClose();
}

bool SettingsPanel::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey && onClose)
    {
        onClose();
        return true;
    }
    return false;
}

void SettingsPanel::parentHierarchyChanged()
{
    if (getParentComponent() != nullptr && isShowing())
        grabKeyboardFocus();
}
