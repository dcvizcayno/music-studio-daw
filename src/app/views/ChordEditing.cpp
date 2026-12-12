#include "ChordEditing.h"
#include "InstrumentPicker.h"

#include <ms/model/Scales.h>

#include <cstring>

namespace ms::app::chords
{
    namespace h = model::harmony;

    double insertBeat (Studio& studio)
    {
        const auto& song = studio.project();
        if (const auto* c = h::findChord (song, studio.selectedChord()))
            return c->beat + c->lengthBeats;
        auto beat = std::max (0.0, std::floor (studio.playhead() + 1.0e-6));
        if (const auto* inside = h::chordAt (song, beat))
            beat = inside->beat + inside->lengthBeats;
        return beat;
    }

    void finishEdit (Studio& studio)
    {
        auto& song = studio.project();
        if (! song.chords.empty())
            song.chordLaneShown = true;   // the lane appears as soon as there is something on it
        const auto result = h::updateParts (song);
        studio.changed();
        if (! result.editedByHand.empty())
        {
            juce::String names;
            for (const auto id : result.editedByHand)
                if (const auto* p = song.findPattern (id))
                    names << (names.isEmpty() ? "" : ", ") << juce::String::fromUTF8 (p->name.c_str());
            studio.setMessage (names + (result.editedByHand.size() == 1 ? " was" : " were")
                               + " edited by hand, so it keeps its notes. Chords tab > Update parts rewrites it from the chords.");
        }
    }

    model::Id addChordAt (Studio& studio, model::ChordSymbol c, double beat, double lengthBeats)
    {
        studio.checkpoint();
        const auto id = h::placeChord (studio.project(), c, beat, lengthBeats);
        if (id == model::invalidId)
        {
            studio.setMessage ("The chord lane is full");
            return id;
        }
        finishEdit (studio);
        studio.selectChord (id);
        return id;
    }

    model::Id addChord (Studio& studio, model::ChordSymbol c, double lengthBeats)
    {
        return addChordAt (studio, c, insertBeat (studio), lengthBeats);
    }

    bool editSelected (Studio& studio, const std::function<void (model::ChordSymbol&)>& edit)
    {
        auto* c = h::findChord (studio.project(), studio.selectedChord());
        if (c == nullptr)
            return false;
        studio.checkpoint();
        c = h::findChord (studio.project(), studio.selectedChord());
        edit (*c);
        finishEdit (studio);
        return true;
    }

    bool replaceSelected (Studio& studio, model::ChordSymbol next)
    {
        return editSelected (studio, [&next] (model::ChordSymbol& c)
        {
            next.id = c.id;
            next.beat = c.beat;
            next.lengthBeats = c.lengthBeats;
            c = next;
        });
    }

    bool removeSelected (Studio& studio)
    {
        const auto id = studio.selectedChord();
        if (h::findChord (studio.project(), id) == nullptr)
            return false;
        studio.checkpoint();
        // The chord before takes the selection, so Backspace can be pressed again.
        const auto* chord = h::findChord (studio.project(), id);
        const auto* before = h::chordBefore (studio.project(), chord->beat);
        const auto next = before != nullptr ? before->id : model::invalidId;
        h::removeChord (studio.project(), id);
        finishEdit (studio);
        studio.selectChord (next);
        return true;
    }

    bool moveChord (Studio& studio, model::Id id, double beat, double lengthBeats, bool takeUndoStep)
    {
        if (h::findChord (studio.project(), id) == nullptr)
            return false;
        if (takeUndoStep)
            studio.checkpoint();
        h::setChordTime (studio.project(), id, beat, lengthBeats);
        finishEdit (studio);
        return true;
    }

    bool split (Studio& studio, model::Id id, double beat)
    {
        if (h::findChord (studio.project(), id) == nullptr)
            return false;
        auto before = studio.project();
        const auto right = h::splitChord (studio.project(), id, beat);
        if (right == model::invalidId)
            return false;
        studio.checkpointFrom (std::move (before));
        finishEdit (studio);
        return true;
    }

