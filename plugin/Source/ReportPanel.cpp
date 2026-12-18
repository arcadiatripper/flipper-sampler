// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "Widgets.h"
#include "ReportPanel.h"
#include "FileCommit.h"
#include "Controls.h"
#include "I18n.h"
#include "PluginProcessor.h"
#include "Theme.h"

using i18n::tr;
using theme::Weight;
namespace rp = flipperplug::report;

namespace
{
juce::Font footerFont()
{
    return theme::font (theme::text::small, theme::skin == theme::Skin::grey ? Weight::semibold : Weight::medium);
}

// a speech bubble 11 x 9 with its tail, outlined (on whole pixels)
void bubble (juce::Graphics& g, float x, float cy, juce::Colour ink)
{
    juce::Path p;
    p.addRoundedRectangle (x + 0.5f, cy - 5.0f, 11.0f, 7.5f, 2.5f);
    p.startNewSubPath (x + 3.0f, cy + 2.5f);
    p.lineTo (x + 2.5f, cy + 5.0f);
    p.lineTo (x + 5.5f, cy + 2.5f);
    g.setColour (ink);
    g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void style (juce::TextEditor& e, bool multi, bool readOnly)
{
    const auto f = theme::font (readOnly ? theme::text::small : theme::text::base, readOnly ? Weight::medium : Weight::semibold);
    e.setMultiLine (multi, true);
    e.setReturnKeyStartsNewLine (multi);
    e.setReadOnly (readOnly);
    e.setScrollbarsShown (true);
    e.setCaretVisible (! readOnly);
    e.setFont (f);
    e.applyFontToAllText (f);
    // (0.7.2) no box of its own: the panel draws the skin's field well behind it, and the focus ring (as a Field's)
    e.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    e.setColour (juce::TextEditor::textColourId, readOnly ? theme::soft : theme::ink);
    e.setColour (juce::TextEditor::highlightColourId, theme::pick.withAlpha (0.6f));
    e.setColour (juce::TextEditor::highlightedTextColourId, theme::pickText);
    e.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    e.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    e.setColour (juce::CaretComponent::caretColourId, theme::ink);
    e.setIndents (multi ? 10 : 12, multi ? 7 : 5);
}

// a box of several lines: its corner at most a one-line field's (purple's pill would be a capsule)
constexpr float multiRadius = 11.0f;

constexpr int cardWidth = 620, pad = theme::sheet::pad, labelHeight = 18;  // (0.7.2, #32: the sheets' padding, was 22)
} // namespace

// --- the footer's key -----------------------------------------------------------------------------------------------

ReportLink::ReportLink()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    relabel();
}

void ReportLink::relabel()
{
    words = tr ("report a bug");
    setTooltip (i18n::iconTip ("report a bug", "tell us what went wrong; you see everything that goes before it is sent"));
    repaint();
}

int ReportLink::getIdealWidth() const { return 11 + 5 + (int) std::ceil (theme::textWidth (footerFont(), words)) + 2; }

void ReportLink::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat() + offset;
    const auto ink = darkDeck ? (isMouseOver() ? juce::Colour (0xfff2f5fa) : juce::Colour (0xff9aa8c4))
                              : (isMouseOver() ? theme::ink : theme::footerInk());
    bubble (g, r.getX(), std::round (r.getCentreY()), ink);
    g.setFont (footerFont());
    g.setColour (ink);
    g.drawText (words, r.withTrimmedLeft (16.0f), juce::Justification::centredLeft, false);
}

void ReportLink::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasClicked() && ! e.mods.isPopupMenu() && onClick)
        onClick();
}

// --- the window -----------------------------------------------------------------------------------------------------

