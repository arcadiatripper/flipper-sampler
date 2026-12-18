// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The screen's side of MIDI learn (0.5.0): the right-click menu on a control, the badges on the controls MIDI moves
// (and the one being learned, blinking), the screen's own actions a controller presses (pages, help, chop by,
// re-chop), and the MIDI rows of the settings window: knob pickup, 8 knobs in a row and its order, one line per
// binding (what it moves, from where, how its knob counts, its pickup, forget), save as default. The platter (0.5.0
// step 6) takes several sources: a line each, with its sensitivity in the pickup's place.
#include "Format.h"
#include "Widgets.h"
#include "PluginEditor.h"
#include "I18n.h"

using i18n::tr;
using theme::Weight;
using Target = flipperplug::midi::Target;

namespace
{
namespace midi = flipperplug::midi;

juce::String u (const char* utf8) { return juce::String::fromUTF8 (utf8); }
using numfmt::noteName;  // (0.7.2, #52: Format.h; 60 = C3)
// a binding's source in words (the menus, the settings' list): the pitch wheel by its name; on a badge, short ("PB")
juce::String badgeOf (const midi::Binding& b) { return midi::sourceText (b, [] (int n) { return noteName (n); }); }
juce::String sourceOf (const midi::Binding& b) { return b.source == midi::Source::bend ? tr ("pitch wheel") : badgeOf (b); }
juce::String sensitivityText (float x)
{
    return u ("\xc3\x97") + (x < 1.0f ? juce::String (x, x < 0.5f ? 2 : 1) : juce::String (juce::roundToInt (x)));
}
juce::String nameOf (Target t)
{
    // (0.7.1) an fx pad by the name on its pad ("fx pad echo", "fx pad cut")
    if (const int slot = midi::fxPadOf (t); slot >= 0)
        return tr ("fx pad") + " " + fxui::padFullName (slot);  // (0.7.2, #44: the whole name in the list)
    return tr (juce::String::fromUTF8 (midi::info (t).name));
}
const juce::String dot = u (" \xc2\xb7 ");
bool blinkPhase() { return (juce::Time::getMillisecondCounter() / 300) % 2 == 0; }

using MenuShower = std::function<void (juce::PopupMenu&, juce::Component&, std::function<void (int)>)>;

juce::String encodingText (midi::Encoding e)
{
    switch (e)
    {
        case midi::Encoding::twos: return tr ("relative") + " 1 / 127";
        case midi::Encoding::offset: return tr ("relative") + " 65 / 63";
        case midi::Encoding::signMag: return tr ("relative") + " 1 / 65";
        case midi::Encoding::absolute: break;
    }
    return tr ("absolute");
}

juce::String pickupText (midi::Pickup p)
{
    switch (p)
    {
        case midi::Pickup::jump: return tr ("jump");
        case midi::Pickup::catchUp: return tr ("catch when passing");
        case midi::Pickup::setting: break;
    }
    return tr ("as set above");
}

juce::Font nameFont() { return theme::font (theme::text::base, Weight::medium); }
juce::Font smallFont() { return theme::font (theme::text::small, Weight::medium); }
juce::Font headFont() { return theme::labelFont (theme::text::caption, Weight::semibold); }

// the MIDI list's columns (x in the row): what it moves, from where, the channel, how its knob counts, its pickup;
// forget at the right end
constexpr int colSource = 214, colChannel = 300, colMode = 372, colPickup = 560;

// the list's column names
class ListHead final : public juce::Component
{
public:
    void paint (juce::Graphics& g) override
    {
        g.setFont (headFont());
        g.setColour (theme::soft);
        const auto r = getLocalBounds();
        auto at = [&] (int x, int w, const char* english) {
            widgets::drawSpied (g, theme::cased (theme::Role::label, tr (english)), x, 0, w, r.getHeight(), juce::Justification::centredLeft);
        };
        at (0, colSource - 4, "control");
        at (colSource, colChannel - colSource - 4, "MIDI");
        at (colChannel, colMode - colChannel - 4, "channel");
        at (colMode, colPickup - colMode - 4, "knob sends");
        at (colPickup, 160, "pickup");
    }
};

// one binding: what it moves (a red mark when a pad plays its note too; "soon" for one not built yet), its source and
// channel, how its knob counts and its pickup (keys: a menu each), forget
class BindingRow final : public juce::Component
{
public:
    BindingRow (FlipperProcessor& p, midi::Binding b, MenuShower m) : proc (p), binding (b), menu (std::move (m))
    {
        const auto& in = midi::info (b.target);
        const bool cc = b.source == midi::Source::cc;
        setName ("binding " + juce::String (in.id));  // tests find it by this
        forget.setName ("forget");
        for (auto* k : { &mode, &pickup, &forget })
            k->setSmall (true);
        forget.setText (tr ("forget"));
        const bool several = midi::isRecordInput (b.target);  // the platter and its hold: this source alone
        forget.onClick = [this, several] {
            if (several)
                proc.forgetBinding (binding);
            else
                proc.forget (binding.target);
        };
        addAndMakeVisible (forget);
        if (cc && ! midi::isHeld (b.target))  // (a held control's button: while held | toggle, drawn)
        {
            mode.setText (encodingText (b.encoding) + (b.encodingByHand ? "" : u (" \xe2\x80\xa2")));
            mode.setTooltip (tr (b.encodingByHand ? "picked by hand" : "found when it was learned"));
            mode.onClick = [this] { pickEncoding(); };
            addAndMakeVisible (mode);
        }
        // the pickup is for a knob turned to a value (an endless knob and a note have nothing to catch; the platter's
        // hand never jumps, and a fine source moves its control as it is)
        if (cc && b.encoding == midi::Encoding::absolute && in.kind == midi::Kind::knob && ! several && b.target != midi::Target::recFader)
        {
            pickup.setText (pickupText (b.pickup));
            pickup.onClick = [this] { pickPickup(); };
            addAndMakeVisible (pickup);
        }
        // the platter: how far a move turns it, in the pickup's place
        if (b.target == midi::Target::platter && midi::platterRole (b) != midi::PlatterRole::hold)
        {
            pickup.setText (tr ("sensitivity") + " " + sensitivityText (b.sensitivity));
            pickup.onClick = [this] { pickSensitivity(); };
            addAndMakeVisible (pickup);
        }
    }
    const midi::Binding& getBinding() const { return binding; }
    bool collides() const { return binding.source == midi::Source::note && proc.noteCollides ((int) binding.number); }

