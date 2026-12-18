// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "PlaybackMode.h"
#include "PluginEditor.h"
#include "FileCommit.h"
#include "FlipperFolder.h"
#include "Format.h"
#include "SessionWatch.h"
#include "TakePanel.h"
#include "Unicode.h"
#include "UserSettings.h"
#include "I18n.h"
#include "Theme.h"
#include "SheetDialog.h"

using i18n::tr;
using i18n::iconTip;
using theme::Weight;

namespace
{
constexpr std::array<float, 4> uiScales { 0.75f, 1.0f, 1.25f, 1.5f };
constexpr auto& splitCounts = flipperplug::Chop::splitCounts;
constexpr std::array<double, 5> divisionBeats { 0.25, 0.5, 1.0, 2.0, 4.0 };  // 1/16 .. a bar

juce::String u (const char* utf8) { return juce::String::fromUTF8 (utf8); }
// (0.7.2, #52) the numbers' words: Format.h
using numfmt::bpmText, numfmt::dbText, numfmt::khzText, numfmt::msText, numfmt::signedText, numfmt::timeText, numfmt::trimText,
    numfmt::typedMs, numfmt::typedNumber, numfmt::typedPercent, numfmt::hundredths, numfmt::hundredthsShort, numfmt::noteName;
const juce::StringArray audioExtensions { "wav", "wave", "aif", "aiff", "flac", "mp3", "ogg", "m4a", "caf", "opus" };
const juce::String dot = u (" \xc2\xb7 "), arrow = u ("\xe2\x86\x92 "), dash = u ("\xe2\x80\x94"), enDash = u ("\xe2\x80\x93");

juce::NormalisableRange<float> skewedRange (float lo, float hi, float centre, float step)
{
    juce::NormalisableRange<float> r (lo, hi, step);
    r.setSkewForCentre (centre);
    return r;
}

juce::Font semibold (float px) { return theme::font (px, Weight::semibold); }
juce::Font medium (float px) { return theme::font (px, Weight::medium); }

void enable (juce::Component& c, bool on)
{
    if (c.isEnabled() != on)
        c.setEnabled (on);
}

void show (juce::Component& c, bool on)
{
    if (c.isVisible() != on)
        c.setVisible (on);
}

// the tips (TIPS on the design page); the English text is the key into the Korean table
namespace tipText
{
const char* const kind = "<b>loop</b> has a tempo and can follow the DAW<br><b>one-shot</b> no tempo";
const char* const tempo = "Source BPM. Click to type or drag vertically. Shift adjusts hundredths. Use the arrow to halve, double or restore the tempo. Existing cuts stay in place.";

const char* const drums = "how stretch shapes the sound. <b>crisp</b> keeps every hit sharp: turn it on for beats and drum loops, leave it off for melodies, chords and voices.";
const char* const engine = "Pick a sound for repitch, stretch or grain. <b>m60</b> and <b>1200</b> add 12-bit grit, <b>e16+</b> brings 16-bit punch, and <b>spc</b> softens the edges. Each machine has its own controls below the list.";
const char* const target = "<b>DAW tempo</b> sets Tune once. To enter another target, use the source BPM menu.";
const char* const chop = "<b>auto</b> cuts at hits<br><b>grid</b> cuts by beat or equal parts<br><b>lazy</b> cuts as you play";
const char* const edit = "<b>%s</b> the knobs change this slice<br><b>all</b> they change every slice at once<br>"
                         "<b>shift</b> + click pads: a range \xc2\xb7 <b>cmd</b> + click: one more";
const char* const skip = "<b>skip</b> this slice never plays and leaves the pads; the pads after it move up. Right-click on the waveform "
                         "does the same.";
const char* const playAs = "<b>pads</b> one slice per pad from C3. Extended Chop starts at C-2 and uses all 128 notes.<br><b>melody</b> play one slice across the keyboard. With the default FX keys setting, channel 16 plays FX in melody mode.";
const char* const pages = "each page is another set of pads";
const char* const root = "drag up or down, or scroll by semitone<br>hold shift to move by octaves<br>double-click to type a note or MIDI number";
const char* const voices = "<b>mono</b> a new hit cuts the one before<br><b>poly</b> hits ring over each other";
const char* const padPlays = "<b>hold</b> plays until you let go<br><b>trigger</b> one tap plays the whole slice"
                             "<br>in melody, ADSR takes priority when enabled";
const char* const pitch = "<b>drag</b> semitones \xc2\xb7 <b>shift</b> + drag cents<br><b>double-click</b> back to 0 \xc2\xb7 click the number to "
                          "type it (-3 20)";
const char* const pitchHint = "<b>shift</b> + drag: cents";
const char* const start = "<b>start</b> where this slice starts, in samples; the slice before ends there too.<br>"
                          "<b>drag</b> up or down, or the wheel \xc2\xb7 <b>shift</b> one sample a step \xc2\xb7 <b>click</b> the number to type it";
const char* const end = "<b>end</b> where this slice stops, in samples; the next slice stays (the settings can link them).<br>"
                        "<b>drag</b> up or down, or the wheel \xc2\xb7 <b>shift</b> one sample a step \xc2\xb7 <b>click</b> the number to type it";
const char* const pond = "the visualizer answers every hit that plays. <b>click</b> it for the next look";  // (0.7.3, 레네: "visualizer가 맞지않냐")
// (0.6.1) the header's volume meter
const char* const volume = "<b>volume</b> what leaves flipper: the top bar is left, the bottom one right; a tick holds the loudest moment, the red mark "
                           "from the right end is the limiter at work, the dot lights when the sound reached the top (click it to clear). <b>drag</b> "
                           "the handle (shift: finer) \xc2\xb7 <b>double-click</b> 0 dB \xc2\xb7 <b>click</b> the number to type one";
const char* const dice = "<b>dice</b> a new chop with as many slices; locked markers and skipped slices stay. <b>click</b> rolls; "
                         "<b>drag</b> farther for wilder: 1 pip keeps to the strongest hits, 6 cut anywhere. Undo goes back.";
const char* const chopMidi = "<b>chop to MIDI</b> the chop as a MIDI clip: <b>drag</b> the key onto a DAW track and each slice plays where "
                             "the loop reaches it (pad 1's note and up). <b>click</b> to save it as a file.";
const char* const recordSpeed = "<b>record speed</b> the old trick of sampling a record faster (45 or 78 instead of 33) and "
                                "playing it back lower, to fit longer sounds and get a grittier top end. The key and the tempo stay "
                                "the same.";
const char* const melodyPitch = "<b>melody pitch</b> on 1200: <b>exact</b> keeps notes in tune. <b>like 1200</b> uses the machine’s pitch steps. <b>1200's range</b> uses those steps only from −8 to +7 semitones. Grain keeps its own tuning.";
const char* const key = "<b>detected</b> the key of the range from S to E: as recorded \xe2\x86\x92 as it sounds with Tune. "
                        "<b>\xe2\x88\x92" "22 ct</b> how far it sits from standard tuning (A = 440 Hz). <b>click</b> for other guesses, to "
                        "set the key by hand or to detect again.";
} // namespace tipText

// the pond's looks, in the order a click goes through them (pond::Style)
const char* const pondNames[] { "paper", "strings", "koi", "ink", "scope", "spectrum" };

// Recent flips persisted in UserSettings (up to 5 existing .flip files, shown inside "< new flip >" menu)
juce::Array<juce::File> loadRecentFlips()
{
    juce::Array<juce::File> out;
    const auto raw = flipperplug::UserSettings::getString ("recentFlips", {});
    for (const auto& line : juce::StringArray::fromLines (raw))
    {
        const juce::File f (line.trim());
        if (f.existsAsFile() && ! out.contains (f))
            out.add (f);
        if (out.size() >= 5)
            break;
    }
    return out;
}

void rememberRecentFlip (const juce::File& file)
{
    if (! file.existsAsFile())
        return;
    juce::StringArray lines;
    lines.add (file.getFullPathName());
    for (const auto& f : loadRecentFlips())
        if (f != file && lines.size() < 5)
            lines.add (f.getFullPathName());
    flipperplug::UserSettings::setString ("recentFlips", lines.joinIntoString ("\n"));
}

juce::String trUtf8 (const char* english) { return tr (juce::String::fromUTF8 (english)); }

// CSS line boxes of the mock (font size × line height)
constexpr float nameLine = 13.5f * 1.25f, factsLine = 11.5f * 1.25f, hintLine = 11.5f * 1.3f;
} // namespace

// === TextBlock ================================================================================================

TextBlock::TextBlock() { setInterceptsMouseClicks (false, false); }

void TextBlock::setLines (std::vector<Line> l)
{
    if (l == lines)
        return;
    lines = std::move (l);
    ++linesRevision;
    repaint();
}

void TextBlock::setRightAligned (bool r)
{
    right = r;
    repaint();
}

void TextBlock::setCentred (bool c)
{
    centred = c;
    repaint();
}

void TextBlock::setEllipsis (bool e)
{
    ellipsis = e;
    repaint();
}

void TextBlock::setOffset (juce::Point<float> o)
{
    if (o == offset)
        return;
    offset = o;
    repaint();
}

namespace
{
// where each run starts (from the line's left) and the line's width; runs in the same font as the run before are
// measured together, so the pair across them keeps its kerning (the logo's "." tucks under the "r")
std::vector<float> runStarts (const TextBlock::Line& line, float& width)
{
    std::vector<float> x;
    float groupStart = 0.0f;
    juce::String group;
    const juce::Font* groupFont = nullptr;
    for (auto& r : line.runs)
    {
        if (groupFont == nullptr || ! (*groupFont == r.font))
        {
            groupStart += groupFont != nullptr ? theme::textWidth (*groupFont, group) : 0.0f;
            group.clear();
            groupFont = &r.font;
        }
        group += r.text;
        x.push_back (groupStart + theme::textWidth (r.font, group) - theme::textWidth (r.font, r.text));
    }
    width = groupStart + (groupFont != nullptr ? theme::textWidth (*groupFont, group) : 0.0f);
    return x;
}

float lineWidth (const TextBlock::Line& line)
{
    float w = 0.0f;
    runStarts (line, w);
    return w;
}

juce::Colour colourOf (TextBlock::Ink i)
{
    switch (i)
    {
        case TextBlock::Ink::soft: return theme::soft;
        case TextBlock::Ink::led: return theme::led;
        case TextBlock::Ink::logo: return theme::c (theme::mat.logo);
        case TextBlock::Ink::logoDot: return theme::c (theme::mat.logoDot);
        case TextBlock::Ink::footer: return theme::footerInk();
        case TextBlock::Ink::waveGuide: return juce::Colour (0xffdce3f5);
        case TextBlock::Ink::ink: break;
    }
    return theme::ink;
}
} // namespace

int TextBlock::getIdealWidth() const
{
    return widthMemo.get (linesRevision, [this] {
        if (waveTitle && lines.size() == 2)
            return (int) std::ceil (lineWidth (lines[0]) + titleGap + lineWidth (lines[1])) + 4;
        float w = 0.0f;
        for (auto& l : lines)
            w = std::max (w, lineWidth (l));
        return (int) std::ceil (w);
    });
}

int TextBlock::getIdealHeight() const
{
    if (waveTitle) return 18;
    float h = 0.0f;
    for (auto& l : lines)
        h += l.height;
    return (int) std::ceil (h);
}

bool TextBlock::isCut() const { return ellipsis && getWidth() > 0 && getIdealWidth() > getWidth(); }

juce::String TextBlock::getTooltip()
{
    if (smart && juce::SettableTooltipClient::getTooltip().isNotEmpty()) return juce::SettableTooltipClient::getTooltip();
    if (isCut() && ! lines.empty())
    {
        juce::StringArray whole;
        for (const auto& l : lines)
        {
            juce::String t;
            for (const auto& r : l.runs)
                t += r.text;
            whole.add (t);
            if (! smart)
                break;
        }
        return whole.joinIntoString ("\n");
    }
    return SettableTooltipClient::getTooltip();
}

namespace
{
// (0.7.2, #23) a line made to fit: the first its middle out ("head…tail", the tail as long as it can be, at most half),
// the others their last " · " parts dropped whole, then an end "…"
juce::String shortened (const juce::String& text, const juce::Font& f, float width, bool first)
{
    if (theme::textWidth (f, text) <= width)
        return text;
    const auto dots = juce::String::fromUTF8 ("\xe2\x80\xa6");
    if (! first)
    {
        auto t = text;
        const auto sep = juce::String::fromUTF8 (" \xc2\xb7 ");
        while (t.contains (sep) && theme::textWidth (f, t) > width)
            t = t.upToLastOccurrenceOf (sep, false, false);
        if (theme::textWidth (f, t) <= width)
            return t;
        while (t.isNotEmpty() && theme::textWidth (f, t + dots) > width)
            t = t.dropLastCharacters (1);
        return t.trimEnd() + dots;
    }
    const int n = text.length();
    juce::String result = dots;
    for (int lo = 2, hi = n - 1; lo <= hi;)
    {
        const int keep = (lo + hi) / 2, tail = keep / 2;
        const auto t = text.substring (0, keep - tail).trimEnd() + dots + text.substring (n - tail).trimStart();
        if (theme::textWidth (f, t) <= width)
        {
            result = t;
            lo = keep + 1;
        }
        else
            hi = keep - 1;
    }
    return result;
}
} // namespace

void TextBlock::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat() + offset;
    if (waveTitle && lines.size() == 2)
    {
        const auto& name = lines[0].runs.front();
        const auto& facts = lines[1].runs.front();
        const auto first = shownLine (0), second = shownLine (1);
        const auto nameWidth = theme::textWidth (name.font, first);
        const auto factsWidth = theme::textWidth (facts.font, second);
        const auto divider = std::round (bounds.getCentreX() + (nameWidth - factsWidth) * 0.5f);
        g.setColour (juce::Colour (0xffe5ecff));
        g.setFont (name.font);
        g.drawText (first, bounds.withRight (divider - titleGap * 0.5f), juce::Justification::centredRight, false);
        g.setColour (juce::Colour (0xff58617a));
        g.fillRect (divider, bounds.getCentreY() - 5.0f, 1.0f, 10.0f);
        g.setColour (juce::Colour (facts.ink == Ink::ink ? 0xfff6f7ff : 0xffb1bfd9));
        g.setFont (facts.font);
        g.drawText (second, bounds.withLeft (divider + titleGap * 0.5f), juce::Justification::centredLeft, false);
        return;
    }
    if (italic)
        g.addTransform (juce::AffineTransform::shear (-0.2f, 0.0f).translated (0.2f * bounds.getCentreY(), 0.0f));
    float total = 0.0f;
    for (auto& l : lines)
        total += l.height;
    float y = bounds.getY() + (bounds.getHeight() - total) * 0.5f;
    for (auto& l : lines)
    {
        const juce::Rectangle<float> box (bounds.getX(), y, bounds.getWidth(), l.height);
        y += l.height;
        if (l.runs.size() == 1)
        {
            const auto& r = l.runs.front();
            g.setFont (r.font);
            g.setColour (darkDeck && r.ink == Ink::footer ? juce::Colour (0xff9aa8c4) : colourOf (r.ink));
            const auto shown = smart && ellipsis ? shortened (r.text, r.font, box.getWidth() - 2.0f, &l == &lines.front()) : r.text;
            g.drawText (shown, box, right ? juce::Justification::centredRight : (centred ? juce::Justification::centred : juce::Justification::centredLeft),
                        ellipsis);
            continue;
        }
        float width = 0.0f;
        const auto starts = runStarts (l, width);
        const float x0 = right ? box.getRight() - width : (centred ? box.getCentreX() - width * 0.5f : box.getX());
        for (size_t i = 0; i < l.runs.size(); ++i)
        {
            const auto& r = l.runs[i];
            const float w = theme::textWidth (r.font, r.text);
            g.setFont (r.font);
            g.setColour (darkDeck && r.ink == Ink::footer ? juce::Colour (0xff9aa8c4) : colourOf (r.ink));
            g.drawText (r.text, box.withX (x0 + starts[i]).withWidth (w + 2.0f), juce::Justification::centredLeft, false);
        }
    }
}

juce::String TextBlock::shownLine (int line) const
{
    if (line < 0 || line >= (int) lines.size() || lines[(size_t) line].runs.size() != 1)
        return {};
    const auto& r = lines[(size_t) line].runs.front();
    if (waveTitle && lines.size() == 2)
    {
        const float room = std::max (0.0f, (float) getWidth() - titleGap - 4.0f);
        const float facts = std::min (lineWidth (lines[1]), std::max (room * 0.65f, room - lineWidth (lines[0])));
        return shortened (r.text, r.font, line == 0 ? room - facts : facts, line == 0);
    }
    return smart && ellipsis ? shortened (r.text, r.font, (float) getWidth() - 2.0f, line == 0) : r.text;
}

void TextBlock::mouseUp (const juce::MouseEvent& e)
{
    if (onClick && isEnabled() && getLocalBounds().contains (e.getPosition()) && ! e.mods.isPopupMenu())
        onClick();
}

// === BoxFrame =================================================================================================

void BoxFrame::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour (theme::c (theme::mat.keyEdge));
    theme::strokeFace (g, r.reduced (0.5f), 7.5f, 1.0f);
}

class FlipperView::MelodyEnvelopePanel final : public juce::Component
{
public:
    explicit MelodyEnvelopePanel (FlipperProcessor& proc)
    {
        setName ("melody envelope panel");
        enabled.setCompact (true);
        enabled.bind (proc.apvts.getParameter (FlipperProcessor::melodyEnvelopeEnabledId));
        enabled.setName ("enable melody envelope");
        addAndMakeVisible (enabled);
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            auto& knob = knobs[i];
            knob.setName (FlipperProcessor::melodyEnvelopeIds[i]);
            knob.setSmall (true);
            knob.bind (proc.apvts.getParameter (FlipperProcessor::melodyEnvelopeIds[i]));
            knob.fitRange();
            addAndMakeVisible (knob);
        }
    }

    void relabel()
    {
        enabled.setText (tr ("use envelope"));
        const char* const captions[] { "Attack", "Decay", "Sustain", "Release" };
        const char* const labels[] { "A", "D", "S", "R" };
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            knobs[i].setCaption (labels[i]);
            knobs[i].setTooltip (tr (captions[i]));
            knobs[i].fitRange();
        }
    }

    void sync (bool active)
    {
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            auto& knob = knobs[i];
            knob.setEnabled (active);
            const float value = knob.getValue();
            if (values[i] != value)
            {
                values[i] = value;
                knob.repaint();
            }
        }
    }

    void paint (juce::Graphics& g) override
    {
        theme::menuCard (g, getLocalBounds().toFloat().reduced (4.0f), 8.0f, 2.0f, 4.0f);
    }

    void resized() override
    {
        auto row = getLocalBounds().reduced (14, 12);
        auto header = row.removeFromTop (25);
        enabled.setBounds (header.removeFromLeft (enabled.getIdealWidth()));
        row.removeFromTop (7);
        const int width = row.getWidth() / (int) knobs.size();
        for (auto& knob : knobs)
            knob.setBounds (row.removeFromLeft (width).withSizeKeepingCentre (knob.getIdealWidth(), knob.getIdealHeight()));
    }

    widgets::Toggle enabled;
    std::array<widgets::Knob, 4> knobs;
private:
    std::array<float, 4> values {};
};

// === FlipperView ==============================================================================================

