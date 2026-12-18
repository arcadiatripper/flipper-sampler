// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The update notice on the screen (0.6.3, UpdateCheck.h): a small lit dot at the logo's top right when a newer flipper
// is out; a click on it opens the notice (the version, its notes, "get it", "stop telling me about this version"). An
// important one shows once as a band across the top of the window instead. Nothing shows when the settings turn it off,
// when the feed has nothing newer, or when there is no feed at all.
#include "Widgets.h"
#include "PluginEditor.h"
#include "I18n.h"

using i18n::tr;
using theme::Weight;

// --- the dot -----------------------------------------------------------------------------------------------------

UpdateDot::UpdateDot()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setMouseClickGrabsKeyboardFocus (false);
    setPaintingIsUnclipped (true);
}

void UpdateDot::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (8.0f, 8.0f);
    g.setColour (theme::led.withAlpha (0.28f));
    g.fillEllipse (r.expanded (2.5f));
    g.setColour (theme::led);
    g.fillEllipse (r);
    g.setColour (theme::ink.withAlpha (0.6f));
    g.drawEllipse (r, 1.0f);
}

void UpdateDot::mouseUp (const juce::MouseEvent& e)
{
    if (onClick && getLocalBounds().contains (e.getPosition()) && ! e.mods.isPopupMenu())
        onClick();
}

// --- the notice --------------------------------------------------------------------------------------------------

UpdatePanel::UpdatePanel()
{
    setMouseClickGrabsKeyboardFocus (false);
    for (auto* k : { &getKey, &quietKey, &closeKey })
    {
        k->setCompact (true);
        k->setSmall (true);
        addAndMakeVisible (*k);
    }
    closeKey.setText (juce::String::fromUTF8 ("\xc3\x97"));
}

void UpdatePanel::setNotice (const flipperplug::update::Notice& n, bool asBand)
{
    notice = n;
    band = asBand;
    getKey.setText (tr ("get it"));
    quietKey.setText (tr ("stop telling me about this version"));
    getKey.setEnabled (n.url.isNotEmpty());
    resized();
    repaint();
}

juce::String UpdatePanel::headline() const { return tr ("a new version %s is out").replace ("%s", notice.latest); }

juce::String UpdatePanel::notes() const
{
    const auto& n = i18n::korean() ? (notice.notesKo.isNotEmpty() ? notice.notesKo : notice.notesEn)
                                   : (notice.notesEn.isNotEmpty() ? notice.notesEn : notice.notesKo);
    return n;
}

void UpdatePanel::resized()
{
    const auto b = getLocalBounds().reduced (band ? 8 : 12, band ? 5 : 10);
    const int h = widgets::size::compact;
    closeKey.setBounds (b.getRight() - closeKey.getIdealWidth(), band ? b.getCentreY() - h / 2 : b.getY(), closeKey.getIdealWidth(), h);
    const int qw = quietKey.getIdealWidth(), gw = getKey.getIdealWidth();
    if (band)
    {
        quietKey.setBounds (closeKey.getX() - 8 - qw, b.getCentreY() - h / 2, qw, h);
        getKey.setBounds (quietKey.getX() - 8 - gw, b.getCentreY() - h / 2, gw, h);
    }
    else
    {
        getKey.setBounds (b.getX(), b.getBottom() - h, gw, h);
        quietKey.setBounds (getKey.getRight() + 8, b.getBottom() - h, qw, h);
    }
}