    void resized() override
    {
        const int h = widgets::size::control, y = (getHeight() - h) / 2 - 1;
        mode.setBounds (colMode, y, std::min (mode.getIdealWidth(), colPickup - colMode - 8), h);
        pickup.setBounds (colPickup, y, pickup.getIdealWidth(), h);
        forget.setBounds (getWidth() - widgets::size::shadow - 1 - forget.getIdealWidth(), y, forget.getIdealWidth(), h);
    }
    void paint (juce::Graphics& g) override
    {
        const int h = getHeight() - 4;
        const auto name = theme::cased (theme::Role::ui, nameOf (binding.target));
        g.setFont (nameFont());
        g.setColour (theme::ink);
        widgets::drawSpied (g, name, 0, 0, colSource - 30, h, juce::Justification::centredLeft);
        float x = std::min (theme::textWidth (nameFont(), name), (float) colSource - 30.0f) + 7.0f;
        if (midi::info (binding.target).where == midi::Where::soon)
        {
            const auto box = theme::soonBadgeBox (tr ("soon"), x, (float) h * 0.5f);
            theme::soonBadge (g, box, tr ("soon"));
            x = box.getRight() + 6.0f;
        }
        if (collides())
        {
            theme::warnMark (g, { x, (float) h * 0.5f - 7.0f, 14.0f, 14.0f });
        }
        g.setColour (theme::ink);
        g.setFont (theme::valueFont (theme::text::base, Weight::bold));
        widgets::drawSpied (g, sourceOf (binding), colSource, 0, colChannel - colSource - 6, h, juce::Justification::centredLeft);
        g.setColour (theme::soft);
        g.setFont (smallFont());
        g.drawText (tr ("channel") + " "  /* (0.7.2, #44: the word, not "ch") */ + juce::String ((int) binding.channel + 1), colChannel, 0, colMode - colChannel - 6, h,
                    juce::Justification::centredLeft, true);
        if (midi::isHeld (binding.target) && binding.source != midi::Source::bend)
            widgets::drawSpied (g, tr (binding.latch ? "toggle" : "while held"), colMode, 0, colPickup - colMode - 8, h, juce::Justification::centredLeft);
        else if (binding.source == midi::Source::note)
            g.drawText (tr (binding.target == midi::Target::platter ? "while held" : "a note"),
                        colMode, 0, colPickup - colMode - 8, h, juce::Justification::centredLeft, true);
        else if (binding.source == midi::Source::bend)
            g.drawText (binding.target == midi::Target::platter ? tr ("pushes and pulls") : tr ("fine steps"), colMode, 0, colPickup - colMode - 8, h,
                        juce::Justification::centredLeft, true);
        else if (binding.source == midi::Source::cc14)
            widgets::drawSpied (g, tr ("fine steps") + tr (" (14 bit)"), colMode, 0, colPickup - colMode - 8, h, juce::Justification::centredLeft);
        g.setColour (theme::ink.withAlpha (0.08f));
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
    }

private:
    void pickEncoding()
    {
        juce::PopupMenu m;
        m.addSectionHeader (tr ("the knob sends"));
        const midi::Encoding all[] { midi::Encoding::absolute, midi::Encoding::twos, midi::Encoding::offset, midi::Encoding::signMag };
        for (int i = 0; i < 4; ++i)
            m.addItem (i + 1, encodingText (all[i]), true, all[i] == binding.encoding);
        auto& p = proc;
        const auto b = binding;
        menu (m, mode, [&p, b, all] (int r) {
            if (r < 1 || r > 4)
                return;
            if (midi::isRecordInput (b.target))
                p.setBindingEncoding (b, all[r - 1]);
            else
                p.setEncoding (b.target, all[r - 1]);
        });
    }
    void pickSensitivity()
    {
        juce::PopupMenu m;
        m.addSectionHeader (tr ("sensitivity"));
        for (int i = 0; i < (int) midi::sensitivities.size(); ++i)
        {
            const float x = midi::sensitivities[(size_t) i];
            m.addItem (i + 1, sensitivityText (x), true, std::abs (x - binding.sensitivity) < 1.0e-4f);
        }
        auto& p = proc;
        const auto b = binding;
        menu (m, pickup, [&p, b] (int r) {
            if (r >= 1 && r <= (int) midi::sensitivities.size())
                p.setBindingSensitivity (b, midi::sensitivities[(size_t) r - 1]);
        });
    }
    void pickPickup()
    {
        juce::PopupMenu m;
        m.addSectionHeader (tr ("pickup"));
        const midi::Pickup all[] { midi::Pickup::setting, midi::Pickup::jump, midi::Pickup::catchUp };
        for (int i = 0; i < 3; ++i)
            m.addItem (i + 1, pickupText (all[i]), true, all[i] == binding.pickup);
        auto& p = proc;
        const auto t = binding.target;
        menu (m, pickup, [&p, t, all] (int r) {
            if (r >= 1 && r <= 3)
                p.setBindingPickup (t, all[r - 1]);
        });
    }
    FlipperProcessor& proc;
    midi::Binding binding;
    MenuShower menu;
    widgets::Key mode, pickup, forget;
};

// 8 knobs in a row: the eight in their order, each with the source it has; the one being learned blinks. A click on
// one picks what that knob moves (the two swap places)
class RowOrder final : public juce::Component
{
public:
    RowOrder (FlipperProcessor& p, MenuShower m) : proc (p), menu (std::move (m)) {}
    juce::Rectangle<float> chip (int i) const
    {
        constexpr float gap = 6.0f;
        const float w = ((float) getWidth() - 3.0f - 7.0f * gap) / 8.0f;
        return { (float) i * (w + gap), 1.0f, w, (float) getHeight() - 6.0f };
    }
    void paint (juce::Graphics& g) override
    {
        const auto order = proc.rowOrder();
        const int step = proc.learningRowStep();
        const bool on = blinkPhase();
        for (int i = 0; i < 8; ++i)
        {
            const auto r = chip (i);
            const auto t = order[(size_t) i];
            const bool now = step == i;
            g.setColour (now && on ? theme::pick : theme::well);
            theme::fillFace (g, r, 9.0f);
            if (now)
            {
                g.setColour (theme::led);
                theme::strokeFace (g, r.reduced (1.0f), 9.0f, 2.0f);
            }
            const auto ink = now && on ? theme::pickText : theme::ink;
            auto text = r.reduced (6.0f, 3.0f);
            g.setColour (ink);
            g.setFont (theme::font (theme::text::small, Weight::semibold));
            g.drawFittedText (juce::String (i + 1) + "  " + theme::cased (theme::Role::ui, nameOf (t)), text.removeFromTop (text.getHeight() * 0.55f).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.8f);
            const auto* b = proc.midiMap().find (t);
            g.setColour (now && on ? theme::pickText : theme::soft);
            g.setFont (theme::font (10.0f, Weight::medium));
            const auto under = now ? tr ("turn it") : (b != nullptr ? sourceOf (*b) : (midi::info (t).where == midi::Where::soon ? tr ("soon") : u ("\xe2\x80\x94")));
            g.drawFittedText (under, text.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        }
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < 8; ++i)
            if (chip (i).contains (e.position))
            {
                const auto order = proc.rowOrder();
                juce::PopupMenu m;
                m.addSectionHeader (tr ("knob %d moves").replace ("%d", juce::String (i + 1)));
                for (int j = 0; j < 8; ++j)
                    m.addItem (j + 1, nameOf (order[(size_t) j]), true, j == i);
                auto& p = proc;
                juce::Component::SafePointer<RowOrder> safe (this);
                menu (m, *this, [&p, safe, i, order] (int r) {
                    if (r < 1 || r > 8 || r - 1 == i)
                        return;
                    auto o = order;
                    std::swap (o[(size_t) i], o[(size_t) r - 1]);
                    p.setRowOrder (o);
                    if (safe != nullptr)
                        safe->repaint();
                });
                return;
            }
    }

private:
    FlipperProcessor& proc;
    MenuShower menu;
};
} // namespace