FlipperView::FlipperView (FlipperProcessor& p)
    : waveform (p), pads (p), proc (p), fxPads (p), repeatStrip (p, TouchStrip::Kind::repeat), filterStrip (p, TouchStrip::Kind::filter), platter (p),
      drumScreen (p)
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setLookAndFeel (&look);
    widgets::Dropdown::setListHost (*this);  // the engine and scale lists open here, at any scale
    night = proc.getNight();
    skin = wantedSkin();
    sfc = wantedSfc();
    wearSkin();
    look.useCurrentTheme();
    // black prints the header on a band of its own: these draw their words in its inks
    for (auto* c : std::initializer_list<juce::Component*> { &soundTab, &fxTab, &drumTab, &volumeMeter, &standaloneTempo })
        c->getProperties().set ("band", true);
    i18n::setKorean (proc.getLanguage() == "ko");

    // header
    for (auto* button : { &undoKey, &redoKey, &helpKey, &gearKey, &nightKey, &panicKey })
        button->setHeaderIcon();
    undoKey.setIcon (theme::Icon::undo);
    undoKey.setSmall (true);
    undoKey.onClick = [this] {
        proc.undo();  // what MIDI moved is in the history first
        refresh();
    };
    redoKey.setIcon (theme::Icon::redo);
    redoKey.setSmall (true);
    redoKey.onClick = [this] {
        proc.redo();
        refresh();
    };
    presetField.setArrows (true);
    presetField.setEditable (false);
    presetField.onClick = [this] { showFlipMenu(); };
    presetField.onPrev = [this] { stepFlip (-1); };
    presetField.onNext = [this] { stepFlip (1); };
    panicKey.setIcon (theme::Icon::bang, true);
    panicKey.onClick = [this] { proc.panic(); };
    volumeMeter.bind (proc.apvts.getParameter ("volume"));  // (0.6.1) its width holds over the range: a drag never moves the header
    helpKey.setIcon (theme::Icon::ask);
    helpKey.onClick = [this] { setHelp (! help); };
    gearKey.setIcon (theme::Icon::gear);
    gearKey.onClick = [this] { showSettingsMenu(); };
    nightKey.onClick = [this] { setNight (! night); };
    // (0.6.1) the standalone app's header (its tempo field and the volume meter): the keys after the pond as small as undo's
    for (auto* k : { &panicKey, &helpKey, &gearKey, &nightKey })
        k->setSmall (proc.isStandalone());
    standaloneTempo.setCentred (true);
    standaloneTempo.setSizingText ("888.8");  // shown to 0.1 BPM (20 … 300)
    standaloneTempo.setNumeric ("0123456789.");  // (0.5.1) a tempo: digits and its point only
    standaloneTempo.textToEdit = [this] { return bpmText (proc.getStandaloneBpm()); };
    standaloneTempo.onSubmit = [this] (const juce::String& t) {
        const double v = t.retainCharacters ("0123456789.").getDoubleValue();
        if (v >= 20.0)
            proc.setStandaloneBpm (v);
        refresh();
    };
    // (0.6.1) the screen switch: one segment of two cells
    soundTab.setSegment (0);
    drumTab.setSegment (2);  // (drum, 레네 2026-10-18: sampler | drum | fx, the drum the middle cell)
    fxTab.setSegment (1);
    for (auto* c : std::initializer_list<juce::Component*> { &logo, &undoKey, &redoKey, &presetField, &soundTab, &fxTab, &drumTab, &pond, &panicKey,
                                                              &volumeMeter, &helpKey, &gearKey, &nightKey })
        addAndMakeVisible (c);
    addChildComponent (standaloneTempo);
    standaloneTempo.setVisible (proc.isStandalone());

    // row 1: the sample
    folderKey.setIcon (theme::Icon::folder);
    folderKey.onClick = [this] { chooseFile(); };
    recordKey.setCompact (true);
    recordKey.setSmall (true);  // (an icon key: its word is its tooltip)
    recordKey.setGlyph (widgets::Key::Glyph::record);
    recordKey.onClick = [this] { showTakePanel(); };
    // (0.7.1, 레네) in the chop bar with the whole sample's icon keys: held, the whole sample plays as it is (let go, it stops)
    previewKey.setCompact (true);
    previewKey.setSmall (true);
    previewKey.setGlyph (widgets::Key::Glyph::play);
    previewKey.onPress = [this] (bool down) {
        if (down && proc.sample() != nullptr)
            proc.startPreview (proc.sample());
        else
            proc.stopPreview();
    };
    sampleName.useWaveTitle();
    sampleName.setEllipsis (true);
    sampleName.setShortenSmartly (true);  // (0.7.2, #23)
    sampleName.setInterceptsMouseClicks (true, false);
    sampleName.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    sampleName.onClick = [this] { chooseFile(); };
    loopSeg.bind (proc.apvts.getParameter ("sample_loop"));
    loopSeg.onChange = [this] (int) { refresh(); };
    tempoField.setCaret (true);
    tempoField.setNumeric ("0123456789.,");  // (0.5.1) a tempo: digits and its point only
    tempoField.textToEdit = [this] {
        const auto info = proc.sampleInfo();
        return info.bpm > 0.0 ? bpmText (info.bpm) : juce::String();
    };
    tempoField.onSubmit = [this] (const juce::String& t) {
        if (shown && proc.sample() == shown) applyTypedTempo (t);
    };
    tempoField.onCaret = [this] { showTempoMenu(); };
    tempoField.onScrub = [this] (int pixels, bool fine) {
        auto* bpm = proc.apvts.getParameter ("sample_bpm");
        if (! shown || proc.sample() != shown) return;
        if (! scrubbingTempo)
        {
            const auto info = proc.sampleInfo();
            scrubBpm = info.bpm > 0 ? info.bpm : (proc.hostBpm() > 0 ? proc.hostBpm() : 120.0);
            scrubbingTempo = true;
            bpm->beginChangeGesture();
            if (! info.loop) setParamWithGesture ("sample_loop", 1.0f);
        }
        // Coarse movement retains fractional pixels. Fine movement starts at
        // the BPM the player sees, without inheriting that hidden remainder.
        else if (fine)
            scrubBpm = proc.sampleInfo().bpm;
        scrubBpm = juce::jlimit (1.0, 300.0, scrubBpm + pixels * (fine ? 0.01 : 0.25));
        const double value = fine ? std::round (scrubBpm * 100.0) / 100.0 : std::round (scrubBpm);
        if (std::abs (value - proc.sampleInfo().bpm) > 0.001)
            bpm->setValueNotifyingHost (bpm->convertTo0to1 ((float) value));
        refresh();
    };
    tempoField.onScrubEnd = [this] {
        if (scrubbingTempo) proc.apvts.getParameter ("sample_bpm")->endChangeGesture();
        scrubbingTempo = false;
    };
    keyChip.onClick = [this] { showKeyMenu(); };
    // (0.6.1) the sample row and the sound row are one row (the approved draft): no step badges, no row titles, the
    // controls compact; the captions say nothing on the screen any more (the controls' words do), they keep their
    // tips (help mode: hovering the control)
    loopSeg.setCompact (true);
    samplePrevKey.setName ("previous sample");
    sampleNextKey.setName ("next sample");
    samplePrevKey.setCompact (true);
    sampleNextKey.setCompact (true);
    samplePrevKey.setSmall (true);
    sampleNextKey.setSmall (true);
    samplePrevKey.setText (juce::String::fromUTF8 ("\xe2\x80\xb9"));
    sampleNextKey.setText (juce::String::fromUTF8 ("\xe2\x80\xba"));
    samplePrevKey.onClick = [this] { proc.stepSampleInFolder (-1); };
    sampleNextKey.onClick = [this] { proc.stepSampleInFolder (+1); };
    for (auto* c : std::initializer_list<juce::Component*> { &folderKey, &recordKey, &previewKey, &loopSeg, &tempoField, &keyChip })
        addAndMakeVisible (c);
    addChildComponent (samplePrevKey);
    addChildComponent (sampleNextKey);

    // the sound (its half of the row); the engine is the header's chip (0.6.1)
    bindSound();
    modeSeg.setCompact (true);
    keyKnob.setSmall (true);
    speedKnob.setSmall (true);
    for (auto* k : { &grainPosition, &grainSize, &grainDensity, &grainRate, &grainDepth }) k->setSmall (true);
    drumsToggle.setCompact (true);
    syncToggle.setCompact (true);
    dawTempoKey.setCompact (true);
    dawTempoKey.setPill (true);  // (0.7.1, 레네: the keep-tempo row's switch of the same name is a pill)
    addAndMakeVisible (engine);
    for (auto* c : std::initializer_list<juce::Component*> { &modeSeg, &keyKnob })
        addAndMakeVisible (c);
    for (auto* c : std::initializer_list<juce::Component*> { &speedKnob, &grainPosition, &grainSize, &grainDensity, &grainRate, &grainDepth, &drumsToggle, &syncToggle, &dawTempoKey })
        addChildComponent (c);
    for (auto* c : std::initializer_list<juce::Component*> { &kindCap, &tempoCap, &modeCap, &engineCap, &drumsCap, &targetCap })
        addChildComponent (c);  // never shown: their tips only

    // the waveform box
    waveform.onSelectSlice = [this] (int slice, juce::ModifierKeys mods) { selectSlice (slice, mods); };
    waveform.onChopChanged = [this] { refresh(); };
    waveform.colourOf = [this] (int slice) { return colourOf (slice); };
    addAndMakeVisible (waveform);
    waveform.addChildComponent (sampleName);
    addAndMakeVisible (boxFrame);
    bindChop();
    for (auto* c : std::initializer_list<juce::Component*> { &chopCap, &chopSeg, &magnetToggle, &diceKey, &countText })
        addAndMakeVisible (c);
    // (0.7.1, 레네) the stereo view and the channels heard
    stereoKey.setCompact (true);
    stereoKey.setSmall (true);
    addChildComponent (stereoKey);
    addChildComponent (channelKey);
    stereoKey.setGlyph (widgets::Key::Glyph::stereo);
    stereoKey.onClick = [this] {
        stereoView = ! stereoView;
        syncChannels();
    };
    channelKey.bind ([this] { return (int) proc.getChannels(); }, [this] (int i) {
        if (i == flipperplug::numChannelModes)
        {
            stereoView = ! stereoView;  // (the "oo" row: the view, not the channels)
            syncChannels();
            return;
        }
        pickChannels (i);
    });
    setChannelItems();
    for (auto* c : std::initializer_list<juce::Component*> { &slicesKnob, &gridModeKey, &divisionKey, &splitKey, &lazyModeKey, &lazyKey, &lazyHelpKey, &lazyGuide, &reChopKey, &countCap })
        addChildComponent (c);
    countText.setRightAligned (true);
    countText.setInterceptsMouseClicks (true, false);  // help on: hovering the count shows the how-to when it has no room
    countCap.attach (&countText);

    // drawer
    bindDrawer();
    melodyEnvelopePanel = std::make_unique<MelodyEnvelopePanel> (proc);
    addChildComponent (*melodyEnvelopePanel);
    addChildComponent (melodyEnvelopeKey);
    melodyEnvelopeKey.setName ("melody envelope");
    melodyEnvelopeKey.setCompact (true);
    melodyEnvelopeKey.useStatusLamp();
    melodyEnvelopeKey.onClick = [this] {
        const bool open = ! melodyEnvelopePanel->isVisible();
        show (*melodyEnvelopePanel, open);
        if (open)
            melodyEnvelopePanel->toFront (false);
        refresh();
    };
    for (auto* sg : { &editSeg, &editFull, &editShort })
        sg->setTight (true);
    for (auto* c : std::initializer_list<juce::Component*> { &editCap, &editSeg, &startKnob, &endKnob, &pitchKnob, &reverseToggle, &levelKnob,
                                                              &sliceFilterKnob, &attackKnob, &releaseKnob, &skipToggle })
        addAndMakeVisible (c);
    addChildComponent (skipCap);  // no words, only skip's tip (0.4.1)
    skipCap.attach (&skipToggle);

    // row 3: play
    bindPlay();
    for (auto* s : { &playAsSeg, &pagesSeg, &voicesSeg, &padPlaysSeg })
        s->setCompact (true);
    for (auto* c : std::initializer_list<juce::Component*> { &playAsCap, &playAsSeg, &voicesCap, &voicesSeg, &padPlaysCap, &padPlaysSeg,
                                                              &gainCap, &gainKnob, &normalizeKey })
        addAndMakeVisible (c);
    for (auto* c : std::initializer_list<juce::Component*> { &pagesCap, &pagesSeg, &scaleCap, &scaleDropdown, &rootCap, &rootValue,
                                                              &glideKnob, &chopMidiKey })
        addChildComponent (c);
    fxPresetKey.setName ("fx preset menu");
    fxPresetKey.setCompact (true);
    fxPresetKey.setDeck (0, false, false, true);
    fxPresetKey.onClick = [this] { showFxPresetMenu(); };
    fxPresetPrevKey.setName ("fx preset previous");
    fxPresetPrevKey.setCompact (true);
    fxPresetPrevKey.setSmall (true);
    fxPresetPrevKey.setDeck (0, false, false, true);
    fxPresetPrevKey.setText (juce::String::fromUTF8 ("\xe2\x80\xb9"));
    fxPresetPrevKey.onClick = [this] { finishFxPresetLoad (proc.stepFxPreset (-1)); };
    fxPresetNextKey.setName ("fx preset next");
    fxPresetNextKey.setCompact (true);
    fxPresetNextKey.setSmall (true);
    fxPresetNextKey.setDeck (0, false, false, true);
    fxPresetNextKey.setText (juce::String::fromUTF8 ("\xe2\x80\xba"));
    fxPresetNextKey.onClick = [this] { finishFxPresetLoad (proc.stepFxPreset (+1)); };
    addChildComponent (fxPresetCap);
    addChildComponent (fxPresetKey);
    addChildComponent (fxPresetPrevKey);
    addChildComponent (fxPresetNextKey);

    pads.onSelectSlice = [this] (int slice, juce::ModifierKeys mods) { selectSlice (slice, mods); };
    pads.colourOf = [this] (int slice) { return colourOf (slice); };
    SheetDialog::setHost (*this);
    addAndMakeVisible (pads);

    // footer: bottom-left dot-matrix tripper logo; keep footerText/handleText hidden on main screen
    addAndMakeVisible (footerLogo);
    addChildComponent (footerText);
    addChildComponent (plateKey);  // over the skin's plate (layout)
    plateKey.onClick = [this] { openEngineList(); };
    addChildComponent (midiText);
    midiText.setRightAligned (true);
    addChildComponent (handleText);
    addAndMakeVisible (reportLink);  // (0.7.1)
    reportLink.onClick = [this] { openReport(); };
    footerText.setInterceptsMouseClicks (false, false);
    handleText.setInterceptsMouseClicks (false, false);

    // the FX screen (0.5.0): the rack, its detail row, the fx pads' drawer and the fx pads (shown by layoutFx), the
    // record row (0.5.0 step 6)
    bindFx();
    bindRecord();

    // help: the tips over everything
    for (auto* c : { &kindCap, &tempoCap, &modeCap, &engineCap, &drumsCap, &targetCap, &chopCap, &countCap, &editCap, &skipCap, &playAsCap,
                     &pagesCap, &scaleCap, &rootCap, &voicesCap, &padPlaysCap })
        tips.watch (*c);
    skipCap.setTipAlignRight (true);
    voicesCap.setTipAlignRight (true);
    padPlaysCap.setTipAlignRight (true);
    countCap.setTipAlignRight (true);
    addAndMakeVisible (badges);  // the MIDI marks, under the tips
    tips.setAlwaysOnTop (true);  // over the open lists too (they are added later): the record speed's tip in the engine list
    addAndMakeVisible (tips);

    // names: the layout check's messages
    const std::pair<juce::Component*, const char*> names[] {
        { &logo, "logo" }, { &undoKey, "undo" }, { &redoKey, "redo" }, { &presetField, "flip" }, { &soundTab, "sound tab" },
        { &fxTab, "FX tab" }, { &drumTab, "drum tab" }, { &standaloneTempo, "standalone tempo" }, { &pond, "pond" }, { &panicKey, "stop all" },
        { &volumeMeter, "volume" }, { &helpKey, "help" }, { &gearKey, "settings" }, { &nightKey, "night" },
        { &folderKey, "open" }, { &recordKey, "record a take" }, { &previewKey, "preview" }, { &sampleName, "sample name" },
        { &kindCap, "sample is caption" }, { &loopSeg, "one-shot | loop" }, { &tempoCap, "original tempo caption" },
        { &tempoField, "original tempo" }, { &keyChip, "key chip" },
        { &modeCap, "mode caption" }, { &modeSeg, "mode" }, { &engineCap, "engine caption" }, { &engine, "engine" }, { &keyKnob, "key" },
        { &grainPosition, "grain position" }, { &grainSize, "grain size" }, { &grainDensity, "grain density" },
        { &grainRate, "grain LFO rate" }, { &grainDepth, "grain LFO depth" },
        { &speedKnob, "speed" }, { &drumsCap, "drums caption" }, { &drumsToggle, "drums" }, { &syncToggle, "follow DAW tempo" }, { &targetCap, "match caption" },
        { &dawTempoKey, "DAW tempo" }, { &boxFrame, "box frame" }, { &waveform, "waveform" },
        { &chopCap, "chop by caption" }, { &chopSeg, "chop by" }, { &slicesKnob, "slices" }, { &divisionKey, "division" },
        { &gridModeKey, "grid mode" }, { &splitKey, "split count" }, { &lazyModeKey, "lazy mode" }, { &lazyHelpKey, "lazy keys" }, { &lazyGuide, "lazy shortcut guide" }, { &lazyKey, "lazy start" }, { &reChopKey, "re-chop" }, { &magnetToggle, "magnet" }, { &stereoKey, "stereo view" }, { &channelKey, "channels" }, { &diceKey, "dice" }, { &truncateKey, "truncate" },
        { &countText, "slice count" }, { &countCap, "how-to tip" }, { &editCap, "edit caption" }, { &editSeg, "edit" },
        { &startKnob, "slice start" }, { &endKnob, "slice end" }, { &pitchKnob, "pitch" }, { &reverseToggle, "reverse" }, { &levelKnob, "slice volume" }, { &sliceFilterKnob, "slice filter" }, { &attackKnob, "fade in" },
        { &releaseKnob, "fade out" }, { &skipCap, "this slice caption" }, { &skipToggle, "skip" },
        { &playAsCap, "play as caption" }, { &playAsSeg, "play as" }, { &pagesCap, "pages caption" },
        { &pagesSeg, "pages" }, { &scaleCap, "scale caption" }, { &scaleDropdown, "scale" }, { &rootCap, "root caption" },
        { &rootValue, "root" },
        { &chopMidiKey, "chop to MIDI" }, { &gainCap, "sample gain caption" }, { &gainKnob, "sample gain" }, { &normalizeKey, "normalize" }, { &voicesCap, "voices caption" }, { &voicesSeg, "voices" }, { &padPlaysCap, "pad plays caption" },
        { &padPlaysSeg, "pad plays" }, { &pads, "pads" }, { &plateKey, "engine plate" }, { &footerText, "footer" }, { &handleText, "handle" }, { &reportLink, "report a bug" }, { &midiText, "MIDI range" }, { &badges, "MIDI badges" }, { &tips, "tips" }
    };
    for (auto& [c, n] : names)
        c->setName (n);
    pads.getProperties().set ("iconTip", true);  // (0.7.1) its only tip is the reverse mark's: an icon's, soon

    // MIDI learn (0.5.0): the controls a controller can move, a right-click on one learns it
    {
        using T = flipperplug::midi::Target;
        learnables = { { &volumeMeter, T::volume }, { &loopSeg, T::loop }, { &modeSeg, T::mode }, { &keyKnob, T::key },
                       { &grainPosition, T::grainPosition }, { &grainSize, T::grainSize }, { &grainDensity, T::grainDensity },
                       { &grainRate, T::grainRate }, { &grainDepth, T::grainDepth },
                       { &speedKnob, T::speed }, { &drumsToggle, T::drums }, { &syncToggle, T::sync }, { &playAsSeg, T::playAs },
                       { &voicesSeg, T::voices }, { &padPlaysSeg, T::padPlays }, { &startKnob, T::sliceStart }, { &endKnob, T::sliceEnd },
                       { &pitchKnob, T::slicePitch }, { &levelKnob, T::sliceVolume }, { &attackKnob, T::fadeIn },
                       { &releaseKnob, T::fadeOut }, { &reverseToggle, T::reverse }, { &skipToggle, T::skip }, { &editSeg, T::applyTo },
                       { &chopSeg, T::chopBy }, { &slicesKnob, T::slices }, { &divisionKey, T::division }, { &reChopKey, T::reChop },
                       { &lazyKey, T::lazy }, { &magnetToggle, T::magnet }, { &pagesSeg, T::pages }, { &undoKey, T::undo },
                       { &redoKey, T::redo }, { &helpKey, T::help }, { &panicKey, T::panic }, { &diceKey, T::dice },
                       { &diceKey, T::chaos } };
        for (auto [c, t] : std::initializer_list<std::pair<juce::Component*, T>> {
                 { &sliceFilterKnob, T::sliceFilter }, { &glideKnob, T::glide }, { &limitSeg, T::limiter },
                 { &samplePrevKey, T::samplePrevious }, { &sampleNextKey, T::sampleNext },
                 { &melodyEnvelopePanel->enabled, T::envOn }, { &melodyEnvelopeKey, T::envOn },
                 { &platter, T::xyX }, { &platter, T::xyY }, { &platter, T::xyActive }, { &platter, T::xyProgram } })
            learnables.emplace_back (c, t);
        for (int i = 0; i < 4; ++i)
            learnables.emplace_back (&melodyEnvelopePanel->knobs[(size_t) i], (T) ((int) T::envAttack + i));
        // the rack (0.5.0): the tiles' dials and lamps, each detail row's controls, then the tiles themselves (a
        // right-click on a tile learns its big knob: the badge stays on the dial)
        for (int k = 0; k < fxui::numSlots; ++k)
            learnables.emplace_back (&tiles[(size_t) k]->dial, flipperplug::midi::fxBig (k));
        for (int k = 0; k < fxui::numSlots; ++k)
            learnables.emplace_back (&tiles[(size_t) k]->lamp, flipperplug::midi::fxLamp (k));
        for (auto& item : fxItems)
            learnables.emplace_back (item.control.get(), item.target);
        for (int k = 0; k < fxui::numSlots; ++k)
            learnables.emplace_back (tiles[(size_t) k].get(), flipperplug::midi::fxBig (k));
        // Prefer the dedicated length selector for the badge and learning ring. The pattern's
        // shortcut still offers both sections. The drawer owns its rows while it is open.
        for (const auto& [c, t] : std::initializer_list<std::pair<juce::Component*, T>> {
                 { &recPlayKey, T::recPlay }, { &recStopKey, T::recStopKey },
                 { &recStopKnob, T::recStop }, { &recStartKnob, T::recStart }, { &gestureSeg, T::recPattern },
                 { &lengthSeg, T::recLength }, { &gestureSeg, T::recLength }, { &fader, T::recFader }, { &curveSeg, T::recCurve },
                 { &syncLamp, T::recCue }, { &spinSeg, T::recSpin },
                 { &holdKey, T::recHold }, { &cueSetKey, T::cueSetKey }, { &cueBackKey, T::cueBackKey },
                 { &fxTab, T::view },  // (0.6.1: the header's switch is the screen parameter)
                 // (0.6.3) the strips: each its hold and its step or place; the triplet key its own; the drawer's
                 { &repeatStrip, T::stripRepeat }, { &repeatStrip, T::stripRepeatRate }, { &repeatStrip.tripletKey(), T::stripRepeatTriplet },
                 { &filterStrip, T::stripFilter }, { &filterStrip, T::stripFilterPos }, { &drawerShapesA, T::recPattern },
                 { &drawerShapesB, T::recPattern }, { &drawerShapesC, T::recPattern }, { &drawerShapesD, T::recPattern }, { &drawerLengthSeg, T::recLength },
                 // (0.7.1 learn sweep) the sample's keys and knobs, the chop bar's channels, the fader's cut
                 { &truncateKey, T::truncate }, { &normalizeKey, T::normalize }, { &previewKey, T::preview },
                 { &gainKnob, T::sampleGain }, { &engine, T::engine }, { &channelKey, T::channels }, { &stereoKey, T::stereoView },
                 { &cutKey, flipperplug::midi::fxPadTarget (0) },
                 // (레네, after 0.7.2) the DAW's start, the pattern heard while held, the keyboard's zone
                 { &spinUpSeg, T::recSpinUp }, { &hearKey, T::scratchHear }, { &zoneKey, T::scratchZone } })
            learnables.emplace_back (c, t);
        // (0.7.1) the drum screen's panel (its picked cells)
        for (const auto& [c, t] : drumScreen.learnables())
            learnables.emplace_back (c, t);
        // (0.7.1) the deck's fx pads: each pad its own (a right-click learns the pad under the mouse)
        // (every slot: the deck shows 8 of them, the 0.5 rows all 16; the cut's is the fader's key above)
        for (int slot = 0; slot < fxslots::count; ++slot)
            learnables.emplace_back (&fxPads, flipperplug::midi::fxPadTarget (slot));
        addMouseListener (&learnClicks, true);
        bindUpdates();  // (0.6.3)
        // (drum) the drum screen over the rows, under the MIDI marks, the tips and the update notice
        addChildComponent (drumScreen);
        drumScreen.setName ("drum screen");
        drumScreen.onError = [this] (const juce::String& e) { showFlipError (e); };
        // (drum) an empty flipper's two choices, over the screens (the header and the footer stay)
        addChildComponent (startChoices);
        startChoices.setName ("start choices");
        startChoices.onSampleFiles = [this] (const juce::StringArray& f) { filesDropped (f, 0, 0); };
        startChoices.onPickSample = [this] { chooseFile(); };
        startChoices.setKitChoice (true);
        drumScreen.showMenuVia = [this] (juce::PopupMenu& m, juce::PopupMenu::Options o, std::function<void (int)> done) { showMenu (m, std::move (o), std::move (done)); };
        startChoices.onMakeKit = [this] {
            proc.setDrumView (true);
            setFxView (false);
            showDrum (true);
        };
        startChoices.onKitFiles = [this] (const juce::StringArray& f) {
            proc.setDrumView (true);
            setFxView (false);
            showDrum (true);
            drumScreen.loadFiles (f, 0);
        };
        for (auto* c : std::initializer_list<juce::Component*> { &badges, &tips, &updateDot, &updatePanel })
            c->toFront (false);
        proc.onMidiCommand = [this] (T t, int op, float value) { return handleMidiCommand (t, op, value); };
    }

    int played = 0;
    playedSeen = proc.lastPlayed (played);  // only notes from now on move the screen
    (void) proc.takeOutputMeter();          // (0.6.1) the meter shows what plays from now on, not a peak from before
    revisionSeen = proc.chopRevision();
    for (int k = 0; k < FlipperProcessor::maxSlices; ++k)
        hitsSeen[(size_t) k] = proc.sliceHits (k);  // only hits from now on flip the pond
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
        drumHitsSeen[(size_t) c] = proc.cellHits (c);
    pond.setAnimated (proc.getAnimation());
    // the pond's look is the person's, the same in every flipper on this computer; a click on the pond goes on
    pond.setStyle (flipperplug::UserSettings::getInt ("pondStyle", (int) pond::Style::spectrum));
    pond.onStyleChange = [] (int s) { flipperplug::UserSettings::setInt ("pondStyle", s); };
    // the chop's method (hits, beats, tap: auto, grid, lazy); after hand edits (manual) the tab shown last, else auto
    // (ChopMethod::manual is 3: clamped to 2 it reopened on lazy, with its start key and no re-chop)
    switch (proc.chop().method)
    {
        case flipperplug::ChopMethod::hits: chopTab = 0; break;
        case flipperplug::ChopMethod::beats: chopTab = 1; break;
        case flipperplug::ChopMethod::tap: chopTab = 2; break;
        case flipperplug::ChopMethod::manual:
        case flipperplug::ChopMethod::dice: chopTab = juce::jlimit (0, 2, std::max (0, proc.getChopTab())); break;
    }
    if (proc.isLazyChopping())
        chopTab = 2;
    proc.addChangeListener (this);
    pads.showSlice (proc.getSelectedSlice());
    relabel();
    setSize (width, height);
    refresh();
    stallWatch = std::make_unique<flipperplug::StallWatch> (proc.eventsLog());  // (0.7.1)
    proc.stallWatch = stallWatch.get();
    stallWatch->setPaused (true);  // the host starts the first frame when the editor is attached and shown
    askAboutCrash();  // (0.7.1) flipper went down last time: asked once, in the first window
}

void FlipperView::setWindowActive (bool active)
{
    if (active)
    {
        if (! isTimerRunning())
        {
            stallWatch->setPaused (false);
            startTimerHz (60);
        }
        return;
    }
    if (isTimerRunning())
    {
        stopTimer();
        stallWatch->setPaused (true);
        screenPosKnown = false;
        if (takeBox != nullptr && takeBox->isVisible())
            takeBox->dismiss();
    }
    releaseMouseHolds();
}

// Hosts can hide or destroy the window before JUCE sends mouseUp. Release only the
// controls this window pressed so that MIDI notes, automation and latches keep playing.
void FlipperView::releaseMouseHolds()
{
    if (scrubbingTempo) tempoField.onScrubEnd();
    waveform.releasePress();
    pads.releasePress();
    previewKey.releasePress();
    drumScreen.endActiveDrags();
    fxPads.releasePress();
    repeatStrip.releasePress();
    filterStrip.releasePress();
    hearKey.releasePress();
    holdKey.releasePress();
    cutKey.releasePress();
    platter.releasePress();
}

FlipperView::~FlipperView()
{
    stopTimer();
    if (proc.stallWatch == stallWatch.get())
        proc.stallWatch = nullptr;
    updates->removeChangeListener (this);
    releaseMouseHolds();
    // a die still tumbling lands now: its roll was asked for
    diceKey.onLanded = nullptr;
    if (diceKey.isRolling())
    {
        diceKey.landNow();
        proc.rollDice();
    }
    proc.onMidiCommand = nullptr;
    closeTakePanel();  // (0.7.0 sweep) the take panel (it holds the processor) goes with the window
    removeMouseListener (&learnClicks);
    proc.setChopTab (chopTab);  // a reopened editor shows it again after hand edits
    proc.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

std::vector<juce::Rectangle<int>> FlipperView::rowBands()
{
    return { headerRow, topRow, waveBox, drawerRow, playRow, padRow, footerRow };  // (0.6.1: the sample and sound rows are one)
}

juce::Rectangle<int> FlipperView::deckBounds() { return deckArea; }

std::vector<juce::Rectangle<int>> FlipperView::fxRowBands()
{
    return { headerRow, rackRow, detailRow, fxWaveBox, chipsRow, deckArea };  // (0.6.0: the deck to the window's bottom)
}

// --- binding -----------------------------------------------------------------------------------------------

bool FlipperView::tempoKnown() const
{
    const auto info = proc.sampleInfo();
    return info.loop && info.bpm > 0.0;
}

bool FlipperView::selectionHoldsEverySlice() const
{
    const int count = proc.sliceCount();
    const auto sel = proc.selection();
    return std::count_if (sel.begin(), sel.end(), [count] (int k) { return k < count; }) >= count;
}

void FlipperView::bindSound()
{
    const auto& modes = flipperplug::playback::items;
    modeSeg.bind (proc.apvts.getParameter ("sample_mode"), { modes.begin(), modes.end() });
    modeSeg.onChange = [this] (int) { refresh(); };
    // the engine: the same list in both modes (레네, 2026-10-15); clean and black (0.3.0), then grey and purple. The
    // picked machine's own controls show at the bottom of the list (black's filter, purple's clarity, the drive)
    // (0.8.0, 레네) the list's order: clean, m60, 1200, a10, spc (the console last, a bonus); the kinds stay as stored
    // (0 clean, 1 grey, 2 black, 3 purple, 4 cyan), only rows 3 and 4 swap
    static constexpr auto engineRow = [] (int i) { return i == 3 ? 4 : (i == 4 ? 3 : i); };
    engine.bind ([this] { return engineRow ((int) proc.sampleInfo().machine.kind); },
                 [this] (int row) {
                     const int i = engineRow (row);
                     tripper::History::Scope one (proc.history);
                     if (i == 4)
                         setParamWithGesture ("engine_e16", 1.0f);
                     else
                     {
                         setParamWithGesture ("engine_e16", 0.0f);
                         setParamWithGesture ("sample_engine", (float) i);
                     }
                     if (i == 3)  // (0.8.0) spc has no record speed row: picked, it plays at normal
                         setParamWithGesture ("record_speed", 0.0f);
                 });
    engine.onPick = [this] (int) { refresh(); };
    // (0.6.1) the header's chip: each machine's colour before its name
    engine.setChip ([] (int row) { return theme::engineDot (engineRow (row)); });
    auto* recordSpeed = proc.apvts.getParameter ("record_speed");
    blackOptions.bind (proc.apvts.getParameter ("black_filter"), recordSpeed, proc.apvts.getParameter ("engine_drive"),
                       proc.apvts.getParameter ("black_melody"));
    // (0.7.0, 레네) bright and dark: a click on the picked one goes to its second step and back (out 6 / 5, out 3 / 4); a
    // pick from another choice starts at the first step
    {
        auto setStep = [this] (int step) {
            if (auto* q = proc.apvts.getParameter ("black_filter_step"); q != nullptr && q->convertFrom0to1 (q->getValue()) != (float) step)
            {
                q->beginChangeGesture();
                q->setValueNotifyingHost (q->convertTo0to1 ((float) step));
                q->endChangeGesture();
            }
        };
        blackOptions.filter.onReclick = [this, setStep] (int i) {
            if (i == 1 || i == 2)
                setStep (blackFilterStep() == 0 ? 1 : 0);
            blackOptions.repaint();
            refresh();
        };
        // the pick and its step back to 1 as one undo step (0.7.0 round 2: two before, the first undo landed on a
        // state never picked)
        blackOptions.filter.bind ([this] {
            const auto* v = proc.apvts.getRawParameterValue ("black_filter");
            return v != nullptr ? juce::jlimit (0, 3, (int) std::lround (v->load())) : 0;
        }, [this, setStep] (int i) {
            tripper::History::Scope one (proc.history);
            setStep (0);
            if (auto* q = proc.apvts.getParameter ("black_filter"))
            {
                q->beginChangeGesture();
                q->setValueNotifyingHost (q->convertTo0to1 ((float) i));
                q->endChangeGesture();
            }
        });
        blackOptions.filter.onChange = [this] (int) {
            blackOptions.repaint();  // (its line, as MachineOptions' own handler did)
            refresh();
        };
    }
    greyOptions.bind (nullptr, recordSpeed, proc.apvts.getParameter ("engine_drive"));
    purpleOptions.bind (proc.apvts.getParameter ("purple_clarity"), recordSpeed, proc.apvts.getParameter ("engine_drive"));
    cyanOptions.bind (proc.apvts.getParameter ("e16_rate"), recordSpeed, proc.apvts.getParameter ("engine_drive"),
                      proc.apvts.getParameter ("e16_filter"));
    cyanOptions.rate.onChange = [this] (int) {
        cyanOptions.repaint();
        refresh();
    };
    cyanOptions.filter.onChange = [this] (int) {
        cyanOptions.repaint();
        refresh();
    };
    // drums: keep tempo only, the stretch keeps every hit sharp
    drumsToggle.bind (proc.apvts.getParameter ("sample_drums"));
    drumsToggle.onChange = [this] (bool) { refresh(); };

    // the tempo the sample lands on, beside the knob that moves it (0.6.1: the one row has no room under the knobs)
    landsOn = [this] {
        const auto info = proc.sampleInfo();
        if (! info.loop || info.bpm <= 0.0)
            return juce::String();
        const flipper::PadParams plainSlice;
        const auto whole = flipper::resolve (plainSlice, info, proc.hostBpm());
        return arrow + bpmText (std::round (flipper::resultBpm (info, whole) * 10.0) / 10.0) + " BPM";
    };
    keyKnob.bindPitch (proc.apvts.getParameter ("sample_key"), proc.apvts.getParameter ("sample_cents"));
    keyKnob.setBipolar (true);
    speedKnob.bind (proc.apvts.getParameter ("sample_speed"));
    grainPosition.bind (proc.apvts.getParameter ("grain_position"));
    grainSize.bind (proc.apvts.getParameter ("grain_size"));
    grainDensity.bind (proc.apvts.getParameter ("grain_density"));
    grainRate.bind (proc.apvts.getParameter ("grain_rate"));
    grainDepth.bind (proc.apvts.getParameter ("grain_depth"));
    grainRate.format = [] (float v) { return juce::String (v, v >= 10.0f ? 0 : 2) + " Hz"; };
    grainDepth.format = [] (float v) { return v <= 0.0f ? tr ("off") : juce::String (v * 100, v < 0.01f ? 1 : 0) + "%"; };
    grainPosition.format = grainDensity.format = [] (float v) { return juce::String (juce::roundToInt (100 * v)) + "%"; };
    grainSize.format = [] (float v) { return juce::String (juce::roundToInt (v)) + " ms"; };
    for (auto* k : { &grainPosition, &grainSize, &grainDensity, &grainRate, &grainDepth }) k->fitRange();
    gainKnob.setSmall (true);
    // (0.7.3, 레네: "노브가 두개가 붙어서") a small knob as the sensitivity's, beside it (it was its value alone)
    gainKnob.setBipolar (true);
    gainKnob.bind (proc.apvts.getParameter ("sample_gain"));
    gainKnob.format = [] (float v) { return dbText (v); };  // (0.7.2, #52: the minus sign)
    gainKnob.fitRange();
    normalizeKey.setCompact (true);
    normalizeKey.setSmall (true);  // (0.7.1: the icon group's size)
    normalizeKey.setGlyph (widgets::Key::Glyph::normalize);  // (0.6.3: an icon key beside the scissors; its name is its tooltip)
    normalizeKey.onClick = [this] {
        proc.normalizeGain();
        refresh();
    };
    speedKnob.format = [] (float v) { return numfmt::speedText (v); };
    // the widths stay put over the whole range, so a drag or a typed value never moves the controls after them
    keyKnob.fitRange();
    speedKnob.fitRange();
    // the top row's third fold (layoutTopRow): the key in hundredths of a semitone, measured on these (never shown)
    for (auto* k : { &keyFull, &keyFolded })
    {
        k->setSmall (true);
        k->bindPitch (proc.apvts.getParameter ("sample_key"), proc.apvts.getParameter ("sample_cents"));
    }
    keyFolded.format = hundredths;
    keyFull.fitRange();
    keyFolded.fitRange();
    syncToggle.bind (proc.apvts.getParameter ("sample_sync"));
    dawTempoKey.onClick = [this] { applyTargetTempo (bpmText (proc.hostBpm())); };
}

void FlipperView::bindChop()
{
    chopCap.setInline (true);
    chopSeg.setCompact (true);
    chopSeg.setSlim (true);  // (0.7.2: as tall as the bar's keys: 4 px clear of the ring and the divider)
    chopSeg.bind ([this] { return chopTab; }, [this] (int i) { showChopTab (i); });
    widgets::Knob::Custom sens;
    sens.range = juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f);
    sens.defaultValue = 0.5f;
    sens.get = [this] { return (float) proc.chop().sensitivity; };
    sens.set = [this] (float v) { proc.chopAtHits ((double) v); };  // chops again as it moves
    sens.begin = [this] { proc.beginChopGesture(); };
    sens.end = [this] { proc.endChopGesture(); };
    slicesKnob.setSmall (true);
    slicesKnob.bind (sens);
    slicesKnob.format = [] (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + " %"; };
    slicesKnob.parse = typedPercent;
    slicesKnob.fitRange();
    slicesKnob.onChange = [this] { refresh(); };
    gridModeKey.bind ([this] { return proc.chop().splitGrid ? 1 : 0; },
                      [this] (int pick) {
                          if (pick == 1)
                              proc.chopEqualParts (std::min (proc.chop().splitCount, proc.sliceCapacity()));
                          else
                              proc.chopAtBeats (proc.chop().beats);
                          refresh();
                      });
    divisionKey.bind (
        [this] {
            for (int i = 0; i < (int) divisionBeats.size(); ++i)
                if (std::abs (proc.chop().beats - divisionBeats[(size_t) i]) < 1.0e-6)
                    return i;
            return -1;
        },
        [this] (int i) {
            proc.chopAtBeats (divisionBeats[(size_t) i]);
            refresh();
        });
    splitKey.bind (
        [this] {
            const auto i = std::find (splitCounts.begin(), splitCounts.end(), std::min (proc.chop().splitCount, proc.sliceCapacity()));
            return i == splitCounts.end() ? -1 : (int) (i - splitCounts.begin());
        },
        [this] (int i) {
            proc.chopEqualParts (splitCounts[(size_t) i]);
            refresh();
        });
    lazyModeKey.bind ([this] { return (int) proc.getLazyMode(); },
                      [this] (int pick) {
                          proc.setLazyMode ((FlipperProcessor::LazyMode) pick);
                          refresh();
                      });
    lazyHelpKey.setCompact (true);
    lazyHelpKey.setSmall (true);
    lazyHelpKey.setText ("?");
    lazyHelpKey.onClick = [this] {
        SheetDialog::show (*this, { tr ("lazy keys"), lazyShortcuts (true), { tr ("ok") } });
    };
    lazyGuide.setCentred (true);
    lazyKey.setCompact (true);
    lazyKey.useTransportColours();
    lazyKey.onClick = [this] {
        if (proc.isLazyChopping())
            proc.stopLazyChop();
        else
            proc.startLazyChop();
        refresh();
    };
    reChopKey.setCompact (true);
    reChopKey.setSmall (true);
    reChopKey.onClick = [this] {
        // the method showing, from scratch (hand-made markers go; locked and skipped ones stay)
        if (chopTab == 1)
            proc.reChopGrid();
        else
            proc.chopAtHits (proc.chop().sensitivity);
        refresh();
    };
    magnetToggle.setCompact (true);
    magnetToggle.setSmall (true);  // (0.7.1: the icon group's size, with the preview key, scissors and normalize)
    magnetToggle.setGlyph (widgets::Key::Glyph::magnet);
    magnetToggle.onClick = [this] {
        proc.setSnap (! proc.getSnap());
        magnetToggle.setOn (proc.getSnap());
    };
    magnetToggle.setOn (proc.getSnap());
    // the die (0.5.0): a click rolls; a drag sets the chaos (its tip shows it) and letting go rolls
    diceKey.setChaos (proc.getChaos());
    diceKey.onClick = [this] { rollDie(); };
    diceKey.onDrag = [this] (double chaos) {
        proc.setChaos (chaos);
        tips.showValue (tr ("chaos") + " <b>" + juce::String (juce::roundToInt (chaos * 100.0)) + " %</b>",
                        tips.getLocalArea (&diceKey, diceKey.getDieBounds()));
    };
    diceKey.onDragEnd = [this] (double chaos) {
        proc.setChaos (chaos);
        tips.hide();
        rollDie();
    };
    diceKey.onLanded = [this] {
        if (proc.rollDice() && proc.getAnimation())
            pads.sweep();
        refresh();
    };
    truncateKey.setCompact (true);
    truncateKey.setSmall (true);  // (0.7.1: the icon group's size)
    truncateKey.setGlyph (widgets::Key::Glyph::scissors);  // (the sign alone: its name is its tooltip)
    truncateKey.onClick = [this] {
        proc.truncateToRange();
        refresh();
    };
    addAndMakeVisible (truncateKey);
}

void FlipperView::rollDie()
{
    if (! proc.canRollDice() || diceKey.isRolling())
        return;
    if (! proc.getAnimation())
    {
        proc.rollDice();  // no tumble, no sweep: the new chop at once
        refresh();
        return;
    }
    diceKey.roll();
}

