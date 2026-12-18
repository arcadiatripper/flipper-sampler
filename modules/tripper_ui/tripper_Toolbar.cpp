// tripper ui — shared parts for tripper plugins. (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "tripper_Toolbar.h"

namespace tripper
{
namespace
{
// pixel icons (2 px cells), same language as the plugins' other pixel icons
void drawPixels (juce::Graphics& g, juce::Rectangle<float> box, std::initializer_list<const char*> rows)
{
    const float cell = 2.0f;
    const float w = (float) std::strlen (*rows.begin()) * cell, h = (float) rows.size() * cell;
    const float x0 = std::round (box.getCentreX() - w / 2.0f), y0 = std::round (box.getCentreY() - h / 2.0f);
    int r = 0;
    for (auto* row : rows)
    {
        for (int c = 0; row[c] != 0; ++c)
            if (row[c] == 'X')
                g.fillRect (juce::Rectangle<float> (x0 + (float) c * cell, y0 + (float) r * cell, cell, cell));
        ++r;
    }
}

void undoIcon (juce::Graphics& g, juce::Rectangle<float> b, bool mirror)
{
    if (! mirror)
        drawPixels (g, b, { "..X....", ".X.....", "XXXXXX.", ".X....X", "..X...X", ".....X." });
    else
        drawPixels (g, b, { "....X..", ".....X.", ".XXXXXX", "X....X.", "X...X..", ".X....." });
}
} // namespace

Toolbar::Toolbar (PresetManager& p, History& h, ABCompare& a, std::function<Style()> s, juce::LookAndFeel* l)
    : presets (p), history (h), ab (a), style (std::move (s)), look (l)
{
    history.onChange = [this] { repaint(); };
    startTimerHz (5);  // keeps the preset "*" (modified) mark up to date
}

Toolbar::~Toolbar() { history.onChange = nullptr; }

void Toolbar::resized()
{
    // square-ish buttons that follow the strip height (22 px at 32 px high, 28 px at 40 px high)
    auto b = getLocalBounds().toFloat();
    const float w = std::round ((float) getHeight() * 0.7f);
    undoR = b.removeFromLeft (w);
    b.removeFromLeft (2.0f);
    redoR = b.removeFromLeft (w);
    b.removeFromLeft (8.0f);
    abR = b.removeFromLeft (2.0f * w + 4.0f);
    b.removeFromLeft (2.0f);
    copyR = b.removeFromLeft (w);
    b.removeFromLeft (8.0f);
    presetR = b;
}

juce::Rectangle<float> Toolbar::area (Part p) const
{
    switch (p)
    {
        case Part::undo: return undoR;
        case Part::redo: return redoR;
        case Part::a:
        case Part::b:
        {
            // like a two-cell pill: 1.5 px border, 3 px padding, 2 px gap
            const auto inner = abR.reduced (4.5f);
            const float cw = (inner.getWidth() - 2.0f) / 2.0f;
            return p == Part::a ? inner.withWidth (cw) : inner.withTrimmedLeft (cw + 2.0f);
        }
        case Part::copy: return copyR;
        case Part::prev: return presetR.withWidth (22.0f);
        case Part::next: return presetR.withTrimmedLeft (presetR.getWidth() - 22.0f);
        case Part::name: return presetR.reduced (22.0f, 0.0f);
        case Part::none: break;
    }
    return {};
}

Toolbar::Part Toolbar::partAt (juce::Point<float> p) const
{
    for (auto part : { Part::undo, Part::redo, Part::a, Part::b, Part::copy, Part::prev, Part::next, Part::name })
        if (area (part).contains (p))
            return part;
    return Part::none;
}

void Toolbar::paint (juce::Graphics& g)
{
    const auto s = style();
    auto box = [&] (juce::Rectangle<float> r) {
        g.setColour (s.track);
        g.fillRect (r);
        g.setColour (s.outline);
        g.drawRect (r, 1.5f);
    };
    auto hover = [&] (Part p, bool inset = true) {
        if (hovered == p)
        {
            g.setColour (s.grid);
            g.fillRect (inset ? area (p).reduced (3.0f) : area (p));
        }
    };

    // undo / redo
    for (auto [part, enabled, mirror] : { std::tuple { Part::undo, history.canUndo(), false }, std::tuple { Part::redo, history.canRedo(), true } })
    {
        box (area (part));
        if (enabled) hover (part);
        g.setColour (enabled ? s.ink : s.inkSoft.withMultipliedAlpha (0.45f));
        undoIcon (g, area (part), mirror);
    }

    // A | B
    box (abR);
    for (auto [part, slot, label] : { std::tuple { Part::a, 0, "A" }, std::tuple { Part::b, 1, "B" } })
    {
        const auto r = area (part);
        if (ab.active() == slot)
        {
            g.setColour (s.accent);
            g.fillRect (r);
        }
        else
            hover (part, false);
        g.setColour (ab.active() == slot ? s.onAccent : s.ink);
        const auto f = s.font (13.0f, true);
        g.setFont (f);
        // centre on the cap height, not the line box (looks centred in a small square)
        const float capH = f.getAscent() * 0.72f;
        g.drawSingleLineText (label, juce::roundToInt (r.getCentreX()), juce::roundToInt (r.getCentreY() + capH / 2.0f),
                              juce::Justification::horizontallyCentred);
    }

    // copy current slot into the other one
    box (copyR);
    hover (Part::copy);
    g.setColour (s.ink);
    drawPixels (g, copyR, { "XXXX...", "X..X...", "X.XXXX.", "XXX..X.", "..X..X.", "..XXXX." });

    // presets: pixel arrows + name ("*" when edited)
    box (presetR);
    hover (Part::prev);
    hover (Part::next);
    hover (Part::name);
    g.setColour (s.ink);
    drawPixels (g, area (Part::prev), { "..X", ".XX", "XXX", ".XX", "..X" });
    drawPixels (g, area (Part::next), { "X..", "XX.", "XXX", "XX.", "X.." });
    auto name = presets.currentName();
    const bool none = name.isEmpty();
    if (none) name = texts.noPreset;
    if (presets.isModified()) name += " *";
    g.setFont (s.font (12.0f, true));
    g.setColour (none ? s.inkSoft : s.ink);
    g.drawFittedText (name, area (Part::name).reduced (2.0f, 2.0f).toNearestInt(), juce::Justification::centred, 1, 0.85f);
}

void Toolbar::mouseMove (const juce::MouseEvent& e)
{
    if (const auto p = partAt (e.position); p != hovered)
    {
        hovered = p;
        repaint();
    }
    setMouseCursor (hovered == Part::none ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
}

void Toolbar::mouseExit (const juce::MouseEvent&)
{
    hovered = Part::none;
    repaint();
}

void Toolbar::loadPreset (const PresetManager::Entry& e)
{
    History::Scope scope (history);  // a preset change is one undo step
    presets.load (e);
}

void Toolbar::mouseDown (const juce::MouseEvent& e)
{
    switch (partAt (e.position))
    {
        case Part::undo: history.undo(); break;
        case Part::redo: history.redo(); break;
        case Part::a: ab.select (0); break;
        case Part::b: ab.select (1); break;
        case Part::copy: ab.copyToOther(); break;
        case Part::prev:
        case Part::next:
        {
            History::Scope scope (history);
            presets.step (partAt (e.position) == Part::prev ? -1 : 1);
            break;
        }
        case Part::name: showPresetMenu(); break;
        case Part::none: break;
    }
    repaint();
}

void Toolbar::showPresetMenu()
{
    if (beforePopup) beforePopup();
    const auto all = presets.list();
    const auto cur = presets.currentName();
    const bool curUser = presets.currentIsUser();
    juce::PopupMenu m;
    m.setLookAndFeel (look);
    m.addSectionHeader (texts.factory);
    // factory presets: top-level ones first, then one submenu per category (in the order the plugin lists them)
    int id = 1;
    juce::StringArray categories;
    for (auto& e : all)
    {
        if (e.factory && e.category.isEmpty())
            m.addItem (id, e.name, true, e.name == cur && ! curUser);
        if (e.factory && e.category.isNotEmpty())
            categories.addIfNotAlreadyThere (e.category);
        ++id;
    }
    for (auto& c : categories)
    {
        juce::PopupMenu sub;
        bool holdsCurrent = false;
        int i = 1;
        for (auto& e : all)
        {
            if (e.factory && e.category == c)
            {
                sub.addItem (i, e.name, true, e.name == cur && ! curUser);
                holdsCurrent = holdsCurrent || (e.name == cur && ! curUser);
            }
            ++i;
        }
        m.addSubMenu (categoryLabel ? categoryLabel (c) : c, sub, true, nullptr, holdsCurrent);
    }
    id = 1;
    for (auto& e : all)
        if (e.factory)
            ++id;
    bool anyUser = false;
    for (auto& e : all)
        if (! e.factory)
        {
            if (! anyUser) { m.addSectionHeader (texts.mine); anyUser = true; }
            m.addItem (id++, e.name, true, e.name == cur && curUser);
        }
    m.addSeparator();
    constexpr int saveId = 10001, saveAsId = 10002, deleteId = 10003, folderId = 10004;
    if (curUser)
        m.addItem (saveId, texts.save.replace ("%s", cur), presets.isModified());
    m.addItem (saveAsId, texts.saveAs);
    if (curUser)
        m.addItem (deleteId, texts.remove.replace ("%s", cur));
    m.addItem (folderId, texts.folder);

    juce::Component::SafePointer<Toolbar> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth ((int) presetR.getWidth()),
                     [safe, all, cur] (int result) {
        if (safe == nullptr || result == 0)
            return;
        auto& pm = safe->presets;
        if (result <= (int) all.size())
            safe->loadPreset (all[(size_t) result - 1]);
        else if (result == saveId)
            pm.saveUser (cur);
        else if (result == saveAsId)
            safe->saveAs();
        else if (result == deleteId)
        {
            for (auto& e : all)
                if (! e.factory && e.name == cur)
                    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                      .withIconType (juce::MessageBoxIconType::NoIcon)
                                                      .withTitle (safe->texts.deleteTitle)
                                                      .withMessage (safe->texts.deleteMessage.replace ("%s", cur))
                                                      .withButton (safe->texts.deleteButton)
                                                      .withButton (safe->texts.cancel)
                                                      .withAssociatedComponent (safe),
                                                  [safe, e] (int r) {
                                                      if (safe != nullptr && r == 1)
                                                      {
                                                          safe->presets.deleteUser (e);
                                                          safe->repaint();
                                                      }
                                                  });
        }
        else if (result == folderId)
        {
            pm.folder().createDirectory();
            pm.folder().revealToUser();
        }
        safe->repaint();
    });
}