// --- the badges ------------------------------------------------------------------------------------------------

juce::Font MidiBadges::font() { return theme::font (9.5f, Weight::bold); }

juce::Rectangle<float> MidiBadges::boxFor (const Badge& b)
{
    const float w = std::ceil (theme::textWidth (font(), b.text)) + 9.0f, h = 12.0f;
    const auto c = b.control.toFloat();
    if (b.dial > 0)
    {
        // under the dial, over its foot
        const float d = (float) b.dial;
        return { std::round (c.getX() + d * 0.5f - w * 0.5f), std::round (c.getCentreY() + d * 0.5f - 6.0f), w, h };
    }
    const float x = c.getRight() + 2.0f - w - (float) b.shift;
    if (b.bottom)
        return { x, c.getBottom() - 7.0f, w, h };  // on the bottom right corner
    return { x, c.getY() - 5.0f, w, h };  // on the top right corner
}

// (0.7.0) controls packed close (the header's meter 1 px before help) put their corner badges over each other: a
// badge that covers the one of the control to its right moves left, right to left along the row, as little as it takes
static void spreadBadges (std::vector<MidiBadges::Badge>& b)
{
    std::vector<size_t> order (b.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::sort (order.begin(), order.end(), [&b] (size_t x, size_t y) { return b[x].control.getRight() > b[y].control.getRight(); });
    for (size_t k = 0; k < order.size(); ++k)
    {
        auto& me = b[order[k]];
        if (me.dial > 0)
            continue;
        me.shift = 0;
        for (size_t j = 0; j < k; ++j)
        {
            const auto right = MidiBadges::boxFor (b[order[j]]), mine = MidiBadges::boxFor (me);
            if (mine.intersects (right) && mine.getX() < right.getX())
                me.shift += (int) std::ceil (mine.getRight() - right.getX()) + 1;
        }
    }
    // (0.7.1: small icon keys side by side, a dial's badge under its knob) one still over another, whichever side it came
    // from: it moves left of it, as little as it takes
    for (size_t k = 0; k < order.size(); ++k)
    {
        auto& me = b[order[k]];
        if (me.dial > 0)
            continue;
        for (int round = 0; round < 8; ++round)
        {
            bool moved = false;
            for (size_t j = 0; j < b.size(); ++j)
            {
                if (&b[j] == &me)
                    continue;
                const auto other = MidiBadges::boxFor (b[j]), mine = MidiBadges::boxFor (me);
                if (mine.intersects (other))
                {
                    me.shift += (int) std::ceil (mine.getRight() - other.getX()) + 1;
                    moved = true;
                }
            }
            if (! moved)
                break;
        }
    }
}

void MidiBadges::set (std::vector<Badge> b, juce::Rectangle<int> l, bool on)
{
    const bool blinkNow = ! l.isEmpty() && on;
    spreadBadges (b);
    if (b == badges && l == learning && blinkNow == blink)
        return;
    auto dirty = [this] {
        for (auto& x : badges)
            repaint (boxFor (x).getSmallestIntegerContainer().expanded (2));
        if (! learning.isEmpty())
            repaint (learning.expanded (6));
    };
    dirty();
    badges = std::move (b);
    learning = l;
    blink = blinkNow;
    dirty();
}

void MidiBadges::setRing (juce::Rectangle<float> box, float corner)
{
    if (box == ringBox && juce::exactlyEqual (corner, ringCorner))
        return;
    repaint (ringBox.getSmallestIntegerContainer().expanded (6));
    ringBox = box;
    ringCorner = corner;
    repaint (ringBox.getSmallestIntegerContainer().expanded (6));
}

void MidiBadges::paint (juce::Graphics& g)
{
    if (! learning.isEmpty() && blink)
    {
        g.setColour (theme::led);
        // (0.7.2, #72) the ring 3 px outside the control in its own shape: a circle round a dial or the record, a key's,
        // seg's or pad's corner (+ 3) in this skin (it was 9 px everywhere). (0.6.2: the deck's turntable meets the
        // window's left edge: the ring stays inside the window)
        const auto box = (ringBox.isEmpty() ? learning.toFloat() : ringBox).expanded (3.0f);
        juce::Graphics::ScopedSaveState keep (g);
        g.reduceClipRegion (getLocalBounds().reduced (1));
        if (ringCorner < 0.0f)
            g.drawEllipse (box.reduced (1.0f), 2.0f);
        else
            theme::strokeFace (g, box, ringBox.isEmpty() ? 9.0f : std::min (ringCorner + 3.0f, box.getHeight() * 0.5f), 2.0f);
    }
    g.setFont (font());
    for (auto& b : badges)
    {
        const bool learn = b.learn;  // the one being learned: "MIDI" in the LED colour, blinking
        if (learn && ! blink)
            continue;
        const auto r = boxFor (b);
        g.setColour (learn ? theme::led : theme::ink.withAlpha (0.88f));
        theme::fillFace (g, r, r.getHeight() * 0.5f);
        g.setColour (learn ? theme::textOn (theme::led, theme::ink) : theme::paper);  // (0.7.2, #72: was white)
        g.drawText (b.text, r, juce::Justification::centred, false);
    }
}

// --- learning ------------------------------------------------------------------------------------------------------

juce::Component* FlipperView::controlOf (Target t) const
{
    for (auto& [c, target] : learnables)
        if (target == t)
            return c;
    return nullptr;
}

Target FlipperView::targetOf (const juce::Component* c) const
{
    for (; c != nullptr && c != this; c = c->getParentComponent())
        for (auto& [control, target] : learnables)
            if (control == c)
                return target;
    return Target::none;
}

std::vector<Target> FlipperView::targetsOf (const juce::Component* c) const
{
    std::vector<Target> out;
    for (; c != nullptr && c != this && out.empty(); c = c->getParentComponent())
        for (auto& [control, target] : learnables)
            if (control == c)
                out.push_back (target);
    return out;
}

void FlipperView::LearnClicks::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu())
        return;
    // (0.7.1) an fx pad: the pad under the mouse (the grid is one component, its pads each a target)
    for (const juce::Component* c = e.eventComponent; c != nullptr && c != &view; c = c->getParentComponent())
        if (c == &view.fxPads)
        {
            if (const int pad = view.fxPads.padAt (e.getEventRelativeTo (&view.fxPads).position); pad >= 0)
                view.showLearnMenuFor (midi::fxPadTarget (view.fxPads.slotOf (pad)), view.fxPads);
            return;
        }
    // (0.6.3) the scratch gesture's own menu is its drawer now ("more ▾", visible): a right-click learns MIDI as anywhere
    const auto t = view.targetOf (e.eventComponent);
    // The XY surface opens its own axis/program picker first.
    if (t != Target::none && view.controlOf (t) != &view.platter && e.eventComponent != nullptr)
        view.showLearnMenuFor (t, *e.eventComponent);
}