void FlipperView::bindDrawer()
{
    // the row centred in the drawer (0.4.1, 레네: reverse and skip sat on its floor, under the captions): "apply to"
    // left of its control and the smaller knobs, as in the chop bar, which leaves it the room; "this slice" over
    // skip went into skip's tip (the whole drawer is the slice's)
    editCap.setInline (true);
    for (auto* k : { &pitchKnob, &levelKnob, &sliceFilterKnob, &attackKnob, &releaseKnob })
        k->setSmall (true);
    // (0.6.1) the drawer is one 38 px row (the approved draft): its seg and switches at the chop bar's compact height
    for (auto* sg : { &editSeg, &editFull, &editShort })
        sg->setCompact (true);
    reverseToggle.setCompact (true);
    skipToggle.setCompact (true);
    // (0.7.1, 레네) icon keys as re-chop and its neighbours, side by side; their words in their tips, lit while on
    reverseToggle.setGlyph ((int) widgets::Key::Glyph::reverse);
    skipToggle.setGlyph ((int) widgets::Key::Glyph::skip);
    // Several slices picked: a drag or the wheel moves each one by the same amount from where it was when the
    // gesture began (one at -3 st, the lot moved -2 st: it goes to -5 st, as on a popular groove box; a quiet slice
    // stays quieter), each held inside the range; a typed value or a double-click sets them all to it.
    auto begin = [this] {
        proc.beginChopGesture();
        editStart.clear();
        for (int k : proc.selection())
            editStart.emplace_back (k, proc.sliceSettings (k));
        editShown = proc.sliceSettings (proc.getSelectedSlice());
    };
    auto end = [this] {
        proc.endChopGesture();
        editStart.clear();
    };
    auto edit = [this] (std::function<void (flipperplug::SliceSettings&)> f) { proc.setSliceSettings (proc.selection(), f); };
    // value = what the knob shows for the shown slice; the others move by the same amount
    auto move = [this] (float value, juce::NormalisableRange<float> range, std::function<float (const flipperplug::SliceSettings&)> get,
                        std::function<void (flipperplug::SliceSettings&, float)> set) {
        const float by = value - get (editShown);
        proc.setSliceSettings (proc.selection(), [&] (int k, flipperplug::SliceSettings& s) {
            const auto from = std::find_if (editStart.begin(), editStart.end(), [k] (const auto& e) { return e.first == k; });
            if (from == editStart.end())
                set (s, value);  // no gesture began (or picked since): the value itself
            else
                set (s, range.snapToLegalValue (juce::jlimit (range.start, range.end, get (from->second) + by)));
        });
    };

    editSeg.bind (
        [this] {
            const int count = proc.sliceCount();
            if (count == 0)
                return -1;
            return count > 1 && (int) proc.selection().size() >= count ? 1 : 0;
        },
        [this] (int i) {
            if (i == 1)
                proc.selectAll();
            else
                proc.setSelectedSlice (proc.getSelectedSlice());
            refresh();
        });

    // start and end (0.6.4, 레네: MPC style): where the slice starts and stops, in whole frames of the sample's own rate.
    // A drag or the wheel moves every picked slice by the same number of frames; a typed number puts the shown slice
    // there and the others by as much. Exact: no magnet. The ms offsets the chop stores (and MIDI moves) follow
    auto trim = [this] (widgets::SampleField& field, bool isEnd) {
        auto at = [this, isEnd] (int k) { return isEnd ? proc.sliceStopFrame (k) : proc.sliceStartFrame (k); };
        auto apply = [this, isEnd] (const std::vector<std::pair<int, int64_t>>& to) {
            if (isEnd)
                proc.setSliceStopFrames (to);
            else
                proc.setSliceStartFrames (to);
        };
        widgets::SampleField::Binding b;
        b.get = [this, at] { return proc.sample() != nullptr ? at (proc.getSelectedSlice()) : (int64_t) -1; };
        b.begin = [this, at] {
            proc.beginChopGesture();
            trimFrom.clear();
            for (int k : proc.selection())
                trimFrom.emplace_back (k, (double) at (k));
            trimShown = (double) at (proc.getSelectedSlice());
        };
        b.end = [this] {
            proc.endChopGesture();
            trimFrom.clear();
        };
        auto moveAll = [this, apply] (int64_t v) {
            const auto by = v - (int64_t) trimShown;
            std::vector<std::pair<int, int64_t>> to;
            for (int k : proc.selection())
            {
                const auto from = std::find_if (trimFrom.begin(), trimFrom.end(), [k] (const auto& e) { return e.first == k; });
                to.emplace_back (k, from == trimFrom.end() ? v : std::max<int64_t> (0, (int64_t) from->second + by));
            }
            apply (to);
            refresh();
        };
        b.set = moveAll;
        b.setExact = moveAll;
        b.framesPerPixel = [this] { return waveform.framesPerPixel(); };
        b.sampleRate = [this] { return proc.chop().sampleRate; };
        field.bind (b);
    };
    trim (startKnob, false);
    trim (endKnob, true);

    pitchKnob.setBipolar (true);
    pitchKnob.bindPitch (widgets::Knob::Pitch {
        [this] { return proc.sliceSettings (proc.getSelectedSlice()).tune; },
        [move] (int cents) {
            move ((float) cents, { -2400.0f, 2400.0f, 1.0f }, [] (auto& s) { return (float) s.tune; },
                  [] (auto& s, float v) { s.tune = juce::roundToInt (v); });
        },
        begin, end, -2400, 2400, 0,
        [edit] (int cents) { edit ([cents] (flipperplug::SliceSettings& s) { s.tune = cents; }); } });
    reverseToggle.bind ([this] { return proc.sliceSettings (proc.getSelectedSlice()).reverse; },
                        [edit] (bool on) { edit ([on] (flipperplug::SliceSettings& s) { s.reverse = on; }); });

    auto custom = [&] (juce::NormalisableRange<float> range, float def, std::function<float (const flipperplug::SliceSettings&)> get,
                       std::function<void (flipperplug::SliceSettings&, float)> set) {
        widgets::Knob::Custom c;
        c.range = range;
        c.defaultValue = def;
        c.get = [this, get] { return get (proc.sliceSettings (proc.getSelectedSlice())); };
        c.set = [move, range, get, set] (float v) { move (v, range, get, set); };
        c.setExact = [edit, set] (float v) { edit ([set, v] (flipperplug::SliceSettings& s) { set (s, v); }); };
        c.begin = begin;
        c.end = end;
        return c;
    };
    levelKnob.bind (custom (skewedRange (-60.0f, 12.0f, -6.0f, 0.1f), 0.0f, [] (auto& s) { return s.level; },
                            [] (auto& s, float v) { s.level = v; }));
    levelKnob.format = [] (float v) { return dbText (v); };
    // (Flipper 2.0) Per-slice 1-knob DJ filter: -1..0 LP (18k -> 120 Hz), 0 open (100% bypassed), 0..+1 HP (35 -> 8k Hz)
    sliceFilterKnob.setBipolar (true);
    sliceFilterKnob.bind (custom (juce::NormalisableRange<float> (-1.0f, 1.0f, 0.005f), 0.0f, [] (auto& s) { return s.filter; },
                                  [] (auto& s, float v) { s.filter = std::abs (v) < 0.012f ? 0.0f : juce::jlimit (-1.0f, 1.0f, v); }));
    sliceFilterKnob.format = [] (float v) {
        if (std::abs (v) < 0.012f)
            return tr ("open", "filter");
        const bool hp = v > 0.0f;
        const double amt = (double) std::abs (v);
        const double hz = hp ? 35.0 * std::pow (8000.0 / 35.0, amt) : 18000.0 * std::pow (120.0 / 18000.0, amt);
        const auto prefix = hp ? juce::String ("HP ") : juce::String ("LP ");
        if (hz >= 10000.0)
            return prefix + juce::String (juce::roundToInt (hz / 1000.0)) + "k";
        if (hz >= 1000.0)
            return prefix + juce::String (hz / 1000.0, 1) + "k";
        return prefix + juce::String (juce::roundToInt (hz));
    };
    sliceFilterKnob.parse = [] (const juce::String& t) -> std::optional<float> {
        const auto s = t.trim().toLowerCase();
        if (s.isEmpty())
            return std::nullopt;
        if (s == "open" || s == "0" || s == tr ("open", "filter").toLowerCase())
            return 0.0f;
        const bool isHp = s.startsWith ("hp") || s.startsWith ("+");
        const bool isLp = s.startsWith ("lp") || s.startsWith ("-");
        if (isHp || isLp)
        {
            auto num = s.trimCharactersAtStart ("lph+- ");
            const bool kilo = num.containsChar ('k');
            num = num.retainCharacters ("0123456789.");
            if (num.isEmpty())
                return std::nullopt;
            const double val = num.getDoubleValue();
            if ((s.startsWith ("+") || s.startsWith ("-")) && ! kilo && val <= 100.0)
                return juce::jlimit (-1.0f, 1.0f, (float) ((isHp ? 1.0 : -1.0) * (val <= 1.0 ? val : val / 100.0)));
            const double hz = kilo ? val * 1000.0 : val;
            if (hz <= 0.0)
                return std::nullopt;
            if (isHp)
            {
                const double c = juce::jlimit (35.0, 8000.0, hz);
                return (float) juce::jlimit (0.015, 1.0, std::log (c / 35.0) / std::log (8000.0 / 35.0));
            }
            const double c = juce::jlimit (120.0, 18000.0, hz);
            return -(float) juce::jlimit (0.015, 1.0, std::log (c / 18000.0) / std::log (120.0 / 18000.0));
        }
        return std::nullopt;
    };
    // (0.6.1) the fades: the MIDI map's curve (no dead zone, 0.01 ms steps under 1 ms), so a controller moves them the same
    attackKnob.bind (custom (flipperplug::midi::knobRange (flipperplug::midi::Target::fadeIn), 0.0f, [] (auto& s) { return s.attack; },
                             [] (auto& s, float v) { s.attack = v; }));
    attackKnob.format = [] (float v) { return msText (v); };
    attackKnob.parse = typedMs;
    releaseKnob.bind (custom (flipperplug::midi::knobRange (flipperplug::midi::Target::fadeOut), 0.0f, [] (auto& s) { return s.release; },
                              [] (auto& s, float v) { s.release = v; }));
    releaseKnob.format = [] (float v) { return msText (v); };
    releaseKnob.parse = typedMs;
    for (auto* k : { &pitchKnob, &levelKnob, &sliceFilterKnob, &attackKnob, &releaseKnob })
        k->fitRange();  // the drawer row stays put while a value changes
    // the folds' measures (layoutDrawer): pitch with its cents beside the semitones and under them
    for (auto* k : { &pitchFull, &pitchFolded })
    {
        k->setSmall (true);
        k->bindPitch (widgets::Knob::Pitch { [] { return 0; }, [] (int) {}, {}, {}, -2400, 2400, 0, {} });
    }
    pitchFolded.format = hundredthsShort;
    pitchFolded.fitRange();
    pitchFull.fitRange();
    // the shown slice is always a slice: switching it on skips the selected slices (one undo step), and the drawer
    // moves on to the part that took its place; with every slice selected it is off (nothing would be left to play)
    skipToggle.bind ([] { return false; },
                     [this] (bool on) {
                         if (on && ! selectionHoldsEverySlice())
                             proc.skipSlices (proc.selection());
                         refresh();
                     });
}

void FlipperView::bindPlay()
{
    // pads · melody · scratch (0.5.0 step 7): keys and scratch, one undo step
    // (0.5.1: play mode, one parameter, and its fourth item fx keys; the old keys and scratch switches follow it)
    // (0.6.0: the sampler screen's play as is pads | melody; scratch and fx keys are the fx screen's)
    playAsSeg.bind ([this] { return proc.playMode() == FlipperProcessor::melodyMode ? 1 : 0; },
                    [this] (int i) {
                        tripper::History::Scope scope (proc.history);  // one undo step
                        proc.setPlayMode (i == 1 ? FlipperProcessor::melodyMode : FlipperProcessor::padsMode);
                        if (i == FlipperProcessor::melodyMode)  // melody starts on the slice that was selected
                            setParamWithGesture ("keys_pad", (float) (proc.getSelectedSlice() + 1));
                        refresh();
                    });
    pagesSeg.bind ([this] { return pads.getPage(); },
                   [this] (int i) {
                       pads.setPage (i);
                       refresh();
                   });
    pagesSeg.setMarkPick (true);  // (0.7.2, #46: the page shown, not a toggle that is on)
    scaleDropdown.bind ([this] { return (int) proc.keysScale(); }, [this] (int i) { setParamWithGesture ("keys_scale", (float) i); });
    scaleDropdown.onOpen = [this] { showScaleMenu(); };
    // (Flipper 2.0) Melody mode portamento glide (0..2000 ms, smooth log skew centred at 150 ms, single Undo per drag)
    glideKnob.setName ("glide");
    glideKnob.setSmall (true);
    {
        widgets::Knob::Custom gc;
        gc.range = juce::NormalisableRange<float> (0.0f, flipper::Engine::maxMelodyGlideMs, 1.0f);
        gc.range.setSkewForCentre (150.0f);
        gc.defaultValue = 0.0f;
        gc.get = [this] { return proc.getMelodyGlideMs(); };
        gc.set = [this] (float v) { proc.setMelodyGlideMs (v); };
        gc.setExact = gc.set;
        gc.begin = [this] { proc.beginCellTrimGesture(); };
        gc.end = [this] { proc.endCellTrimGesture(); };
        glideKnob.bind (gc);
        glideKnob.format = [] (float v) {
            if (v < 0.5f)
                return tr ("off");
            if (v >= 999.5f)
                return juce::String (v / 1000.0f, 2) + " s";
            return juce::String (juce::roundToInt (v)) + " ms";
        };
        glideKnob.fitRange();
    }
    // Drag, wheel, direct entry and the piano all update the same project root.
    const auto setRoot = [this] (int note) {
        proc.setKeysRoot (note);
        pads.showKey (proc.getKeysRoot());
        refresh();
    };
    rootValue.octave = 12;
    rootValue.onStep = [this, setRoot] (int steps) { setRoot (proc.getKeysRoot() + steps); };
    rootValue.textToEdit = [this] { return noteName (proc.getKeysRoot()); };
    rootValue.onSubmit = [setRoot] (const juce::String& t) {
        const auto n = widgets::parseNote (t);
        if (! n.has_value() || *n < 0)
            return false;
        setRoot (*n);
        return true;
    };
    pads.onPadMenu = [this] (int slice) { showPadPatternMenu (slice); };
    pads.onKeyMenu = [this, setRoot] (int note) {
        juce::PopupMenu m;
        m.addItem (1, tr ("make %s the root").replace ("%s", noteName (note)), note != proc.getKeysRoot());
        juce::Component::SafePointer<FlipperView> safe (this);
        showMenu (m, menuAtMouse (*this),
                  [safe, note, setRoot] (int r) {
                      if (safe != nullptr && r == 1)
                          setRoot (note);
                  });
    };
    voicesSeg.bind (proc.apvts.getParameter ("sample_voices"));
    padPlaysSeg.bind (proc.apvts.getParameter ("sample_play"));
    // chop to MIDI (0.5.0): a drag hands the chop out as a .mid, a click says so and offers to save it
    chopMidiKey.onDragOut = [this] { dragChopMidi(); };
    chopMidiKey.onClick = [this] { showChopMidiMenu(); };
}

// --- words ---------------------------------------------------------------------------------------------------

void FlipperView::relabel()
{
    auto line = [] (const juce::String& text, const juce::Font& f, TextBlock::Ink ink, float h) {
        return TextBlock::Line { { TextBlock::Run { text, f, ink } }, h };
    };
    wearSkin();
    logo.setLines ({ TextBlock::Line { { { "flipper", theme::logoFont(), TextBlock::Ink::logo }, { ".", theme::logoFont(), TextBlock::Ink::logoDot } },
                                       (float) headerRow.getHeight() } });  // (0.5.1: the header's height, 42)
    // the footer stays in the flipper face in every skin; the bands and the palm rest hold it in their inks
    // (0.6.3, 레네: no personal name on the front) the brand at the left, the account at the right in italics
    const auto footerFont = flipperfonts::get (theme::text::small, skin == theme::Skin::grey ? Weight::semibold : Weight::medium);
    // (0.7.1, 레네) both credits at the left, "© tripper / @arcadiatripper" (the handle slanted; 0.7.2, 레네: a slash, was
    // " · "); the right is the bug report's
    footerText.setLines ({ line (u ("\xc2\xa9 tripper /"), footerFont, TextBlock::Ink::footer, 18.0f) });
    handleText.setLines ({ line ("@arcadiatripper", footerFont, TextBlock::Ink::footer, 18.0f) });
    handleText.setItalic (true);
    reportLink.relabel();

    // (0.7.1, 레네) an icon key's tip: its name and what it does
    undoKey.setTooltip (iconTip ("undo", "back one step"));
    redoKey.setTooltip (iconTip ("redo", "the step undone, again"));
    panicKey.setTooltip (iconTip ("stop all", "every sound stops now"));
    helpKey.setTooltip (iconTip ("help", "on: point at anything to read what it does"));
    gearKey.setTooltip (iconTip ("settings", "audio, MIDI, looks and more"));
    folderKey.setTooltip (iconTip ("open a sample", "pick an audio file to chop"));
    recordKey.setTooltip (iconTip ("record a take", proc.isStandalone() && ! proc.hasSidechain()
                                                        ? "resample output 1 with FX"
                                                        : "record an input or resample output 1 with FX"));
    previewKey.setTooltip (iconTip ("preview", "hold to hear the whole file"));  // (0.7.1)
    soundTab.setText (tr ("chop", "mode"));
    fxTab.setText (tr ("fx", "mode"));
    drumTab.setText (tr ("drum", "mode"));
    tips.watch (soundTab, tr ("Select Chop for this track. The dot marks which mode receives MIDI notes."));
    tips.watch (drumTab, tr ("Select Drum for this track. The dot marks which mode receives MIDI notes."));
    drumScreen.relabel();
    startChoices.relabel();
    relabelFx();
    relabelRecord();
    volumeMeter.setTitle (tr ("volume"));
    levelKnob.setTooltip (tr ("slice volume"));
    volumeMeter.setTooltip (tr ("master volume") + u (" \xc2\xb7 ") + tr ("double-click: 0 dB"));
    tips.watch (volumeMeter, trUtf8 (tipText::volume), true);
    standaloneTempo.setCaption (tr ("tempo"));

    kindCap.setText (tr ("sample is"));
    kindCap.setTip (trUtf8 (tipText::kind));
    loopSeg.setLabels ({ tr ("one-shot"), tr ("loop") });
    tempoCap.setText (tr ("original tempo"));
    tempoCap.setTip (trUtf8 (tipText::tempo));
    tempoField.setCentred (true);
    tempoField.setTip (tr ("Click to type BPM. Drag up or down. Hold Shift for fine adjustment."));

    keyChip.setSizingLines ({ tr ("detected"), tr ("by hand") });
    keyChip.setCentsShown (false);  // (0.6.1: in the chop bar; the cents are in its tooltip)
    tips.watch (keyChip, trUtf8 (tipText::key));

    modeCap.setText (tr ("mode"));
    const auto modeTip = tr ("repitch links pitch and speed. stretch separates them. in grain, hold a slice and switch engines to change its tone.");
    modeCap.setTip (modeTip);
    modeSeg.setLabels ({ tr ("repitch"), tr ("stretch"), tr ("grain") });
    modeSeg.setTooltip (modeTip);
    modeFull.setLabels ({ tr ("repitch"), tr ("stretch"), tr ("grain") });
    modeShort.setLabels ({ tr ("repitch"), tr ("stretch"), tr ("grain") });
    modeShort.setStacked (false);  // always 1 line: repitch | stretch fits comfortably at every width
    engineCap.setText (tr ("engine"));
    engineCap.setTip (trUtf8 (tipText::engine));
    engine.setTooltip (tr ("engine: the machine the sound plays through. Click to pick one and its own settings"));
    plateKey.setTooltip (tr ("engine: click to pick another machine and its settings"));
    // each choice says what it does (0.4.1): black's filters which of the machine's outputs they are, purple's
    // clarities the rate they keep the sample at. The record speed under each (0.5.0; its numbers the same in both
    // languages), its tip in help mode
    // (0.5.1: 33 1/3, 45, 78, with "(normal)" under 33 1/3 and one line of what it does: "normal" alone said nothing of
    // what the other two are)
    const juce::StringArray speeds { u ("33\xe2\x85\x93"), "45", "78" };
    for (MachineOptions* o : { (MachineOptions*) &greyOptions, (MachineOptions*) &blackOptions, (MachineOptions*) &purpleOptions, (MachineOptions*) &cyanOptions })
    {
        // (0.8.0, 레네) no notes under the record speed: what it does shows on hover
        o->setSpeedNotes ({}, {});
        o->speed.setTooltip (u ("33\xe2\x85\x93 ") + "(" + tr ("normal") + ") " + u ("\xc2\xb7 ")
                             + tr ("faster in, played back lower: a grittier top, more sound fits"));
    }
    blackOptions.setMelodyTexts (tr ("melody pitch"), { tr ("exact"), tr ("like 1200"), tr ("1200's range") });
    blackOptions.setStepLines (juce::StringArray { juce::String(), tr ("a little less bright: a fixed filter near 11.6 kHz, a touch softer (output 5)"),
                                                   tr ("a little less dark: a fixed filter near 9.6 kHz, between dark and bright (output 4)"), juce::String() });
    blackOptions.setTexts (tr ("filter"), { tr ("none"), tr ("bright"), tr ("dark"), tr ("moving") },
                           { tr (u ("none: the raw outputs, all the grit up top (the machine's outputs 7\xe2\x80\x93" "8)")),
                             tr ("bright: a high fixed filter near 13 kHz trims only the harsh top (output 6)"),
                             tr ("dark: a lower fixed filter near 8 kHz, warm and round (output 3)"),
                             tr (u ("moving: opens wide on every hit, then closes as the sound rings (outputs 1\xe2\x80\x93" "2)")) },
                           tr ("record speed"), speeds, tr ("drive"), tr (u ("down: grainier \xc2\xb7 up: hotter, hard clip")));
    greyOptions.setTexts ({}, {}, {}, tr ("record speed"), speeds, tr ("drive"), tr (u ("down: grainier \xc2\xb7 up: harder 12-bit crunch")));
    purpleOptions.setTexts (tr ("clarity"), { tr ("clear"), tr ("normal"), tr ("muffled") },
                            { tr ("clear: kept at 32 kHz, bright and crisp"), tr ("normal: kept at 16 kHz, the console's own sound"),
                              tr ("muffled: kept at 8 kHz, as if under a blanket") },
                            tr ("record speed"), speeds, tr ("drive"), tr (u ("down: grainier \xc2\xb7 up: hotter chip clip")));
    cyanOptions.setMelodyTexts (tr ("4-pole filter"), { tr ("open", "filter"), tr ("warm"), tr ("punch"), tr ("dark") });
    cyanOptions.setTexts (tr ("sample rate"), { "44.6 kHz", "29.8 kHz", "22.3 kHz", "11.2 kHz" },
                          { tr ("44.6 kHz: crisp studio workstation punch, wide top end"),
                            tr ("29.8 kHz: classic early-90s sweet spot, glossy mids and weight"),
                            tr ("22.3 kHz: bright glassy aliasing shimmer when pitched down"),
                            tr ("11.2 kHz: crunchy lo-fi chop grit with tight linear edge") },
                          tr ("record speed"), speeds, tr ("drive"), tr (u ("down: thinner \xc2\xb7 up: warm 16-bit preamp punch")));
    for (MachineOptions* o : { (MachineOptions*) &greyOptions, (MachineOptions*) &blackOptions, (MachineOptions*) &purpleOptions, (MachineOptions*) &cyanOptions })
        tips.watch (o->speed, trUtf8 (tipText::recordSpeed));
    tips.watch (blackOptions.melody, trUtf8 (tipText::melodyPitch));
    tips.watch (cyanOptions.filter, tr ("<b>4-pole filter</b> per-voice digital K1/K2 filter: open, warm LP, punch LP+HP, or dark LP"));
    keyKnob.setCaption (tr ("tune"));
    keyFull.setCaption (tr ("tune"));
    keyFolded.setCaption (tr ("tune"));
    tips.watch (pond, trUtf8 (tipText::pond));
    // the pitch knobs: a tip in help mode, and once on this computer a hint that shift moves the cents
    for (auto* k : { &keyKnob, &pitchKnob })
    {
        tips.watch (*k, (k == &keyKnob ? tr ("Tune the whole sample.") : tr ("Pitch offset for the selected slices.")) + "<br>" + trUtf8 (tipText::pitch));
        tips.setHint (*k, trUtf8 (tipText::pitchHint), [] { return ! flipperplug::UserSettings::getBool ("hintPitchShift", false); },
                      [] { flipperplug::UserSettings::setBool ("hintPitchShift", true); });
        k->onFineChange = [] {
            if (! flipperplug::UserSettings::getBool ("hintPitchShift", false))
                flipperplug::UserSettings::setBool ("hintPitchShift", true);
        };
    }
    // (0.7.0) once on this computer: the cells' right-click menu has more
    tips.setHint (drumScreen.hintAnchor(), tr ("right-click a cell for more: its output, its choke group, saving the kit"),
                  [] { return ! flipperplug::UserSettings::getBool ("hintCellMenu", false); },
                  [] { flipperplug::UserSettings::setBool ("hintCellMenu", true); });
    speedKnob.setCaption (tr ("speed"));
    grainRate.setCaption (tr ("LFO rate"));
    grainDepth.setCaption (tr ("depth", "grain"));
    grainPosition.setCaption (tr ("position"));
    grainSize.setCaption (tr ("size"));
    grainDensity.setCaption (tr ("density"));
    auto grainTip = [this] (widgets::Knob& knob, const char* helpText) {
        knob.setTooltip (tr (helpText));
        tips.watch (knob, tr (helpText));
    };
    grainTip (grainRate, "sweep position with a sine wave. 0.25 Hz takes four seconds per cycle.");
    grainTip (grainDepth, "set how far position moves within each slice. zero turns the LFO off.");
    grainTip (grainPosition, "move through each slice while holding a note. reverse reads from the other end.");
    grainTip (grainSize, "short grains sound rough. longer grains preserve more of the note.");
    grainTip (grainDensity, "turn up to overlap more grains for a smoother texture.");
    // (0.7.2, #60) its caption over it, as the play row's other controls ("sample gain": whose gain), the knob its value
    // (레네, after 0.7.2: "숫자만 넣는거어때? -1.3 dB 이렇게", "'전체' 샘플게인이라고 해줘") in the chop bar its value alone, as
    // wide as its widest ("−24.0 dB"), its name in its tip: the whole sample's gain (the slices' own are in the row under)
    gainKnob.setCaption (tr ("gain"));  // (0.7.3: "감도 | 게인" side by side; its whole name in its tip, the help and the MIDI list)
    gainKnob.setTooltip (tr ("whole sample gain") + ": " + tr (u ("drag up or down, double-click for 0 dB; ▶ plays the sample at it")));
    gainCap.setText (tr ("whole sample gain"));
    gainKnob.fitRange();
    normalizeKey.setText ({});
    normalizeKey.setTooltip (tr ("normalize") + ": " + tr ("the whole sample's loudest point from S to E up to 0 dB"));
    tips.watch (gainKnob, tr (u ("<b>whole sample gain</b> the whole sample louder or softer (every pad, scratch and ▶ preview), before the effects; "
                                 "each slice's volume is in the row under. The sampler's only: the drum cells have their own. Drag up or down, double-click: 0 dB")));
    tips.watch (normalizeKey, tr ("<b>normalize</b> sets the gain so the loudest point between S and E reaches 0 dBFS. The sampler's only: a drum cell has its own"));
    drumsCap.setText (tr ("stretch"));
    drumsCap.setTip (trUtf8 (tipText::drums));
    drumsToggle.setText (tr ("crisp"));  // (D1: one name at every width; 0.7.2: what it does, not "drums": the drum tab's word)
    drumsToggle.setTooltip (tr ("crisp: keeps drum hits sharp while stretching (on for beats & drums, off for melodies, chords & vocals)"));
    syncToggle.setText (tr ("DAW tempo"));  // (0.7.1, 레네: one name at every width)
    for (auto* t : { &syncFull, &syncShort, &syncTiny, &drumsFull, &drumsShort })
        t->setCompact (true);
    syncFull.setText (tr ("follow DAW tempo"));
    syncShort.setText (tr ("DAW tempo"));
    syncTiny.setText (tr ("DAW tempo"));  // (0.7.2: the sixth fold's, "DAW / tempo" on two lines; it was "DAW", unused)
    syncTiny.setStacked (true);
    drumsFull.setText (tr ("crisp"));
    drumsShort.setText (tr ("crisp"));
    targetCap.setInline (true);  // the target BPM sits beside the key in the top row
    targetCap.attach (&dawTempoKey);
    tips.watch (dawTempoKey, trUtf8 (tipText::target));
    targetCap.setTip (trUtf8 (tipText::target));
    dawTempoKey.setText (tr ("DAW tempo"));  // concise label matching keep-tempo mode (frees room for sample name)

    labelChopBar();
    chopCap.setTip (trUtf8 (tipText::chop));
    tips.watch (chopSeg, "<b>" + tr ("chop by") + "</b> " + trUtf8 (tipText::chop));  // (0.7.3: the caption gone, the help on the seg)
    slicesKnob.setTooltip (tr ("sensitivity") + ": " + tr ("how strong a hit has to be to start a slice: higher, more slices"));
    reChopKey.setText ({});  // (D3: the sign alone; its name is its tooltip)
    reChopKey.setTooltip (iconTip ("re-chop", "chops again the way the tab shown does"));
    stereoKey.setTooltip (iconTip ("stereo view", "the left and right channels as two lanes"));  // (0.7.1)
    magnetToggle.setText ({});  // (0.7.0, 레네: the sign alone; its name is its tooltip and the MIDI list's)
    magnetToggle.setTooltip (iconTip ("magnet", "markers you move snap to the hits"));
    diceKey.setText ({});  // (D3)
    truncateKey.setText ({});
    truncateKey.setTooltip (tr ("truncate") + ": " + tr ("keeps only S to E"));
    tips.watch (truncateKey, tr ("<b>truncate</b> keeps only S to E: the rest of the sample is cut away (the project and the flip save "
                                 "less). Undo brings it back"));
    diceKey.setTooltip (iconTip ("dice", u ("click: roll \xc2\xb7 drag: how wild")));
    tips.watch (diceKey, trUtf8 (tipText::dice));

    editCap.setText (tr ("apply to"));
    {
        // the shown slice's item as wide as the widest label it can show ("slice 64", "64 slices"), so nothing in the
        // row moves while the pads play and the shown slice changes (0.4.1)
        juce::StringArray shown { tr ("no slices") };
        for (int n = 1; n <= FlipperProcessor::maxSlices; ++n)
        {
            shown.add (tr ("slice %d").replace ("%d", juce::String (n)));
            if (n > 1)
                shown.add (tr ("%d slices").replace ("%d", juce::String (n)));
        }
        editSeg.setSizingLabels ({ shown, {} });
        editFull.setSizingLabels ({ shown, {} });
        editShort.setSizingLabels ({ shown, {} });
        editFull.setLabels ({ shown[1], tr ("all", "drawer") });  // (0.7.2: one word, as shown)
        editShort.setLabels ({ shown[1], tr ("all", "drawer") });
    }
    // (0.7.2, #41) the unit in the caption where the drawer has room (layoutDrawer decides: drawerUnits)
    startKnob.setCaption (tr (drawerUnits ? "start (samples)" : "start"));
    endKnob.setCaption (tr (drawerUnits ? "end (samples)" : "end"));
    tips.watch (startKnob, trUtf8 (tipText::start));
    tips.watch (endKnob, trUtf8 (tipText::end));
    for (auto* k : { &pitchKnob, &pitchFull, &pitchFolded })
        k->setCaption (tr ("pitch"));
    reverseToggle.setText (tr ("reverse"));
    reverseToggle.setDoes (tr ("this slice plays backwards"));
    levelKnob.setCaption (tr ("volume"));
    sliceFilterKnob.setCaption (tr ("filter"));
    sliceFilterKnob.setTooltip (tr ("per-slice 1-knob DJ filter: turn left for low-pass, right for high-pass, double-click to reset"));
    tips.watch (sliceFilterKnob, tr ("<b>filter</b> per-slice 1-knob DJ filter: turn left for low-pass, right for high-pass, double-click to reset to open"));
    attackKnob.setCaption (tr ("fade in"));
    releaseKnob.setCaption (tr ("fade out"));
    skipCap.setTip (trUtf8 (tipText::skip));
    skipToggle.setText (tr ("skip"));
    skipToggle.setDoes (tr ("this slice is left out; the pads after it move up"));

    playAsCap.setText (tr ("play as"));
    playAsCap.setTip (trUtf8 (tipText::playAs));
    playAsSeg.setLabels ({ tr ("pads"), tr ("melody") });  // (0.6.0: two; the fx screen is the header's switch)
    pagesCap.setText (tr ("pages"));
    pagesCap.setTip (trUtf8 (tipText::pages));
    scaleCap.setText (tr ("scale"));
    rootCap.setText (tr ("root"));
    rootCap.setTip (trUtf8 (tipText::root));
    rootValue.setTooltip (tr ("drag up or down, double-click to type"));
    glideKnob.setCaption (tr ("glide"));
    glideKnob.setTooltip (tr ("melody portamento slide time between notes (0 = off)"));
    tips.watch (glideKnob, tr ("<b>glide</b> melody portamento slide time between notes (0 = off)"));
    samplePrevKey.setTooltip (tr ("previous sample in folder"));
    sampleNextKey.setTooltip (tr ("next sample in folder"));
    fxPresetCap.setText (tr ("fx preset"));
    fxPresetKey.setTooltip (tr ("factory and saved FX rack presets (separate from flips and drum kits)"));
    fxPresetPrevKey.setTooltip (tr ("previous FX preset"));
    fxPresetNextKey.setTooltip (tr ("next FX preset"));
    tips.watch (fxPresetKey, tr ("<b>fx preset</b> factory and saved FX rack presets (separate from flips and drum kits)"), true);
    tips.watch (fxPresetPrevKey, tr ("previous FX preset"), true);
    tips.watch (fxPresetNextKey, tr ("next FX preset"), true);
    chopMidiKey.setText (tr ("chop to MIDI"));
    chopMidiKey.setTooltip (tr (u ("drag it onto a DAW track \xc2\xb7 click: save as a file")));
    tips.watch (chopMidiKey, trUtf8 (tipText::chopMidi));
    voicesCap.setText (tr ("voices"));
    voicesCap.setTip (trUtf8 (tipText::voices));
    voicesSeg.setLabels ({ tr ("mono"), tr ("poly") });
    padPlaysCap.setText (tr ("playback"));
    padPlaysCap.setTip (trUtf8 (tipText::padPlays));
    padPlaysSeg.setLabels ({ tr ("hold", "playback"), tr ("trigger", "playback") });

    std::vector<widgets::Dropdown::Item> scales;
    for (int i = 0; i < flipper::keys::numScales; ++i)
        scales.push_back ({ tr (flipper::keys::scale ((flipper::keys::Scale) i).name), {} });
    scaleDropdown.setItems (std::move (scales));

    // the texts that follow the state (engine list, lazy key, slice labels) are set when they differ
    updateTexts();
    resized();
    repaint();
}