void Toolbar::saveAs()
{
    if (beforePopup) beforePopup();
    auto* w = new juce::AlertWindow (texts.saveTitle, texts.name, juce::MessageBoxIconType::NoIcon, this);
    w->setLookAndFeel (look);
    w->addTextEditor ("name", presets.currentName().isEmpty() ? texts.newName : presets.currentName());
    w->addButton (texts.saveButton, 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (texts.cancel, 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<Toolbar> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r) {
        if (safe == nullptr || r != 1)
            return;
        const auto name = PresetManager::sanitise (w->getTextEditorContents ("name"));
        if (name.isEmpty())
            return;
        auto doSave = [safe, name] {
            if (safe != nullptr)
            {
                safe->presets.saveUser (name);
                safe->repaint();
            }
        };
        if (safe->presets.list().end() != std::find_if (safe->presets.list().begin(), safe->presets.list().end(),
                                                        [&name] (const PresetManager::Entry& e) { return ! e.factory && e.name == name; }))
            juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                              .withIconType (juce::MessageBoxIconType::NoIcon)
                                              .withTitle (safe->texts.saveTitle)
                                              .withMessage (safe->texts.exists.replace ("%s", name))
                                              .withButton (safe->texts.replace)
                                              .withButton (safe->texts.cancel)
                                              .withAssociatedComponent (safe),
                                          [doSave] (int b) { if (b == 1) doSave(); });
        else
            doSave();
    }), true);
}