void FlipperView::showLearnMenu (Target t)
{
    if (auto* c = controlOf (t))
        showLearnMenuFor (t, *c);
}

// A logical parameter can appear on several controls. Anchor the menu to the actual
// click and only list the targets of that control, including in the scratch drawer.
void FlipperView::showLearnMenuFor (Target t, juce::Component& owner)
{
    auto* c = &owner;
    // every target this control is (the die: its roll, then its chaos), a section each: items 1, 2 for the first,
    // 3, 4 for the second
    auto all = (c == &fxPads || c == &platter) ? std::vector<Target> { t } : targetsOf (c);  // (an fx pad: that pad alone)
    if (all.empty())
        all = { t };
    // per section (id = 100 * section + item): 1 learn, 2 forget; a held control: 3 while held, 4 toggle; a knob on a
    // CC: 10 + the encoding (the knob sends: a value, or one of the endless kinds)
    const midi::Encoding encodings[] { midi::Encoding::absolute, midi::Encoding::twos, midi::Encoding::offset, midi::Encoding::signMag };
    juce::PopupMenu m;
    for (size_t i = 0; i < all.size(); ++i)
    {
        const auto target = all[i];
        const auto* b = proc.midiMap().find (target);
        const bool now = proc.learning() == target;
        const int id = 100 * (int) i;
        m.addSectionHeader ("MIDI" + dot + nameOf (target));
        // the platter and its hold take several sources: learning again adds one, forget takes them all
        const int has = proc.midiMap().count (target);
        const bool several = midi::isRecordInput (target) && has > 0;
        m.addItem (id + 1, now ? tr ("stop learning") : (several ? tr ("learn one more") : tr ("MIDI learn")));
        m.addItem (id + 2, has > 1 ? tr ("forget all %d").replace ("%d", juce::String (has))
                                   : (b != nullptr ? tr ("forget %s").replace ("%s", sourceOf (*b)) : tr ("forget")),
                   b != nullptr);
        if (midi::isHeld (target) && b != nullptr)
        {
            m.addItem (id + 3, tr ("while held"), true, ! b->latch);
            m.addItem (id + 4, tr ("toggle: press on, press again off"), true, b->latch);
        }
        if (b != nullptr && b->source == midi::Source::cc && midi::info (target).kind == midi::Kind::knob)
        {
            juce::PopupMenu sends;
            for (int k = 0; k < 4; ++k)
                sends.addItem (id + 10 + k, encodingText (encodings[k]), true, b->encoding == encodings[k]);
            m.addSubMenu (tr ("the knob sends"), sends);
        }
    }
    const auto options = menuAtMouse (*c);
    juce::Component::SafePointer<FlipperView> safe (this);
    showMenu (m, options, [safe, all, encodings] (int r) {
        if (safe == nullptr || r <= 0 || r / 100 >= (int) all.size())
            return;
        const auto target = all[(size_t) (r / 100)];
        auto& p = safe->proc;
        switch (const int item = r % 100)
        {
            case 1: p.learn (p.learning() == target ? Target::none : target); break;
            case 2: p.forget (target); break;
            case 3: p.setLatch (target, false); break;
            case 4: p.setLatch (target, true); break;
            default:
                if (item >= 10 && item < 14)
                {
                    // Commit the CCs for this target in one map change. Updating
                    // the live vector while iterating it invalidates the bindings.
                    p.setEncoding (target, encodings[item - 10]);
                }
                break;
        }
        safe->refresh();
    });
}