juce::String FlipperView::sampleMessage() const
{
    if (proc.isLoading())
        return tr ("loading...");
    if (proc.lastError().isNotEmpty())
        return tr (proc.lastError());
    return tr ("drop a sample here");
}

juce::String FlipperView::sliceCountText() const
{
    const int count = proc.sliceCount();
    if (countShort)
        return juce::String (count) + (count >= proc.sliceCapacity() ? "!" : "");  // (0.6.3: the chop bar's last fold)
    auto t = count == 1 ? tr ("1 slice") : tr ("%d slices").replace ("%d", juce::String (count));
    if (count >= proc.sliceCapacity())
        t += " (" + tr ("max") + ")";
    return t;
}

juce::String FlipperView::editLabel() const
{
    const int count = proc.sliceCount();
    if (count == 0 || proc.sample() == nullptr)
        return tr ("no slices");
    const auto sel = proc.selection();
    if (sel.size() > 1)
        return tr ("%d slices").replace ("%d", juce::String ((int) sel.size()));
    return tr ("slice %d").replace ("%d", juce::String (proc.getSelectedSlice() + 1));
}

// every text that follows the state; each is set only when it changed (setters repaint)
void FlipperView::updateTexts()
{
    using Ink = TextBlock::Ink;
    auto s = proc.sample();
    const auto info = proc.sampleInfo();

    // the flip (" *" = changed since it was saved or opened: a suffix, so a long name's "…" never hides it)
    {
        const auto file = proc.currentFlip();
        const auto name = file != juce::File() ? flipperplug::unicode::nfc (file.getFileNameWithoutExtension()) : tr ("new flip");
        if (presetField.getText() != name)
            presetField.setText (name);
        presetField.setSuffix (file != juce::File() && proc.isFlipChanged() ? " *" : "");
    }
    nightKey.setIcon (night ? theme::Icon::sun : theme::Icon::moon);
    nightKey.setTooltip (night ? iconTip ("day", "light colours") : iconTip ("night", "dark colours"));
    if (proc.isStandalone())
    {
        const auto t = bpmText (std::round (proc.getStandaloneBpm() * 10.0) / 10.0);  // typing starts with all of it
        if (standaloneTempo.getText() != t)
            standaloneTempo.setText (t);
    }

    // the sample's name and facts, or what is happening instead: a load running or failed shows beside the name of
    // the sample that stays loaded (a failed load keeps it), in place of its facts, until the next load
    {
        const bool busy = proc.isLoading(), failed = ! busy && proc.lastError().isNotEmpty();
        const auto ink = failed ? Ink::ink : Ink::soft;  // (0.7.2, #36: a failed load in ink, not red: red is for sound)
        // (0.7.2, #23) the name without its audio file's extension (".wav" ran into the "…": four dots)
        auto shownName = s != nullptr ? s->name : juce::String();
        for (auto* ext : { ".wav", ".wave", ".aif", ".aiff", ".flac", ".mp3", ".ogg", ".m4a" })
            if (shownName.endsWithIgnoreCase (ext) && shownName.length() > (int) std::strlen (ext))
                shownName = shownName.dropLastCharacters ((int) std::strlen (ext));
        sampleName.setTooltip (s != nullptr && s->path.isNotEmpty() ? s->path : juce::String());
        if (s != nullptr)
            sampleName.setLines ({ { { { shownName, semibold (theme::text::small), Ink::ink } }, nameLine },
                                   { { { busy || failed ? sampleMessage()
                                                        : timeText (s->seconds()) + dot + khzText (s->audio.sampleRate),  // (0.7.1: the file's, whichever channels are heard)
                                         medium (theme::text::small), ink } },
                                     factsLine } });
        else
            sampleName.setLines ({ { { { sampleMessage(), medium (theme::text::small), ink } }, factsLine } });
    }

    // the range's key (0.5.0): the background's answer, or the key set by hand, as it sounds with the key knob
    // (and the machine's grid: the engine, its clarity and record speed, the mode, pads or melody)
    if (const auto from = juce::String (proc.keySerial()) + ":" + juce::String (info.key) + ":" + juce::String (info.cents) + ":"
                          + juce::String ((int) i18n::korean()) + ":" + juce::String ((int) (s != nullptr)) + ":"
                          + juce::String ((int) info.machine.kind) + juce::String ((int) info.machine.clarity)
                          + juce::String ((int) info.machine.speed) + juce::String ((int) info.machine.melody) + juce::String ((int) info.mode)
                          + juce::String ((int) proc.isKeysMode());
        from != keyChipSeen)
    {
        keyChipSeen = from;
        const auto k = keyShown();
        keyChip.set (k.line, k.value, k.cents, k.soft);
        keyChip.setTooltip (tr (u ("click: other keys \xc2\xb7 set by hand")) + (k.cents.isNotEmpty() ? dot + k.cents : juce::String()));
    }

    // the tempo it lands on (0.6.1: the knobs' tooltip; none for a one-shot or a loop without a tempo)
    if (landsOn)
    {
        const auto t = landsOn();
        const bool classic = info.mode == flipper::Mode::classic;
        // (0.7.2, #52) the folded key ("+24.50 st") says its value as the rest of the window writes it: "+24 st +50 ct"
        targetCap.setText (classic ? t : juce::String());
        juce::String keyTip = classic ? t : juce::String();
        if (keyKnob.format != nullptr && keyKnob.getPitchText() != keyKnob.getValueText())
            keyTip = keyKnob.getPitchText() + (keyTip.isNotEmpty() ? dot + keyTip : juce::String());
        if (keyKnob.getTooltip() != keyTip)
            keyKnob.setTooltip (keyTip);
        if (speedKnob.getTooltip() != t)
            speedKnob.setTooltip (t);
    }

    // the original tempo: "—" for a one-shot, empty (placeholder) for a loop without one
    {
        const auto t = ! info.loop ? dash : (info.bpm > 0.0 ? bpmText (info.bpm) : juce::String());
        if (tempoField.getText() != t)
            tempoField.setText (t);
        tempoField.setDimmed (! info.loop);
        tempoField.setPlaceholder (dash);
    }

    // the engine list (the same in both modes)
    {
        // (0.6.1) the four names as written, lowercase in both languages and every skin
        std::vector<widgets::Dropdown::Item> items { { "clean", tr ("the sample as it is") },
                                                     { "m60", tr (u ("tight and warm \xc2\xb7 late-80s \xc2\xb7 12-bit \xc2\xb7 40 kHz")), true, false, true,
                                                       &greyOptions },
                                                     { "1200", tr (u ("gritty and dark \xc2\xb7 late-80s \xc2\xb7 12-bit \xc2\xb7 26 kHz")), true, false, false,
                                                       &blackOptions },
                                                     { "e16+", tr (u ("punchy and bright \xc2\xb7 early-90s \xc2\xb7 16-bit \xc2\xb7 30 kHz")), true, false, false,
                                                       &cyanOptions },
                                                     { "spc", tr (u ("soft and muffled \xc2\xb7 early-90s console \xc2\xb7 4-bit \xc2\xb7 32 kHz")), true, false, false,
                                                       &purpleOptions } };
        const auto& now = engine.getItems();
        bool same = now.size() == items.size();
        for (size_t i = 0; same && i < items.size(); ++i)
            same = now[i].name == items[i].name && now[i].description == items[i].description && now[i].enabled == items[i].enabled
                   && now[i].options == items[i].options;
        if (! same)
            engine.setItems (std::move (items));
        // the machines' options take the list's whole width (their lines wrap in it), the same for all four
        const std::initializer_list<MachineOptions*> machines { &greyOptions, &blackOptions, &purpleOptions, &cyanOptions };
        int room = engine.getListRoom();
        for (auto* o : machines)
            room = std::max (room, o->getNeededWidth());
        for (auto* o : machines)
            o->setRoom (room);
    }

    // the chop bar
    {
        const bool running = proc.isLazyChopping();
        lazyKey.setOn (running);
        lazyKey.setGlyph (running ? widgets::Key::Glyph::stop : widgets::Key::Glyph::play);
        const auto t = running ? tr ("finish", "lazy chop") : tr ("start");
        lazyKey.setText (t);
        const auto count = TextBlock::Run { sliceCountText(), semibold (theme::text::small), Ink::ink };
        std::vector<TextBlock::Line> lines { { { count }, hintLine } };
        if (countShort)
        {
            // (0.7.1, 레네: never a bare number) the number under its caption, as a knob's value under its name
            lines = { { { { theme::cased (theme::Role::label, tr ("slices", "count")), theme::labelFont (theme::text::caption, Weight::medium), Ink::soft } }, 12.0f },  // (0.7.2, #46: a caption's face, was semibold)
                      { { count }, hintLine } };
        }
        juce::String howTo;
        if (s != nullptr && help && chopTab != 2)
        {
            // the how-to beside the count when it fits (a lazy chop's always, help or not); otherwise hovering the
            // count shows it as a tip
            const int room = countText.getWidth();  // (0.6.1: the key chip at the bar's end)
            const auto f = medium (theme::text::small);
            std::vector<TextBlock::Line> withHowTo;
            const auto a = tr ("double-click: add or remove a marker"), b = tr ("right-click: skip a slice");
            howTo = a + "<br>" + b;
            withHowTo = { { { count, { dot.trimEnd() + " " + a, f, Ink::soft } }, hintLine }, { { { b, f, Ink::soft } }, hintLine } };
            float widest = 0.0f;
            for (auto& l : withHowTo)
                widest = std::max (widest, lineWidth (l));
            if (widest <= (float) room)
            {
                lines = withHowTo;
                howTo.clear();
            }
        }
        if (s == nullptr)
            lines.clear();  // no sample: no count
        countText.setLines (std::move (lines));
        countCap.setTip (howTo);
        const bool sampler = ! fxLaid && ! drumShown;
        const bool showGuide = s != nullptr && sampler && chopTab == 2;
        if (showGuide)
        {
            const auto shortcuts = lazyShortcuts (false);
            lazyGuide.setLines ({ { { { shortcuts, semibold (theme::text::small), Ink::waveGuide } }, 14.0f } });
            if (lazyHelpKey.getTooltip() != shortcuts)
                lazyHelpKey.setTooltip (shortcuts);
        }
        show (lazyGuide, showGuide && lazyGuide.getIdealWidth() <= lazyGuide.getWidth());
        const bool grid = sampler && chopTab == 1;
        const bool split = proc.chop().splitGrid;
        if (grid && ! split)
        {
            const auto detail = info.loop && info.bpm > 0.0 ? bpmText (info.bpm) + " BPM"
                : tr ("No BPM · %d equal parts").replace ("%d", juce::String (proc.chop().gridPartsWithoutTempo (proc.chop().beats)));
            reChopKey.setTooltip (iconTip ("re-chop", "Keeps locked and skipped slices. Replaces other cuts.") + dot + detail);
        }
        else
            reChopKey.setTooltip (iconTip ("re-chop", "chops again the way the tab shown does"));
        show (divisionKey, grid && ! split);
        show (splitKey, grid && split);
    }

    // the drawer
    {
        const juce::StringArray labels { editLabel(), tr ("all", "drawer") };  // (0.7.2, #15: one word in every skin, not folded)
        if (editSeg.getProperties()["labels"].toString() != labels.joinIntoString ("\n"))
        {
            editSeg.getProperties().set ("labels", labels.joinIntoString ("\n"));
            editSeg.setLabels (labels);
            auto tip = trUtf8 (tipText::edit).replace ("%s", labels[0]);
           #if ! JUCE_MAC
            tip = tip.replace ("<b>cmd</b>", "<b>ctrl</b>").replace ("<b>Cmd</b>", "<b>Ctrl</b>");
           #endif
            editCap.setTip (tip);
        }
    }

    // the play row
    {
        // (0.6.1) only the pages the slices need (1 · 2 · 3 · 4 for up to 64), and the one showing
        juce::StringArray labels;
        const int count = proc.sliceCount();
        const int needed = std::max ({ 1, (count + pads.perPage() - 1) / pads.perPage(), pads.getPage() + 1 });
        for (int i = 0; i < std::min (needed, pads.pageCount()); ++i)
            labels.add (juce::String (i + 1));
        if (pagesSeg.getProperties()["labels"].toString() != labels.joinIntoString (" "))
        {
            pagesSeg.getProperties().set ("labels", labels.joinIntoString (" "));
            pagesSeg.setLabels (labels);
        }
        // (0.7.2, #46) one page: dimmed, nothing to pick (a lone lit "1" read as a toggle that is on)
        if (const bool more = labels.size() > 1; pagesSeg.isEnabled() != more)
            pagesSeg.setEnabled (more);
    }

    // MIDI routing belongs in Help. Tab hover never covers the visualizer.
    show (midiText, help);
    if (help)
    {
        const bool drum = proc.getDrumView(), lazy = ! drum && proc.isLazyChopping();
        const bool melody = ! drum && ! lazy && keysMode();
        const int key = drum ? FlipperProcessor::defaultDrumNote : melody ? proc.getKeysRoot() : proc.getBaseNote();
        const bool ko = i18n::korean();
        auto label = u (drum ? (ko ? "드럼 연주" : "DRUM") : lazy ? (ko ? "레이지 찹" : "LAZY")
                      : melody ? (ko ? "멜로디" : "MELODY") : (ko ? "찹 연주" : "CHOP"));
        juce::String detail = noteName (key) + "  /  MIDI " + juce::String (key);
        if (drum)
            detail = noteName (key) + enDash + noteName (key + 15) + "  /  MIDI 60" + enDash + "75";
        else if (lazy && proc.getLazyMode() == FlipperProcessor::LazyMode::oneKey)
            detail = noteName (key) + dot + noteName (key + 1) + dot + noteName (key + 2) + "  /  MIDI " + juce::String (key) + enDash + juce::String (key + 2);
        else if (melody)
            detail = tr ("slice") + " " + juce::String (proc.keysSlice() + 1) + dot + tr ("root") + " " + detail;
        else if (lazy)
        {
            int last = 0;
            while (last + 1 < proc.sliceCapacity() && proc.lazyPadEnabled (last + 1)) ++last;
            if (last > 0) detail = noteName (key) + enDash + noteName (key + last) + "  /  MIDI " + juce::String (key) + enDash + juce::String (key + last);
        }
        else if (s != nullptr && proc.sliceCount() == 0)
            detail = tr (proc.chop().skippedCount() > 0 ? "no slices, every slice is skipped" : "no slices");
        else if (s != nullptr)
        {
            int index = std::min (proc.sliceCapacity(), proc.sliceCount()) - 1;
            while (index > 0 && proc.noteOfPad (index) > 127) --index;
            const int last = proc.noteOfPad (index);
            if (last > key) detail = noteName (key) + enDash + noteName (last) + "  /  MIDI " + juce::String (key) + enDash + juce::String (last);
        }
        if (! drum && ! melody && ! lazy && proc.getPadWhiteKeys() && proc.sliceCount() > 1)
            detail += dot + tr ("white keys only");
        const auto midi = label + dot + detail;
        midiText.setLines ({ { { { midi, medium (theme::text::small), Ink::footer } }, 18.0f } });  // (0.7.2: the footer's ink, on both screens)
    }
}

void FlipperView::updateEnablement()
{
    const auto info = proc.sampleInfo();
    const double host = proc.hostBpm();
    const bool known = info.loop && info.bpm > 0.0;
    const flipper::PadParams plainSlice;
    const auto whole = flipper::resolve (plainSlice, info, host);  // the sample without any slice's tune
    const bool has = proc.sample() != nullptr;
    const bool sliced = has && proc.sliceCount() > 0;
    const bool lazy = proc.isLazyChopping();

    enable (undoKey, proc.history.canUndo());
    enable (redoKey, proc.history.canRedo());
    enable (speedKnob, ! whole.synced);           // the DAW's tempo sets the speed
    enable (tempoField, has);
    enable (syncToggle, known);                    // only a loop with a tempo can follow the DAW
    enable (dawTempoKey, known && host > 0.0);     // and the DAW's
    // (0.7.1 sweep) the other controls turned off here: why, in their tips while they are off
    {
        FlipperTooltips::setWhyOff (speedKnob, tr ("DAW tempo is on: the DAW's tempo sets the speed. Turn DAW tempo off to set it here."));

        FlipperTooltips::setWhyOff (skipToggle, tr ("one slice at least stays: every slice picked can't be skipped."));
        const auto chopFirst = ! has ? tr ("load a sample first.") : lazy ? tr ("stop the lazy chop first.") : tr ("chop the sample into slices first.");
        FlipperTooltips::setWhyOff (diceKey, chopFirst);
        FlipperTooltips::setWhyOff (chopMidiKey, chopFirst);
        for (auto* c : std::initializer_list<juce::Component*> { &chopSeg, &slicesKnob, &divisionKey, &lazyKey, &reChopKey, &keyChip, &previewKey,
                                                                  &truncateKey, &normalizeKey })
            FlipperTooltips::setWhyOff (*c, tr ("load a sample first."));
    }
    // (0.7.1, 레네) a switch that cannot be used says why, in its tip
    {
        const auto why = ! has ? juce::String()
                         : ! info.loop ? tr ("a one-shot has no tempo to follow the DAW's. Set the sample to loop to turn this on.")
                         : info.bpm <= 0.0 ? tr ("the sample has no tempo yet. Type its BPM to turn this on.")
                                           : juce::String();
        const auto hostWhy = known && host > 0.0 ? tr ("Tune once to %s BPM. Pitch and speed change together.").replace ("%s", bpmText (host))
                             : known ? tr ("the DAW tells no tempo (it may be stopped).") : why;
        if (syncToggle.getTooltip() != why)
            syncToggle.setTooltip (why);
        FlipperTooltips::setWhyOff (dawTempoKey, hostWhy);
        if (dawTempoKey.getTooltip() != hostWhy)
            dawTempoKey.setTooltip (hostWhy);
    }
    for (auto* c : std::initializer_list<juce::Component*> { &chopSeg, &slicesKnob, &divisionKey, &lazyKey })
        enable (*c, has);
    enable (lazyModeKey, ! lazy);
    FlipperTooltips::setWhyOff (lazyModeKey, tr ("stop the lazy chop first."));
    enable (gridModeKey, has && ! lazy);
    enable (splitKey, has && ! lazy);
    enable (reChopKey, has && chopTab != 2);
    enable (previewKey, has && ! lazy);
    enable (normalizeKey, has && ! lazy);
    enable (samplePrevKey, proc.canStepSampleInFolder());
    enable (sampleNextKey, proc.canStepSampleInFolder());
    chopSeg.setItemEnabled (0, ! lazy);  // stop the lazy chop first
    chopSeg.setItemEnabled (1, ! lazy);
    enable (diceKey, proc.canRollDice() || diceKey.isRolling());  // a sample with slices, no lazy chop running
    enable (chopMidiKey, proc.canChopToMidi());                    // the same
    enable (keyChip, has && ! lazy);
    {
        const auto s = proc.sample();
        const auto& c = proc.chop();
        enable (truncateKey, s != nullptr && ! proc.isLazyChopping() && (c.rangeStart > 0 || c.rangeEnd < s->audio.frames()));
    }                                          // a key needs a sample
    for (auto* c : std::initializer_list<juce::Component*> { &editSeg, &startKnob, &endKnob, &pitchKnob, &reverseToggle, &levelKnob,
                                                              &sliceFilterKnob, &attackKnob, &releaseKnob })
        enable (*c, sliced);
    // Echo-specific controls are shown only when in use (layoutFx).
    {
        const int crushMode = juce::roundToInt (proc.apvts.getRawParameterValue ("fx_crush_mode")->load());
        for (auto& item : fxItems)
        {
            using FxTarget = flipperplug::midi::Target;
            if (item.target == FxTarget::fxCrushRate || item.target == FxTarget::fxCrushSmooth || item.target == FxTarget::fxCrushBits)
                enable (*item.control, crushMode != 1);
            if (item.target == FxTarget::fxCrushOutput)
                enable (*item.control, crushMode != 0);
        }
    }
    enable (skipToggle, sliced && ! selectionHoldsEverySlice());  // one slice at least stays
}

// --- layout ------------------------------------------------------------------------------------------------

void FlipperView::resized()
{
    drumScreen.setBounds (0, headerRow.getBottom() + 8, width, footerRow.getY() - 5 - (headerRow.getBottom() + 8));
    startChoices.setBounds (drumScreen.getBounds());
    tips.setBounds (getLocalBounds());
    badges.setBounds (getLocalBounds());
    if (settingsPanel != nullptr)
        settingsPanel->setBounds (getLocalBounds());
    if (reportPanel != nullptr)
        reportPanel->setBounds (getLocalBounds());
    // (0.6.0) the fx screen's waveform: a thin one, the slices' chips under it
    boxFrame.setBounds (fxLaid ? fxWaveBox : waveBox);
    waveform.setBounds (fxLaid ? fxWaveBox.reduced (2, 2) : waveBody);
    layoutHeader();
    // the sound screen's rows (the FX screen hides them: layoutFx)
    if (! fxLaid)
    {
        layoutTopRow();
        layoutChopBar();
        layoutDrawer();
    }
    layoutPlayRow();
    layoutFx();
    layoutRecord();
    layoutSampleName();
    // The m60 palm rest is 3 px taller than the other footer bands.
    const juce::Point<float> footerOffset { 0.0f, skin == theme::Skin::grey ? 1.5f : 0.0f };
    // bottom-left: dot-matrix tripper logo (main screen only; @arcadiatripper stays in settings AboutCard)
    const int logoWidth = (int) std::ceil (tripperlogo::widthFor (TripperFooterLogo::logoHeight) + footerOffset.x) + 2;
    const auto logoBounds = footerRow.withWidth (logoWidth);
    footerLogo.setBounds (logoBounds);
    footerLogo.offset = footerOffset;
    footerLogo.setOnDarkDeck (fxLaid);
    footerText.setBounds (logoBounds);
    footerText.setOffset (footerOffset);
    handleText.setBounds (logoBounds.withWidth (0).withX (logoBounds.getRight()));
    handleText.setOffset ({ 0.0f, footerOffset.y });
    // the right: the bug report (0.7.1), the plate and the MIDI range left of it
    const int reportWidth = reportLink.getIdealWidth();
    reportLink.setBounds (footerRow.withLeft (footerRow.getRight() - (int) std::ceil (footerOffset.x) - reportWidth).withWidth (reportWidth));
    reportLink.setOffset ({ 0.0f, footerOffset.y });
    reportLink.setOnDarkDeck (fxLaid);
    footerRight = reportLink.getX();
    const int midiWidth = midiText.getIdealWidth() + 2;
    midiText.setBounds (footerRow.withLeft (footerRight - 12 - midiWidth).withWidth (midiWidth));
    midiText.setOnDarkDeck (fxLaid);
    // (0.6.1) the skin's plate opens the engine list (help on: the MIDI range is there instead)
    const auto plate = plateBounds();
    plateKey.setBounds (plate.getSmallestIntegerContainer());
    show (plateKey, ! plate.isEmpty() && ! help);  // (0.7.2: on the fx screen too: one footer)
    updateUpdates();  // (0.6.3: the dot sits by the logo)
    laidOut = layoutKey();
}

void FlipperView::layoutHeader()
{
    using namespace widgets;
    // Reserve the same cells for both languages, including the longest engine name.
    constexpr int gap = 6, keyGap = 4, key = 28;
    constexpr int chopW = 46, drumW = 46, fxW = 28, engineW = 82;
    volumeMeter.setCompact (true);
    RowLayout right (headerRow, gap, true);
    right.spacer()
        .add (volumeMeter, volumeMeter.getIdealWidth(), volumeMeter.getIdealHeight())
        .space (keyGap - gap)
        .add (helpKey, key, size::control)
        .space (keyGap - gap)
        .add (gearKey, key, size::control)
        .space (keyGap - gap)
        .add (nightKey, key, size::control)
        .space (keyGap - gap)
        .add (panicKey, key, size::control);
    right.apply();
    RowLayout left (headerRow, gap, true);
    left.add (logo, logo.getIdealWidth() + 1, headerRow.getHeight())
        .space (4)
        .add (undoKey, key, size::control)
        .space (keyGap - gap)
        .add (redoKey, key, size::control)
        .add (presetField, 116, size::control)
        .add (soundTab, chopW, size::control)
        .space (-gap)
        .add (drumTab, drumW, size::control)
        .space (-gap)
        .add (fxTab, fxW, size::control)
        .add (engine, engineW, size::control);
    int x = left.apply() + gap;
    theme::tipAvoid = logo.getBounds().toFloat();  // (0.7.2, #48: a help bubble never covers the logo)
    const int top = headerRow.getCentreY() - size::control / 2;
    if (proc.isStandalone())
    {
        constexpr int w = 54;
        standaloneTempo.setBounds (x, top, w, size::control);
        x += w + gap;
    }
    pond.setBounds (x, top, std::max (0, volumeMeter.getX() - gap - x), size::control);  // (0.6.4: all the room between, 레네)
}

void FlipperView::layoutSampleName()
{
    const auto area = waveform.sampleTitleArea (std::min (720, sampleName.getIdealWidth()));
    show (sampleName, ! fxLaid && ! lazyGuide.isVisible() && ! area.isEmpty());
    if (! area.isEmpty())
        sampleName.setBounds (area);
}

void FlipperView::layoutTopRow()
{
    using namespace widgets;
    // Fixed zero-jump slot geometry across 924 px: changing BPM digits (85.39 <-> 170.78),
    // switching repitch <-> stretch, or stepping samples NEVER moves neighboring controls or wraps buttons to 2 lines!
    const auto mode = proc.sampleInfo().mode;
    const bool classic = mode == flipper::Mode::classic;
    const bool grain = mode == flipper::Mode::grain;
    const int x0 = topRow.getX();
    const int cy = topRow.getCentreY();
    auto place = [x0, cy] (juce::Component& c, int rx, int w, int h) {
        c.setBounds (x0 + rx, cy - h / 2, w, h);
    };

    loopSeg.setTight (true);
    modeSeg.setTight (true);
    modeSeg.setLabels ({ tr ("repitch"), tr ("stretch"), tr ("grain") });
    modeSeg.setStacked (false);
    drumsToggle.setCompact (true);
    drumsToggle.setText (tr ("crisp"));
    syncToggle.setCompact (true);
    syncToggle.setText (tr ("DAW tempo"));
    syncToggle.setStacked (false);
    keyKnob.format = keyFolded.format;
    keyKnob.fitRange();
    topFolds = 0;

    place (folderKey, 0, size::iconKey, size::compact);
    place (recordKey, 39, 32, size::compact);
    place (samplePrevKey, 74, 27, size::compact);
    place (sampleNextKey, 104, 27, size::compact);
    // Fixed landmarks across the three playback modes and both languages.
    modeSeg.setFill (true);
    place (modeSeg, 136, 172, modeSeg.getIdealHeight());
    tempoField.setCaption ("BPM");
    tempoField.setSuffix ("");
    tempoField.setSizingText ("199.99");
    place (tempoField, 314, 76, size::compact);
    place (keyKnob, 393, 97, keyKnob.getIdealHeight());

    // Keep the modulation pair together immediately after the three grain controls.
    place (grainPosition, 493, 79, grainPosition.getIdealHeight());
    place (grainSize, 575, 88, grainSize.getIdealHeight());
    place (grainDensity, 666, 84, grainDensity.getIdealHeight());
    place (grainRate, 753, 88, grainRate.getIdealHeight());
    place (grainDepth, 844, 80, grainDepth.getIdealHeight());
    for (auto* k : { &grainPosition, &grainSize, &grainDensity, &grainRate, &grainDepth }) show (*k, ! fxLaid && grain);

    // In Grain the tempo menu still offers one-shot and loop.
    loopSeg.setFill (true);
    place (loopSeg, 498, 124, loopSeg.getIdealHeight());
    show (loopSeg, ! fxLaid && ! grain);
    place (speedKnob, 631, 90, speedKnob.getIdealHeight());
    place (drumsToggle, 727, 81, size::compact);
    place (targetCap, 633, 108, size::caption);
    place (syncToggle, 815, 109, size::compact);
    dawTempoKey.setBounds (syncToggle.getBounds());

    show (samplePrevKey, ! fxLaid);
    show (sampleNextKey, ! fxLaid);
    for (auto* c : std::initializer_list<juce::Component*> { &speedKnob, &drumsToggle, &syncToggle })
        show (*c, ! fxLaid && ! classic && ! grain);
    show (targetCap, ! fxLaid && classic);
    show (dawTempoKey, ! fxLaid && classic);

    // Keep captions attached to their controls for Help (?) tips
    const std::pair<Caption*, juce::Component*> caps[] { { &kindCap, &loopSeg }, { &tempoCap, &tempoField }, { &modeCap, &modeSeg },
                                                         { &engineCap, &engine }, { &drumsCap, &drumsToggle } };
    for (auto [cap, control] : caps)
    {
        cap->attach (control);
        cap->setBounds (control->getX(), control->getY(), 0, 0);
    }
}

