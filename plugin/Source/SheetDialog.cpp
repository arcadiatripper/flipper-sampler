// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "SheetDialog.h"
#include "Theme.h"
#include "Widgets.h"

namespace
{
const juce::Identifier hostProperty { "sheetDialogHost" };
juce::Array<SheetDialog*> showing;
constexpr int minWidth = 420, margin = 20, keyGap = 8, fieldHeight = 30, gap = 12;
juce::Font titleFont() { return theme::font (theme::sheet::titlePx, theme::Weight::bold); }
juce::Font messageFont() { return theme::font (theme::text::base, theme::Weight::medium); }

juce::Component* findHost (juce::Component& from)
{
    for (auto* c = &from; c != nullptr; c = c->getParentComponent())
        if ((bool) c->getProperties().getWithDefault (hostProperty, false))
            return c;
    // (an editor, over the view it holds)
    for (auto* c : from.getChildren())
        if ((bool) c->getProperties().getWithDefault (hostProperty, false))
            return c;
    return &from;
}
} // namespace

void SheetDialog::setHost (juce::Component& c) { c.getProperties().set (hostProperty, true); }

SheetDialog& SheetDialog::open (juce::Component& from, const Spec& s, const juce::String* text, std::function<void (int, const juce::String&)> a)
{
    auto* d = new SheetDialog (*findHost (from), s, text, std::move (a));  // (it owns itself: finish, or its host's end)
    return *d;
}

void SheetDialog::show (juce::Component& from, const Spec& s, std::function<void (int)> a)
{
    open (from, s, nullptr, [a = std::move (a)] (int code, const juce::String&) {
        if (a)
            a (code);
    });
}

void SheetDialog::askText (juce::Component& from, const Spec& s, const juce::String& text, std::function<void (int, const juce::String&)> a)
{
    open (from, s, &text, std::move (a));
}

SheetDialog::SheetDialog (juce::Component& h, const Spec& s, const juce::String* text, std::function<void (int, const juce::String&)> a)
    : host (h), spec (s), answer (std::move (a)), focusBefore (juce::Component::getCurrentlyFocusedComponent())
{
    setName ("sheet dialog");
    setWantsKeyboardFocus (true);
    for (int i = 0; i < spec.keys.size(); ++i)
    {
        auto* k = keys.add (new widgets::Key (spec.keys[i]));
        auto* key = static_cast<widgets::Key*> (k);
        key->setOn (i == 0);  // (Enter's)
        key->onClick = [this, i] { finish (codeOfKey (i)); };
        addAndMakeVisible (key);
    }
    if (text != nullptr)
    {
        field = std::make_unique<juce::TextEditor> ("name");
        field->setFont (messageFont());
        field->setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);  // (its frame: paint)
        field->setColour (juce::TextEditor::textColourId, theme::ink);
        field->setColour (juce::TextEditor::highlightColourId, theme::pick);
        field->setColour (juce::TextEditor::highlightedTextColourId, theme::pickText);
        field->setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        field->setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
        field->setColour (juce::CaretComponent::caretColourId, theme::ink);
        field->setIndents (8, 6);
        field->setText (*text, false);
        field->onReturnKey = [this] { finish (codeOfKey (0)); };
        field->onEscapeKey = [this] { finish (0); };
        addAndMakeVisible (*field);
    }
    showing.add (this);
    host.addComponentListener (this);
    host.addAndMakeVisible (*this);
    setBounds (host.getLocalBounds());
    toFront (false);
    if (field != nullptr)
        field->selectAll();
    takeKeyboard();
}

void SheetDialog::takeKeyboard()
{
    if (finished || ! isShowing())
        return;
    if (field != nullptr)
        field->grabKeyboardFocus();
    else
        grabKeyboardFocus();
}

// (a window that asks as it opens: its size and its place on the screen come after)
void SheetDialog::componentMovedOrResized (juce::Component&, bool, bool resized)
{
    if (resized)
        setBounds (host.getLocalBounds());
}

void SheetDialog::parentHierarchyChanged() { takeKeyboard(); }

SheetDialog::~SheetDialog()
{
    showing.removeFirstMatchingValue (this);
    host.removeComponentListener (this);
}

void SheetDialog::componentBeingDeleted (juce::Component&) { delete this; }

int SheetDialog::codeOfKey (int index) const
{
    if (spec.keys.size() < 2)
        return 1;
    return index == (spec.cancelKey >= 0 ? spec.cancelKey : spec.keys.size() - 1) ? 0 : index + 1;
}

void SheetDialog::finish (int code)
{
    if (finished)
        return;
    finished = true;
    setVisible (false);
    if (focusBefore != nullptr && focusBefore->isShowing())
        focusBefore->grabKeyboardFocus();
    // after the press that got here has been handled, the sheet gone: the answer may open another
    auto a = std::move (answer);
    const auto words = field != nullptr ? field->getText() : juce::String();
    juce::Component::SafePointer<SheetDialog> self (this);
    juce::MessageManager::callAsync ([self, a, code, words] {
        if (self == nullptr)
            return;  // (its window went first: no one to answer)
        delete self.getComponent();
        if (a)
            a (code, words);
    });
}