void FlipperView::updateBadges()
{
    const auto& map = proc.midiMap();
    const auto learningNow = proc.learning();
    std::vector<MidiBadges::Badge> list;
    juce::Rectangle<int> learningBox;
    std::vector<Target> badged;  // a target two controls are (a rack tile and its dial; fx on): one badge, on the first
    for (auto& [c, t] : learnables)
    {
        bool shown = true;  // it and every parent up to the screen (a rack tile's dial: the tile too)
        for (const juce::Component* x = c; x != nullptr && x != this; x = x->getParentComponent())
            shown = shown && x->isVisible();
        if (! shown)
            continue;
        if (std::find (badged.begin(), badged.end(), t) != badged.end())
            continue;
        const auto* b = map.find (t);
        const bool learn = t == learningNow;
        if (b == nullptr && ! learn)
            continue;
        MidiBadges::Badge badge;
        badge.control = badges.getLocalArea (c->getParentComponent(), c->getBounds());
        if (c == &fxPads)  // (0.7.1) an fx pad's badge on its pad (a slot the grid does not show: none)
        {
            int pad = -1;
            for (int i = 0; i < fxPads.count() && pad < 0; ++i)
                if (midi::fxPadTarget (fxPads.slotOf (i)) == t)
                    pad = i;
            if (pad < 0)
                continue;
            badge.control = badges.getLocalArea (&fxPads, fxPads.padBounds (pad).getSmallestIntegerContainer());
        }
        if (c == &platter)
        {
            const int part = (int) t - (int) Target::xyActive;
            badge.control = badge.control.withWidth (badge.control.getWidth() / 4);
            badge.control.translate (part * badge.control.getWidth(), 0);
        }
        badge.text = learn ? juce::String ("MIDI") : badgeOf (*b);
        if (! learn && map.count (t) > 1)  // the platter's several sources: the first, and how many more
            badge.text << " +" << (map.count (t) - 1);
        if (auto* k = dynamic_cast<widgets::Knob*> (c); k != nullptr)
            badge.dial = k->isDialOnly() ? std::min (c->getWidth(), c->getHeight())
                                         : (c->getHeight() <= widgets::size::knobSmall ? widgets::size::knobSmall : widgets::size::knob);
        // the die's chaos under its roll's; the platter's under it (its hold's on top); scratch mode under play as's,
        // the pattern's length under the pattern's (0.5.0 step 7)
        badge.bottom = t == Target::chaos || t == Target::platter || t == Target::scratchMode || t == Target::recLength;
        badge.learn = learn;
        if (learn)
        {
            learningBox = badge.control;
            // (0.7.2, #72) the ring's shape: a circle round a knob's dial or the record, a pad's corner on pads, else the
            // skin's control corner (purple: a pill)
            juce::Rectangle<float> ring = badge.control.toFloat();
            float corner = theme::controlRadius (ring.getHeight());
            if (auto* k = dynamic_cast<widgets::Knob*> (c); k != nullptr)
                ring = badges.getLocalArea (k, k->dialArea()), corner = -1.0f;
            else if (c == &fxPads || c == &pads)
                corner = theme::padRadius();
            badges.setRing (ring, corner);
        }
        list.push_back (badge);
        badged.push_back (t);
    }
    badges.set (std::move (list), learningBox, blinkPhase());
}