void FlipperView::layoutChopBar()
{
    using namespace widgets;
    // Fixed 3-zone zero-jump architecture across 896 px:
    //   Zone A (0..154):   auto | grid | lazy (always tight, never resizes!)
    //   Zone B (160..346): mode-specific slot (sensitivity / 1/16..bar / start-stop)
    //   Zone C (352..896): permanent whole-sample tools (gain, 6 icons, stereo, slices, detected key — NEVER vanish!)
    diceKey.setText ({});
    diceKey.setTooltip (iconTip ("dice", u ("click: roll \xc2\xb7 drag: how wild")));
    reChopKey.setText ({});
    reChopKey.setGlyph (widgets::Key::Glyph::rechop);

    const bool wasShort = countShort;
    countShort = true;
    stereoFolded = true;
    countHidden = false;
    chopGap = theme::space::group;
    chopFold = 5;
    chopSeg.setTight (true);
    chopSeg.setFill (true);
    for (auto* pick : { &gridModeKey, &divisionKey, &splitKey, &lazyModeKey })
        pick->setTight (true);
    channelKey.setTight (true);
    if (! wasShort)
        countText.setLines ({});

    layoutChopBarOnce();
    show (countText, ! fxLaid);
    countText.setTooltip (tr ("how many slices"));
}

// (0.7.4) the slice's colour dot and what it draws round it: black's LED glows 4 px out, past the 2 px its repaint
// took (the old colour's glow stayed there, 33 of 255 off, until a whole repaint)
juce::Rectangle<int> FlipperView::colourDotArea() const
{
    return colourDot.getSmallestIntegerContainer().expanded (6);
}

// (after 0.7.3) the flipper folder: picked in a folder chooser, then set (setFlipperFolder)
void FlipperView::chooseFlipperFolder()
{
    folderChooser = std::make_unique<juce::FileChooser> (tr ("the flipper folder"), flipperplug::folder::chosen().getParentDirectory());
    juce::Component::SafePointer<FlipperView> safe (this);
    folderChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [safe] (const juce::FileChooser& fc) {
        if (safe != nullptr && fc.getResult() != juce::File())
            safe->setFlipperFolder (fc.getResult());
    });
}

// the setting changed at once; what the old folder holds moves only when the person says so (never silently): a card
// asks, then says if a file could not move (it and the rest stay where they were)
void FlipperView::setFlipperFolder (const juce::File& to)
{
    namespace fo = flipperplug::folder;
    const auto from = fo::inUse();
    fo::choose (to);
    if (settingsPanel != nullptr)
        showSettingsMenu();  // (its row: the new path)
    const auto dest = fo::inUse();
    const int n = from != dest ? fo::countFiles (from) : 0;
    if (n <= 0)
        return;
    // (Escape or a click outside: leave them, the safe answer)
    SheetDialog::show (*this, { {}, tr ("move the %d files from the old folder to the new one?").replace ("%d", juce::String (n)), { tr ("move"), tr ("leave them") }, true },
                       [safe = juce::Component::SafePointer<FlipperView> (this), from, dest, n] (int b) {
        if (safe == nullptr || b != 1)
            return;
        const auto r = fo::moveContents (from, dest);
        if (r.failed.isEmpty())
            return;
        // (a failure: what moved, and which file did not; nothing is lost: it and the rest are where they were)
        SheetDialog::show (*safe, { {}, tr ("%1 of %2 moved. %3 could not move: it and the rest stay in the old folder.")
                                            .replace ("%1", juce::String (r.moved)).replace ("%2", juce::String (n)).replace ("%3", juce::File (r.failed).getFileName()), { tr ("ok") } });
    });
}

// the chop bar's words in the language now (layoutChopBar measures it in both)
void FlipperView::labelChopBar()
{
    chopCap.setText (tr ("chop by"));
    chopSeg.setLabels ({ tr ("auto"), tr ("grid"), tr ("lazy") });
    slicesKnob.setCaption (tr ("sensitivity"));  // (0.7.3, 레네: "슬라이스 개수를 감도로": it sets how strong a hit cuts)
    gridModeKey.setItems ({ { tr ("beat", "grid mode"), tr ("slice at note intervals") }, { tr ("split"), tr ("divide the range equally") } });
    const auto gridInfo = proc.sampleInfo();
    gridHasTempo = gridInfo.loop && gridInfo.bpm > 0.0;
    const juce::StringArray notes { "1/16", "1/8", "1/4", "1/2", tr ("bar") };
    std::vector<widgets::Dropdown::Item> intervals;
    for (size_t i = 0; i < divisionBeats.size(); ++i)
    {
        const auto parts = juce::String (proc.chop().gridPartsWithoutTempo (divisionBeats[i]));
        intervals.push_back ({ notes[(int) i], gridHasTempo ? juce::String() : tr ("No BPM · %d equal parts").replace ("%d", parts) });
    }
    divisionKey.setItems (std::move (intervals));
    std::vector<widgets::Dropdown::Item> counts;
    for (const int count : splitCounts)
        if (count <= proc.sliceCapacity())
            counts.push_back ({ tr ("%d slices").replace ("%d", juce::String (count)), {} });
    splitKey.setItems (std::move (counts));
    lazyModeKey.setItems ({ { tr ("one-key"), tr ("one key cuts; two keys replay and undo") },
                            { tr ("classic"), tr ("cut in order, replay individual slices") } });
    keyChip.setSizingLines ({ tr ("detected"), tr ("by hand") });
    melodyEnvelopeKey.setText ("ADSR");
    melodyEnvelopeKey.setTooltip (tr ("melody envelope"));
    melodyEnvelopePanel->relabel();
}

juce::String FlipperView::lazyShortcuts (bool detailed) const
{
    auto text = proc.getLazyMode() == FlipperProcessor::LazyMode::oneKey
                  ? (detailed ? tr ("arm with Start. %1 starts and cuts. %2 plays from the last cut. %3 removes the last cut and plays from the previous one. Finish keeps your slices.")
                              : tr ("%1 start / cut   |   %2 replay   |   %3 undo cut"))
                  : (detailed ? tr ("Press Start, then %1 to play. Cut with %2, %3 and the next pads in order. Earlier pads play one slice each. Replay the last pad to resume cutting. Finish keeps your slices.")
                              : tr ("%1 start   |   next pad cuts   |   earlier pads play one slice"));
    if (! detailed && proc.getLazyMode() == FlipperProcessor::LazyMode::classic && proc.isLazyChopping())
    {
        if (proc.lazyNextSlice() == 1 && proc.chop().sliceCount() == 1)
            text = tr ("%1 start / restart   |   %2 first cut");
    }
    for (int pad = 0; pad < 3; ++pad)
    {
        const int note = proc.lazyNoteOfPad (pad);
        text = text.replace ("%" + juce::String (pad + 1), note <= 127 ? juce::MidiMessage::getMidiNoteName (note, true, true, 3)
                                                                        : tr ("pad %d").replace ("%d", juce::String (pad + 1)));
    }
    return text;
}

bool FlipperView::layoutChopBarOnce()
{
    using namespace widgets;
    const int x0 = chopBar.getX();
    const int cy = chopBar.getCentreY();
    auto place = [x0, cy] (juce::Component& c, int rx, int w, int h) {
        c.setBounds (x0 + rx, cy - h / 2, w, h);
    };

    // Zone A (0..154): auto | grid | lazy (constant width across every tab)
    place (chopSeg, 2, 152, chopSeg.getIdealHeight());
    show (chopCap, false);
    chopCap.setBounds ({});
    chopSeg.setTooltip (tr ("chop by") + ": " + tr ("auto") + " / " + tr ("grid") + " / " + tr ("lazy"));

    // Zone B (160..346, 186 px): mode-specific slot
    place (slicesKnob, 160, std::min (186, slicesKnob.getIdealWidth()), slicesKnob.getIdealHeight());
    place (gridModeKey, 160, 82, size::compact);
    place (divisionKey, 248, 98, size::compact);
    place (splitKey, 248, 98, size::compact);
    place (lazyModeKey, 160, 82, size::compact);
    place (lazyKey, 248, 64, size::compact);
    place (lazyHelpKey, 316, 30, size::compact);
    const auto guideRow = waveBody.reduced (12, 0).removeFromTop (25);
    lazyGuide.setBounds (guideRow.reduced (98, 0));
    lazyGuide.toFront (false);

    // Zone C (352..896): permanent whole-sample tools (ALWAYS visible & anchored in every chop mode!)
    place (gainKnob, 352, 94, gainKnob.getIdealHeight());
    place (reChopKey, 449, 30, size::compact);
    place (diceKey, 482, 30, size::compact);
    place (previewKey, 515, 30, size::compact);
    place (truncateKey, 548, 30, size::compact);
    place (normalizeKey, 581, 30, size::compact);
    place (magnetToggle, 614, 30, size::compact);
    place (channelKey, 647, 86, size::compact);

    countText.setBounds (x0 + 737, chopBar.getY(), 43, chopBar.getHeight());
    countCap.setBounds (countText.getRight(), countText.getY(), 0, 0);

    keyChip.setCompact (true);
    const int chipH = keyChip.getIdealHeight();
    keyChip.setBounds (x0 + 784, cy - chipH / 2, 112, chipH);

    show (slicesKnob, ! fxLaid && chopTab == 0);
    show (gridModeKey, ! fxLaid && chopTab == 1);
    show (lazyModeKey, ! fxLaid && chopTab == 2);
    show (lazyHelpKey, ! fxLaid && chopTab == 2);
    show (lazyKey, ! fxLaid && chopTab == 2);
    show (gainKnob, ! fxLaid);
    show (reChopKey, ! fxLaid);
    show (diceKey, ! fxLaid);
    show (previewKey, ! fxLaid);
    show (truncateKey, ! fxLaid);
    show (normalizeKey, ! fxLaid);
    show (magnetToggle, ! fxLaid);
    show (stereoKey, false);  // stereo view lives cleanly in channelKey menu (zero layout jump)
    show (channelKey, ! fxLaid);
    show (keyChip, ! fxLaid);
    show (gainCap, false);
    return true;
}

void FlipperView::layoutDrawer()
{
    using namespace widgets;
    // every control centred on the drawer's middle line, "apply to" left of its control (the chop bar's way); start
    // and end (0.5.0) after it, as in the mock. Where that leaves less than 8 px between the controls (a skin's wider
    // words, Korean), the row folds, as little as it has to, in this order:
    //   1  "apply to" goes into the seg's tip (as "this slice" went into skip's, 0.4.1): always, 0.7.2
    //   2  (gone, 0.7.2: the seg reads "all" in every skin and width; a word that changed with the skin read as
    //      another control, and the help named one not on the screen)
    //   3  reverse and skip stand one over the other at the row's end
    //   4  pitch shows its cents as hundredths of a semitone, on its one line ("+3.20"; 0.6.1: no second line, the
    //      drawer is one 38 px row in every skin)
    // Each fold is decided from widths that never change with the values (the knobs fit their ranges), so the row
    // stays put while it plays.
    const auto area = drawerContent.withTrimmedLeft ((int) colourDot.getWidth() + 8);
    // (0.7.1, 레네) left-aligned in even columns: start and end one width, volume and the fades one width (pitch at least
    // that: its cents need more), each the widest of its kind (the dials evenly spaced, the row still for any value),
    // then reverse and skip as two icon keys; the
    // spare room at the right end. Folds as little as it has to: "apply to" into the seg's tip, "all slices" as "all",
    // pitch's cents as hundredths on its one line
    constexpr int foldsThereAre = 3;
    auto fieldWidth = [&] { return std::max (startKnob.getIdealWidth(), endKnob.getIdealWidth()); };
    auto pitchWidth = [&] (int f) { return (f >= 3 ? pitchFolded : pitchFull).getIdealWidth(); };
    auto baseWidthAt = [&] (int f) {
        const int field = fieldWidth();
        return editShort.getIdealWidth() + (f >= 1 ? 0 : editCap.getIdealWidth() + 7) + 2 * field
               + pitchWidth (f) + levelKnob.getIdealWidth() + sliceFilterKnob.getIdealWidth()
               + attackKnob.getIdealWidth() + releaseKnob.getIdealWidth()
               + reverseToggle.getIdealWidth() + skipToggle.getIdealWidth();
    };
    auto widthAt = [&] (int f, int g) { return baseWidthAt (f) + 9 * g; };
    auto captions = [this] (bool units) {
        startKnob.setCaption (tr (units ? "start (samples)" : "start"));
        endKnob.setCaption (tr (units ? "end (samples)" : "end"));
    };
    // Keep the sample unit visible before giving extra width to the pitch readout.
    captions (true);
    int f = 1;
    while (f < foldsThereAre && widthAt (f, 6) > area.getWidth())
        ++f;
    drawerUnits = widthAt (f, 6) <= area.getWidth();
    if (! drawerUnits)
        captions (false);
    if (f != drawerFolds)
    {
        drawerFolds = f;
        applyDrawerFolds();
    }
    const int field = fieldWidth();
    const int availGap = (area.getWidth() - baseWidthAt (f)) / 9;
    const int gap = juce::jlimit (4, 8, availGap);

    RowLayout row (area, gap, true);
    if (f == 0)
        row.add (editCap, editSeg, editSeg.getIdealWidth(), editSeg.getIdealHeight());
    else
        row.add (editSeg, editSeg.getIdealWidth(), editSeg.getIdealHeight());
    row.add (startKnob, field, startKnob.getIdealHeight())
        .add (endKnob, field, endKnob.getIdealHeight())
        .add (pitchKnob, pitchWidth (f), pitchKnob.getIdealHeight())
        .add (levelKnob, levelKnob.getIdealWidth(), levelKnob.getIdealHeight())
        .add (sliceFilterKnob, sliceFilterKnob.getIdealWidth(), sliceFilterKnob.getIdealHeight())
        .add (attackKnob, attackKnob.getIdealWidth(), attackKnob.getIdealHeight())
        .add (releaseKnob, releaseKnob.getIdealWidth(), releaseKnob.getIdealHeight())
        .add (reverseToggle, reverseToggle.getIdealWidth(), size::compact)
        .add (skipToggle, skipToggle.getIdealWidth(), size::compact);
    row.apply();
    show (editCap, f == 0);
    show (switchSlot, false);
    if (f > 0)
    {
        editCap.attach (&editSeg);  // its tip shows over the seg
        editCap.setBounds (editSeg.getX(), editSeg.getY(), 0, 0);
    }
    skipCap.setBounds (skipToggle.getRight(), skipToggle.getY(), 0, 0);  // its tip shows over the key
}

// the folds' looks: the seg's short "all" (the second), pitch's cents on their own line (the fourth)
void FlipperView::applyDrawerFolds()
{
    if (drawerFolds >= 3)
    {
        pitchKnob.format = hundredthsShort;  // (0.6.1: one line, "+3.20")
        pitchKnob.underLine = nullptr;
        pitchKnob.fitRange();
    }
    else
    {
        pitchKnob.format = nullptr;
        pitchKnob.underLine = nullptr;
        pitchKnob.fitRange();
    }
    editSeg.getProperties().remove ("labels");  // updateTexts sets them again
    updateTexts();
}

void FlipperView::layoutPlayRow()
{
    using namespace widgets;
    // Keep the controls the same size in both modes. Only melody reserves space for ADSR.
    const bool keys = keysMode();
    for (auto* s : { &playAsSeg, &pagesSeg, &voicesSeg, &padPlaysSeg })
        s->setTight (true);
    for (auto* s : { &playAsSeg, &voicesSeg, &padPlaysSeg })
        s->setFill (true);
    chopMidiKey.setCompact (false);

    const int x0 = playRow.getX();
    const int ctrlY = playRow.getBottom() - size::control;
    auto placeGroup = [x0, ctrlY] (Caption& cap, juce::Component& c, int rx, int w, int h) {
        c.setBounds (x0 + rx, ctrlY + (size::control - h) / 2, w, h);
        cap.attach (&c);
        cap.setBounds (c.getX(), c.getY() - size::caption, std::max (w, cap.getIdealWidth()), size::caption);
    };

    // 0..132 (132 px): play as (pads | melody) — fixed width, zero jump!
    placeGroup (playAsCap, playAsSeg, 0, 132, playAsSeg.getIdealHeight());

    // 142..462 (320 px): mode-specific center slot (pads: pages | melody: scale + root + glide)
    placeGroup (pagesCap, pagesSeg, 142, std::min (220, pagesSeg.getIdealWidth()), pagesSeg.getIdealHeight());
    placeGroup (scaleCap, scaleDropdown, 142, 118, size::segCompact);
    placeGroup (rootCap, rootValue, 268, 94, size::segCompact);
    glideKnob.setBounds (x0 + 370, ctrlY + (size::control - glideKnob.getIdealHeight()) / 2, 92, glideKnob.getIdealHeight());

    // Anchor the whole group to the right edge so pads don't leave a hole where ADSR was.
    constexpr int envWidth = 68, envGap = 6, playbackWidth = 122, voicesWidth = 112;
    const int playbackX = playRow.getWidth() - playbackWidth - (keys ? envWidth + envGap : 0);
    const int voicesX = playbackX - 10 - voicesWidth;
    const int midiW = std::min (128, chopMidiKey.getFullWidth());
    chopMidiKey.setBounds (x0 + voicesX - 134, ctrlY + (size::control - chopMidiKey.getIdealHeight()) / 2, midiW, chopMidiKey.getIdealHeight());
    placeGroup (voicesCap, voicesSeg, voicesX, voicesWidth, voicesSeg.getIdealHeight());
    placeGroup (padPlaysCap, padPlaysSeg, playbackX, playbackWidth, padPlaysSeg.getIdealHeight());

    const bool showEnvelope = keys && ! fxLaid && ! drumShown;
    if (showEnvelope)
    {
        const auto keyArea = juce::Rectangle<int> (playRow.getRight() - envWidth, ctrlY, envWidth, size::control);
        melodyEnvelopeKey.setBounds (keyArea.withSizeKeepingCentre (envWidth, size::compact));
        const int width = 374, height = 92;
        melodyEnvelopePanel->setBounds (keyArea.getRight() - width, playRow.getY() - height - 2, width, height);
    }
    show (melodyEnvelopeKey, showEnvelope);

    show (chopMidiKey, ! fxLaid);
    for (auto* c : std::initializer_list<juce::Component*> { &pagesCap, &pagesSeg })
        show (*c, ! fxLaid && ! keys);
    for (auto* c : std::initializer_list<juce::Component*> { &scaleCap, &scaleDropdown, &rootCap, &rootValue, &glideKnob })
        show (*c, ! fxLaid && keys);
    if (! rootValue.isVisible())
        rootValue.cancelInteraction();
}

juce::String FlipperView::layoutKey() const
{
    // everything a row's layout depends on: the controls' sizes (texts, language) and what is showing
    juce::String k;
    k << (int) i18n::korean() << (int) skin << chopTab << (int) keysMode() << (int) proc.sampleInfo().mode << (int) help
      << (int) proc.isStandalone() << soundingEngine() << (int) (proc.sample() != nullptr) << (int) proc.canStepSampleInFolder() << ':';  // (the plate's words: the sounding engine's)
    auto w = [&k] (int v) { k << v << ','; };
    // the FX screen (0.5.0): which screen, the slot shown, where the fx pads are, its controls' widths
    k << (int) fxLaid << fxSlotShown << (int) proc.getFxTwoRows() << (int) (proc.apvts.getRawParameterValue ("fx_echo_sync")->load() >= 0.5f)
      << (proc.apvts.getRawParameterValue ("fx_echo_chip")->load() >= 0.5f ? 3 : juce::roundToInt (proc.apvts.getRawParameterValue ("fx_echo_mode")->load())) << ':';
    for (int o : proc.getFxOrder())  // (0.6.0: the rack's order places the tiles)
        k << o;
    if (fxLaid)
    {
        for (auto& item : fxItems)
            if (item.slot == fxSlotShown)
            {
                if (auto* kn = dynamic_cast<widgets::Knob*> (item.control.get()))
                    w (kn->getIdealWidth());
                else if (auto* sg = dynamic_cast<widgets::Seg*> (item.control.get()))
                    w (sg->getIdealWidth());
                else if (auto* tg = dynamic_cast<widgets::Toggle*> (item.control.get()))
                    w (tg->getIdealWidth());
            }
        w (fxTitle.getIdealWidth());
        w (fxPadsTitle.getIdealWidth());
        w (fxPressSeg.getIdealWidth());
        w (fxKicksSeg.getIdealWidth());
        w (fxRowsSeg.getIdealWidth());
        w (fxNotesField.getIdealWidth());
        w (fxListenToggle.getIdealWidth());
        for (auto* c : { &fxPressCap, &fxKicksCap, &fxRowsCap, &fxNotesCap })
            w (c->getIdealWidth());
        // the record row
        w (recordTitle.getIdealWidth());
        w (faderTitle.getIdealWidth());
        w (recPlayKey.getIdealWidth());
        w (recStopKey.getIdealWidth());
        w (recDawToggle.getIdealWidth());
        for (auto* knob : { &recStopKnob, &recStartKnob, &recCurveKnob })
            w (knob->getIdealWidth());
    }
    w (logo.getIdealWidth());
    w (soundTab.getIdealWidth());
    w (fxTab.getIdealWidth());
    w (volumeMeter.getIdealWidth());
    w (standaloneTempo.getIdealWidth());
    w (loopSeg.getIdealWidth());
    w (tempoField.getIdealWidth());
    w (keyChip.getIdealWidth());
    w (modeSeg.getIdealWidth());
    w (engine.getIdealWidth());
    w (keyKnob.getIdealWidth());
    w (keyKnob.getIdealHeight());
    w (speedKnob.getIdealWidth());
    w (speedKnob.getIdealHeight());
    w (drumsToggle.getIdealWidth());
    w (syncToggle.getIdealWidth());
    w (dawTempoKey.getIdealWidth());
    w (chopSeg.getIdealWidth());
    w (slicesKnob.getIdealWidth());
    w (proc.chop().splitGrid ? 1 : 0);
    w (lazyKey.getIdealWidth());
    w (reChopKey.getIdealWidth());
    w (magnetToggle.getIdealWidth());
    w (diceKey.getIdealWidth());
    w (truncateKey.getIdealWidth());
    w (editSeg.getIdealWidth());
    w (editCap.getIdealWidth());
    w (startKnob.getIdealWidth());
    w (endKnob.getIdealWidth());
    w (pitchKnob.getIdealWidth());
    w (pitchKnob.getIdealHeight());
    w (pitchFull.getIdealWidth());
    w (pitchFolded.getIdealWidth());
    w (editFull.getIdealWidth());
    w (editShort.getIdealWidth());
    w (reverseToggle.getIdealWidth());
    w (levelKnob.getIdealWidth());
    w (sliceFilterKnob.getIdealWidth());
    w (attackKnob.getIdealWidth());
    w (releaseKnob.getIdealWidth());
    w (skipToggle.getIdealWidth());
    w (playAsSeg.getIdealWidth());
    w (pagesSeg.getIdealWidth());
    w (scaleDropdown.getIdealWidth());
    w (glideKnob.getIdealWidth());
    w (fxPresetKey.getIdealWidth());
    w (chopMidiKey.getIdealWidth());
    w (gainKnob.getIdealWidth());
    w (normalizeKey.getIdealWidth());
    w (voicesSeg.getIdealWidth());
    w (padPlaysSeg.getIdealWidth());
    w (midiText.getIdealWidth());
    return k;
}

// --- state -------------------------------------------------------------------------------------------------

void FlipperView::showChopTab (int tab)
{
    if (proc.isLazyChopping() && tab != 2)
        return;  // stop it first
    chopTab = juce::jlimit (0, 2, tab);
    proc.setChopTab (chopTab);
    refresh();
    repaint (waveBox);
}

void FlipperView::setPadsPerPage (int n)
{
    proc.setPadsPerPage (n);
    pads.showSlice (proc.getSelectedSlice());
    refresh();
    pads.repaint();
}

void FlipperView::setHelp (bool on)
{
    help = on;
    helpKey.setOn (on);
    tips.setHelp (on);
    tooltips.setSuppressed (on);
    iconTips.setSuppressed (on);
    refresh();
}

void FlipperView::selectSlice (int slice, juce::ModifierKeys mods)
{
    if (slice < 0 || slice >= FlipperProcessor::maxSlices)
        return;
    const bool add = mods.isShiftDown() || mods.isCommandDown();
    if (mods.isShiftDown())
        proc.selectRange (slice);
    else
        proc.setSelectedSlice (slice, add);
    if (! add)
    {
        pads.showSlice (slice);
        if (! proc.recordStatus().scratching)
            proc.putSliceOnRecord (slice);
        if (keysMode() && proc.keysSlice() != slice)
            setParamWithGesture ("keys_pad", (float) (slice + 1));  // melody plays the selected slice
    }
    refresh();
}

juce::Colour FlipperView::colourOf (int slice) const
{
    return colours[(size_t) juce::jlimit (0, FlipperProcessor::maxSlices - 1, slice)];
}

void FlipperView::updateColours()
{
    // the brightness is worked out (and cached) by the processor for each sample and set of slice frames
    const auto s = proc.sample();
    const int mode = proc.getPadColours();
    if (coloursValid && proc.chopRevision() == coloursRevision && s.get() == coloursSample && mode == coloursMode && skin == coloursSkin)
        return;
    coloursValid = true;
    coloursSkin = skin;
    coloursRevision = proc.chopRevision();
    coloursSample = s.get();
    coloursMode = mode;
    const auto m = mode == 1 ? theme::PadColours::sixteen : theme::PadColours::sound;
    for (int k = 0; k < FlipperProcessor::maxSlices; ++k)
        colours[(size_t) k] = theme::sliceColour (k, proc.sliceBrightness (k), m);
    pads.repaint();
    waveform.repaint();
    repaint (colourDotArea());  // (0.7.4: its glow included)
}

void FlipperView::feedMeter()
{
    const auto m = proc.takeOutputMeter();
    volumeMeter.feed (m.left, m.right, m.gain, proc.limitMode() != flipper::fx::LimitMode::off, juce::Time::getMillisecondCounterHiRes());
    pond.setAudioLevel (m.left, m.right);
    if (pond.wantsSamples())
    {
        const auto& frame = proc.requestDisplayFrame();
        if (frame.serial != lastDisplayFrame)
        {
            lastDisplayFrame = frame.serial;
            pond.setSamples (frame.left.data(), frame.right.data(), frame.size, frame.rate);
        }
    }
}

void FlipperView::feedPond()
{
    // a slice whose note-on count moved since the last tick started (MIDI, a pad, a melody key): the pond flips
    // from where it sits in the range, in its colour
    const bool animate = proc.getAnimation();
    if (pond.isAnimated() != animate)
        pond.setAnimated (animate);
    const int count = proc.sliceCount();
    const auto mode = proc.getPadColours() == 1 ? theme::PadColours::sixteen : theme::PadColours::sound;
    for (int k = 0; k < FlipperProcessor::maxSlices; ++k)
    {
        const auto n = proc.sliceHits (k);
        if (n == hitsSeen[(size_t) k])
            continue;
        hitsSeen[(size_t) k] = n;
        if (! animate || k >= count)
            continue;
        const float b = proc.sliceBrightness (k);
        pond.hit (k, proc.slicePlace (k), theme::sliceColour (k, b, mode), theme::pondColour (k, b, mode), b, proc.sliceVelocity (k),
                  proc.sliceSettings (k).reverse);
    }
    // (Flipper 2.0) Also feed Drum Kit cell hits into the header visualizer!
    for (int c = 0; c < flipperplug::DrumKit::numCells; ++c)
    {
        const auto n = proc.cellHits (c);
        if (n == drumHitsSeen[(size_t) c])
            continue;
        drumHitsSeen[(size_t) c] = n;
        if (! animate)
            continue;
        const float x = ((float) c + 0.5f) / (float) flipperplug::DrumKit::numCells;
        const float b = 0.25f + 0.55f * ((float) (c % 4) / 3.0f);
        pond.hit (c, x, theme::sliceColour (c, b, theme::PadColours::sixteen), theme::pondColour (c, b, theme::PadColours::sixteen), b, 0.85f, false);
    }
}

// (0.6.4, 레네) chop to MIDI in repitch: its notes go where the loop really plays, on the DAW's grid only at the tempo the
// loop plays at (its tempo times the key's speed); the tip says that tempo when the DAW is elsewhere ("" when on it, a
// one-shot, no tempo known, keep tempo)
juce::String FlipperView::chopMidiGridHint() const
{
    const auto info = proc.sampleInfo();
    if (info.mode != flipper::Mode::classic || ! info.loop || info.bpm <= 0.0 || proc.sample() == nullptr)
        return {};
    const auto r = flipper::resolve (flipper::PadParams {}, info, proc.hostBpm());
    const double want = flipper::resultBpm (info, r), daw = proc.tempoNow();
    if (want <= 0.0 || daw <= 0.0 || std::abs (daw - want) <= 0.05)
        return {};
    return tr ("set the DAW tempo to %s BPM to land on the grid").replace ("%s", juce::String (want, 1));
}

void FlipperView::showTakePanel()
{
    look.useCurrentTheme();
    // (0.7.0 sweep) the box and its panel are this window's (the panel holds the processor and runs a timer): gone with
    // it, never after
    closeTakePanel();
    takePanel = std::make_unique<TakePanel> (proc, takeSetup);
    takePanel->whereNow = [this] { return proc.getDrumView() ? drumScreen.getPicked() : -1; };
    takePanel->setLookAndFeel (&look);
    takeBox = std::make_unique<juce::CallOutBox> (*takePanel, getLocalArea (&recordKey, recordKey.getLocalBounds()), this);
    takeBox->setLookAndFeel (&look);
    takeBox->setVisible (true);
    takeBox->enterModalState (true, nullptr, false);  // (a click elsewhere hides it; the next one or the window deletes it)
}

void FlipperView::closeTakePanel()
{
    takeBox.reset();
    takePanel.reset();
}