    model::Id duplicate (Studio& studio, model::Id id)
    {
        const auto* c = h::findChord (studio.project(), id);
        if (c == nullptr)
            return model::invalidId;
        const auto copy = *c;
        return addChordAt (studio, copy, copy.beat + copy.lengthBeats, copy.lengthBeats);
    }

    void setLaneShown (Studio& studio, bool shown)
    {
        if (studio.project().chordLaneShown == shown)
            return;
        studio.project().chordLaneShown = shown;
        studio.changed();
    }

    model::Id auditionInstrument (Studio& studio)
    {
        const auto& song = studio.project();
        for (const auto& part : song.chordParts)
            if (song.findInstrument (part.instrument) != nullptr && part.style == static_cast<int> (h::PartStyle::block))
                return part.instrument;
        const auto selected = studio.selectedInstrument();
        if (song.findInstrument (selected) != nullptr && model::scale::isPitched (song, selected))
            return selected;
        for (const auto& inst : song.instruments)
            if (model::scale::isPitched (song, inst.id))
                return inst.id;
        return model::invalidId;
    }

    void audition (Studio& studio, const model::ChordSymbol& chord)
    {
        const auto instrument = auditionInstrument (studio);
        if (instrument == model::invalidId)
        {
            studio.setMessage ("Add a pitched instrument (or write a part with Make part) to hear chords");
            return;
        }
        const auto keys = h::voice (chord, h::laneKey (studio.project()), 60);
        for (const auto k : keys)
            studio.player().previewNote (instrument, k, 0.7f, true);
        auto* s = &studio;
        juce::Timer::callAfterDelay (650, [s, instrument, keys]
        {
            for (const auto k : keys)
                s->player().previewNote (instrument, k, 0.0f, false);
        });
    }

    void makePart (Studio& studio, juce::Component* target, h::PartStyle style)
    {
        if (studio.project().chords.empty())
        {
            studio.setMessage ("Add chords first: click a pad or press 1 to 7");
            return;
        }
        auto* s = &studio;
        instrumentpicker::show (target, studio, true, [s, style] (juce::String spec)
        {
            s->checkpoint();
            const auto instrument = instrumentpicker::addFromSpec (*s, spec);
            if (instrument == model::invalidId)
            {
                s->setMessage ("Could not add that instrument");
                return;
            }
            const auto pattern = h::writePart (s->project(), instrument, style);
            s->changed();
            if (const auto* inst = s->project().findInstrument (instrument); inst != nullptr && pattern != model::invalidId)
                s->setMessage ("Wrote the " + juce::String (style == h::PartStyle::bassRoots ? "bass" : "chord")
                               + " part on " + juce::String::fromUTF8 (inst->name.c_str())
                               + ". It follows the chord lane until you edit its notes.");
        });
    }

    double& newChordBeats() noexcept
    {
        static double beats = 0.0;
        return beats;
    }

    double newChordLength (const Studio& studio)
    {
        const auto chosen = newChordBeats();
        return chosen > 0.0 ? chosen : const_cast<Studio&> (studio).project().beatsPerBar();
    }