ReportPanel::ReportPanel (FlipperProcessor& p, const juce::String& facts) : proc (p), infoText (facts)
{
    setWantsKeyboardFocus (true);
    for (auto* e : { &what, &expected })
        style (*e, true, false);
    style (contact, false, false);
    style (info, true, true);
    for (auto* e : { &what, &expected, &contact, &info })
        e->onEscapeKey = [this] {
            if (onClose)
                onClose();
        };
    info.setText (infoText, false);
    info.moveCaretToTop (false);  // (its first line shown: the version)
    what.setTextToShowWhenEmpty (tr ("what you did, and what went wrong"), theme::soft);
    // (0.7.2, #57) "(optional)" in the labels alone: an example here, an address's shape there (the line under it says why)
    expected.setTextToShowWhenEmpty (tr ("for example: pad 4 should have played to the end"), theme::soft);
    contact.setTextToShowWhenEmpty ("name@example.com", theme::soft);
    what.onTextChange = [this] { sync(); };
    repeat.setLabels ({ tr ("yes"), tr ("no"), tr ("sometimes") });
    repeat.bind ([this] { return repeatPick; }, [this] (int i) { repeatPick = i; });
    include.setText (tr ("include it"));
    include.bind ([this] { return includeOn; }, [this] (bool on) {
        includeOn = on;
        widgets::setAlphaClipped (info, on ? 1.0f : 0.45f);  // (0.7.5: Widgets.h)
        repaint();  // (its well, drawn here, dims with it)
    });
    consent.setText (tr ("I agree to send the above anonymously, used only to fix bugs"));
    consent.bind ([this] { return agreed; }, [this] (bool on) {
        agreed = on;
        sync();
    });
    sendKey.setText (tr ("send"));
    sendKey.onClick = [this] { press(); };
    saveKey.setText (tr ("save as a file"));
    saveKey.onClick = [this] { saveAsFile(); };
    closeKey.setText (tr ("close", "window"));
    closeKey.onClick = [this] {
        if (onClose)
            onClose();
    };
    for (auto* c : std::initializer_list<juce::Component*> { &what, &expected, &contact, &info, &repeat, &include, &consent, &sendKey, &saveKey, &closeKey })
        addAndMakeVisible (c);
    openPage = [] (const juce::URL& u) { u.launchInDefaultBrowser(); };
    copyText = [] (const juce::String& t) { juce::SystemClipboard::copyTextToClipboard (t); };
    saveText = {};  // a chooser (saveAsFile)
    juce::Desktop::getInstance().addFocusChangeListener (this);
    sync();
}

ReportPanel::~ReportPanel()
{
    juce::Desktop::getInstance().removeFocusChangeListener (this);
    stopTimer();
}

void ReportPanel::globalFocusChanged (juce::Component*) { repaint(); }  // (the focus ring moves)

rp::Fields ReportPanel::fields() const
{
    rp::Fields f;
    f.what = what.getText();
    f.expected = expected.getText();
    f.contact = contact.getText();
    f.repeat = (rp::Repeat) juce::jlimit (-1, 2, repeatPick);
    f.withInfo = includeOn;
    f.info = infoText;
    return f;
}

bool ReportPanel::canSend() const { return agreed && what.getText().trim().isNotEmpty(); }

void ReportPanel::sync()
{
    const bool resting = juce::Time::getMillisecondCounterHiRes() < blockedUntil;
    sendKey.setEnabled (canSend() && ! sending && ! resting);
    FlipperTooltips::setWhyOff (sendKey, ! agreed ? tr ("tick the box above to send: you agree to send it anonymously, only to fix bugs.")
                                          : what.getText().trim().isEmpty() ? tr ("write what happened first.")
                                                                            : tr ("sent a moment ago: wait a little before sending again."));
}

void ReportPanel::press()
{
    if (! canSend() || sending || juce::Time::getMillisecondCounterHiRes() < blockedUntil)
        return;
    ++sends;
    sending = true;
    blockedUntil = juce::Time::getMillisecondCounterHiRes() + 30000.0;
    startTimer (500);
    status = tr ("sending...");
    sync();
    repaint();
    if (! form.ready())
    {
        sent ({ false, "the report form is not set up yet" });
        return;
    }
    juce::Component::SafePointer<ReportPanel> safe (this);
    rp::send (proc.reportJobs(), form, fields(), [safe] (rp::Result r) {
        if (safe != nullptr)
            safe->sent (r);
    });
}

void ReportPanel::sent (const rp::Result& r)
{
    sending = false;
    if (r.sent)
        status = tr ("sent, thank you");
    else
        fallBack (r.why);
    sync();
    repaint();
}

void ReportPanel::fallBack (const juce::String& why)
{
    // the whole text on the clipboard; the form's page with what fits filled in, to paste the rest; or a file
    const auto text = rp::compose (fields());
    if (copyText)
        copyText (text);
    const auto page = rp::prefilled (form, fields());
    if (! page.isEmpty() && openPage)
    {
        openPage (page);
        status = tr ("could not send it here") + " (" + tr (why) + "). " + tr ("It is copied: paste it into the page that opened, or save it as a file.");
    }
    else
        status = tr ("could not send it here") + " (" + tr (why) + "). " + tr ("It is copied: save it as a file to send it later.");
}

void ReportPanel::saveAsFile()
{
    const auto text = rp::compose (fields());
    if (saveText)
    {
        saveText (text);
        return;
    }
    chooser = std::make_unique<juce::FileChooser> (tr ("save as a file"),
                                                   juce::File::getSpecialLocation (juce::File::userDesktopDirectory)
                                                       .getChildFile ("flipper bug report " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M") + ".txt"),
                                                   "*.txt");
    juce::Component::SafePointer<ReportPanel> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [safe, text] (const juce::FileChooser& fc) {
        const auto f = fc.getResult();
        if (safe == nullptr || f == juce::File())
            return;
        safe->status = flipperplug::files::replaceText (f, text) ? tr ("saved") : tr ("the file could not be saved");
        safe->repaint();
    });
}

void ReportPanel::timerCallback()
{
    if (juce::Time::getMillisecondCounterHiRes() >= blockedUntil)
        stopTimer();
    sync();
}