void FlipperView::loadTakeAsking (const juce::File& file, int cell)
{
    if (! file.existsAsFile())
        return;
    // (drum) a take headed for a cell (the drum screen showed when it started): into that cell (its sample replaced,
    // the flip stays)
    if (cell >= 0)
    {
        juce::Component::SafePointer<FlipperView> safe (this);
        proc.loadCellsAsync ({ file.getFullPathName() }, cell, [safe] (const juce::String& err) {
            if (safe != nullptr)
                safe->showFlipError (FlipperProcessor::cellErrorText (err, [] (const juce::String& s) { return tr (s); }));
        }, [safe] {
            if (safe != nullptr)
                safe->drumScreen.sync();
        });
        return;
    }
    juce::Component::SafePointer<FlipperView> safe (this);
    auto load = [safe, file] {
        if (safe != nullptr)
        {
            safe->proc.loadFile (file);
            safe->refresh();
        }
    };
    const auto cur = proc.currentFlip();
    const bool unsaved = proc.sample() != nullptr && (cur == juce::File() ? proc.history.canUndo() : proc.isFlipChanged());
    if (! unsaved)
    {
        load();
        return;
    }
    // three buttons: save 1, discard 2, cancel 0 (cancel: the take stays in its folder)
    SheetDialog::show (*safe, { tr ("the take"), tr ("this flip is not saved yet.") + "\n" + tr ("the take is kept in %s").replace ("%s", file.getParentDirectory().getFullPathName()), { tr ("save"), tr ("discard"), tr ("cancel") } }, [safe, load, cur] (int b) {
        if (safe == nullptr)
            return;
        if (b == 2)
            load();
        else if (b == 1)
        {
            if (cur != juce::File())
            {
                const auto err = safe->proc.saveFlip (cur);
                safe->showFlipError (err);
                if (err.isEmpty())
                    load();
            }
            else
                safe->flipNameDialog (false, load);
        }
    });
}

void FlipperView::refresh()
{
    const bool showKit = proc.getDrumView() && ! proc.getFxView();
    if (showKit != drumShown)
        showDrum (showKit);
    const auto gridInfo = proc.sampleInfo();
    if ((int) splitKey.getProperties()["capacity"] != proc.sliceCapacity() || gridHasTempo != (gridInfo.loop && gridInfo.bpm > 0.0))
    {
        splitKey.getProperties().set ("capacity", proc.sliceCapacity());
        labelChopBar();
    }
    if (drumShown)
        drumScreen.sync();
    syncStartChoices();
    if (magnetToggle.isOn() != proc.getSnap())
        magnetToggle.setOn (proc.getSnap());  // (a MIDI move or the settings)
    {
        // (0.6.4) the take: the key lit while it waits or records; one that ended becomes the sample
        const auto st = proc.recorder().state();
        recordKey.setOn (st == flipperplug::Recorder::State::armed || st == flipperplug::Recorder::State::recording);
        juce::String err;
        flipper::Audio take;
        juce::File file;
        if (proc.collectTake (file, err, take))  // (this one, or one that ended while no window was open)
        {
            // (0.7.0 sweep) a take the disk would not hold: said, never silently gone; its sound becomes the sample (or
            // the picked cell) when that loses nothing unsaved, as a take on disk would
            if (err.isEmpty())
                loadTakeAsking (file, proc.takeGoesTo());
            else
            {
                showFlipError (err);
                if (take.frames() > 0 && proc.takeGoesTo() >= 0)  // (0.7.0: where it was headed when it started)
                {
                    proc.loadCellAudio (proc.takeGoesTo(), std::move (take), "rec.wav");
                    drumScreen.sync();
                }
                else if (take.frames() > 0 && (proc.sample() == nullptr || (proc.currentFlip() == juce::File() ? ! proc.history.canUndo() : ! proc.isFlipChanged())))
                    proc.loadAudio (std::move (take), "rec.wav");
            }
        }
    }
    {
        const auto base = tr (u ("drag it onto a DAW track \xc2\xb7 click: save as a file"));
        const auto hint = chopMidiGridHint();
        const auto tip = hint.isEmpty() ? base : base + "\n" + hint;
        if (chopMidiKey.getTooltip() != tip)
            chopMidiKey.setTooltip (tip);
    }
    wearSkin();
    if (const auto want = wantedSkin(); want != skin || wantedSfc() != sfc)
    {
        const bool sameSkin = want == skin;
        skin = want;
        sfc = wantedSfc();
        wearSkin();
        skinChanged (! sameSkin);
    }
    const bool grainPlate = ! proc.getDrumView() && proc.sampleInfo().mode == flipper::Mode::grain;
    const int plateState = (grainPlate ? 64 : 0) + soundingEngine() * 8 + (proc.apvts.getRawParameterValue ("e16_rate") != nullptr
                                                   ? juce::jlimit (0, 3, juce::roundToInt (proc.apvts.getRawParameterValue ("e16_rate")->load())) : 0);
    if (plateState != plateEngine)
    {
        // (fixes-073) a kept skin's plate says the engine sounding: its words again when that changes
        plateEngine = plateState;
        repaint (getLocalBounds().withTop ((int) plateStripTop()));
    }
    if (settingsPanel != nullptr)
        settingsPanel->sync();
    auto s = proc.sample();
    if (s != shown)
    {
        // (0.7.1) the same stored sample heard in other channels: drawn again where it is (the zoom stays)
        const auto stored = proc.originalSample();
        tempoField.cancelInteraction();
        waveform.setSample (s, shown != nullptr && s != nullptr && stored == shownStored);
        shown = s;
        shownStored = stored;
        pads.showSlice (proc.getSelectedSlice());
    }
    syncChannels();
    waveform.setMessage (sampleMessage());

    // melody follows the keys slice (undo, automation)
    const bool keys = keysMode();
    if (keys && proc.keysSlice() != proc.getSelectedSlice())
        proc.setSelectedSlice (proc.keysSlice());

    // the screen follows the slice a note plays (not while the host plays: that would flicker)
    int played = 0;
    if (const auto n = proc.lastPlayed (played); n != playedSeen)
    {
        playedSeen = n;
        // (레네, after 0.7.2) several slices picked stay picked, as the drum screen's cells
        if (! keys && played < proc.sliceCount() && ! proc.isLazyChopping() && proc.selection().size() <= 1)
        {
            proc.setSelectedSlice (played);
            pads.showSlice (played);
            if (! proc.recordStatus().scratching)
                proc.putSliceOnRecord (played);  // auto-select played pad as active FX scratch target!
        }
    }

    // the chop method showing follows the chop (undo, a lazy chop, a project opening)
    const bool chopChanged = proc.chopRevision() != revisionSeen;
    if (chopChanged)
    {
        revisionSeen = proc.chopRevision();
        // (after hand edits or a roll of the die: the tab stays as it is)
        const auto m = proc.chop().method;
        if (m == flipperplug::ChopMethod::hits || m == flipperplug::ChopMethod::beats || m == flipperplug::ChopMethod::tap)
            chopTab = (int) m;
        // fewer slices (a skip, a re-chop, undo): a page that has none left turns to the shown slice's
        if (pads.getPage() * pads.perPage() >= std::max (1, proc.sliceCount()))
            pads.showSlice (proc.getSelectedSlice());
    }
    if (proc.isLazyChopping() && chopTab != 2)
        chopTab = 2;
    proc.setChopTab (chopTab);

    updateColours();
    feedPond();
    feedMeter();
    updateTexts();
    updateEnablement();
    const bool envAvailable = keysMode() && ! fxLaid && ! drumShown && ! proc.isLazyChopping() && proc.sample() != nullptr;
    if (! envAvailable)
        show (*melodyEnvelopePanel, false);
    enable (melodyEnvelopeKey, envAvailable);
    const bool envOn = proc.melodyEnvelopeEnabled();
    melodyEnvelopeKey.setOn (envOn);
    if (melodyEnvelopePanel->isVisible())
        melodyEnvelopePanel->sync (envOn);
    updateFx();
    updateRecord();
    // (Flipper 2.0) Update FX preset button label (Key::setText guards against unchanged text)
    {
        const auto fxName = proc.getFxPresetName();
        const auto fxLbl = (fxName.isNotEmpty() ? fxName : tr ("choose a preset")) + juce::String::fromUTF8 (" \xe2\x96\xbe");
        fxPresetKey.setText (fxLbl);
    }
    if (layoutKey() != laidOut)
    {
        resized();
        updateTexts();  // the count's how-to depends on the room it got
    }

    // controls bound to callbacks (not parameters) redraw when what they show changes
    const auto sel = proc.selection();
    if (chopChanged || sel != selectionSeen || pads.getPage() != pageSeen)
    {
        selectionSeen = sel;
        pageSeen = pads.getPage();
        for (auto* c : std::initializer_list<juce::Component*> { &editSeg, &startKnob, &endKnob, &pitchKnob, &reverseToggle, &levelKnob,
                                                                  &sliceFilterKnob, &attackKnob, &releaseKnob, &skipToggle, &slicesKnob, &divisionKey, &chopSeg,
                                                                  &magnetToggle, &pagesSeg })
            c->repaint();
        repaint (colourDotArea());  // (0.7.4: its glow included)
    }
    // the rest redraws only when what it shows changed, so an idle editor repaints nothing: the knobs' under-lines
    // (they follow the host tempo too), the controls bound to callbacks of parameters, the pads and the waveform
    auto line = [] (const widgets::Knob& k) { return k.underLine ? (uint64_t) k.underLine().hashCode64() : 0; };
    repaintWhenChanged (keyKnob, line (keyKnob));
    repaintWhenChanged (speedKnob, line (speedKnob));
    repaintWhenChanged (engine, (uint64_t) (uint32_t) engine.getSelected());
    {
        // (0.7.0) black's filter step: the dots in bright and dark, its line and its tooltip
        const int picked = blackOptions.filter.getSelected(), step = blackFilterStep();
        blackOptions.filter.setItemDots (1, 2, picked == 1 ? step : 0);
        blackOptions.filter.setItemDots (2, 2, picked == 2 ? step : 0);
        blackOptions.setLineStep (picked == 1 || picked == 2 ? step : 0);
        static const char* const stepTips[] { "bright \xc2\xb7 13.1 kHz (output 6) \xe2\x80\x94 click again for 11.6 kHz",
                                              "a little less bright \xc2\xb7 11.6 kHz (output 5) \xe2\x80\x94 click again for 13.1 kHz",
                                              "dark \xc2\xb7 7.9 kHz (output 3) \xe2\x80\x94 click again for 9.6 kHz",
                                              "a little less dark \xc2\xb7 9.6 kHz (output 4) \xe2\x80\x94 click again for 7.9 kHz" };
        const auto tip = picked == 1 || picked == 2 ? trUtf8 (stepTips[(picked - 1) * 2 + step])
                                                    : tr ("bright and dark: click the picked one again for its second step");
        if (blackOptions.filter.getTooltip() != tip)
            blackOptions.filter.setTooltip (tip);
        repaintWhenChanged (blackOptions, (uint64_t) (uint32_t) picked | ((uint64_t) (uint32_t) step << 8));  // its line says the filter
    }
    repaintWhenChanged (purpleOptions, (uint64_t) (uint32_t) purpleOptions.clarity.getSelected());  // and this one the clarity
    repaintWhenChanged (cyanOptions, (uint64_t) (uint32_t) cyanOptions.rate.getSelected()
                                         | ((uint64_t) (uint32_t) cyanOptions.filter.getSelected() << 8));
    repaintWhenChanged (playAsSeg, (uint64_t) (uint32_t) playAsSeg.getSelected());
    repaintWhenChanged (scaleDropdown, (uint64_t) (uint32_t) scaleDropdown.getSelected());
    repaintWhenChanged (rootValue, (uint64_t) (uint32_t) proc.getKeysRoot());
    if (! diceKey.isDragging())
        diceKey.setChaos (proc.getChaos());  // (a CC, a project; the pips repaint only when they change)
    pads.sync();
    waveform.sync();
    layoutSampleName();
    updateBadges();
    // the settings' MIDI rows follow the map (learned, forgotten, the row's order): built again after this event
    if (settingsPanel != nullptr && ! settingsRebuildPending && midiSettingsKey() != settingsBuiltFor)
    {
        settingsRebuildPending = true;
        juce::Component::SafePointer<FlipperView> safe (this);
        juce::MessageManager::callAsync ([safe] {
            if (safe == nullptr)
                return;
            safe->settingsRebuildPending = false;
            if (safe->settingsPanel != nullptr)
                safe->showSettingsMenu();
        });
    }
}

void FlipperView::repaintWhenChanged (juce::Component& c, uint64_t shows)
{
    const auto [it, added] = shownSeen.try_emplace (&c, shows);
    if (added || it->second == shows)
        return;  // (the first time: it was drawn as it is now)
    it->second = shows;
    c.repaint();
}

std::function<void (juce::Graphics&)> FlipperView::paintSpy;
bool FlipperView::directBackgroundForTests = false;

void FlipperView::paintBackgroundCached (juce::Graphics& g)
{
    const float s = g.getInternalContext().getPhysicalPixelScaleFactor();
    const int w = (int) std::ceil ((float) getWidth() * s), h = (int) std::ceil ((float) getHeight() * s);
    if (directBackgroundForTests || s <= 0.0f || w <= 0 || h <= 0 || w > 8192 || h > 8192)
    {
        theme::paintBackground (g, getLocalBounds());
        return;
    }
    auto mix = [] (uint64_t k, uint64_t v) { return (k ^ v) * 0x100000001b3ull; };
    uint64_t key = mix (mix (0xcbf29ce484222325ull, (uint64_t) w << 32 | (uint64_t) h), (uint64_t) getWidth() << 32 | (uint64_t) getHeight());
    key = mix (key, ((uint64_t) (int) theme::skin << 2) | ((uint64_t) (theme::night ? 1 : 0) << 1) | (uint64_t) (theme::sfcVariant ? 1 : 0));
    key = mix (key, (uint64_t) juce::roundToInt (s * 1000.0f));
    for (auto c : { theme::paper.getARGB(), theme::dot.getARGB(), theme::mat.texLight, theme::mat.texDark, theme::mat.caseC })
        key = mix (key, (uint64_t) c);
    if (key != backgroundKey || ! backgroundCache.isValid())
    {
        backgroundKey = key;
        backgroundCache = juce::Image (juce::Image::RGB, w, h, true);
        juce::Graphics bg (backgroundCache);
        bg.addTransform (juce::AffineTransform::scale (s));
        theme::paintBackground (bg, getLocalBounds());
    }
    g.drawImageTransformed (backgroundCache, juce::AffineTransform::scale (1.0f / s));
}

void FlipperView::paint (juce::Graphics& g)
{
    if (paintSpy)
        paintSpy (g);
    wearSkin();  // this window's skin: the children paint after this, in the same skin
    paintBackgroundCached (g);
    paintSkinParts (g, true, ! fxLaid);

    const auto box = (fxLaid ? fxWaveBox : waveBox).toFloat();  // (0.6.0: the fx screen's thin one has no chop bar)
    const bool bar = ! fxLaid;
    const juce::Colour white (0xffffffff), black (0xff000000);
    if (g.clipRegionIntersects (box.expanded (10.0f).getSmallestIntegerContainer()))
    {
        constexpr float rad = 8.0f;
        const bool dark = theme::isDark();
        g.setColour (dark ? black.withAlpha (0.45f) : black.withAlpha (0.09f));
        theme::fillFace (g, box.translated (0.0f, 2.0f), rad);
        g.setColour (theme::c (theme::mat.waveBg));
        theme::fillFace (g, box, rad);
        theme::insetShadow (g, box, rad, 1.0f, 0.0f, white.withAlpha (dark ? 0.07f : 0.85f));
        if (bar)
        {
            g.setColour (theme::c (theme::mat.keyEdge).withMultipliedAlpha (dark ? 0.8f : 0.9f));
            g.fillRect (box.getX() + 1.0f, (float) waveBody.getY() - 2.0f, box.getWidth() - 2.0f, 1.0f);
            g.setColour (white.withAlpha (dark ? 0.05f : 0.5f));
            g.fillRect (box.getX() + 1.0f, (float) waveBody.getY() - 1.0f, box.getWidth() - 2.0f, 1.0f);
        }
        if (dropping)
        {
            juce::Path frame, dashed;
            frame.addPath (theme::faceShape (box.expanded (4.0f), 11.0f));
            const float pattern[] = { 7.0f, 5.0f };
            juce::PathStrokeType (2.0f).createDashedStroke (dashed, frame, pattern, 2);
            g.setColour (theme::led);
            g.fillPath (dashed);
        }
    }

    if (fxLaid)
    {
        paintFx (g);  // the rack's captions, the detail row, the fx pads' drawer
        paintSkinParts (g, false, true);  // (0.7.2) the sampler's footer over the deck's bottom: one footer in both
        return;
    }

    // Unified recessed studio slice inspector strip with glowing slice-color LED indicator
    const auto drawer = drawerRow.toFloat();
    if (! g.clipRegionIntersects (drawer.expanded (10.0f).getSmallestIntegerContainer()))
        return;
    const bool sliced = proc.sample() != nullptr && proc.sliceCount() > 0;
    const auto dotColour = sliced ? colourOf (proc.getSelectedSlice()) : theme::well;
    constexpr float drad = 7.0f;
    const bool dark = theme::isDark();
    g.setColour (white.withAlpha (dark ? 0.05f : 0.7f));
    theme::fillFace (g, drawer.translated (0.0f, 1.0f), drad);
    g.setColour (theme::track);
    theme::fillFace (g, drawer, drad);
    theme::insetShadow (g, drawer, drad, 1.0f, 2.0f, black.withAlpha (dark ? 0.50f : 0.12f));
    g.setColour (theme::c (theme::mat.keyEdge).withMultipliedAlpha (dark ? 0.75f : 0.8f));
    theme::strokeFace (g, drawer.reduced (0.5f), drad - 0.5f, 1.0f);
    const auto d = colourDot.withSizeKeepingCentre (9.0f, 9.0f);
    if (sliced)
        for (int i = 3; i >= 1; --i)
        {
            g.setColour (dotColour.withAlpha (0.14f));
            g.fillEllipse (d.expanded (1.8f * (float) i));
        }
    g.setColour (sliced ? dotColour : theme::soft.withAlpha (0.35f));
    g.fillEllipse (d);
}

// --- skins ------------------------------------------------------------------------------------------------

// (after 0.7.3, 레네: "4가지나 있는데 그중 누군가는 아카이로 sp1200 소리 내고싶을거아냐") the skin: -1 follows the engine,
// 0 .. 3 always clean, grey, black, purple (UserSettings "skinFixed"; none: 0.7.3's "skinFollowsEngine", off = always
// clean, which is never written again, so an older flipper reads its own)
int FlipperView::skinSetting()
{
    static thread_local uint64_t cachedRev = 0;
    static thread_local int cachedVal = -1;
    const uint64_t rev = flipperplug::UserSettings::revision();
    if (rev == cachedRev)
        return cachedVal;
    const int fixed = flipperplug::UserSettings::getInt ("skinFixed", -2);
    cachedVal = (fixed >= -1 && fixed <= 5) ? fixed : (flipperplug::UserSettings::getBool ("skinFollowsEngine", true) ? -1 : 0);
    cachedRev = rev;
    return cachedVal;
}

void FlipperView::setSkinSetting (int s) { flipperplug::UserSettings::setInt ("skinFixed", juce::jlimit (-1, 5, s)); }

bool FlipperView::sfcSetting()
{
    static thread_local uint64_t cachedRev = 0;
    static thread_local bool cachedVal = false;
    const uint64_t rev = flipperplug::UserSettings::revision();
    if (rev == cachedRev)
        return cachedVal;
    cachedVal = flipperplug::UserSettings::getBool ("sfcPalette", false);
    cachedRev = rev;
    return cachedVal;
}

void FlipperView::setSfcSetting (bool on) { flipperplug::UserSettings::setBool ("sfcPalette", on); }

theme::Skin FlipperView::wantedSkin() const
{
    // sample_engine / engine_e16 and the setting: 0 clean, 1 grey (m60), 2 black (1200), 3 purple (spc), 4 sfc, 5 cyan (e16)
    const int fixed = skinSetting();
    if (fixed >= 0)
    {
        switch (fixed)
        {
            case 1: return theme::Skin::grey;
            case 2: return theme::Skin::black;
            case 3:
            case 4: return theme::Skin::purple;
            case 5: return theme::Skin::cyan;
            default: return theme::Skin::clean;
        }
    }
    switch (soundingEngine())
    {
        case 1: return theme::Skin::grey;
        case 2: return theme::Skin::black;
        case 3: return theme::Skin::purple;
        case 4: return theme::Skin::cyan;
        default: break;
    }
    return theme::Skin::clean;
}

bool FlipperView::wantedSfc() const
{
    const int fixed = skinSetting();
    if (fixed == 4)
        return true;
    if (fixed == 3 || fixed < 0)
        return sfcSetting();
    return false;
}

void FlipperView::wearSkin() { theme::apply (skin, night, sfc); }

void FlipperView::skinChanged (bool land)
{
    look.useCurrentTheme();
    coloursValid = false;
    relabel();  // the words in the skin's faces, every width measured again, laid out again
    waveform.themeChanged();
    if (settingsPanel != nullptr)
        settingsPanel->resized();  // its rows measured in the new faces
    if (land && proc.getAnimation())
        waveform.land();  // only the sample screen moves (레네 2026-10-15)
    for (auto* c : getChildren())
        c->repaint();
    repaint();
}

namespace
{
// a plate's words with the dots between them in their own colour ("BLACK · 12-BIT SAMPLING · 26.04 kHz")
void plate (juce::Graphics& g, juce::Rectangle<float> box, const juce::String& text, const juce::Font& f, juce::Colour ink, juce::Colour dots)
{
    const auto parts = juce::StringArray::fromTokens (text, juce::String::fromUTF8 ("\xc2\xb7"), "");
    const auto middle = juce::String::fromUTF8 ("\xc2\xb7");
    float x = box.getX();
    for (int i = 0; i < parts.size(); ++i)
    {
        const auto part = parts[i];
        g.setFont (f);
        g.setColour (ink);
        g.drawText (part, juce::Rectangle<float> (x, box.getY(), theme::textWidth (f, part) + 2.0f, box.getHeight()), juce::Justification::centredLeft, false);
        x += theme::textWidth (f, part);
        if (i + 1 < parts.size())
        {
            g.setColour (dots);
            g.drawText (middle, juce::Rectangle<float> (x, box.getY(), theme::textWidth (f, middle) + 2.0f, box.getHeight()), juce::Justification::centredLeft, false);
            x += theme::textWidth (f, middle);
        }
    }
}

float plateWidth (const juce::String& text, const juce::Font& f) { return theme::textWidth (f, text); }

// the plates (0.6.1: a click on one opens the engine list, so where they are is worked out in one place)
const juce::Rectangle<float> blackBottomBand (7.0f, 615.0f, 946.0f, 20.0f), greyRest (8.0f, 615.0f, 944.0f, 23.0f);
const juce::String plateDot = juce::String::fromUTF8 (" \xc2\xb7 ");
// (0.7.2, #27) one frame for every skin's plate: the name, the bits, the rate (the engine list's last two), no
// abbreviations ("SAMPLING", "ADPCM" went; black's rate as its list says, 26 kHz); clean the same frame, its words
juce::String blackPlateText() { return "1200" + plateDot + "12-bit" + plateDot + "26 kHz"; }
juce::String greyPlateText() { return "m60" + plateDot + "12-bit" + plateDot + "40 kHz"; }
juce::String purplePlateText() { return "spc" + plateDot + "4-bit" + plateDot + "32 kHz"; }
// (0.7.2, 레네: "그건 영어로하는게 나아보임. 간지를 위해") a plate is printed, in English in both languages, as the others
juce::String cleanPlateText() { return "clean" + plateDot + "the sample as it is"; }
juce::String enginePlateText (int engine)
{
    switch (engine)
    {
        case 1: return greyPlateText();
        case 2: return blackPlateText();
        case 3: return purplePlateText();
        default: break;
    }
    return cleanPlateText();
}
} // namespace

// (0.6.3) the plates end before the account's name at the footer's right
juce::Rectangle<float> FlipperView::footerBandForTests() const
{
    return skin == theme::Skin::black ? blackBottomBand : skin == theme::Skin::grey ? greyRest : footerRow.toFloat();
}

float FlipperView::footerWordsCentreForTests (const juce::Component& c) const
{
    const float y = c.getBounds().toFloat().getCentreY();
    if (auto* t = dynamic_cast<const TextBlock*> (&c))
        return y + t->getOffset().y;
    if (auto* r = dynamic_cast<const ReportLink*> (&c))
        return y + r->getOffset().y;
    return y;
}

void FlipperView::askAboutCrash()
{
    auto past = flipperplug::session::takePrompt();
    if (! past.has_value())
        return;
    // (the keys as ever: don't ask again | no thanks | report it; Enter reports: only the report's window, nothing is
    // sent from here; Escape or a click outside: no thanks)
    SheetDialog::show (*this, { {}, tr ("flipper closed unexpectedly last time. Report it?"), { tr ("report it"), tr ("no thanks"), tr ("don't ask again") }, true, 1 },
                       [safe = juce::Component::SafePointer<FlipperView> (this), facts = past->report()] (int b) {
        if (b == 3)
            flipperplug::session::setNeverAsk (true);
        else if (b == 1 && safe != nullptr)
            safe->openReport (facts);
    });
}

void FlipperView::openReport (const juce::String& facts)
{
    reportPanel = std::make_unique<ReportPanel> (proc, facts.isNotEmpty() ? facts : flipperplug::report::technicalInfo (proc));
    reportPanel->onClose = [this, which = reportPanel.get()] {
        juce::Component::SafePointer<FlipperView> safe (this);
        juce::MessageManager::callAsync ([safe, which] {
            if (safe != nullptr && safe->reportPanel.get() == which)
                safe->reportPanel.reset();  // (only that window: one opened since stays)
        });
    };
    addAndMakeVisible (*reportPanel);
    reportPanel->setBounds (getLocalBounds());
    reportPanel->toFront (true);
}

float FlipperView::plateRight() const { return footerRight > 0 ? (float) footerRight - 12.0f : 942.0f; }

float FlipperView::plateStripTop() const { return std::min ({ (float) footerRow.getY(), blackBottomBand.getY(), greyRest.getY() }) - 8.0f; }

int FlipperView::soundingEngine() const
{
    return (int) proc.sampleInfo().machine.kind;
}

juce::String FlipperView::plateText() const
{
    const auto info = proc.sampleInfo();
    const int eng = (int) info.machine.kind;
    if (! proc.getDrumView() && info.mode == flipper::Mode::grain)
    {
        static constexpr const char* names[] { "direct", "m60", "1200", "spc", "e16+" };
        return "grain" + plateDot + names[eng];
    }
    if (eng == 4)
    {
        static const char* const rates[] { "44.6 kHz", "29.8 kHz", "22.3 kHz", "11.2 kHz" };
        const auto* r = proc.apvts.getRawParameterValue ("e16_rate");
        const int idx = r != nullptr ? juce::jlimit (0, 3, juce::roundToInt (r->load())) : 1;
        return "e16+" + plateDot + "16-bit" + plateDot + rates[idx];
    }
    return enginePlateText (eng);
}

juce::String FlipperView::plateTextForTests() const { return plateText(); }

juce::Rectangle<float> FlipperView::plateBounds() const
{
    const auto f = flipperfonts::get (flipperfonts::Family::greyLcd, 10.5f, Weight::semibold).withExtraKerningFactor (0.03f);
    const float leftPad = 19.0f, rightPad = 10.0f, h = 19.0f;
    const float w = std::ceil (plateWidth (plateText(), f)) + leftPad + rightPad;
    const float right = plateRight(), centre = (float) footerRow.getCentreY();
    return { right - w, centre - h * 0.5f, w, h };
}

FlipperView::PlateInks FlipperView::plateInks() const
{
    return { theme::ink, theme::c (theme::mat.keyEdge), theme::soft, theme::well, theme::ink, theme::pick };
}

void FlipperView::paintPlate (juce::Graphics& g)
{
    // Unified Tripper Y2K dot-matrix hardware engine nameplate pill (all-lowercase, symmetric alignment)
    const int e = soundingEngine();
    const auto r = plateBounds();
    const auto f = flipperfonts::get (flipperfonts::Family::greyLcd, 10.5f, Weight::semibold).withExtraKerningFactor (0.03f);
    const auto text = plateText();
    const auto dotCol = theme::engineDot (e);
    const bool onDeck = fxLaid;
    g.setColour (onDeck ? juce::Colour (0xff121520) : theme::well);
    theme::fillFace (g, r, 5.0f);
    g.setColour (onDeck ? juce::Colour (0xffffffff).withAlpha (0.14f) : theme::c (theme::mat.keyEdge));
    theme::strokeFace (g, r.reduced (0.5f), 4.5f, 1.0f);
    const juce::Rectangle<float> pip (r.getX() + 7.5f, r.getCentreY() - 2.5f, 5.0f, 5.0f);
    g.setColour (dotCol.withAlpha (0.28f));
    g.fillEllipse (pip.expanded (2.0f));
    g.setColour (dotCol);
    g.fillEllipse (pip);
    const auto textCol = onDeck ? juce::Colour (0xffe2e8f5).withAlpha (0.90f) : theme::ink.withAlpha (0.90f);
    plate (g, r.withTrimmedLeft (18.5f).withTrimmedRight (8.5f), text, f, textCol, dotCol);
}

void FlipperView::paintSkinParts (juce::Graphics& g, bool top, bool bottom)
{
    const juce::Colour white (0xffffffff), black (0xff000000);
    // Clean subtle architectural header & footer dividers (non-clean skins already draw their chassis seam in paintWindow)
    if (top && skin == theme::Skin::clean && g.clipRegionIntersects (juce::Rectangle<int> (0, headerRow.getBottom() - 2, getWidth(), 10)))
    {
        const float y = (float) headerRow.getBottom() + 5.0f;
        g.setColour (theme::isDark() ? white.withAlpha (0.06f) : black.withAlpha (0.09f));
        g.fillRect (18.0f, y, (float) getWidth() - 36.0f, 1.0f);
    }
    if (bottom && g.clipRegionIntersects (juce::Rectangle<int> (0, footerRow.getY() - 6, getWidth(), 8)))
    {
        const float y = (float) footerRow.getY() - 4.0f;
        g.setColour ((theme::isDark() || fxLaid) ? white.withAlpha (0.07f) : black.withAlpha (0.09f));
        g.fillRect (18.0f, y, (float) getWidth() - 36.0f, 1.0f);
    }
    const float plateTop = plateStripTop();
    const bool plateShows = bottom && ! midiText.isVisible()
                            && g.clipRegionIntersects (juce::Rectangle<float> (0.0f, plateTop, (float) getWidth(), (float) getHeight() - plateTop).getSmallestIntegerContainer());
    if (plateShows)
    {
        paintPlate (g);
    }
}

void FlipperView::changeListenerCallback (juce::ChangeBroadcaster* from)
{
    if (from == &updates.get())
    {
        updateUpdates();  // (0.6.3: a notice came, or was dismissed in another flipper)
        return;
    }
    refresh();
    // the whole window only when what all of it shows changed: another sample, skin, language or day and night. A chop
    // edit (a marker dragged, a slice knob turned: a change message for each step) repaints what it changed through
    // refresh. (0.5.2: this repainted the whole window on each step, about 47 ms at 200 %: the screen hitched in Logic
    // while dragging)
    const auto key = (uint64_t) (uintptr_t) proc.sample().get() ^ ((uint64_t) skin << 56) ^ ((uint64_t) i18n::korean() << 60)
                     ^ ((uint64_t) theme::night << 61);
    if (key != wholeShownFor)
    {
        wholeShownFor = key;
        repaint();
    }
}

// --- files -------------------------------------------------------------------------------------------------

bool FlipperView::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
    {
        const auto ext = juce::File (f).getFileExtension().trimCharactersAtStart (".").toLowerCase();
        if (audioExtensions.contains (ext) || ext == "flip")
            return true;
    }
    return false;
}

void FlipperView::fileDragEnter (const juce::StringArray&, int, int)
{
    dropping = true;
    repaint (waveBox.expanded (8));
}

void FlipperView::fileDragExit (const juce::StringArray&)
{
    dropping = false;
    repaint (waveBox.expanded (8));
}

