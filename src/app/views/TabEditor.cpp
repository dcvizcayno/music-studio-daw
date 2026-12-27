#include "TabEditor.h"
#include "../PdfWriter.h"

#include <ms/model/Lyrics.h>
#include <ms/model/LyricAlign.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ms::app
{
    using namespace ui;
    namespace fb = model::fretboard;
    using model::TabTechnique;

    namespace
    {
        constexpr int toolbarHeight = 30;
        constexpr int stringGap = 14;
        constexpr int statusHeight = 18;
        constexpr int labelWidth = 26;
        constexpr double minPxPerBeat = 28.0;

        struct TechSpec { const char* label; const char* tip; };
        constexpr TechSpec techSpecs[] {
            { "H", "Hammer-on: hammer-on from the previous note on this string" },
            { "P", "Pull-off: pull-off from the previous note on this string" },
            { "Bend", "Bend: none, half (one semitone), full (two semitones)" },
            { "Release", "Release the bend back to the written pitch" },
            { "Slide up", "Slide up into the next note on this string" },
            { "Slide down", "Slide down into the next note on this string" },
            { "P.M.", "Palm mute" },
            { "Vibrato", "Vibrato" },
            { "Ghost", "Ghost note, shown in parentheses and played softer" },
            { "Dead", "Dead (muted) stroke, shown as x" },
        };

        bool techOn (const TabTechnique& t, const juce::String& which)
        {
            if (which == "H") return t.has (TabTechnique::hammerOn);
            if (which == "P") return t.has (TabTechnique::pullOff);
            if (which == "Bend" || which.startsWith ("Bend ")) return t.bend != 0;
            if (which == "Release") return t.has (TabTechnique::release);
            if (which == "Slide up") return t.slide > 0;
            if (which == "Slide down") return t.slide < 0;
            if (which == "P.M.") return t.has (TabTechnique::palmMute);
            if (which == "Vibrato") return t.has (TabTechnique::vibrato);
            if (which == "Ghost") return t.has (TabTechnique::ghost);
            if (which == "Dead") return t.has (TabTechnique::dead);
            return false;
        }

        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
    }

    TabEditor::TabEditor (Studio& s, std::function<Context()> c) : studio (s), context (std::move (c))
    {
        setWantsKeyboardFocus (true);
        setTitle ("Tablature");
        setDescription ("Type fret numbers. Up and Down choose the string, Left and Right move by the grid step, Delete removes.");
        for (const auto& spec : techSpecs)
        {
            auto b = std::make_unique<juce::TextButton> (spec.label);
            b->setTooltip (spec.tip);
            b->setClickingTogglesState (false);
            const juce::String which (spec.label);
            b->onClick = [this, which] { toggleTechnique (which); grabKeyboardFocus(); };
            addAndMakeVisible (*b);
            techniqueButtons.push_back (std::move (b));
        }
        printButton.setTooltip ("Print or save the tab and lyrics as a PDF");
        printButton.onClick = [this] { if (onPrint) onPrint(); };
        addAndMakeVisible (printButton);
        refreshButtons();
    }

    int TabEditor::preferredHeight (int strings) noexcept
    {
        return toolbarHeight + stringGap * (std::max (1, strings) + 1) + statusHeight + 12;   // + the syllable line
    }

    void TabEditor::resized()
    {
        auto bar = getLocalBounds().removeFromTop (toolbarHeight).reduced (space::sm, 3);
        for (size_t i = 0; i < techniqueButtons.size(); ++i)
        {
            auto& b = techniqueButtons[i];
            const juce::String measureText = juce::String (techSpecs[i].label) == "Bend" ? juce::String ("Bend full") : juce::String (techSpecs[i].label);
            const int w = std::max (30, static_cast<int> (juce::GlyphArrangement::getStringWidth (font (type::caption), measureText)) + 14);
            const bool fits = bar.getWidth() >= w + 80;
            b->setVisible (fits);
            if (fits)
            {
                b->setBounds (bar.removeFromLeft (w));
                bar.removeFromLeft (2);
            }
        }
        printButton.setBounds (bar.removeFromRight (std::min (72, bar.getWidth())));
    }

    juce::Rectangle<int> TabEditor::staffArea() const
    {
        return getLocalBounds().withTrimmedTop (toolbarHeight).withTrimmedBottom (statusHeight).withTrimmedLeft (labelWidth + space::sm).withTrimmedRight (space::sm);
    }

    float TabEditor::pxPerBeat() const
    {
        const auto* pattern = studio.project().findPattern (studio.selectedPattern());
        const auto beats = pattern != nullptr ? std::max (1.0, pattern->lengthBeats()) : 4.0;
        return static_cast<float> (std::max (minPxPerBeat, staffArea().getWidth() / beats));
    }

    float TabEditor::stringY (int string, int strings) const
    {
        // Highest string on top, as tab is read.
        const auto area = staffArea();
        return static_cast<float> (area.getY() + stringGap * (strings - string));
    }

    std::vector<model::Note>* TabEditor::notesList()
    {
        auto* pattern = studio.project().findPattern (studio.selectedPattern());
        const auto ctx = context();
        if (pattern == nullptr || studio.project().findInstrument (ctx.instrument) == nullptr)
            return nullptr;
        return &pattern->notes[ctx.instrument];
    }

    model::Note* TabEditor::findNote (model::Id id)
    {
        if (auto* list = notesList())
            for (auto& n : *list)
                if (n.id == id)
                    return &n;
        return nullptr;
    }

    std::vector<model::tab::Cell> TabEditor::cells() const
    {
        const auto ctx = context();
        const auto* pattern = studio.project().findPattern (studio.selectedPattern());
        if (pattern == nullptr || ctx.tuning == nullptr)
            return {};
        const auto it = pattern->notes.find (ctx.instrument);
        if (it == pattern->notes.end())
            return {};
        return model::tab::layout (*ctx.tuning, ctx.capo, it->second);
    }

    std::string TabEditor::asciiTab() const
    {
        const auto ctx = context();
        const auto* pattern = studio.project().findPattern (studio.selectedPattern());
        if (ctx.tuning == nullptr || pattern == nullptr)
            return {};
        return model::tab::asciiTab (*ctx.tuning, cells(), pattern->lengthBeats());
    }

    void TabEditor::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        g.setColour (colour::hairline);
        g.fillRect (0, toolbarHeight - 1, getWidth(), 1);

        const auto ctx = context();
        if (ctx.tuning == nullptr)
            return;
        const auto strings = ctx.tuning->stringCount();
        const auto area = staffArea();
        const auto ppb = pxPerBeat();
        const auto* pattern = studio.project().findPattern (studio.selectedPattern());
        const auto beats = pattern != nullptr ? pattern->lengthBeats() : 4.0;
        const auto bpb = std::max (1.0, studio.project().beatsPerBar());
        const auto x0 = static_cast<float> (area.getX());

        // Beat and bar grid
        for (int b = 0; b <= static_cast<int> (std::ceil (beats)); ++b)
        {
            const auto x = x0 + static_cast<float> (b) * ppb;
            const bool bar = std::fmod (static_cast<double> (b), bpb) < 1.0e-6;
            g.setColour (bar ? colour::lineStrong : colour::line);
            g.fillRect (juce::Rectangle<float> (x, stringY (strings - 1, strings), bar ? 1.5f : 1.0f, static_cast<float> (stringGap * (strings - 1))));
        }
        // Strings and their names
        g.setFont (monoFont (type::caption));
        for (int s = 0; s < strings; ++s)
        {
            const auto y = stringY (s, strings);
            g.setColour (colour::hairline.brighter (0.2f));
            g.fillRect (juce::Rectangle<float> (x0, y, static_cast<float> (beats) * ppb, 1.0f));
            g.setColour (s == cursorStr ? colour::accent : colour::textDim);
            g.drawText (utf8 (fb::pitchName (ctx.tuning->openMidi[static_cast<size_t> (s)])),
                        juce::Rectangle<float> (static_cast<float> (space::sm), y - 7.0f, static_cast<float> (labelWidth), 14.0f), juce::Justification::centredLeft);
        }
        // Cursor (string x step)
        {
            const auto x = x0 + static_cast<float> (cursorAt) * ppb;
            const auto y = stringY (cursorStr, strings);
            g.setColour (colour::accent.withAlpha (0.25f));
            g.fillRoundedRectangle (juce::Rectangle<float> (x, y - 7.0f, std::max (10.0f, static_cast<float> (ctx.stepBeats) * ppb), 14.0f), 3.0f);
        }
        // Cells
        const auto all = cells();
        const auto issues = model::tab::validate (all);
        int unplayable = 0;
        g.setFont (monoFont (type::caption).boldened());
        for (const auto& c : all)
        {
            if (c.string < 0)
            {
                ++unplayable;
                continue;
            }
            const auto text = utf8 (model::tab::cellText (c));
            const auto x = x0 + static_cast<float> (c.startBeat) * ppb;
            const auto y = stringY (c.string, strings);
            const auto w = std::max (12.0f, static_cast<float> (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text)) + 4.0f);
            auto box = juce::Rectangle<float> (x - 1.0f, y - 7.0f, w, 14.0f);
            g.setColour (colour::panel);
            g.fillRect (box);
            const bool flagged = std::any_of (issues.begin(), issues.end(), [&c] (const auto& i) { return i.note == c.note; }) || c.pinInvalid;
            g.setColour (flagged ? colour::warning : colour::text);
            g.drawText (text, box, juce::Justification::centredLeft, false);
            if (c.technique.has (TabTechnique::palmMute))
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                g.drawText ("P.M.", juce::Rectangle<float> (x, stringY (strings - 1, strings) - 14.0f, 40.0f, 10.0f), juce::Justification::centredLeft);
                g.setFont (monoFont (type::caption).boldened());
            }
            if (c.note == selected)
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (box.expanded (1.5f), 3.0f, 1.5f);
            }
        }
        // Syllables aligned in this pattern (ADR-0206), on the same beats as the tab.
        {
            const auto placed = model::lyricalign::placedInPattern (studio.project(), studio.selectedPattern());
            g.setFont (font (type::caption));
            const auto ly = stringY (0, strings) + 8.0f;
            for (const auto& pl : placed)
            {
                const auto x = x0 + static_cast<float> (pl.beat) * ppb;
                g.setColour (pl.shown.stale ? colour::textFaint : colour::textDim);
                if (pl.shown.extend)
                    g.fillRect (juce::Rectangle<float> (x, ly + 9.0f, 12.0f, 1.0f));
                else
                    g.drawText (utf8 (pl.shown.text) + (pl.shown.hyphen ? " -" : ""), juce::Rectangle<float> (x, ly, 120.0f, 12.0f), juce::Justification::centredLeft, false);
            }
        }
        // Playhead (song beats mapped into the pattern loop)
        if (studio.isPlaying() && beats > 0.0)
        {
            const auto local = std::fmod (std::max (0.0, studio.playhead()), beats);
            const auto x = x0 + static_cast<float> (local) * ppb;
            g.setColour (colour::playhead);
            g.drawRect (juce::Rectangle<float> (x - 1.0f, stringY (strings - 1, strings) - 8.0f, 3.0f, static_cast<float> (stringGap * (strings - 1)) + 16.0f), 1.0f);
        }
        // Status line
        auto statusLine = status;
        if (statusLine.isEmpty())
        {
            if (unplayable > 0)
                statusLine = juce::String (unplayable) + (unplayable == 1 ? " note cannot" : " notes cannot") + " be played in this tuning; kept as written";
            else if (! issues.empty())
                statusLine = utf8 (issues.front().message);
            else
                statusLine = "String " + juce::String (strings - cursorStr) + ", beat " + juce::String (cursorAt + 1.0, 2) + ". Type a fret number.";
        }
        g.setFont (font (type::caption));
        g.setColour (unplayable > 0 || ! issues.empty() ? colour::warning : colour::textDim);
        g.drawText (statusLine, getLocalBounds().removeFromBottom (statusHeight).reduced (space::sm, 0), juce::Justification::centredLeft, true);
    }

    void TabEditor::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        const auto ctx = context();
        if (ctx.tuning == nullptr)
            return;
        const auto strings = ctx.tuning->stringCount();
        const auto area = staffArea();
        const auto s = juce::jlimit (0, strings - 1, static_cast<int> (std::lround ((stringY (0, strings) - static_cast<float> (e.y)) / stringGap)));
        const auto beat = std::max (0.0, (e.x - area.getX()) / static_cast<double> (pxPerBeat()));
        // A note under the pointer on that string is selected; otherwise the cursor moves there.
        selected = model::invalidId;
        for (const auto& c : cells())
            if (c.string == s && beat >= c.startBeat - 0.05 && beat < c.startBeat + std::max (0.25, c.lengthBeats))
            {
                selected = c.note;
                cursorAt = c.startBeat;
            }
        if (selected == model::invalidId)
            cursorAt = std::floor (beat / ctx.stepBeats + 1.0e-6) * ctx.stepBeats;
        cursorStr = s;
        pendingFret = -1;
        status.clear();
        refreshButtons();
        repaint();
    }

    void TabEditor::setCursor (int string, double beat)
    {
        const auto ctx = context();
        cursorStr = ctx.tuning != nullptr ? juce::jlimit (0, ctx.tuning->stringCount() - 1, string) : 0;
        cursorAt = std::max (0.0, beat);
        selected = model::invalidId;
        for (const auto& c : cells())
            if (c.string == cursorStr && std::abs (c.startBeat - cursorAt) < 1.0e-6)
                selected = c.note;
        pendingFret = -1;
        refreshButtons();
        repaint();
    }

    bool TabEditor::keyPressed (const juce::KeyPress& k)
    {
        const auto ch = k.getTextCharacter();
        if (ch >= '0' && ch <= '9' && ! k.getModifiers().isCommandDown() && ! k.getModifiers().isAltDown())
        {
            const auto now = juce::Time::getMillisecondCounter();
            typeDigit (static_cast<int> (ch - '0'), pendingFret < 0 || now - lastDigitMs > 900);
            lastDigitMs = now;
            return true;
        }
        const auto ctx = context();
        if (k == juce::KeyPress::upKey || k == juce::KeyPress::downKey)
        {
            moveString (k == juce::KeyPress::upKey ? 1 : -1);
            return true;
        }
        if (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey)
        {
            setCursor (cursorStr, cursorAt + (k == juce::KeyPress::leftKey ? -ctx.stepBeats : ctx.stepBeats));
            return true;
        }
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
        {
            deleteSelected();
            return true;
        }
        return false;   // everything else reaches the global shortcuts
    }

    void TabEditor::typeDigit (int digit, bool newEntry)
    {
        pendingFret = newEntry || pendingFret < 0 ? digit : pendingFret * 10 + digit;
        if (pendingFret > fb::defaultMaxFret)
            pendingFret = digit;
        writeFret (pendingFret);
    }

    void TabEditor::storeContext (model::Instrument& inst)
    {
        const auto ctx = context();
        if (ctx.tuning != nullptr)
        {
            inst.tabTuning = ctx.tuning->id;
            inst.tabCapo = ctx.capo;
        }
    }

    void TabEditor::writeFret (int fret)
    {
        const auto ctx = context();
        auto& song = studio.project();
        auto* pattern = song.findPattern (studio.selectedPattern());
        auto* inst = song.findInstrument (ctx.instrument);
        if (ctx.tuning == nullptr || pattern == nullptr || inst == nullptr)
        {
            status = "Choose a pattern and an instrument first";
            repaint();
            return;
        }
        const auto key = model::tab::keyForFret (*ctx.tuning, cursorStr, fret, ctx.capo);
        if (key < 0 || key > 127)
        {
            status = "Fret " + juce::String (fret) + " is not on this neck";
            repaint();
            return;
        }
        studio.checkpoint();
        auto& list = pattern->notes[ctx.instrument];
        auto* existing = findNote (selected);
        if (existing != nullptr && std::abs (existing->startBeat - cursorAt) < 1.0e-6)
        {
            existing->key = key;   // same note id, new pitch from the fret
            existing->tabString = static_cast<std::int8_t> (cursorStr);
        }
        else
        {
            model::Note n;
            n.id = song.newId();
            n.startBeat = cursorAt;
            n.lengthBeats = ctx.stepBeats;
            n.key = key;
            n.velocity = 0.85f;
            n.tabString = static_cast<std::int8_t> (cursorStr);
            list.push_back (n);
            selected = n.id;
            if (cursorAt + ctx.stepBeats > pattern->lengthBeats())
                pattern->lengthSteps = std::min (model::maxPatternSteps, static_cast<int> (std::ceil ((cursorAt + ctx.stepBeats) / model::beatsPerStep)));
        }
        storeContext (*inst);
        status.clear();
        studio.changed();
        refreshButtons();
        repaint();
    }

    void TabEditor::moveString (int delta)
    {
        const auto ctx = context();
        if (ctx.tuning == nullptr)
            return;
        const auto target = cursorStr + delta;
        if (target < 0 || target >= ctx.tuning->stringCount())
            return;
        pendingFret = -1;
        if (auto* n = findNote (selected))
        {
            // Re-string the selected note: same pitch, new fret; refuse what the string cannot play.
            auto copy = *n;
            if (! model::tab::pinString (copy, *ctx.tuning, ctx.capo, target))
            {
                status = utf8 (fb::noteName (n->key)) + " cannot be played on that string";
                repaint();
                return;
            }
            studio.checkpoint();
            n->tabString = copy.tabString;
            if (auto* inst = studio.project().findInstrument (ctx.instrument))
                storeContext (*inst);
            cursorStr = target;
            status.clear();
            studio.changed();
            repaint();
            return;
        }
        setCursor (target, cursorAt);
    }

    void TabEditor::deleteSelected()
    {
        auto* list = notesList();
        if (list == nullptr || findNote (selected) == nullptr)
            return;
        studio.checkpoint();
        list->erase (std::remove_if (list->begin(), list->end(), [this] (const model::Note& n) { return n.id == selected; }), list->end());
        selected = model::invalidId;
        studio.changed();
        refreshButtons();
        repaint();
    }

    void TabEditor::toggleTechnique (const juce::String& which)
    {
        auto* n = findNote (selected);
        if (n == nullptr)
        {
            status = "Select a note in the tab first";
            repaint();
            return;
        }
        studio.checkpoint();
        auto& t = n->tab;
        auto flip = [&t] (TabTechnique::Flag f) { t.flags = static_cast<std::uint8_t> (t.flags ^ f); };
        if (which == "H")            { flip (TabTechnique::hammerOn); t.flags &= static_cast<std::uint8_t> (~TabTechnique::pullOff); }
        else if (which == "P")       { flip (TabTechnique::pullOff); t.flags &= static_cast<std::uint8_t> (~TabTechnique::hammerOn); }
        else if (which == "Bend")    t.bend = static_cast<std::int8_t> ((t.bend + 1) % 3);
        else if (which == "Release") flip (TabTechnique::release);
        else if (which == "Slide up")   t.slide = static_cast<std::int8_t> (t.slide > 0 ? 0 : 1);
        else if (which == "Slide down") t.slide = static_cast<std::int8_t> (t.slide < 0 ? 0 : -1);
        else if (which == "P.M.")    flip (TabTechnique::palmMute);
        else if (which == "Vibrato") flip (TabTechnique::vibrato);
        else if (which == "Ghost")   { flip (TabTechnique::ghost); t.flags &= static_cast<std::uint8_t> (~TabTechnique::dead); }
        else if (which == "Dead")    { flip (TabTechnique::dead); t.flags &= static_cast<std::uint8_t> (~TabTechnique::ghost); }
        status.clear();
        studio.changed();
        refreshButtons();
        repaint();
    }

    void TabEditor::refreshButtons()
    {
        const auto* n = const_cast<TabEditor*> (this)->findNote (selected);
        for (size_t i = 0; i < techniqueButtons.size(); ++i)
        {
            auto& b = techniqueButtons[i];
            const juce::String key (techSpecs[i].label);
            b->setEnabled (n != nullptr);
            const bool on = n != nullptr && techOn (n->tab, key);
            b->setToggleState (on, juce::dontSendNotification);
            if (key == "Bend")
                b->setButtonText (n != nullptr && n->tab.bend == 1 ? juce::String ("Bend ") + juce::String::charToString (0x00bd)
                                  : n != nullptr && n->tab.bend == 2 ? juce::String ("Bend full") : juce::String ("Bend"));
        }
    }

    bool TabEditor::isTechniqueButtonOn (const juce::String& which) const
    {
        for (size_t i = 0; i < techniqueButtons.size(); ++i)
            if (juce::String (techSpecs[i].label) == which)
                return techniqueButtons[i]->getToggleState();
        return false;
    }

    juce::String TabEditor::techniqueButtonLabel (const juce::String& which) const
    {
        for (size_t i = 0; i < techniqueButtons.size(); ++i)
            if (juce::String (techSpecs[i].label) == which)
                return techniqueButtons[i]->getButtonText();
        return {};
    }

    // ================================================================ Printing

    void TabEditor::paintPrintTab (juce::Graphics& g, juce::Rectangle<float> area, const fb::Tuning& tuning,
                                   const std::vector<model::tab::Cell>& all, double fromBeat, double toBeat, double beatsPerBar)
    {
        const auto ink = juce::Colours::black, faint = juce::Colour (0xff5a5a5a);
        const auto strings = tuning.stringCount();
        const auto gap = area.getHeight() / static_cast<float> (std::max (1, strings + 1));
        const auto left = area.getX() + 34.0f;
        const auto width = area.getRight() - left;
        const auto ppb = width / static_cast<float> (std::max (1.0e-3, toBeat - fromBeat));
        auto y = [&] (int s) { return area.getY() + gap * static_cast<float> (strings - s); };
        g.setFont (juce::FontOptions (gap * 0.8f, juce::Font::bold));
        g.setColour (ink);
        g.drawText ("TAB", juce::Rectangle<float> (area.getX(), y (strings - 1), 30.0f, y (0) - y (strings - 1)), juce::Justification::centred);
        for (int s = 0; s < strings; ++s)
        {
            g.setColour (faint);
            g.fillRect (left, y (s), width, 1.0f);
        }
        for (double b = fromBeat; b <= toBeat + 1.0e-6; b += beatsPerBar)
        {
            const auto x = left + static_cast<float> (b - fromBeat) * ppb;
            g.setColour (ink);
            g.fillRect (x, y (strings - 1), 1.5f, y (0) - y (strings - 1));
            if (b > toBeat - 1.0e-6)
                break;   // the closing bar line has no number
            g.setFont (juce::FontOptions (gap * 0.7f));
            g.drawText (juce::String (static_cast<int> (std::lround (b / beatsPerBar)) + 1), juce::Rectangle<float> (x + 2.0f, y (strings - 1) - gap * 1.1f, 40.0f, gap), juce::Justification::centredLeft);
        }
        g.setFont (juce::FontOptions (gap * 0.95f, juce::Font::bold));
        for (const auto& c : all)
        {
            if (c.string < 0 || c.startBeat < fromBeat - 1.0e-6 || c.startBeat >= toBeat - 1.0e-6)
                continue;
            const auto text = utf8 (model::tab::cellText (c));
            const auto x = left + static_cast<float> (c.startBeat - fromBeat) * ppb + 3.0f;
            const auto w = static_cast<float> (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text)) + 4.0f;
            g.setColour (juce::Colours::white);
            g.fillRect (x - 2.0f, y (c.string) - gap * 0.5f, w, gap);
            g.setColour (ink);
            g.drawText (text, juce::Rectangle<float> (x, y (c.string) - gap * 0.5f, w, gap), juce::Justification::centredLeft, false);
            if (c.technique.has (TabTechnique::palmMute))
            {
                g.setFont (juce::FontOptions (gap * 0.65f));
                g.drawText ("P.M.", juce::Rectangle<float> (x, y (strings - 1) - gap * 1.9f, 50.0f, gap * 0.8f), juce::Justification::centredLeft);
                g.setFont (juce::FontOptions (gap * 0.95f, juce::Font::bold));
            }
        }
    }

    std::vector<juce::Image> renderGuitarPrint (const model::Project& song, const model::Pattern* pattern, model::Id instrument,
                                                const fb::Tuning& tuning, int capo, const GuitarPrintOptions& options)
    {
        std::vector<juce::Image> pages;
        if (! options.any())
            return pages;
        constexpr int pageW = 1240, pageH = 1754, margin = 100;   // A4 at 150 dpi
        const auto ink = juce::Colours::black;
        juce::Image page;
        std::unique_ptr<juce::Graphics> g;
        float y = 0.0f;
        auto newPage = [&]
        {
            page = juce::Image (juce::Image::RGB, pageW, pageH, true);
            g = std::make_unique<juce::Graphics> (page);
            g->fillAll (juce::Colours::white);
            pages.push_back (page);
            y = static_cast<float> (margin);
        };
        auto need = [&] (float h) { if (y + h > pageH - margin) newPage(); };
        newPage();

        // Title block
        const auto title = song.info[model::SongField::title];
        const auto author = song.info[model::SongField::author];
        g->setColour (ink);
        g->setFont (juce::FontOptions (44.0f, juce::Font::bold));
        g->drawText (title.empty() ? juce::String ("Untitled") : utf8 (title), juce::Rectangle<float> (margin, y, pageW - 2 * margin, 56.0f), juce::Justification::centred, true);
        y += 60.0f;
        if (! author.empty())
        {
            g->setFont (juce::FontOptions (26.0f));
            g->drawText (utf8 (author), juce::Rectangle<float> (margin, y, pageW - 2 * margin, 34.0f), juce::Justification::centred, true);
            y += 38.0f;
        }
        const auto* inst = song.findInstrument (instrument);
        g->setFont (juce::FontOptions (22.0f));
        juce::String sub = utf8 (tuning.name);
        if (capo > 0) sub << "  |  Capo " << capo;
        if (inst != nullptr) sub = utf8 (inst->name) + "  |  " + sub;
        g->drawText (sub, juce::Rectangle<float> (margin, y, pageW - 2 * margin, 30.0f), juce::Justification::centred, true);
        y += 56.0f;

        if (options.tablature && pattern != nullptr)
        {
            const auto it = pattern->notes.find (instrument);
            const auto cells = it != pattern->notes.end() ? model::tab::layout (tuning, capo, it->second) : std::vector<model::tab::Cell> {};
            const auto bpb = std::max (1.0, song.beatsPerBar());
            const auto total = std::max (bpb, pattern->lengthBeats());
            // Up to four bars per system, fewer when that would crowd eighth notes and syllables.
            const auto usable = static_cast<double> (pageW - 2 * margin - 34);
            const auto barsPerSystem = std::clamp (static_cast<int> (usable / (bpb * 110.0)), 1, 4);
            const auto systemBeats = bpb * barsPerSystem;
            const auto systemH = static_cast<float> (22 * (tuning.stringCount() + 1) + 40);
            const auto placed = model::lyricalign::placedInPattern (song, pattern->id);
            for (double from = 0.0; from < total - 1.0e-6; from += systemBeats)
            {
                need (systemH + (options.lyrics && ! placed.empty() ? 26.0f : 0.0f));   // a whole system (bars, numbers, frets, syllables) stays on one page
                // One scale for every system: a short last system is drawn shorter, not stretched.
                const auto to = std::min (total, from + systemBeats);
                const auto width = static_cast<float> (pageW - 2 * margin - 34) * static_cast<float> ((to - from) / systemBeats) + 34.0f;
                TabEditor::paintPrintTab (*g, juce::Rectangle<float> (margin, y + 30.0f, width, systemH - 40.0f), tuning, cells, from, to, bpb);
                if (options.lyrics && ! placed.empty())
                {
                    // The syllables of this system, on its beats, just below the tab (ADR-0206). A hyphen
                    // at the end of a system is repeated nowhere: the next syllable starts the next system.
                    const auto left = static_cast<float> (margin) + 34.0f;
                    const auto ppb = (width - 34.0f) / static_cast<float> (std::max (1.0e-3, to - from));
                    g->setFont (juce::FontOptions (22.0f));
                    float nextFree = 0.0f;   // syllables never overlap: a long one pushes the next along
                    for (size_t k = 0; k < placed.size(); ++k)
                    {
                        const auto& pl = placed[k];
                        if (pl.beat < from - 1.0e-6 || pl.beat >= to - 1.0e-6)
                            continue;
                        const auto x = std::max (left + static_cast<float> (pl.beat - from) * ppb + 3.0f, nextFree);
                        g->setColour (pl.shown.stale ? juce::Colour (0xff6a6a6a) : ink);
                        if (pl.shown.extend)
                            g->fillRect (x, y + systemH + 4.0f, 18.0f, 1.5f);
                        else
                        {
                            const bool lastInSystem = k + 1 >= placed.size() || placed[k + 1].beat >= to - 1.0e-6;
                            const auto text = utf8 (pl.shown.text) + (pl.shown.hyphen && ! lastInSystem ? " -" : (pl.shown.hyphen ? "-" : ""));
                            g->drawText (text, juce::Rectangle<float> (x, y + systemH - 12.0f, 200.0f, 26.0f), juce::Justification::centredLeft, false);
                            nextFree = x + static_cast<float> (juce::GlyphArrangement::getStringWidth (g->getCurrentFont(), text)) + 8.0f;
                        }
                    }
                    y += 22.0f;
                }
                y += systemH;
            }
            int missing = 0;
            for (const auto& c : cells) missing += c.string < 0 ? 1 : 0;
            if (missing > 0)
            {
                need (30.0f);
                g->setFont (juce::FontOptions (20.0f, juce::Font::italic));
                g->drawText (juce::String (missing) + " note(s) cannot be played in this tuning and are not shown in the tab.",
                             juce::Rectangle<float> (margin, y, pageW - 2 * margin, 26.0f), juce::Justification::centredLeft, true);
                y += 30.0f;
            }
            y += 20.0f;
        }

        if (options.lyrics && ! song.lyricsSheet.text.empty())
        {
            need (60.0f);
            g->setFont (juce::FontOptions (28.0f, juce::Font::bold));
            g->drawText ("Lyrics", juce::Rectangle<float> (margin, y, pageW - 2 * margin, 36.0f), juce::Justification::centredLeft);
            y += 46.0f;
            const auto lines = juce::StringArray::fromLines (utf8 (song.lyricsSheet.text));
            for (const auto& line : lines)
            {
                const bool heading = line.trim().startsWithChar ('[') && line.trim().endsWithChar (']');
                const juce::Font f (juce::FontOptions (heading ? 24.0f : 25.0f, heading ? juce::Font::bold : juce::Font::plain));
                juce::AttributedString as;
                as.append (line.isEmpty() ? juce::String (" ") : line, f, ink);
                juce::TextLayout layout;
                layout.createLayout (as, static_cast<float> (pageW - 2 * margin));   // long lines wrap
                const auto h = std::max (layout.getHeight(), 30.0f) + (heading ? 8.0f : 4.0f);
                need (h);
                layout.draw (*g, juce::Rectangle<float> (margin, y, pageW - 2 * margin, h));
                y += h;
            }
        }
        g.reset();
        // Page numbers on multi-page output.
        if (pages.size() > 1)
            for (size_t i = 0; i < pages.size(); ++i)
            {
                juce::Graphics pg (pages[i]);
                pg.setColour (ink);
                pg.setFont (juce::FontOptions (18.0f));
                pg.drawText (juce::String (static_cast<int> (i) + 1) + " / " + juce::String (static_cast<int> (pages.size())),
                             juce::Rectangle<float> (0, pageH - 60, pageW, 24), juce::Justification::centred);
            }
        return pages;
    }

    core::Result writeGuitarPrintPdf (const juce::File& file, const std::vector<juce::Image>& pages)
    {
        if (pages.empty())
            return core::Result::failure ("Nothing to print: choose Tablature or Lyrics");
        const auto temp = file.getSiblingFile (file.getFileName() + ".part");
        temp.deleteFile();
        if (auto r = writeImagesAsPdf (temp, pages); ! r.ok())
        {
            temp.deleteFile();
            return r;
        }
        if (! temp.moveFileTo (file))
        {
            temp.deleteFile();
            return core::Result::failure ("Could not replace " + file.getFullPathName().toStdString());
        }
        return core::Result::success();
    }
}