bool FlipperView::handleMidiCommand (Target t, int op, float value)
{
    using C = FlipperProcessor::Command;
    const int sign = value > 0.0f ? 1 : (value < 0.0f ? -1 : 0);
    auto pick = [&] (int cur, int items) {
        if (op == C::set)
            return juce::roundToInt (juce::jlimit (0.0f, 1.0f, value) * (float) (items - 1));
        if (op == C::step)
            return juce::jlimit (0, items - 1, cur + sign);
        return (cur + 1) % items;  // a note: the next one
    };
    switch (t)
    {
        case Target::pages:
        {
            // (review: the pages the slices need, not every page there could be: a note goes round them, a CC spreads
            // over them)
            const int per = std::max (1, pads.perPage());
            const int n = std::min (pads.pageCount(), (std::max (1, proc.sliceCount()) + per - 1) / per);
            if (n > 1)
            {
                const int next = pick (juce::jlimit (0, n - 1, pads.getPage()), n);
                pads.setPage (next);
                refresh();
            }
            return true;
        }
        case Target::help: setHelp (! help); return true;
        case Target::chopBy:
            if (proc.sample() != nullptr && ! proc.isLazyChopping())
                showChopTab (pick (chopTab, 3));
            return true;
        case Target::reChop:
            if (chopTab == 2)
                return false;  // the lazy tab shows no re-chop key: the chop's own method
            if (proc.sample() != nullptr && reChopKey.onClick)
                reChopKey.onClick();
            return true;
        case Target::dice:
            rollDie();  // the tumble, then the roll (a press while it tumbles: nothing)
            return true;
        case Target::stereoView:  // (0.7.1) the view's, the screen's own (a note or a CC under 64 / from 64)
            if (const bool want = op == C::set ? value >= 0.5f : ! stereoView; want != stereoView)
            {
                stereoView = want;
                syncChannels();
            }
            return true;
        default: break;  // the processor's (chaos: the die follows it on the next tick)
    }
    return false;  // the processor's own
}