void FlipperView::filesDropped (const juce::StringArray& files, int, int)
{
    dropping = false;
    for (auto& f : files)
    {
        const auto ext = juce::File (f).getFileExtension().trimCharactersAtStart (".").toLowerCase();
        if (ext == "flip")
        {
            openFlipAsking (juce::File (f));
            break;
        }
        if (audioExtensions.contains (ext))
        {
            proc.loadFile (juce::File (f));
            break;
        }
    }
    repaint();
}

void FlipperView::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> (tr ("open a sample"), juce::File(),
                                                   "*.wav;*.wave;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a;*.caf;*.opus;*.flip");
    juce::Component::SafePointer<FlipperView> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc) {
                              if (safe == nullptr) return;
                              const auto f = fc.getResult();
                              if (f.hasFileExtension ("flip"))
                                  safe->openFlipAsking (f);
                              else if (f != juce::File())
                                  safe->proc.loadFile (f); // filesystem I/O stays on the loader
                          });
}

void FlipperView::setParamWithGesture (const juce::String& id, float realValue)
{
    if (auto* p = proc.apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (realValue));
        p->endChangeGesture();
    }
}

// --- menus -------------------------------------------------------------------------------------------------

void FlipperView::showMenu (juce::PopupMenu& m, juce::PopupMenu::Options options, std::function<void (int)> done)
{
    // a menu window draws with the menu's own LookAndFeel (or JUCE's default), not its target's: give it ours (its
    // submenus take it from their parent window)
    look.useCurrentTheme();
    m.setLookAndFeel (&look);
    // (0.6.3, 레네: in REAPER on Windows a menu opened far to one side of the click) every menu has a target component:
    // JUCE takes the menu window's scale from it (a host's scaled window, the editor's own 75 – 150 %); a menu given only
    // a screen point was laid out at the desktop's scale, away from the click. The point itself stays where it was
    if (options.getTargetComponent() == nullptr)
    {
        const auto area = options.getTargetScreenArea();
        options = options.withTargetComponent (this).withTargetScreenArea (area);
    }
    if (menuParentForTests != nullptr)
        options = options.withParentComponent (menuParentForTests);
    if (menuCaptureForTests)
    {
        menuCaptureForTests (m, std::move (done));
        return;
    }
    m.showMenuAsync (options, std::move (done));
}

// (0.6.3) a menu at the mouse over this component: the component for the menu's scale, the point from the component's
// own mouse position (through its transforms), so it opens at the click in any host and at any scale
juce::PopupMenu::Options FlipperView::menuAtMouse (juce::Component& c)
{
    const auto at = c.getMouseXYRelative();
    if (! c.getLocalBounds().contains (at))
        return juce::PopupMenu::Options().withTargetComponent (c);
    return juce::PopupMenu::Options().withTargetComponent (c).withTargetScreenArea (c.localAreaToGlobal (juce::Rectangle<int> (at.x, at.y, 1, 1)));
}

void FlipperView::followWindow()
{
    if (! isShowing())
    {
        screenPosKnown = false;
        return;
    }
    const auto at = getScreenPosition();
    if (screenPosKnown && at != lastScreenPos)
    {
        juce::PopupMenu::dismissAllActiveMenus();
        if (takeBox != nullptr)
            closeTakePanel();
    }
    lastScreenPos = at;
    screenPosKnown = true;
}

void FlipperView::openMenu (Menu which)
{
    switch (which)
    {
        case Menu::tempo: showTempoMenu(); break;
        case Menu::settings: showSettingsMenu(); break;
        case Menu::scale: showScaleMenu(); break;
        case Menu::flips: showFlipMenu(); break;
        case Menu::chopMidi: showChopMidiMenu(); break;
        case Menu::key: showKeyMenu(); break;
        case Menu::keyHand: showKeyMenu (true); break;
        case Menu::pattern: showPatternMenu(); break;
        case Menu::padPattern: showPadPatternMenu (proc.getSelectedSlice()); break;
    }
}

void FlipperView::showTempoMenu()
{
    auto s = proc.sample();
    if (s == nullptr)
        return;
    const auto info = proc.sampleInfo();
    const bool known = info.loop && info.bpm > 0;
    const auto now = known ? info.bpm : 0.0;
    const auto guess = s->firstBpmGuess();
    juce::PopupMenu m;
    enum { half = 1, twice, reset, oneShot, target, recut, candidate = 100 };
    const auto bpm = [] (double v) { return bpmText (v) + " BPM"; };
    const double slower = std::round (now * 50.0) / 100.0;
    const double faster = now * 2.0;
    if (known)
    {
        m.addItem (half, u ("\xc3\xb7 2") + dot + bpm (slower), slower >= 1.0);
        m.addItem (twice, u ("\xc3\x97 2") + dot + bpm (faster), faster <= 300.0);
    }
    m.addItem (reset, tr ("restore detected tempo") + dot + (guess > 0 ? bpm (guess) : tr ("one-shot")),
               std::abs (now - guess) >= 0.005 || info.loop != (guess > 0));
    if (info.mode == flipper::Mode::classic)
        m.addItem (target, tr ("tune to BPM..."), known);
    if (chopTab == 1 && ! proc.chop().splitGrid)
        m.addItem (recut, tr ("re-chop to this tempo"), known && ! proc.isLazyChopping());
    std::vector<double> values;
    bool ticked = false;
    const auto add = [&] (double value, juce::String label) {
        if (value < 1.0 || value > 300.0) return;
        const bool selected = ! ticked && std::abs (now - value) < 0.005;
        ticked |= selected;
        m.addItem (candidate + (int) values.size(), label, true, selected);
        values.push_back (value);
    };
    if (s->nameBpm > 0.0)
    {
        m.addSectionHeader (tr ("tempo from the file name"));
        add (s->nameBpm, bpm (s->nameBpm));
    }
    if (! s->tempos.empty())
    {
        m.addSectionHeader (tr ("tempo from the length"));
        for (size_t i = 0; i < std::min<size_t> (5, s->tempos.size()); ++i)
        {
            const auto& c = s->tempos[i];
            const auto v = std::round (c.bpm * 100.0) / 100.0;
            add (v, bpm (v) + "  (" + juce::String (c.bars) + " " + tr (c.bars == 1 ? "bar" : "bars") + ")");
        }
    }
    m.addSeparator();
    m.addItem (oneShot, tr ("no tempo (one-shot)"), true, ! info.loop);
    juce::Component::SafePointer<FlipperView> safe (this);
    showMenu (m, juce::PopupMenu::Options().withTargetComponent (tempoField), [safe, s, values, slower, faster, guess] (int r) {
        if (safe == nullptr || r <= 0 || safe->proc.sample() != s) return;
        if (r == target)
        {
            SheetDialog::askText (*safe, { tr ("target BPM"), tr ("Repitch changes Tune to reach this tempo. The source BPM stays the same."),
                                           { tr ("apply"), tr ("cancel") } },
                                  bpmText (safe->proc.hostBpm() > 0 ? safe->proc.hostBpm() : safe->proc.sampleInfo().bpm),
                                  [safe, s] (int button, const juce::String& words) {
                                      if (button == 1 && safe != nullptr && safe->proc.sample() == s)
                                          safe->applyTargetTempo (words);
                                  });
            return;
        }
        if (r == recut)
        {
            if (! safe->proc.chop().splitGrid && safe->chopTab == 1)
                safe->proc.reChopGrid();
            safe->refresh();
            return;
        }
        double value = 0;
        if (r == half) value = slower;
        else if (r == twice) value = faster;
        else if (r == reset) value = guess;
        else if (r >= candidate && r < candidate + (int) values.size()) value = values[(size_t) (r - candidate)];
        else if (r != oneShot) return;
        safe->applyTypedTempo (bpmText (value));
    });
}

// The settings window (0.2.6): built here, row by row, with the words of the language now; built again when the
// language changes. The choices apply at once.
void FlipperView::showSettingsMenu()
{
    const auto scrolled = settingsPanel != nullptr ? settingsPanel->viewport().getViewPosition() : juce::Point<int>();  // built again
    settingsPanel = std::make_unique<SettingsPanel>();
    auto& sp = *settingsPanel;
    juce::Component::SafePointer<FlipperView> safe (this);
    sp.onClose = [safe] {
        if (safe != nullptr)
            juce::MessageManager::callAsync ([safe] {
                if (safe != nullptr)
                    safe->closeSettings();
            });
    };
    sp.setTitle (tr ("settings"));
    // (0.7.2, #43) the version alone: the credits are on the about card above (레네's name only there, CLAUDE.md), the
    // window's footer has © tripper / @arcadiatripper
    sp.setFooter ("flipper v" FLIPPER_DISPLAY_VERSION);

    // left: how it looks, the pads
    sp.addSection (tr ("how it looks"), 0);
    sp.addChoice (tr ("language"), { "English", u ("\xed\x95\x9c\xea\xb5\xad\xec\x96\xb4") }, [] { return i18n::korean() ? 1 : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          juce::MessageManager::callAsync ([safe, i] {
                              if (safe != nullptr)
                                  safe->setKorean (i == 1);  // the window is built again in the new words
                          });
                  }, 0);
    {
        juce::StringArray sizes;
        for (float f : uiScales)
            sizes.add (juce::String (juce::roundToInt (f * 100.0f)) + " %");
        sp.addChoice (tr ("window size"), sizes, [safe] {
            if (safe == nullptr)
                return -1;
            for (int i = 0; i < (int) uiScales.size(); ++i)
                if (std::abs (safe->proc.getUiScale() - uiScales[(size_t) i]) < 0.01f)
                    return i;
            return -1;
        }, [safe] (int i) {
            if (safe != nullptr && safe->onScaleChange)
                safe->onScaleChange (uiScales[(size_t) i]);
        }, 0);
    }
    sp.addChoice (tr ("day") + " / " + tr ("night"), { tr ("day"), tr ("night") }, [safe] { return safe != nullptr && safe->night ? 1 : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->setNight (i == 1);
                  }, 0);
    {
        juce::StringArray looks;
        for (int i = 0; i < pond::numStyles; ++i)
            looks.add (tr (pondNames[i], "pond"));
        looks.add (tr ("off"));
        sp.addChoice (tr ("visualizer"), looks, [safe] {  // (0.7.3, 레네: only the koi is a pond)
            if (safe == nullptr)
                return -1;
            return safe->proc.getAnimation() ? safe->pond.getStyle() : pond::numStyles;
        }, [safe] (int i) {
            if (safe == nullptr)
                return;
            if (i >= pond::numStyles)
                safe->proc.setAnimation (false);
            else
            {
                safe->proc.setAnimation (true);
                safe->pond.setStyle (i);
                flipperplug::UserSettings::setInt ("pondStyle", i);
            }
        }, 0);
        sp.setNote (tr (u ("the visualizer in the header answers every hit that plays \xc2\xb7 a click on it: the next look (paper confetti, plucked strings, a koi pond, marbled ink, stereo scope, spectrum)")), 0);  // (0.7.2, #31: its tip as a line, as every row's)
    }
    // The window follows the engine or keeps one of the six looks on this computer.
    auto spcSegRef = std::make_shared<widgets::Seg*> (nullptr);
    // (0.8.0) shown as follow, clean, m60, 1200, e16+, spc, sfc; stored as before (-1 follow, 0 clean, 1 m60, 2 1200,
    // 3 spc, 4 sfc, 5 e16+)
    sp.addChoice (tr ("skin"), { tr ("follow engine", "skin"), tr ("clean", "skin"), tr ("m60", "skin"), tr ("1200", "skin"), tr ("e16+", "skin"), tr ("spc", "skin"), tr ("sfc", "skin") },
                  [] { const int s = skinSetting(); return s == 5 ? 4 : (s == 3 ? 5 : (s == 4 ? 6 : s + 1)); },
                  [safe, spcSegRef] (int i) {
                      setSkinSetting (i == 4 ? 5 : (i == 5 ? 3 : (i == 6 ? 4 : i - 1)));
                      if (*spcSegRef != nullptr)
                          (*spcSegRef)->setEnabled (skinSetting() < 0 || skinSetting() == 3);
                      if (safe != nullptr)
                          safe->refresh();
                  }, 0).setTight (true);
    sp.setNote (tr ("kept: the window keeps that skin whatever the engine plays (m60's look with 1200's sound, say); follow engine: each engine its own"), 0);
    {
        auto& seg = sp.addChoice (tr ("spc palette"), { tr ("US (violet)"), tr (u ("JP \xc2\xb7 SFC (4-color)")) },
                                  [] { return sfcSetting() ? 1 : 0; },
                                  [safe] (int i) {
                                      setSfcSetting (i == 1);
                                      if (safe != nullptr)
                                          safe->refresh();
                                  }, 0);
        *spcSegRef = &seg;
        seg.setEnabled (skinSetting() < 0 || skinSetting() == 3);
        FlipperTooltips::setWhyOff (seg, tr ("available with follow engine or the spc skin"));
    }
    // (after 0.7.2, 레네: "세라토샘플처럼") zoomed in, the view follows the playhead (this computer's)
    sp.addChoice (tr ("follow the playhead when zoomed"), { tr ("on"), tr ("off") }, [] { return WaveformView::followSetting() ? 0 : 1; },
                  [] (int i) { WaveformView::setFollowSetting (i == 0); }, 0);
    sp.setNote (tr (u ("zoomed in, the view moves with the slice or the preview playing \xc2\xb7 a scroll, the wheel or a click pauses it until the next hit")), 0);
    sp.addSection (tr ("pads"), 0);
    // (0.6.1, 레네) pads on a page: 16 big ones, 8 x 2 (the default; four pages), or 32, 8 x 4 (two pages)
    sp.addChoice (tr ("pads on a page"), { juce::String::fromUTF8 ("16 (8 \xc3\x97 2)"), juce::String::fromUTF8 ("32 (8 \xc3\x97 4)") },
                  [safe] { return safe != nullptr && safe->proc.getPadsPerPage() == 32 ? 1 : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->setPadsPerPage (i == 1 ? 32 : 16);
                  }, 0);
    sp.addChoice (tr ("pad colors"), { tr ("by sound"), tr ("16 colors") }, [safe] { return safe != nullptr ? safe->proc.getPadColours() : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->proc.setPadColours (i);
                  }, 0);
    sp.addChoice (tr ("chop range"), { tr ("64 slices (C3)"), tr ("128 slices (C-2)") },
                  [safe] { return safe != nullptr && safe->proc.getExtendedChop() ? 1 : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                      {
                          safe->proc.setExtendedChop (i == 1);
                          safe->refresh();
                      }
                  }, 0);
    sp.setNote (tr (u ("Extended Chop uses MIDI notes 0–127 on one channel. Note shortcuts and white-key mapping pause in this range.")), 0);
    sp.setNote (tr ("Choose Chop or Drum for each track. Drum always starts at C3 (MIDI 60)."), 0);
    sp.addChoice (tr ("pads / melody switch"), { tr ("on"), tr ("off") }, [safe] { return safe != nullptr && safe->proc.getKeyswitchNote() < 0 ? 1 : 0; },
                  [safe] (int i) {
                      if (safe == nullptr)
                          return;
                      safe->proc.setKeyswitchNote (i == 0 ? 0 : -1);
                      safe->refresh();
                  }, 0);
    sp.setWarning ([safe] { return safe != nullptr && safe->proc.anyNoteCollides(); });
    // (0.6.1, 레네) the pads on every key or on the white keys only (a computer keyboard plays them key by key)
    sp.addChoice (tr ("pad notes"), { tr ("every key"), tr ("white keys only") }, [safe] { return safe != nullptr && safe->proc.getPadWhiteKeys() ? 1 : 0; },
                  [safe] (int i) {
                      if (safe == nullptr)
                          return;
                      safe->proc.setPadWhiteKeys (i == 1);
                      safe->refresh();
                  }, 0);
    sp.setNote (tr (u ("white keys only: pad 1 is C3, pad 2 D3, pad 3 E3 \xe2\x80\xa6 (the black keys play nothing)")), 0);
    sp.addChoice (tr ("scratch zone"), { tr ("on"), tr ("off") }, [safe] { return safe != nullptr && ! safe->proc.getScratchZone() ? 1 : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->proc.setScratchZone (i == 0);
                  }, 0);
    {
        const int z0 = proc.getZoneStart (FlipperProcessor::Zone::scratch);
        sp.setNote (tr ("%a to %b: a note scratches its slice with the picked pattern while held")
                        .replace ("%a", noteName (z0)).replace ("%b", noteName (std::min (127, z0 + 15))), 0);
    }
    sp.addChoice (tr ("scratch keys in melody"), { tr ("keep"), tr ("give to melody") },
                  [safe] { return safe != nullptr && safe->proc.getMelodyYields() ? 1 : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->proc.setMelodyYields (i == 1);
                  }, 0);
    if (proc.outputsUnknown())
    {
        // (0.7.1) an AU: whether flipper was inserted as a multi-output instrument (off: every cell on output 1)
        sp.addChoice (tr ("inserted as multi-output"), { tr ("on"), tr ("off") }, [safe] { return safe != nullptr && safe->proc.getMultiOut() ? 0 : 1; },
                      [safe] (int i) {
                          if (safe != nullptr)
                              safe->proc.setMultiOut (i == 0);
                      }, 0);
        sp.setNote (tr ("drum cells on outputs 2 to 16 play there only when flipper is inserted as a multi-output instrument in the DAW and this is on; off, they play on output 1"), 0);
    }
    // Configurable Chop note shortcuts.
    {
        using Z = FlipperProcessor::Zone;
        const std::pair<Z, const char*> zones[] { { Z::fx, "fx pads" }, { Z::scratch, "scratch zone" },
                                                  { Z::keyswitch, "pads / melody switch" } };
        for (auto [z, name] : zones)
        {
            SettingsPanel::NoteSpec spec;
            spec.get = [safe, z] { return safe != nullptr ? safe->proc.getZoneStart (z) : 0; };
            spec.set = [safe, z] (int n) {
                if (safe != nullptr)
                {
                    safe->proc.setZoneStart (z, n);
                    safe->refresh();
                }
            };
            spec.lowest = 0;
            spec.highest = z == Z::keyswitch ? 126 : 112;
            sp.addNotePicker (tr (juce::String (name) + " from"), [safe, z] {
                if (safe == nullptr)
                    return juce::String();
                const int n = safe->proc.getZoneStart (z);
                // (0.7.0) the MIDI number too: DAWs name the octaves differently (60 is C3 here)
                return n < 0 ? tr ("off") : juce::MidiMessage::getMidiNoteName (n, true, true, 3) + " (" + juce::String (n) + ")";
            }, spec, 0);
            sp.setWarning ([safe, z] { return safe != nullptr && safe->proc.zoneOverlaps (z); });
        }
    }
    // (0.6.0: the fx pads' placement went: the fx screen's deck holds them 4 x 4)

    // right: playing, this project
    sp.addSection (tr ("playing"), 1);
    // the velocity curve (레네's pick, 0.2.6): one for every pad, in VelocityCurve's order
    sp.addChoice (tr ("velocity"), { tr ("always full"), tr ("soft"), tr ("as played"), tr ("hard") },
                  [safe] { return safe != nullptr ? (int) safe->proc.getVelocityCurve() : -1; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->proc.setVelocityCurve ((flipper::VelocityCurve) i);
                  }, 1);
    sp.setNote (tr (u ("soft: light hits come out louder \xc2\xb7 hard: only hard hits are loud \xc2\xb7 always full: every hit the same")), 1);
    // what the drawer's end knob moves (레네 F7: this slice only, unless linked)
    sp.addChoice (tr ("slice end"), { tr ("this slice only"), tr ("link to next slice") },
                  [safe] { return safe != nullptr && safe->proc.getEndLinked() ? 1 : 0; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->proc.setEndLinked (i == 1);
                  }, 1);
    sp.setNote (tr ("link to next slice: the end knob moves the next slice's start with it"), 1);
    // (0.7.1, 레네) the bakes of stretched pads: R3 (on) or the lighter Signalsmith (off)
    sp.addChoice (tr ("high-quality time stretch"), { tr ("on"), tr ("off") }, [safe] { return safe != nullptr && safe->proc.getHighQualityStretch() ? 0 : 1; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->proc.setHighQualityStretch (i == 0);
                  }, 1);
    sp.setNote (tr (u ("on: the best sound (a pad may take a moment) \xc2\xb7 off: lighter and faster")), 1);
    // (Flipper 2.0) Legacy LP turntable / tonearm / scrub-sensitivity settings removed from UI
    // (internal parameters remain intact for full host project compatibility).
    sp.addSection (tr ("this project"), 1);
    sp.addChoice (tr ("compare A | B"), { "A", "B" }, [safe] { return safe != nullptr ? safe->proc.ab.active() : 0; },
                  [safe] (int i) {
                      if (safe == nullptr)
                          return;
                      safe->proc.ab.select (i);
                      safe->refresh();
                      juce::MessageManager::callAsync ([safe] {
                          if (safe != nullptr && safe->settingsPanel != nullptr)
                              safe->showSettingsMenu();  // the copy key names the other side now
                      });
                  }, 1);
    sp.addAction ({}, tr (proc.ab.active() == 0 ? "copy A to B" : "copy B to A"), [safe] {
        if (safe != nullptr)
            safe->proc.ab.copyToOther();
    }, 1);
    sp.setNote (tr ("keep two settings and switch between them to hear the difference"), 1);  // (0.7.2, #31)
    if (proc.isStandalone())
        sp.addAction (tr ("tempo"), bpmText (proc.getStandaloneBpm()) + " BPM" + u ("\xe2\x80\xa6"), [safe] {
            // (0.7.0 sweep) closed after this click, as the other closes: closing here deletes the key running it
            juce::MessageManager::callAsync ([safe] {
                if (safe == nullptr)
                    return;
                safe->closeSettings();
                safe->standaloneTempo.startEditing();
            });
        }, 1);

    // (0.6.4) the mouse and the keys in one place, for whoever wants them all (each control's tip says its own too)
    // (0.7.2, #59: under the left column's pads, text alone: the two columns come out near the same height)
    sp.addSection (tr ("mouse and keys"), 1);
    for (const char* line : { "knobs: drag up or down \xc2\xb7 shift + drag: fine \xc2\xb7 double-click, alt-click or cmd-click: back to the default "
                              "\xc2\xb7 click the number: type a value",
                              "pads: click plays the slice and picks it \xc2\xb7 shift-click or cmd-click: pick several (no sound) to edit them together",
                              "waveform: double-click adds a marker, on a marker removes it \xc2\xb7 drag a marker to move it \xc2\xb7 alt: no snapping "
                              "\xc2\xb7 shift-click or cmd-click: pick several markers \xc2\xb7 delete: remove the picked markers",
                              "waveform: scroll or pinch zooms \xc2\xb7 shift + scroll moves along \xc2\xb7 double-click the scroll bar: the whole sample",
                              "keys mode: drag along the keys for a run \xc2\xb7 scroll moves along \xc2\xb7 cmd + scroll or pinch zooms",
                              "right-click any knob, switch, key or choice: MIDI learn (and its menu) \xc2\xb7 MIDI-learned notes win over every key zone" })
       #if JUCE_MAC
        sp.setNote (tr (juce::String::fromUTF8 (line)), 1);
       #else
        sp.setNote (tr (juce::String::fromUTF8 (line)).replace ("cmd", "ctrl").replace ("Cmd", "Ctrl"), 1);  // the same key on Windows
       #endif

    // credits (0.5.0): the effect rack's Airwindows plugins (MIT; third_party/airwindows); purple's sound chip model
    // (ISC; third_party/dsp-model: the licence's copyright notice, kept as it asks)
    // (after 0.7.3, 레네: "녹음이 저장되는데 경로를 바꿀수있게 … .flip도 마찬가지 … 통일") the flipper folder, this computer's:
    // Recordings, flips, kits and FX presets under it. Its path (shortened in the middle, whole in the tip), and keys to change it, go
    // back to the default and show it; a chosen folder not there now says so under it (saves go to the default meanwhile)
    sp.addSection (tr ("files"), 1);
    sp.addAction (tr ("flipper folder"), tr (u ("change\xe2\x80\xa6")), [safe] {
        if (safe != nullptr)
            safe->chooseFlipperFolder();
    }, 1);
    {
        struct FolderLine final : juce::Component
        {
            explicit FolderLine (FlipperView& v) : view (v)
            {
                path.setEllipsis (true);
                path.setShortenSmartly (true);
                const auto f = flipperplug::folder::chosen();
                path.setLines ({ TextBlock::Line { { TextBlock::Run { f.getFullPathName(), theme::font (theme::text::small), TextBlock::Ink::soft } }, 16.0f } });
                path.setTooltip (f.getFullPathName());
                back.setText (tr ("back to default"));
                back.setEnabled (! flipperplug::folder::isDefault());
                back.onClick = [this] { view.setFlipperFolder (flipperplug::folder::defaultFolder()); };
               #if JUCE_WINDOWS
                reveal.setText (tr ("show in Explorer"));
               #else
                reveal.setText (tr ("show in Finder"));
               #endif
                reveal.onClick = [] {
                    const auto f = flipperplug::folder::inUse();
                    f.createDirectory();
                    f.revealToUser();
                };
                for (auto* c : std::initializer_list<juce::Component*> { &path, &back, &reveal })
                    addAndMakeVisible (c);
            }
            void resized() override
            {
                auto r = getLocalBounds();
                reveal.setBounds (r.removeFromRight (reveal.getIdealWidth()).withSizeKeepingCentre (reveal.getIdealWidth(), widgets::size::compact));
                r.removeFromRight (8);
                back.setBounds (r.removeFromRight (back.getIdealWidth()).withSizeKeepingCentre (back.getIdealWidth(), widgets::size::compact));
                r.removeFromRight (12);
                path.setBounds (r);
            }
            FlipperView& view;
            TextBlock path;
            widgets::Key back, reveal;
        };
        sp.addCustom (std::make_unique<FolderLine> (*this), 34, 1).setName ("flipper folder path");
    }
    if (flipperplug::folder::fellBack())
        sp.setNote (tr ("this folder can't be written now (a drive not connected?): flipper saves to the default folder until it can"), 1);
    sp.setNote (tr (u ("recordings, flips, kits and FX presets are kept here (recorded, flips, kits, fx) \xc2\xb7 one folder for every flipper on this computer")), 1);
    // (0.6.3) updates (this computer): the notice of a newer flipper (nothing is read until the feed is public)
    sp.addSection (tr ("updates"), 1);
    sp.addChoice (tr ("update notice"), { tr ("on"), tr ("off") }, [safe] { return safe != nullptr && safe->updates->enabled() ? 0 : 1; },
                  [safe] (int i) {
                      if (safe != nullptr)
                          safe->updates->setEnabled (i == 0);
                  }, 1);
    sp.setNote (tr ("once a day flipper checks whether a newer version is out and shows a small dot by its name; it sends nothing of yours (only the request itself)"), 1);
    // (0.7.1) the bug report from every screen (the fx screen has no footer key)
    sp.addAction (tr ("found a bug?"), tr ("report a bug"), [safe] {
        juce::MessageManager::callAsync ([safe] {
            if (safe != nullptr)
            {
                safe->closeSettings();
                safe->openReport();
            }
        });
    }, 1);
    sp.addSection (tr ("credits"), 1);
    sp.addCustom (std::make_unique<AboutCard>(), AboutCard::height, 1);
    sp.setNote (tr ("the effect rack") + ": Airwindows by Chris Johnson, MIT License" + u (" \xc2\xb7 ")
                    + "PurestSaturation, Density3, ClipOnly3, Fracture2, DeRez5, ToTape9, ChorusEnsemble, TapeDust, TapeDelay2, kWoodRoom, "
                      "kRockstar2, Galactic3, Ultralight2, VerbTiny, ADClip9, SweetWide",
                1);
    sp.setNote (tr ("spc's sound chip model") + ": ISC License, Copyright (c) 2004-2025 ares team, Near et al", 1);
    // (0.7.0) the licence and what flipper is built with (the AGPL's appropriate legal notices; 0.7.1: our source MIT)
    sp.setNote (tr ("flipper is free software with no warranty: its source under the MIT License, this plug-in under the AGPL-3.0 (it uses JUCE and Rubber Band). "
                    "Built with JUCE, Rubber Band, Signalsmith Stretch, libFLAC, Ogg Vorbis, Opus and fonts under the OFL: the licences are beside the plug-in (THIRD_PARTY_NOTICES.txt)"),
                1);

    addMidiSettings (sp);  // under both columns

    addAndMakeVisible (sp);
    sp.setBounds (getLocalBounds());
    sp.viewport().setViewPosition (scrolled);
    sp.toFront (true);
    settingsBuiltFor = midiSettingsKey();
}

void FlipperView::closeSettings()
{
    settingsPanel.reset();
    refresh();
    repaint();
}

void FlipperView::showScaleMenu()
{
    juce::PopupMenu m;
    const int now = (int) proc.keysScale();
    // (0.7.1, 레네) the order shown: chromatic; major, minor, harmonic minor and the two pentatonics; then the church
    // modes (dorian, phrygian, mixolydian). The values (the host's, a project's) stay the scale table's
    for (int k = 0; k < flipper::keys::numScales; ++k)
    {
        const int i = flipper::keys::scaleShownAt (k);
        if (k == 1 || k == 6)
            m.addSeparator();
        m.addItem (i + 1, tr (flipper::keys::scale ((flipper::keys::Scale) i).name), true, i == now);
    }
    // where a scale goes on a keyboard (chromatic always uses every key)
    m.addSeparator();  // (0.7.2, #16: a dashed line where a section changes, as every menu)
    m.addSectionHeader (tr ("scale on"));
    const bool chromatic = proc.keysScale() == flipper::keys::Scale::chromatic;
    const bool white = proc.keysLayout() == flipper::keys::Layout::whiteKeys;
    m.addItem (102, tr ("every key (pads)"), ! chromatic, ! chromatic && ! white);  // (0.7.1: first, the default)
    m.addItem (101, tr ("white keys"), ! chromatic, ! chromatic && white);
    juce::Component::SafePointer<FlipperView> safe (this);
    // (0.7.2, #16) over the key, not on it: the pads' row leaves no room under it, and JUCE put the menu over the key
    showMenu (m, juce::PopupMenu::Options().withTargetComponent (scaleDropdown).withPreferredPopupDirection (juce::PopupMenu::Options::PopupDirection::upwards),
              [safe] (int r) {
        if (safe == nullptr || r <= 0)
            return;
        if (r > 100)
            safe->setParamWithGesture ("keys_layout", (float) (r - 101));
        else
            safe->setParamWithGesture ("keys_scale", (float) (r - 1));
        safe->refresh();
    });
}