juce::TextLayout SheetDialog::wrapped (const juce::String& s, const juce::Font& f, float width) const
{
    juce::AttributedString text (s);
    text.setFont (f);
    text.setColour (theme::ink);
    text.setWordWrap (juce::AttributedString::byChar);  // (a path has no spaces to wrap at)
    juce::TextLayout l;
    l.createLayout (text, width);
    return l;
}

void SheetDialog::resized()
{
    const int pad = theme::sheet::pad;
    int keysWidth = 0;
    for (auto* k : keys)
        keysWidth += static_cast<widgets::Key*> (k)->getIdealWidth() + keyGap;
    keysWidth = std::max (0, keysWidth - keyGap);
    const int w = juce::jlimit (std::min (minWidth, getWidth() - 2 * margin), getWidth() - 2 * margin, std::max (minWidth, keysWidth + 2 * pad));
    const float inner = (float) (w - 2 * pad);
    titleLayout = wrapped (theme::cased (theme::Role::ui, spec.title), titleFont(), inner);
    messageLayout = wrapped (spec.message, messageFont(), inner);
    const int titleGap = spec.title.isNotEmpty() ? gap : 0;
    const int titleH = spec.title.isNotEmpty() ? (int) std::ceil (titleLayout.getHeight()) : 0, messageH = (int) std::ceil (messageLayout.getHeight());
    const int h = pad + titleH + titleGap + messageH + (field != nullptr ? gap + fieldHeight : 0) + gap + 4 + widgets::size::control + pad;
    card = juce::Rectangle<int> (w, std::min (h, getHeight() - 2 * margin)).withCentre (getLocalBounds().getCentre());
    auto r = card.reduced (pad);
    titleBox = r.removeFromTop (titleH).toFloat();
    r.removeFromTop (titleGap);
    messageBox = r.removeFromTop (messageH).toFloat();
    if (field != nullptr)
    {
        r.removeFromTop (gap);
        field->setBounds (r.removeFromTop (fieldHeight));
    }
    auto row = card.reduced (pad).removeFromBottom (widgets::size::control);
    for (int n = 0; n < keys.size(); ++n)
    {
        auto* k = static_cast<widgets::Key*> (keys[spec.firstKeyRight ? n : keys.size() - 1 - n]);
        k->setBounds (row.removeFromRight (k->getIdealWidth()));
        row.removeFromRight (keyGap);
    }
}

void SheetDialog::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (theme::scrimAlpha()));
    theme::menuCard (g, card.toFloat(), theme::sheet::radius, 2.0f, 4.0f);
    if (field != nullptr)
    {
        const auto r = field->getBounds().toFloat();
        g.setColour (theme::well);
        theme::fillFace (g, r, 8.0f);
        g.setColour (theme::ink);
        theme::strokeFace (g, r.reduced (0.75f), 7.25f, 1.5f);
    }
    titleLayout.draw (g, titleBox);
    messageLayout.draw (g, messageBox);
    if (widgets::textSpy)
    {
        widgets::textSpy (spec.title, titleFont(), titleBox.withWidth (std::max (titleBox.getWidth(), titleLayout.getWidth())), false);
        widgets::textSpy (spec.message, messageFont(), messageBox.withWidth (std::max (messageBox.getWidth(), messageLayout.getWidth())), false);
    }
}

void SheetDialog::mouseDown (const juce::MouseEvent& e)
{
    if (! card.contains (e.getPosition()))
        finish (0);
}

bool SheetDialog::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::returnKey)
        finish (codeOfKey (0));
    else if (k == juce::KeyPress::escapeKey)
        finish (0);
    return true;  // (nothing plays or moves under a question)
}

SheetDialog* SheetDialog::showingForTests()
{
    for (int i = showing.size(); --i >= 0;)
        if (! showing[i]->finished)
            return showing[i];
    return nullptr;
}

void SheetDialog::clickKeyForTests (int index) { static_cast<widgets::Key*> (keys[index])->onClick(); }

juce::String SheetDialog::fitProblemForTests() const
{
    juce::String bad;
    if (! getLocalBounds().contains (card))
        bad << "the card " << card.toString() << " out of the window; ";
    if (spec.title.isNotEmpty() && (titleLayout.getWidth() > titleBox.getWidth() + 0.5f || titleLayout.getHeight() > titleBox.getHeight() + 0.5f))
        bad << "the title " << titleLayout.getWidth() << " x " << titleLayout.getHeight() << " in " << titleBox.toString() << "; ";
    if (messageLayout.getWidth() > messageBox.getWidth() + 0.5f || messageLayout.getHeight() > messageBox.getHeight() + 0.5f)
        bad << "the message " << messageLayout.getWidth() << " x " << messageLayout.getHeight() << " in " << messageBox.toString() << "; ";
    const auto inner = card.reduced (theme::sheet::pad);
    int left = inner.getX();
    for (int n = 0; n < keys.size(); ++n)
    {
        auto* k = keys[spec.firstKeyRight ? keys.size() - 1 - n : n];
        if (k->getX() < left || ! inner.contains (k->getBounds()) || k->getY() < (int) messageBox.getBottom() + 1)
            bad << "a key " << k->getBounds().toString() << " in " << inner.toString() << "; ";
        left = k->getRight();
    }
    return bad;
}