void UpdatePanel::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    if (band)
    {
        g.setColour (theme::pick);
        g.fillRect (r);
        g.setColour (theme::ink);
        g.fillRect (r.withTop (r.getBottom() - 2.0f));
    }
    else
    {
        const auto card = r.reduced (1.0f).withTrimmedBottom (3.0f);
        g.setColour (theme::shadow);
        theme::fillFace (g, card.translated (0.0f, 3.0f), 12.0f);
        g.setColour (theme::card);
        theme::fillFace (g, card, 12.0f);
        g.setColour (theme::ink);
        theme::strokeFace (g, card.reduced (1.0f), 11.0f, 2.0f);
    }
    const auto b = getLocalBounds().reduced (band ? 14 : 14, band ? 5 : 11);
    const auto head = theme::font (theme::text::base, Weight::bold), body = theme::font (theme::text::small, Weight::medium);
    g.setColour (band ? theme::pickText : theme::ink);
    g.setFont (head);
    if (band)
    {
        // (0.7.1: never a cut label) the headline whole; the server's notes after it, cut with "..." where they run out
        const int room = getKey.getX() - 12 - b.getX();
        const auto line = headline();
        const float lw = std::min ((float) room, std::ceil (theme::textWidth (head, line)) + 1.0f);
        widgets::drawSpied (g, line, b.toFloat().withWidth (lw), juce::Justification::centredLeft);
        if (notes().isNotEmpty() && (float) room > lw + 30.0f)
            g.drawText (juce::String::fromUTF8 (" \xc2\xb7 ") + notes(), b.toFloat().withX ((float) b.getX() + lw).withWidth ((float) room - lw),
                        juce::Justification::centredLeft, true);
        return;
    }
    widgets::drawSpied (g, headline(), b.withHeight (20).withTrimmedRight (closeKey.getWidth() + 6), juce::Justification::centredLeft);
    g.setFont (body);
    g.setColour (theme::soft);
    g.drawFittedText (notes(), b.withTrimmedTop (24).withTrimmedBottom (widgets::size::compact + 6), juce::Justification::topLeft, 3, 1.0f);
}

// --- the editor's side -------------------------------------------------------------------------------------------

void FlipperView::bindUpdates()
{
    addChildComponent (updateDot);
    addChildComponent (updatePanel);
    updateDot.setName ("update dot");
    updatePanel.setName ("update notice");
    updateDot.onClick = [this] { showUpdatePanel (! updatePanel.isVisible()); };
    updatePanel.getKey.onClick = [this] {
        const auto n = updates->current();
        if (n.url.isNotEmpty())
            juce::URL (n.url).launchInDefaultBrowser();
        updates->bandSeen();
        showUpdatePanel (false);
    };
    updatePanel.quietKey.onClick = [this] {
        updates->dismiss();
        showUpdatePanel (false);
    };
    updatePanel.closeKey.onClick = [this] {
        if (updatePanel.isBand())
            updates->bandSeen();
        showUpdatePanel (false);
    };
    updates->addChangeListener (this);
    updates->checkIfDue();
    updateUpdates();
}

void FlipperView::showUpdatePanel (bool on)
{
    if (on)
    {
        updatePanel.setNotice (updates->current(), false);
        const int w = 420, h = 116;
        updatePanel.setBounds (headerRow.getX(), headerRow.getBottom() + 2, w, h);
        updatePanel.setVisible (true);
        updatePanel.toFront (false);
    }
    else
        updatePanel.setVisible (false);
    updateUpdates();
}

// what the header shows: the dot by the logo, or the band (an important one, once), or nothing
void FlipperView::updateUpdates()
{
    using Show = flipperplug::update::Service::Show;
    const auto s = updates->show (FLIPPER_VERSION);
    const bool bandNow = s == Show::band;
    if (bandNow && ! (updatePanel.isVisible() && updatePanel.isBand()))
    {
        updatePanel.setNotice (updates->current(), true);
        updatePanel.setBounds (0, 0, width, 40);
        updatePanel.setVisible (true);
        updatePanel.toFront (false);
    }
    else if (! bandNow && updatePanel.isVisible() && updatePanel.isBand())
        updatePanel.setVisible (false);
    if (s == Show::nothing && updatePanel.isVisible() && ! updatePanel.isBand())
        updatePanel.setVisible (false);
    const bool dot = s == Show::dot;
    if (dot)
    {
        const auto l = logo.getBounds();
        updateDot.setBounds (l.getRight() - 6, l.getY() + 4, 14, 14);
        updateDot.setTooltip ("flipper " FLIPPER_DISPLAY_VERSION + juce::String::fromUTF8 (" \xc2\xb7 ")
                              + tr ("a new version %s is out").replace ("%s", updates->current().latest));
    }
    if (updateDot.isVisible() != dot)
        updateDot.setVisible (dot);
}
