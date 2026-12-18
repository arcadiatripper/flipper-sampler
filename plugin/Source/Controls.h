// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// FlipperLook: how JUCE's own pieces look in flipper (popup menus, dialogs, tooltips, text editors). The controls
// are in Widgets.h.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "Widgets.h"

// Menus (settings, tempo suggestions, presets, right-click) look like the dropdown list: card, 2 px ink border,
// radius 13, hard shadow, the highlighted item in pick. An item text "name\ndescription" gets a second, small line.
// (0.7.1 sweep) a control that cannot be used says why: its "whyOff" property (set where it is turned off) is its
// tip while it is off, over its own
class FlipperTooltips : public juce::TooltipWindow
{
public:
    // (0.7.2, #48) not opaque: the tip is the help bubble's rounded card, the window's own corners show through
    explicit FlipperTooltips (juce::Component* parent = nullptr, int delay = 700) : juce::TooltipWindow (parent, delay) { setOpaque (false); }
    void setSuppressed (bool s)
    {
        suppressed = s;
        if (s)
            hideTip();
    }
    static void setWhyOff (juce::Component& c, const juce::String& why)
    {
        if (c.getProperties()["whyOff"].toString() != why)
            c.getProperties().set ("whyOff", why);
    }
    juce::String getTipFor (juce::Component& c) override
    {
        if (suppressed)
            return {};
        auto tip = [&]() -> juce::String {
            for (auto* x = &c; x != nullptr; x = x->getParentComponent())
                if (! x->isEnabled())
                {
                    if (const auto why = x->getProperties()["whyOff"].toString(); why.isNotEmpty())
                        return why;
                    break;
                }
            return juce::TooltipWindow::getTipFor (c);
        }();
        if (tip.isNotEmpty())
        {
            owner() = &c;  // (0.7.1) the tip is this one's: it is placed beside it (FlipperLook::getTooltipBounds)
            ownerParent() = getParentComponent();
        }
        return tip;
    }
    // (0.7.1, 레네: the magnet showed normalize's tip, far below) the control whose tip shows: the tip is placed beside
    // it, not beside whatever the mouse source says is under it when the tip is drawn
    static juce::Component::SafePointer<juce::Component>& owner()
    {
        static juce::Component::SafePointer<juce::Component> c;
        return c;
    }
    static juce::Component::SafePointer<juce::Component>& ownerParent()
    {
        static juce::Component::SafePointer<juce::Component> p;
        return p;
    }
    // (레네, after 0.7.2: grey's reverse key showed skip's tip far below) a control's own tip as the windows show it (its
    // why-off while off), and the control a shown tip belongs to: the owner when that is its own tip, else from the one
    // under the mouse up through its parents (the two windows share the owner: one could leave another's there)
    static juce::String ownTip (juce::Component& c)
    {
        for (auto* x = &c; x != nullptr; x = x->getParentComponent())
            if (! x->isEnabled())
            {
                if (const auto why = x->getProperties()["whyOff"].toString(); why.isNotEmpty())
                    return why;
                break;
            }
        if (auto* t = dynamic_cast<juce::TooltipClient*> (&c))
            return t->getTooltip();
        return {};
    }
    static juce::Component* tipOwner (const juce::String& text, juce::Component* underMouse)
    {
        if (auto* o = owner().getComponent(); o != nullptr && o->isShowing() && ownTip (*o) == text)
            return o;
        for (auto* x = underMouse; x != nullptr; x = x->getParentComponent())
            if (ownTip (*x) == text)
                return x;
        return nullptr;
    }
private:
    bool suppressed = false;
};

class FlipperLook final : public juce::LookAndFeel_V4
{
public:
    FlipperLook();
    void useCurrentTheme();  // re-reads the palette (day / night) for menus and dialogs
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    juce::Font getPopupMenuFont() override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;

    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                            bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                            const juce::Drawable* icon, const juce::Colour* textColour) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>&, const juce::String&) override;
    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight, int& idealWidth,
                                    int& idealHeight) override;
    void getIdealPopupMenuSectionHeaderSizeWithOptions (const juce::String& text, int standardMenuItemHeight, int& idealWidth,
                                                        int& idealHeight, const juce::PopupMenu::Options&) override;
    int getPopupMenuBorderSize() override;
    int getMenuWindowFlags() override { return 0; }  // our own hard shadow, not the system's soft one
    // JUCE frames a menu window opened inside a component (not on the desktop) in grey: the card is its frame
    void drawResizableFrame (juce::Graphics&, int, int, const juce::BorderSize<int>&) override {}
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    // (0.7.1) a tip of w x h for the control at r: under it, else over it, in area (tests)
    static juce::Rectangle<int> tipBeside (juce::Rectangle<int> r, int w, int h, juce::Rectangle<int> area);
};