//==============================================================================
juce::String wrapAtSpaces (const juce::String& text, const juce::Font& font, float width)
{
    juce::StringArray lines;
    for (auto& paragraph : juce::StringArray::fromLines (text))
    {
        juce::String line;
        for (auto& word : juce::StringArray::fromTokens (paragraph, " ", ""))
        {
            if (word.isEmpty())
                continue;
            const auto candidate = line.isEmpty() ? word : line + " " + word;
            if (line.isNotEmpty() && juce::GlyphArrangement::getStringWidth (font, candidate) > width)
            {
                lines.add (line);
                line = word;
            }
            else
                line = candidate;
        }
        lines.add (line);
    }
    return lines.joinIntoString ("\n");
}

void appendMarked (juce::AttributedString& out, const juce::String& text, const std::function<juce::Font (float, bool)>& font,
                   float size, juce::Colour colour, float width)
{
    const auto measure = font (size, true);
    juce::StringArray lines;
    for (auto& paragraph : juce::StringArray::fromLines (text))
    {
        juce::String line;
        for (auto& word : juce::StringArray::fromTokens (paragraph, " ", ""))
        {
            if (word.isEmpty()) continue;
            const auto candidate = line.isEmpty() ? word : line + " " + word;
            if (line.isNotEmpty() && juce::GlyphArrangement::getStringWidth (measure, candidate.removeCharacters ("*")) > width)
            {
                lines.add (line);
                line = word;
            }
            else
                line = candidate;
        }
        lines.add (line);
    }
    const auto wrapped = lines.joinIntoString ("\n");

    bool bold = false, italic = false;
    juce::String run;
    auto flush = [&] {
        if (run.isEmpty()) return;
        auto f = font (size, bold);
        out.append (run, italic ? f.italicised() : f, colour);
        run.clear();
    };
    for (int i = 0; i < wrapped.length(); ++i)
    {
        if (wrapped[i] == '*')
        {
            flush();
            if (i + 1 < wrapped.length() && wrapped[i + 1] == '*') { bold = ! bold; ++i; }
            else italic = ! italic;
            continue;
        }
        run << juce::String::charToString (wrapped[i]);
    }
    flush();
}