    bool handleKey (Studio& studio, const juce::KeyPress& key)
    {
        const auto code = key.getKeyCode();
        const auto mods = key.getModifiers();
        if (mods.isCommandDown() || mods.isCtrlDown())
            return false;
        // Shifted digits arrive as their symbols on some keyboards and systems.
        static constexpr const char* shifted = "!@#$%^&";
        int degree = -1;
        if (code >= '1' && code <= '7')
            degree = code - '1';
        else if (const auto* at = std::strchr (shifted, static_cast<char> (code)); at != nullptr && code != 0)
            degree = static_cast<int> (at - shifted);
        else if (const auto ch = key.getTextCharacter(); ch >= '1' && ch <= '7')
            degree = static_cast<int> (ch - '1');
        if (degree >= 0)
        {
            const auto notes = mods.isShiftDown() ? 4 : 3;
            const auto chord = mods.isAltDown() ? h::borrowed (degree, h::Borrow::parallel, notes) : h::diatonic (degree, notes);
            addChord (studio, chord, newChordLength (studio));
            audition (studio, chord);
            return true;
        }
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            return removeSelected (studio);
        if (key == juce::KeyPress::returnKey)
        {
            if (const auto* c = h::findChord (studio.project(), studio.selectedChord()))
            {
                audition (studio, *c);
                return true;
            }
            return false;
        }
        if (key == juce::KeyPress::escapeKey && studio.selectedChord() != model::invalidId)
        {
            studio.selectChord (model::invalidId);
            return true;
        }
        return false;
    }

    void paintChord (juce::Graphics& g, juce::Rectangle<float> r, const model::ChordSymbol& c, model::scale::SongKey key,
                     bool selected, float numeralHeight)
    {
        using namespace ui;
        const auto fill = contentColour (h::chordColour (c));
        const auto radius = size::radiusSmall;
        g.setColour (fill);
        g.fillRoundedRectangle (r, radius);
        if (! h::inKey (c, key))
        {
            // Chords that leave the key (borrowed, secondary) carry diagonal stripes.
            juce::Graphics::ScopedSaveState save (g);
            juce::Path clip;
            clip.addRoundedRectangle (r, radius);
            g.reduceClipRegion (clip);
            g.setColour (colour::onContent.withAlpha (0.13f));
            for (auto x = r.getX() - r.getHeight(); x < r.getRight(); x += 9.0f)
                g.drawLine (x, r.getBottom(), x + r.getHeight(), r.getY(), 3.0f);
        }
        if (selected)
        {
            g.setColour (colour::accent);
            g.drawRoundedRectangle (r.expanded (2.0f), radius + 2.0f, 2.0f);
        }

        const auto n = h::numeral (c, key);
        auto inner = r.reduced (6.0f, 3.0f);
        if (inner.getWidth() < 8.0f)
            return;
        const auto big = displayFont (numeralHeight);
        const auto small = font (std::max (9.0f, numeralHeight * 0.5f), Weight::semibold);
        const auto base = juce::String::fromUTF8 (n.base.c_str());
        const auto figure = juce::String::fromUTF8 (n.figure.c_str());
        const auto target = juce::String::fromUTF8 (n.target.c_str());
        const auto nameText = juce::String::fromUTF8 (h::chordName (c, key).c_str());

        const bool twoLines = inner.getHeight() >= numeralHeight + 12.0f;
        auto top = twoLines ? inner.removeFromTop (numeralHeight + 1.0f) : inner;
        g.setColour (colour::onContent);
        juce::GlyphArrangement line;
        auto x = top.getX();
        const auto baseline = top.getY() + numeralHeight * 0.82f;
        line.addLineOfText (big, base, x, baseline);
        x += juce::GlyphArrangement::getStringWidth (big, base) + 1.0f;
        if (figure.isNotEmpty())
        {
            line.addLineOfText (small, figure, x, baseline - numeralHeight * 0.38f);
            x += juce::GlyphArrangement::getStringWidth (small, figure) + 1.0f;
        }
        if (target.isNotEmpty())
            line.addLineOfText (big, target, x, baseline);
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (r.reduced (3.0f, 0.0f).toNearestInt());
            line.draw (g);
        }
        if (twoLines)
        {
            g.setColour (colour::onContent.withAlpha (0.86f));
            g.setFont (font (type::caption, Weight::medium));
            g.drawText (nameText, inner.removeFromTop (14.0f).toNearestInt(), juce::Justification::centredLeft, true);
        }
    }

    juce::String numeralText (const model::ChordSymbol& c, model::scale::SongKey key)
    {
        return juce::String::fromUTF8 (h::numeral (c, key).text().c_str());
    }
}