void FlipperView::showFxPresetMenu()
{
    juce::PopupMenu m;
    const auto curName = proc.getFxPresetName();
    m.addItem (2, tr ("default (reset)"), true, curName.isEmpty());
    m.addSeparator();

    // Full studio chains submenu (resets rack and lights only active slots)
    {
        juce::PopupMenu fullMenu;
        for (int i = 0; i < FlipperProcessor::numFactoryFxPresets; ++i)
        {
            const juce::String n (FlipperProcessor::factoryFxPresetName (i));
            fullMenu.addItem (100 + i, n, true, curName == n);
        }
        m.addSubMenu (tr ("full chains"), fullMenu);
    }

    // Modular per-category submenus (distortion, delay / echo, reverb / space, filter & punch, lo-fi & color)
    const auto& catList = FlipperProcessor::fxCategoryPresets();
    static constexpr const char* categories[] { "distortion", "delay / echo", "reverb / space", "filter & punch", "lo-fi & color" };
    for (const char* cat : categories)
    {
        juce::PopupMenu sub;
        for (const auto& p : catList)
            if (std::strcmp (p.category, cat) == 0)
                sub.addItem (p.id, p.name, true, curName == p.name);
        m.addSubMenu (tr (cat), sub);
    }

    const auto userFiles = FlipperProcessor::listFxPresets();
    if (! userFiles.isEmpty())
    {
        m.addSeparator();
        m.addSectionHeader (tr ("saved presets"));
        for (int i = 0; i < userFiles.size(); ++i)
        {
            const auto n = flipperplug::unicode::nfc (userFiles[i].getFileNameWithoutExtension());
            m.addItem (1000 + i, n, true, curName == n);
        }
    }
    m.addSeparator();
    m.addItem (1, tr ("save current FX preset..."));
    juce::Component::SafePointer<FlipperView> safe (this);
    showMenu (m, juce::PopupMenu::Options().withTargetComponent (&fxPresetKey), [safe, userFiles] (int r) {
        if (safe == nullptr)
            return;
        if (r == 2)
        {
            safe->proc.resetFxRackToDefault();
            safe->refresh();
        }
        else if (r >= 100 && r < 100 + FlipperProcessor::numFactoryFxPresets)
        {
            safe->proc.applyFactoryFxPreset (r - 100);
            safe->refresh();
        }
        else if (r >= 300 && r < 400)
        {
            safe->proc.applyFxCategoryPreset (r);
            safe->refresh();
        }
        else if (r >= 1000 && r < 1000 + userFiles.size())
            safe->finishFxPresetLoad (safe->proc.loadFxPreset (userFiles[r - 1000]));
        else if (r == 1)
            safe->saveFxPresetAs();
    });
}

void FlipperView::finishFxPresetLoad (bool loaded)
{
    if (loaded)
        refresh();
    else
        SheetDialog::show (*this, { tr ("fx preset"), tr ("the FX preset could not be loaded. check the file and try again."), { tr ("ok") } });
}

namespace
{
juce::String fxPathLabel (const juce::File& file)
{
    const auto path = file.getFullPathName();
    if (path.length() <= 300)
        return path;
    return flipperplug::unicode::cutAt (path, 80) + u ("…") + path.getLastCharacters (200);
}
} // namespace

void FlipperView::saveFxPresetAs()
{
    // Presets live in the shared FX library. Show the real destination before
    // asking for a name, including a fallback after a drive was disconnected.
    const auto folder = FlipperProcessor::fxPresetsFolder();
    if (! folder.isDirectory() || ! folder.hasWriteAccess())
    {
        SheetDialog::show (*this, { tr ("fx preset"), tr ("the FX preset folder is unavailable. check the flipper folder in settings.")
                                                     + "\n" + fxPathLabel (folder), { tr ("ok") } });
        return;
    }
    const auto name = proc.getFxPresetName().trimCharactersAtEnd (" *");
    const auto message = (flipperplug::folder::fellBack() ? tr ("the selected folder is unavailable. saving to the default folder.")
                                                         : tr ("save in the FX preset folder")) + "\n" + fxPathLabel (folder);
    juce::Component::SafePointer<FlipperView> safe (this);
    SheetDialog::askText (*this, { tr ("save current FX preset..."), message, { tr ("save"), tr ("cancel") } },
                          name.isEmpty() ? tr ("my fx") : name, [safe, folder] (int answer, const juce::String& words) {
        if (safe == nullptr || answer != 1)
            return;
        auto raw = words.trim();
        if (raw.endsWithIgnoreCase (".flipfx"))
            raw = raw.dropLastCharacters (7).trim();
        if (raw.trimCharactersAtEnd (". ").isEmpty())
        {
            SheetDialog::show (*safe, { tr ("fx preset"), tr ("type a name"), { tr ("ok") } });
            return;
        }
        const auto file = folder.getChildFile (flipperplug::unicode::legalFileName (raw) + ".flipfx");
        auto save = [safe, raw, file] (int confirm) {
            if (safe == nullptr || confirm != 1)
                return;
            // A second editor or a drive removal can change the library while a sheet is open.
            if (file.getParentDirectory() != flipperplug::folder::sub ("fx") || ! safe->proc.saveFxPreset (raw))
                SheetDialog::show (*safe, { tr ("fx preset"), tr ("the FX preset could not be saved. check the folder and try again.")
                                                            + "\n" + fxPathLabel (file), { tr ("ok") } });
            else
                safe->refresh();
        };
        if (file.existsAsFile())
            SheetDialog::show (*safe, { tr ("fx preset"), tr ("\"%s\" already exists. replace it?").replace ("%s", file.getFileName()),
                                        { tr ("replace"), tr ("cancel") } }, save);
        else
            save (1);
    });
}

void FlipperView::showFlipMenu()
{
    const auto all = proc.flips();
    const auto recents = loadRecentFlips();
    const auto cur = proc.currentFlip();
    const bool hasSample = proc.sample() != nullptr || proc.kitHasSample();  // (drum: a kit alone saves too)
    const auto name = flipperplug::unicode::nfc (cur.getFileNameWithoutExtension());
    juce::PopupMenu m;
    constexpr int newId = 10007, recentBase = 20001;
    m.addItem (newId, tr ("new flip"), hasSample || cur != juce::File());  // (0.6.4) a fresh flipper, the start card
    if (! recents.isEmpty())
    {
        m.addSeparator();
        m.addSectionHeader (tr ("recent flips"));
        for (int i = 0; i < recents.size(); ++i)
            m.addItem (recentBase + i, flipperplug::unicode::nfc (recents[i].getFileNameWithoutExtension()), true, recents[i] == cur);
    }
    m.addSeparator();
    m.addSectionHeader (tr ("flips"));
    const int ticked = flipIndex (all, cur);
    for (size_t i = 0; i < all.size(); ++i)
        m.addItem ((int) i + 1, flipperplug::unicode::nfc (all[i].getFileNameWithoutExtension()), true, (int) i == ticked);
    if (all.empty())
        m.addItem (-1, tr ("no flips yet"), false);
    m.addSeparator();
    constexpr int saveId = 10001, saveNewId = 10002, openId = 10003, renameId = 10004, deleteId = 10005, folderId = 10006;
    // (0.7.2, #16) saved and unchanged: it says so (greyed "save this flip" read as a section's title)
    const bool unsaved = cur == juce::File() || proc.isFlipChanged() || ! cur.existsAsFile();
    m.addItem (saveId, tr (hasSample && ! unsaved ? "saved, nothing changed" : "save flip (sample + kit)"), hasSample && unsaved);
    if (cur != juce::File())
        m.addItem (saveNewId, tr ("save as a new flip..."), hasSample);
    m.addItem (openId, tr ("open a flip..."));
    if (cur.existsAsFile())
    {
        m.addItem (renameId, tr ("rename \"%s\"...").replace ("%s", name));
        m.addItem (deleteId, tr ("delete \"%s\"").replace ("%s", name));
    }
    m.addItem (folderId, tr ("open flip folder"));

    juce::Component::SafePointer<FlipperView> safe (this);
    showMenu (m, juce::PopupMenu::Options().withTargetComponent (presetField).withMinimumWidth (presetField.getWidth()),
              [safe, all, recents, cur, name] (int result) {
                  if (safe == nullptr || result <= 0)
                      return;
                  if (result >= recentBase && result < recentBase + recents.size())
                      safe->openFlipAsking (recents[result - recentBase]);
                  else if (result <= (int) all.size())
                      safe->openFlipAsking (all[(size_t) result - 1]);
                  else if (result == newId)
                      safe->newFlipAsking();
                  else if (result == saveId)
                  {
                      if (cur != juce::File())
                      {
                          const auto err = safe->proc.saveFlip (cur);
                          if (err.isEmpty())
                              rememberRecentFlip (cur);
                          safe->showFlipError (err);
                      }
                      else
                          safe->flipNameDialog (false);
                  }
                  else if (result == saveNewId || result == renameId)
                      safe->flipNameDialog (result == renameId);
                  else if (result == openId)
                      safe->chooseFlip();
                  else if (result == deleteId)
                      SheetDialog::show (*safe, { tr ("delete flip"), tr ("move \"%s\" to the Trash?").replace ("%s", name), { tr ("delete"), tr ("cancel") } }, [safe] (int r) {
                          if (safe != nullptr && r == 1)
                          {
                              safe->proc.deleteFlip();
                              safe->refresh();
                          }
                      });
                  else if (result == folderId)
                  {
                      safe->proc.flipFolder().createDirectory();
                      safe->proc.flipFolder().revealToUser();
                  }
                  if (safe != nullptr)
                      safe->refresh();
              });
}

void FlipperView::flipNameDialog (bool rename, std::function<void()> then)
{
    look.useCurrentTheme();
    const auto cur = proc.currentFlip();
    auto suggested = cur != juce::File() ? flipperplug::unicode::nfc (cur.getFileNameWithoutExtension()) : juce::String();
    if (suggested.isEmpty())
        if (const auto s = proc.sample())
            suggested = flipperplug::unicode::nfc (juce::File::createFileWithoutCheckingPath (s->name).getFileNameWithoutExtension());
    juce::Component::SafePointer<FlipperView> safe (this);
    SheetDialog::askText (*this, { tr (rename ? "rename flip" : "save flip"), tr ("name"), { tr (rename ? "rename" : "save"), tr ("cancel") } },
                          suggested.isEmpty() ? tr ("my flip") : suggested, [safe, rename, cur, then] (int r, const juce::String& words) {
                            if (safe == nullptr || r != 1)
                                return;
                            const auto name = FlipperProcessor::flipName (words);
                            if (name.isEmpty())
                                return;
                            if (rename)
                            {
                                safe->showFlipError (safe->proc.renameFlip (name));
                                safe->refresh();
                                return;
                            }
                            const auto other = safe->proc.otherFlipNamed (name, cur);
                            // a name of another flip in another case is that flip (one file on macOS and Windows)
                            const auto file = other != juce::File() ? other : safe->proc.flipFolder().getChildFile (name + flipperplug::FlipFile::extension);
                            auto doSave = [safe, file, then] {
                                if (safe == nullptr)
                                    return;
                                const auto err = safe->proc.saveFlip (file);
                                safe->showFlipError (err);
                                safe->refresh();
                                if (err.isEmpty() && then)
                                    then();
                            };
                            // another flip of that name (names match ignoring case), unless it is this flip's own file
                            if (other != juce::File())
                                SheetDialog::show (*safe, { tr ("save flip"), tr ("\"%s\" already exists. replace it?").replace ("%s", name), { tr ("replace"), tr ("cancel") } }, [doSave] (int b) {
                                    if (b == 1)
                                        doSave();
                                });
                            else
                                doSave();
                        });
}

void FlipperView::openFlipAsking (const juce::File& file)
{
    if (file == juce::File())
        return;
    juce::Component::SafePointer<FlipperView> safe (this);
    auto open = [safe, file] {
        if (safe == nullptr)
            return;
        const auto err = safe->proc.openFlip (file);
        if (err.isEmpty())
            rememberRecentFlip (file);
        safe->showFlipError (err);
        safe->refresh();
    };
    // what is on screen and not saved would be lost: ask first (a flip saved and unchanged, or nothing loaded, opens
    // at once)
    const auto cur = proc.currentFlip();
    const bool unsaved = cur == juce::File() ? (proc.kitHasSample() || (proc.sample() != nullptr && proc.history.canUndo()))
                                             : proc.isFlipChanged() || ! cur.existsAsFile();
    if (! unsaved)
    {
        open();
        return;
    }
    const auto message = cur == juce::File() ? tr ("this flip is not saved yet.")
                                             : tr ("the changes to \"%s\" are not saved.").replace ("%s", flipperplug::unicode::nfc (cur.getFileNameWithoutExtension()));
    SheetDialog::show (*safe, { tr ("open \"%s\"?").replace ("%s", flipperplug::unicode::nfc (file.getFileNameWithoutExtension())), message, { tr ("open"), tr ("cancel") } }, [open] (int b) {
        if (b == 1)
            open();
    });
}

void FlipperView::newFlipAsking()
{
    juce::Component::SafePointer<FlipperView> safe (this);
    auto fresh = [safe] {
        if (safe == nullptr)
            return;
        safe->proc.newFlip();
        safe->refresh();
    };
    // as openFlipAsking: a flip saved and unchanged, or nothing loaded, goes at once
    const auto cur = proc.currentFlip();
    const bool unsaved = cur == juce::File() ? (proc.kitHasSample() || (proc.sample() != nullptr && proc.history.canUndo()))
                                             : proc.isFlipChanged() || ! cur.existsAsFile();
    if (! unsaved)
    {
        fresh();
        return;
    }
    look.useCurrentTheme();
    const auto message = cur == juce::File() ? tr ("this flip is not saved yet.")
                                             : tr ("the changes to \"%s\" are not saved.").replace ("%s", flipperplug::unicode::nfc (cur.getFileNameWithoutExtension()));
    // three buttons: save 1, discard 2, cancel 0
    SheetDialog::show (*safe, { tr ("new flip"), message, { tr ("save"), tr ("discard"), tr ("cancel") } }, [safe, fresh, cur] (int b) {
        if (safe == nullptr)
            return;
        if (b == 2)
            fresh();
        else if (b == 1)
        {
            if (cur != juce::File())
            {
                const auto err = safe->proc.saveFlip (cur);
                safe->showFlipError (err);
                if (err.isEmpty())
                    fresh();
            }
            else
                safe->flipNameDialog (false, fresh);
        }
    });
}

void FlipperView::stepFlip (int delta)
{
    const auto all = proc.flips();
    if (all.empty())
        return;
    const int i = flipIndex (all, proc.currentFlip());
    const int n = (int) all.size();
    const int next = i < 0 ? (delta > 0 ? 0 : n - 1) : ((i + delta) % n + n) % n;
    if (next != i)
        openFlipAsking (all[(size_t) next]);
}

int FlipperView::flipIndex (const std::vector<juce::File>& all, const juce::File& cur)
{
    if (cur == juce::File())
        return -1;
    for (size_t k = 0; k < all.size(); ++k)
        if (flipperplug::unicode::sameName (all[k].getFullPathName(), cur.getFullPathName()))
            return (int) k;
    return -1;
}

void FlipperView::chooseFlip()
{
    proc.flipFolder().createDirectory();
    chooser = std::make_unique<juce::FileChooser> (tr ("open a flip..."), proc.flipFolder(), "*.flip");
    juce::Component::SafePointer<FlipperView> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc) {
                              if (safe != nullptr && fc.getResult().existsAsFile())
                                  safe->openFlipAsking (fc.getResult());
                          });
}

void FlipperView::showFlipError (const juce::String& error)
{
    if (error.isEmpty())
        return;
    SheetDialog::show (*this, { tr ("flips"), tr (error), { tr ("ok") } });
}

// --- chop to MIDI (0.5.0) ----------------------------------------------------------------------------------------

juce::File FlipperView::chopMidiDragFolder()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("flipper chop to MIDI");
}

// Dragged out: the chop's .mid is written now, on the message thread (timed as the loop plays at this moment), named
// after the sample (a DAW names the clip after its file), and handed to the operating system's file drag. A DAW reads
// the file when it lands (some a moment later), and a second drag must not change the file the first one dropped: each
// drag writes into a folder of its own, and folders over an hour old go when the next drag starts.
void FlipperView::dragChopMidi()
{
    if (! proc.canChopToMidi())
        return;
    const auto root = chopMidiDragFolder();
    const auto now = juce::Time::getCurrentTime();
    for (const auto& old : root.findChildFiles (juce::File::findDirectories, false))
        if (now - old.getLastModificationTime() > juce::RelativeTime::hours (1.0))
            old.deleteRecursively();
    const auto file = proc.writeChopMidi (root.getNonexistentChildFile (juce::String (now.toMilliseconds()), {}, false));
    if (! file.existsAsFile())
        SheetDialog::show (*this, { tr ("chop to MIDI"), tr ("the MIDI file could not be saved"), { tr ("ok") } });
    else if (externalDragForTests)
        externalDragForTests (file);
    else if (! juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, &chopMidiKey))
        SheetDialog::show (*this, { tr ("chop to MIDI"), tr ("drag failed. click chop to MIDI to save the file."), { tr ("ok") } });
}

// A click without a drag: a small menu whose first line is the tip (drag it onto a DAW track) and whose item is the
// way round it, the .mid saved where the person picks (the folder picked last on this computer, else Music)
juce::PopupMenu FlipperView::chopMidiMenu() const
{
    juce::PopupMenu m;
    m.addSectionHeader (tr ("drag it onto a DAW track"));
    m.addItem (1, tr ("save as a MIDI file...") + "\n" + proc.chopMidiName() + ".mid");
    return m;
}

void FlipperView::showChopMidiMenu()
{
    if (! proc.canChopToMidi())
        return;
    auto m = chopMidiMenu();
    juce::Component::SafePointer<FlipperView> safe (this);
    showMenu (m, juce::PopupMenu::Options().withTargetComponent (chopMidiKey), [safe] (int r) {
        if (safe == nullptr || r != 1 || ! safe->proc.canChopToMidi())
            return;
        const juce::File last (flipperplug::UserSettings::getString ("chopMidiFolder", {}));
        const auto folder = last.isDirectory() ? last : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        // The clip and its suggested name belong together, even if the sampler changes while choosing a path.
        const auto clip = safe->proc.chopMidi();
        safe->chooser = std::make_unique<juce::FileChooser> (tr ("save the chop as a MIDI file"),
                                                             folder.getChildFile (safe->proc.chopMidiName() + ".mid"), "*.mid;*.midi");
        safe->chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                        | juce::FileBrowserComponent::warnAboutOverwriting,
                                    [safe, clip] (const juce::FileChooser& fc) {
                                        if (safe != nullptr)
                                            safe->saveChosenChopMidi (fc.getResult(), clip);
                                    });
    });
}

// --- the key (0.5.0) ----------------------------------------------------------------------------------------

namespace
{
juce::String keyText (int key) { return juce::String (flipper::keydetect::keyName (key % 12, key >= 12)); }
const juce::String keyArrow = u ("\xe2\x86\x92"), threeDots = u ("\xe2\x80\xa6");
} // namespace

FlipperView::KeyShown FlipperView::keyShown() const
{
    using Status = FlipperProcessor::KeyInfo::Status;
    const auto info = proc.keyInfo();
    KeyShown k;
    k.line = tr (info.pick >= 0 ? "by hand" : "detected");
    const int key = info.key();
    if (info.status == Status::none || key < 0 || (info.pick < 0 && info.status == Status::analysing))
    {
        k.value = info.status == Status::analysing ? threeDots : dash;
        k.soft = true;
        return k;
    }
    // as it sounds now: the key knob's semitones and cents on top of the recording's tuning, and what the machine's read
    // leaves off them (black's N / 128 grid in pads mode; a melody note as the melody pitch choice plays it)
    const auto s = proc.sampleInfo();
    const double tuning = info.status == Status::known ? info.result.tuningCents : 0.0;
    const auto melody = proc.isKeysMode() ? proc.melodyPitch() : flipper::machine::Melody::machine;
    const double grid = s.mode == flipper::Mode::grain ? 0.0
        : flipper::machine::pitchCents (s.machine.kind, s.machine.clarity, s.machine.speed, s.semitones(), melody,
                                        s.mode == flipper::Mode::stretch);
    const auto now = flipper::keydetect::soundsIn (key % 12, key >= 12, tuning + grid, s.semitones());
    k.value = keyText (key);
    if (now.tonic != key % 12)
        k.value << " " << keyArrow << " " << keyText (now.tonic + (now.minor ? 12 : 0));
    if (const int c = (int) std::lround (now.cents); std::abs (c) >= 5)
        k.cents << numfmt::centsText (c);  // (0.7.2, #52: ct, as everywhere)
    return k;
}

juce::PopupMenu FlipperView::keyMenu() const
{
    using Status = FlipperProcessor::KeyInfo::Status;
    const auto info = proc.keyInfo();
    const bool has = proc.sample() != nullptr;
    const int inUse = info.key();
    juce::PopupMenu m;
    m.addSectionHeader (tr ("detected"));
    if (info.status == Status::known)
        for (size_t i = 0; i < info.result.top.size(); ++i)
        {
            const auto& c = info.result.top[i];
            const int key = c.tonic + (c.minor ? 12 : 0);
            juce::PopupMenu::Item item (theme::asWritten (keyText (key)) + (i == 0 ? "\n" + tr ("best guess") : juce::String()));
            item.itemID = 1 + key;
            item.isTicked = key == inUse;
            m.addItem (std::move (item));
        }
    else
        m.addItem (-1, tr (info.status == Status::analysing ? "finding the key..." : "no key found"), false);
    m.addSeparator();
    m.addSubMenu (tr ("set by hand"), keyHandMenu(), has);
    m.addItem (keyMenuAgain, tr ("detect again"), has);
    return m;
}

juce::PopupMenu FlipperView::keyHandMenu() const
{
    // the twelve tonics, major in one column and minor in the next; the key set by hand ticked
    const int pick = proc.getKeyPick();
    juce::PopupMenu hand;
    for (int minor = 0; minor < 2; ++minor)
    {
        if (minor == 1)
            hand.addColumnBreak();
        hand.addSectionHeader (tr (minor == 1 ? "minor" : "major"));
        for (int t = 0; t < 12; ++t)
        {
            const int key = t + 12 * minor;
            juce::PopupMenu::Item item (theme::asWritten (keyText (key)));
            item.itemID = keyMenuHand + key;
            item.isTicked = key == pick;
            hand.addItem (std::move (item));
        }
    }
    return hand;
}

void FlipperView::pickFromKeyMenu (int id)
{
    if (id >= 1 && id <= 24)
        proc.setKeyPick (id - 1);  // a candidate: picked by hand
    else if (id >= keyMenuHand && id < keyMenuHand + 24)
        proc.setKeyPick (id - keyMenuHand);
    else if (id == keyMenuAgain)
        proc.detectKeyAgain();
    else
        return;
    refresh();
}

// (0.7.1, 레네) the channels heard: a list as the engine's (each with what it does); a mono sample has none to pick
namespace
{
const char* channelNames[] { "stereo", "left", "right", "mid", "side" };
} // namespace

void FlipperView::setChannelItems()
{
    std::vector<widgets::Dropdown::Item> items;
    // (0.7.1, 레네) one word each, then the stereo view's switch with its state (the oo key's; the only one where its
    // room went)
    for (int i = 0; i < flipperplug::numChannelModes; ++i)
        items.push_back ({ tr (channelNames[i], "channel"), {} });
    items.push_back ({ tr (stereoView ? "stereo view: on" : "stereo view: off"), {}, true, false, true });

    const auto& now = channelKey.getItems();
    bool same = now.size() == items.size();
    for (size_t i = 0; same && i < items.size(); ++i)
        same = now[i].name == items[i].name && now[i].description == items[i].description;
    if (! same)
        channelKey.setItems (std::move (items));
}

int FlipperView::channelKeyWidth() const
{
    // the five words' widest (the list's last row, the view's switch, is wider and has no say: the key stays the same)
    auto tight = flipperplug::numChannelModes;
    juce::ignoreUnused (tight);
    int w = 0;
    // (0.7.2) the English and the Korean words: the key as wide in both languages (the wider one)
    for (auto* n : channelNames)
        for (const auto& word : { juce::String (n), i18n::koreanOf (n, "channel") })
        {
            widgets::Dropdown probe;
            probe.setTight (channelKey.isTight());
            probe.setItems ({ { word, {} } });
            probe.setSelected (0);
            w = std::max (w, probe.getIdealWidth());
        }
    return w;
}

void FlipperView::syncChannels()
{
    const bool can = proc.canPickChannels();
    const int mode = (int) proc.getChannels();
    setChannelItems();
    if (channelKey.getSelected() != mode)
        channelKey.setSelected (mode);
    channelKey.setTooltip (tr ("pick which channels you hear"));
    stereoKey.setOn (can && stereoView);
    for (auto* k : std::initializer_list<juce::Component*> { &stereoKey, &channelKey })
    {
        k->setEnabled (can);
        FlipperTooltips::setWhyOff (*k, proc.sample() == nullptr ? tr ("load a sample first.") : tr ("it is a mono file."));
    }
    waveform.setLanes (can && stereoView, proc.originalSample(), mode);
}

void FlipperView::pickChannels (int mode)
{
    if (proc.setChannels ((flipperplug::Channels) juce::jlimit (0, flipperplug::numChannelModes - 1, mode)))
        refresh();
}

void FlipperView::showKeyMenu (bool handOnly)
{
    if (proc.sample() == nullptr)
        return;
    auto m = handOnly ? keyHandMenu() : keyMenu();
    keyChip.setOpen (true);
    juce::Component::SafePointer<FlipperView> safe (this);
    showMenu (m, juce::PopupMenu::Options().withTargetComponent (keyChip), [safe] (int r) {
        if (safe == nullptr)
            return;
        safe->keyChip.setOpen (false);
        safe->pickFromKeyMenu (r);
    });
}

void FlipperView::saveChosenChopMidi (const juce::File& chosen, const juce::MemoryBlock& clip)
{
    if (chosen == juce::File())
        return;
    const auto file = chosen.hasFileExtension ("mid;midi") ? chosen : chosen.withFileExtension ("mid");
    // The native chooser warned about the path it returned. Adding .mid can target a different, existing file.
    if (file != chosen && file.existsAsFile())
    {
        juce::Component::SafePointer<FlipperView> safe (this);
        const auto question = tr ("\"%s\" already exists. replace it?").replace ("%s", file.getFileName());
        SheetDialog::show (*this, { tr ("chop to MIDI"), question, { tr ("replace"), tr ("cancel") } },
                           [safe, file, clip] (int answer) {
                               if (safe != nullptr && answer == 1)
                                   safe->saveChopMidiTo (file, clip);
                           });
        return;
    }
    saveChopMidiTo (file, clip);
}

bool FlipperView::saveChopMidiTo (const juce::File& file)
{
    return saveChopMidiTo (file, proc.chopMidi());
}

bool FlipperView::saveChopMidiTo (const juce::File& file, const juce::MemoryBlock& bytes)
{
    if (! bytes.isEmpty() && flipperplug::files::replace (file, bytes.getData(), bytes.getSize()))
    {
        flipperplug::UserSettings::setString ("chopMidiFolder", file.getParentDirectory().getFullPathName());
        return true;
    }
    SheetDialog::show (*this, { tr ("chop to MIDI"), tr ("the MIDI file could not be saved"), { tr ("ok") } });
    return false;
}

namespace
{
double readBpm (const juce::String& text)
{
    const auto t = text.trim().replace (",", ".");
    if (! t.containsAnyOf ("0123456789") || ! t.containsOnly ("0123456789.") || t.indexOfChar ('.') != t.lastIndexOfChar ('.'))
        return -1;
    const auto value = t.getDoubleValue();
    return std::isfinite (value) ? value : -1;
}
}

void FlipperView::applyTargetTempo (const juce::String& typed)
{
    const auto info = proc.sampleInfo();
    if (info.mode != flipper::Mode::classic || ! info.loop || info.bpm <= 0) return;
    const double target = readBpm (typed);
    if (target < 20.0 || target < info.bpm * 0.25 || target > info.bpm * 4.0)
    {
        SheetDialog::show (*this, { tr ("target BPM"), tr ("Choose a tempo within two octaves of the original, at least 20 BPM."), { tr ("ok") } });
        return;
    }
    auto [st, ct] = flipper::classicKeyFor (info.bpm, target);
    tripper::History::Scope scope (proc.history);
    setParamWithGesture ("sample_key", (float) st);
    setParamWithGesture ("sample_cents", (float) ct);
    refresh();
}

void FlipperView::applyTypedTempo (const juce::String& typed)
{
    const auto value = readBpm (typed);
    if (value < 0 || value > 300 || (value > 0 && value < 1)) return;
    tripper::History::Scope scope (proc.history);
    setParamWithGesture ("sample_bpm", (float) value);
    setParamWithGesture ("sample_loop", value > 0 ? 1.0f : 0.0f);
    refresh();
}

void FlipperView::setNight (bool n)
{
    night = n;
    proc.setNight (n);
    wearSkin();
    look.useCurrentTheme();
    waveform.themeChanged();
    updateTexts();
    repaint();
    for (auto* c : getChildren())
        c->repaint();
}

void FlipperView::setKorean (bool korean)
{
    i18n::setKorean (korean);
    proc.setLanguage (korean ? "ko" : "en");
    relabel();
    refresh();
    if (updatePanel.isVisible())
        updatePanel.setNotice (updates->current(), updatePanel.isBand());  // (0.7.0 review) its keys in the new words
    if (settingsPanel != nullptr)
        showSettingsMenu();  // built again in the new words
    for (auto* c : getChildren())
        c->repaint();
}

// --- the snapshot tool and the layout check ------------------------------------------------------------------

widgets::Caption& FlipperView::captionFor (Tip t)
{
    switch (t)
    {
        case Tip::kind: return kindCap;
        case Tip::tempo: return tempoCap;
        case Tip::mode: return modeCap;
        case Tip::engine: return engineCap;
        case Tip::target: return targetCap;
        case Tip::chop: return chopCap;  // (0.7.3: hidden; showTip shows the seg's)
        case Tip::edit: return editCap;
        case Tip::skip: return skipCap;
        case Tip::playAs: return playAsCap;
        case Tip::pages: return pagesCap;
        case Tip::root: return rootCap;
        case Tip::voices: return voicesCap;
        case Tip::padPlays: return padPlaysCap;
        case Tip::drums: return drumsCap;
    }
    return modeCap;
}

void FlipperView::showTip (Tip t)
{
    if (t == Tip::chop)
        tips.show ("<b>" + tr ("chop by") + "</b> " + trUtf8 (tipText::chop), tips.getLocalArea (this, chopSeg.getBounds()), false);  // (0.7.3: on the seg)
    else
        tips.showFor (captionFor (t));
}

void FlipperView::openEngineList() { engine.showList(); }

bool FlipperView::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
    {
        if (melodyEnvelopePanel->isVisible())
        {
            show (*melodyEnvelopePanel, false);
            refresh();
            return true;
        }
        if (help)
        {
            setHelp (false);
            return true;
        }
        if (proc.learning() != flipperplug::midi::Target::none)
        {
            proc.learn (flipperplug::midi::Target::none);
            refresh();
            return true;
        }
        if (gestureDrawer)
        {
            setGestureDrawer (false);
            return true;
        }
    }
    if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0))
    {
        if (proc.history.canUndo())
        {
            proc.undo();
            refresh();
            return true;
        }
    }
    if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0))
    {
        if (proc.history.canRedo())
        {
            proc.redo();
            refresh();
            return true;
        }
    }
    return false;
}

// --- editor ------------------------------------------------------------------------------------------------

FlipperEditor::FlipperEditor (FlipperProcessor& p) : AudioProcessorEditor (p), view (p), proc (p)
{
    addAndMakeVisible (view);
    view.onScaleChange = [this] (float s) { setUiScale (s); };
    setUiScale (p.getUiScale());
    // (Windows) a see-through window without a title bar becomes a per-pixel layered window, the plug-in's window in a
    // DAW too, and those redraw whole: every frame of the pond or the platter repainted the whole editor. It is opaque
    // (the view covers it; paint fills a sliver left at a fractional scale). (0.6.3: on the Mac too: nothing under the
    // view needs painting, so a repaint of the pond or a strip never asks for the editor's background)
    setOpaque (true);
}

void FlipperEditor::paint (juce::Graphics& g)
{
    if (! isOpaque())
        return;
    g.excludeClipRegion (view.getBoundsInParent().reduced (1));
    if (! g.isClipEmpty())
        theme::paintBackground (g, getLocalBounds());
}

void FlipperEditor::setUiScale (float s)
{
    proc.setUiScale (s);
    view.setTransform (juce::AffineTransform::scale (s));
    setSize (juce::roundToInt ((float) FlipperView::width * s), juce::roundToInt ((float) FlipperView::height * s));
}