void drawMarked (juce::Graphics& g, const juce::TextLayout& layout, juce::Rectangle<float> area)
{
    const auto origin = area.getPosition();  // our texts are top-left aligned
    auto& context = g.getInternalContext();
    context.saveState();
    std::vector<uint16_t> glyphs;
    std::vector<juce::Point<float>> positions;
    for (auto& line : layout)
    {
        const auto lineOrigin = origin + line.lineOrigin;
        for (auto* run : line.runs)
        {
            if (run->glyphs.isEmpty()) continue;
            context.setFont (run->font);
            context.setFill (run->colour);
            glyphs.clear();
            positions.clear();
            for (auto& gl : run->glyphs)
            {
                glyphs.push_back ((uint16_t) gl.glyphCode);
                positions.push_back (gl.anchor);
            }
            auto t = juce::AffineTransform::translation (lineOrigin);
            if (run->font.isItalic())  // slant around the baseline: tops lean right
            {
                const float base = run->glyphs.getReference (0).anchor.y;
                t = juce::AffineTransform::translation (0.0f, -base).sheared (-0.2f, 0.0f).translated (0.0f, base).followedBy (t);
            }
            context.drawGlyphs (glyphs, positions, t);
        }
    }
    context.restoreState();
}

HelpOverlay::HelpOverlay (std::function<Style()> s) : style (std::move (s))
{
    setInterceptsMouseClicks (true, false);
}

juce::Rectangle<float> HelpOverlay::closeArea() const
{
    return { (float) getWidth() - 110.0f, 8.0f, 96.0f, 26.0f };
}

void HelpOverlay::mouseDown (const juce::MouseEvent& e)
{
    if (! closeArea().contains (e.position) && ++step < (int) entries.size())
    {
        repaint();
        return;
    }
    setVisible (false);
    step = 0;
    if (onClose) onClose();
}

void HelpOverlay::paint (juce::Graphics& g)
{
    const auto s = style();
    g.fillAll (s.bg.withAlpha (0.88f));

    g.setColour (s.ink);
    g.setFont (s.font (15.0f, true));
    g.drawText (heading, getLocalBounds().removeFromTop (30).withTrimmedLeft (24).toFloat(), juce::Justification::bottomLeft, false);

    // close
    const auto c = closeArea();
    g.setColour (s.track);
    g.fillRect (c);
    g.setColour (s.outline);
    g.drawRect (c, 1.5f);
    g.setColour (s.ink);
    g.setFont (s.font (11.0f, true));
    g.drawText (close + juce::String::fromUTF8 ("  ×"), c, juce::Justification::centred, false);

    if (entries.empty())
        return;
    const auto& e = entries[(size_t) juce::jlimit (0, (int) entries.size() - 1, step)];

    // the control itself: dashed accent frame
    juce::Path frame;
    frame.addRectangle (e.target.expanded (2.0f));
    juce::Path dashed;
    const float dash[] = { 4.0f, 3.0f };
    juce::PathStrokeType (1.5f).createDashedStroke (dashed, frame, dash, 2);
    g.setColour (s.accent);
    g.fillPath (dashed);

    // explanation card: drawn last, so frames and lines never cover it
    juce::AttributedString text;
    text.append (e.title + "\n", s.font (12.0f, true), s.ink);
    {
        appendMarked (text, e.text, s.font, 11.0f, s.ink, e.width - 20.0f);
    }
    text.setLineSpacing (3.0f);
    juce::TextLayout layout;
    layout.createLayout (text, e.width - 20.0f);
    const auto stepText = juce::String (step + 1) + " / " + juce::String ((int) entries.size()) + "   "
                          + (step + 1 < (int) entries.size() ? hint : last);
    const auto card = juce::Rectangle<float> (e.box.x, e.box.y, e.width, layout.getHeight() + 44.0f);

    if (! e.target.expanded (2.0f).intersects (card))  // leader line from the card to the control
    {
        const auto from = card.getConstrainedPoint (e.target.getCentre());
        const auto to = e.target.expanded (2.0f).getConstrainedPoint (card.getCentre());
        g.setColour (s.accent);
        g.drawLine ({ from, to }, 1.5f);
    }
    g.setColour (s.outline);
    g.fillRect (card.translated (4.0f, 4.0f));  // hard shadow, like the plugin's cards
    g.setColour (s.card);
    g.fillRect (card);
    g.setColour (s.outline);
    g.drawRect (card, 2.0f);
    drawMarked (g, layout, card.reduced (10.0f, 9.0f).withTrimmedBottom (22.0f));
    g.setColour (s.inkSoft);
    g.setFont (s.font (10.0f, false));
    g.drawText (stepText, card.reduced (10.0f, 8.0f).removeFromBottom (14.0f), juce::Justification::centredLeft, false);
}
} // namespace tripper