void ReportPanel::resized()
{
    const int cardHeight = std::min (getHeight() - 16, 596);
    card = juce::Rectangle<int> (cardWidth, cardHeight).withCentre (getLocalBounds().getCentre());
    auto r = card.reduced (pad, theme::space::cluster);  // (0.7.2, #64: 16 top and bottom, one step)
    auto top = r.removeFromTop (widgets::size::control);
    closeKey.setBounds (top.removeFromRight (closeKey.getIdealWidth()));
    titleBox = top;
    r.removeFromTop (8);
    whatLabel = r.removeFromTop (labelHeight);
    what.setBounds (r.removeFromTop (70));
    r.removeFromTop (8);
    expectedLabel = r.removeFromTop (labelHeight);
    expected.setBounds (r.removeFromTop (46));
    r.removeFromTop (8);
    auto rep = r.removeFromTop (repeat.getIdealHeight());
    repeat.setBounds (rep.removeFromRight (repeat.getIdealWidth()));
    repeatLabel = rep;
    r.removeFromTop (8);
    contactLabel = r.removeFromTop (labelHeight);
    contact.setBounds (r.removeFromTop (30));
    contactNote = r.removeFromTop (17);
    r.removeFromTop (4);
    auto inf = r.removeFromTop (widgets::size::control);
    include.setBounds (inf.removeFromRight (include.getIdealWidth()));
    infoLabel = inf;
    auto bottom = r.removeFromBottom (widgets::size::control);
    r.removeFromBottom (8);
    consent.setBounds (r.removeFromBottom (widgets::size::control).withWidth (std::min (r.getWidth(), consent.getIdealWidth())));
    r.removeFromBottom (6);
    info.setBounds (r);
    // (its first line shown once it has its size: the version; set before, the editor kept a line scrolled away)
    info.setText (infoText, false);
    info.setCaretPosition (0);
    if (auto* vp = info.getChildComponent (0); auto* view = dynamic_cast<juce::Viewport*> (vp))
        view->setViewPosition (0, 0);
    sendKey.setBounds (bottom.removeFromRight (std::max (90, sendKey.getIdealWidth())));
    bottom.removeFromRight (8);
    saveKey.setBounds (bottom.removeFromRight (saveKey.getIdealWidth()));
    bottom.removeFromRight (12);
    statusBox = bottom;
}

void ReportPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (theme::scrimAlpha()));
    theme::menuCard (g, card.toFloat(), theme::sheet::radius, 2.0f, 4.0f);
    g.setFont (theme::font (theme::sheet::titlePx, Weight::bold));
    g.setColour (theme::ink);
    g.drawText (theme::cased (theme::Role::ui, tr ("report a bug")), titleBox, juce::Justification::centredLeft);
    // the fields' wells (as a Field's: track, card while typing with a 2 px ink ring; the facts in the well colour)
    for (auto* e : { &what, &expected, &contact, &info })
    {
        const auto r = e->getBounds().toFloat();
        const float cap = e->isMultiLine() ? multiRadius : 1.0e6f;
        const bool typing = e->hasKeyboardFocus (true) && ! e->isReadOnly();
        juce::Graphics::ScopedSaveState keep (g);
        g.setOpacity (e->getAlpha());
        theme::fieldWell (g, r, e == &info ? theme::well : (typing ? theme::card : theme::track), cap);
        if (typing)
        {
            g.setColour (theme::ink);
            theme::strokeFace (g, r.reduced (1.0f), std::max (0.0f, theme::fieldRadius (r, cap) - 1.0f), 2.0f);
        }
    }
    const auto label = theme::font (theme::text::base, Weight::semibold);
    const auto note = theme::font (theme::text::small, Weight::medium);
    auto line = [&] (const juce::String& t, juce::Rectangle<int> box, bool soft, const juce::Font& f) {
        g.setFont (f);
        g.setColour (soft ? theme::soft : theme::ink);
        widgets::drawSpied (g, t, box, juce::Justification::centredLeft);
    };
    line (tr ("what happened"), whatLabel, false, label);
    line (tr ("what you expected (optional)"), expectedLabel, false, label);
    line (tr ("does it happen again if you do the same thing?"), repeatLabel, false, label);
    line (tr ("email (optional)"), contactLabel, false, label);
    line (tr ("your email is only used to reply to you"), contactNote, true, note);
    line (tr ("technical info (all of what goes)"), infoLabel, false, label);
    if (status.isNotEmpty())
    {
        g.setFont (note);
        g.setColour (theme::ink);
        g.drawFittedText (status, statusBox, juce::Justification::centredLeft, 2, 0.9f);
    }
}

void ReportPanel::mouseDown (const juce::MouseEvent&) {}  // (a click outside the card does not close it: the words stay)

bool ReportPanel::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey && onClose)
    {
        onClose();
        return true;
    }
    return false;
}