// --- the settings' MIDI rows ---------------------------------------------------------------------------------------

juce::String FlipperView::midiSettingsKey() const
{
    return proc.midiMap().toString() + "|" + juce::String (proc.learningRowStep() >= 0 ? 1 : 0) + "|"
           + midi::rowToString (proc.rowOrder()) + "|" + juce::String ((int) i18n::korean());
}

void FlipperView::addMidiSettings (SettingsPanel& sp)
{
    juce::Component::SafePointer<FlipperView> safe (this);
    MenuShower menu = [safe] (juce::PopupMenu& m, juce::Component& c, std::function<void (int)> done) {
        if (safe != nullptr)
            safe->showMenu (m, juce::PopupMenu::Options().withTargetComponent (&c), std::move (done));
    };
    constexpr int wide = SettingsPanel::wide;
    sp.addSection ("MIDI", wide);
    sp.addChoice (tr ("fx keys"), { tr ("channel 16 in melody"), tr ("use FX channel"), tr ("off") },
                  [safe] { return safe != nullptr ? safe->proc.getFxKeys() : 0; },
                  [safe] (int i) { if (safe != nullptr) safe->proc.setFxKeys (i); }, wide);
    sp.addStepper (tr ("fx pads channel"), [safe] {
        if (safe == nullptr)
            return juce::String();
        const int ch = safe->proc.getFxChannel();
        return ch == 0 ? tr ("all") : juce::String (ch);
    }, [safe] (int d) {
        if (safe != nullptr)
            safe->proc.setFxChannel (juce::jlimit (0, 16, safe->proc.getFxChannel() + (d > 0 ? 1 : -1)));
    }, wide);
    sp.setNote (tr ("In Pads, FX keys use the FX channel. In Melody, choose channel 16 only or keep the FX channel. Off disables FX keys in both modes. Mouse and MIDI learn still work."), wide);
    sp.addChoice (tr ("MIDI knob pickup"), { tr ("jump"), tr ("catch when passing") },
                  [safe] { return safe != nullptr && safe->proc.getPickupCatch() ? 1 : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->proc.setPickupCatch (i == 1);
                  }, wide);
    sp.setNote (tr (u ("catch when passing: a knob on the controller moves its control once it passes the value on the screen, so "
                       "the sound never jumps \xc2\xb7 jump: it moves at once")),
                wide);
    sp.addChoice (tr ("8 knob layout"), { tr ("chop", "mode"), tr ("grain"), "FX" },
                  [safe] { return safe != nullptr ? midi::rowPreset (safe->proc.rowOrder()) : 0; },
                  [safe] (int i) {
                      if (safe == nullptr || i < 0 || i >= 3) return;
                      if (safe->proc.learningRowStep() >= 0) safe->proc.learn (Target::none);
                      safe->proc.setRowOrder (midi::presetRow (i));
                  }, wide);
    const bool row = proc.learningRowStep() >= 0;
    sp.addAction (tr ("8 knobs in a row"), row ? tr ("stop learning") : tr ("learn 8 knobs"), [safe, row] {
        if (safe == nullptr)
            return;
        if (row)
            safe->proc.learn (Target::none);
        else
            safe->proc.learnRow();
    }, wide);
    sp.setNote (tr ("turn the controller's eight knobs one after the other, from the left: they take these in this order. "
                    "Click one to change what it moves."),
                wide);
    sp.addCustom (std::make_unique<RowOrder> (proc, menu), 44, wide);

    const auto& binds = proc.midiMap().binds;
    if (binds.empty())
        sp.setNote (tr ("nothing learned yet: right-click a knob, a switch, a key or a choice on the screen and pick MIDI learn"), wide);
    else
    {
        sp.addCustom (std::make_unique<ListHead>(), 20, wide);
        for (auto& b : binds)
            sp.addCustom (std::make_unique<BindingRow> (proc, b, menu), 42, wide);
        sp.setNote (tr (u ("a red mark: a pad plays that note too (a learned note never plays a pad) \xc2\xb7 \xe2\x80\xa2 found when it was learned")),
                    wide);
    }
    sp.addAction (tr ("new flippers"), tr ("save as default"), [safe] {
        if (safe != nullptr)
            safe->proc.saveMidiDefault();
    }, wide);
    sp.setNote (tr ("each project keeps its own MIDI map; a new flipper on this computer starts with the default"), wide);
}
