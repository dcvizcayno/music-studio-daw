#include "ChordLane.h"
#include "KeyPanel.h"
#include "ChordEditing.h"

namespace ms::app
{
    using namespace ui;
    namespace h = model::harmony;

    namespace
    {
        constexpr float edgeGrab = 6.0f;
    }

    ChordLane::ChordLane (Studio& s, std::function<double (double)> b2x, std::function<double (double)> x2b, std::function<double()> grid)
        : studio (s), beatToX (std::move (b2x)), xToBeat (std::move (x2b)), gridStep (std::move (grid))
    {
        setWantsKeyboardFocus (true);
        setTitle ("Chord lane");
        setDescription ("The song's chords. Double-click to add one, press 1 to 7 to add chords of the key.");
        studio.addListener (this);
    }

    ChordLane::~ChordLane()
    {
        studio.removeListener (this);
    }

    juce::Rectangle<float> ChordLane::chordBounds (const model::ChordSymbol& c) const
    {
        const auto left = static_cast<float> (size::trackHeaderWidth);
        const auto x0 = left + static_cast<float> (beatToX (c.beat));
        const auto x1 = left + static_cast<float> (beatToX (c.beat + c.lengthBeats));
        return { x0 + 1.0f, 5.0f, std::max (2.0f, x1 - x0 - 2.0f), static_cast<float> (getHeight() - 10) };
    }

    const model::ChordSymbol* ChordLane::chordAtX (int x) const
    {
        if (x < size::trackHeaderWidth)
            return nullptr;
        return h::chordAt (studio.project(), xToBeat (x - size::trackHeaderWidth));
    }

    double ChordLane::snapped (double beat) const
    {
        const auto step = gridStep ? gridStep() : 0.0;
        // The chord lane snaps to at least a beat when the arrangement snap is off or finer.
        const auto s = step >= 1.0 ? step : 1.0;
        return std::max (0.0, std::round (beat / s) * s);
    }

    void ChordLane::paint (juce::Graphics& g)
    {
        const auto& song = studio.project();
        const auto key = h::laneKey (song);
        g.fillAll (colour::panel);
        g.setColour (colour::hairline);
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
        g.fillRect (size::trackHeaderWidth - 1, 0, 1, getHeight());

        // Header
        auto header = juce::Rectangle<int> (0, 0, size::trackHeaderWidth - 1, getHeight()).reduced (space::md, space::sm);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::medium));
        g.drawText ("CHORDS", header.removeFromTop (14), juce::Justification::centredLeft);
        g.setColour (colour::text);
        g.setFont (font (type::label, Weight::medium));
        const auto hasKey = model::scale::songKeyOf (song).has_value();
        g.drawText (juce::String::fromUTF8 (model::scale::songKeyName (key).c_str()) + (hasKey ? "" : " (no key set)"),
                    header.removeFromTop (16), juce::Justification::centredLeft, true);
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        const auto changes = static_cast<int> (song.keyChanges.size());
        g.drawText (song.chords.empty() ? "Double-click or press 1-7"
                    : juce::String (static_cast<int> (song.chords.size())) + " chords"
                          + (changes > 0 ? ", " + juce::String (changes) + (changes == 1 ? " key change" : " key changes") : juce::String()),
                    header, juce::Justification::centredLeft, true);
        if (hasKeyboardFocus (false))
        {
            g.setColour (colour::accent);
            g.drawRect (getLocalBounds().withWidth (size::trackHeaderWidth - 1), 1);
        }

        // Timeline part
        const auto left = size::trackHeaderWidth;
        g.reduceClipRegion (left, 0, getWidth() - left, getHeight());

        // Bar lines, as in the lanes below.
        const auto bar = song.beatsPerBar();
        const auto firstBar = std::floor (xToBeat (0.0) / bar);
        for (auto b = firstBar * bar; ; b += bar)
        {
            const auto x = left + beatToX (b);
            if (x > getWidth())
                break;
            g.setColour (colour::gridBar);
            g.fillRect (static_cast<float> (x), 0.0f, 1.0f, static_cast<float> (getHeight()));
        }

        if (song.chords.empty())
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawText ("No chords yet. Double-click here, or open the Chords tab and click a chord.",
                        juce::Rectangle<int> (left + space::md, 0, 600, getHeight()), juce::Justification::centredLeft, true);
        }

        for (const auto& c : song.chords)
        {
            if (c.id == dragId && drag != Drag::none && dragMoved)
                continue;
            const auto r = chordBounds (c);
            if (r.getRight() < static_cast<float> (left) || r.getX() > static_cast<float> (getWidth()))
                continue;
            // A chord that starts at a key change sits under the change's tag.
            const auto drawn = h::keyChangeAt (song, c.beat) != nullptr ? r.withTrimmedTop (11.0f) : r;
            chords::paintChord (g, drawn, c, h::keyAt (song, c.beat), c.id == studio.selectedChord(), 19.0f);
        }

        // Key changes (ADR-0074): a line at the change and the new key in a tag above it.
        for (const auto& k : song.keyChanges)
        {
            const auto x = static_cast<float> (left + beatToX (k.beat));
            if (x < static_cast<float> (left) - 80.0f || x > static_cast<float> (getWidth()))
                continue;
            const auto parsed = model::scale::parseSongKey (k.key);
            const auto label = juce::String::fromUTF8 (parsed ? model::scale::songKeyText (*parsed).c_str() : k.key.c_str());
            g.setColour (colour::text);
            g.fillRect (x - 1.0f, 0.0f, 2.0f, static_cast<float> (getHeight()));
            const auto f = font (type::caption, Weight::semibold);
            const auto w = static_cast<float> (juce::GlyphArrangement::getStringWidthInt (f, label)) + 10.0f;
            const juce::Rectangle<float> tag (x, 0.0f, w, 15.0f);
            g.fillRoundedRectangle (tag, size::radiusSmall);
            g.setColour (colour::panel);
            g.setFont (f);
            g.drawText (label, tag, juce::Justification::centred);
        }

        // Where a dragged chord will land.
        if (drag != Drag::none && dragMoved)
            if (const auto* c = h::findChord (song, dragId))
            {
                auto ghost = *c;
                ghost.beat = ghostBeat;
                ghost.lengthBeats = ghostLength;
                const auto r = chordBounds (ghost);
                chords::paintChord (g, r, ghost, h::keyAt (song, c->beat), true, 19.0f);
            }

        // Playhead
        const auto px = left + beatToX (studio.playhead());
        if (px >= left && px <= getWidth())
        {
            g.setColour (colour::playhead);
            g.fillRect (static_cast<float> (px), 0.0f, 2.0f, static_cast<float> (getHeight()));
        }
    }

    void ChordLane::mouseMove (const juce::MouseEvent& e)
    {
        const auto* c = chordAtX (e.x);
        const bool edge = c != nullptr && std::abs (chordBounds (*c).getRight() - static_cast<float> (e.x)) <= edgeGrab;
        setMouseCursor (edge ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
    }

    void ChordLane::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        drag = Drag::none;
        dragMoved = false;
        const auto beat = xToBeat (e.x - size::trackHeaderWidth);
        // A press just left of a chord's right edge also counts as on that chord.
        const auto* c = chordAtX (e.x);
        if (c == nullptr)
            c = chordAtX (e.x - static_cast<int> (edgeGrab));
        if (e.x < size::trackHeaderWidth)
        {
            if (e.mods.isPopupMenu())
                showMenu (nullptr, 0.0);
            else
                openKeyPanel (0.0);   // the key name in the header opens the Key panel
            return;
        }
        if (e.mods.isPopupMenu())
        {
            if (c != nullptr)
                studio.selectChord (c->id);
            showMenu (c, beat);
            return;
        }
        if (c == nullptr)
        {
            studio.selectChord (model::invalidId);
            return;
        }
        studio.selectChord (c->id);
        dragId = c->id;
        originalBeat = c->beat;
        originalLength = c->lengthBeats;
        ghostBeat = originalBeat;
        ghostLength = originalLength;
        dragStartBeat = beat;
        drag = std::abs (chordBounds (*c).getRight() - static_cast<float> (e.x)) <= edgeGrab ? Drag::resize : Drag::move;
    }

    void ChordLane::mouseDrag (const juce::MouseEvent& e)
    {
        if (drag == Drag::none || e.getDistanceFromDragStart() < 3)
            return;
        dragMoved = true;
        const auto beat = xToBeat (e.x - size::trackHeaderWidth);
        if (drag == Drag::move)
        {
            ghostBeat = snapped (originalBeat + (beat - dragStartBeat));
            ghostLength = originalLength;
        }
        else
        {
            const auto end = std::max (originalBeat + 0.25, snapped (beat));
            ghostBeat = originalBeat;
            ghostLength = end - originalBeat;
        }
        repaint();
    }

    void ChordLane::mouseUp (const juce::MouseEvent& e)
    {
        const auto wasDrag = drag;
        drag = Drag::none;
        if (wasDrag != Drag::none && dragMoved)
        {
            dragMoved = false;
            if (std::abs (ghostBeat - originalBeat) > 1.0e-9 || std::abs (ghostLength - originalLength) > 1.0e-9)
                chords::moveChord (studio, dragId, ghostBeat, ghostLength, true);
            repaint();
            return;
        }
        dragMoved = false;
        if (wasDrag == Drag::move && ! e.mods.isAnyModifierKeyDown())
            if (const auto* c = h::findChord (studio.project(), dragId))
                chords::audition (studio, *c);
    }

    void ChordLane::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (e.x < size::trackHeaderWidth)
            return;
        if (const auto* c = chordAtX (e.x))
        {
            studio.selectChord (c->id);
            if (onOpenChords) onOpenChords();
            return;
        }
        const auto& song = studio.project();
        const auto beat = std::floor (xToBeat (e.x - size::trackHeaderWidth) / std::max (1.0, gridStep ? gridStep() : 1.0))
                          * std::max (1.0, gridStep ? gridStep() : 1.0);
        // Fill up to the next chord, at most one chord length.
        auto length = chords::newChordLength (studio);
        for (const auto& c : song.chords)
            if (c.beat > beat + 1.0e-9)
            {
                length = std::min (length, c.beat - beat);
                break;
            }
        // A new chord continues from the one before: the next degree up a fourth is a safe default.
        auto chord = h::diatonic (0);
        if (const auto* before = h::chordBefore (song, beat))
            chord = h::diatonic (before->degree + 3);
        chords::addChordAt (studio, chord, std::max (0.0, beat), std::max (0.25, length));
        if (onOpenChords) onOpenChords();
    }

    void ChordLane::openKeyPanel (double beat)
    {
        KeyPanel::open (studio, *this, juce::Rectangle<int> (0, 0, size::trackHeaderWidth, getHeight()), beat);
    }

    bool ChordLane::keyPressed (const juce::KeyPress& key)
    {
        return chords::handleKey (studio, key);
    }

    void ChordLane::showMenu (const model::ChordSymbol* c, double beat)
    {
        juce::PopupMenu m;
        const auto id = c != nullptr ? c->id : model::invalidId;
        const auto key = h::keyAt (studio.project(), c != nullptr ? c->beat : beat);
        const auto barBeat = std::max (0.0, std::floor (beat / studio.project().beatsPerBar() + 1.0e-9) * studio.project().beatsPerBar());
        const auto changeBeat = c != nullptr ? c->beat : barBeat;
        if (c != nullptr)
        {
            m.addSectionHeader (juce::String::fromUTF8 (h::chordName (*c, key).c_str()) + "   " + chords::numeralText (*c, key));
            m.addItem (1, "Open in the Chords tab");
            m.addItem (2, "Play it", true);
            m.addSeparator();
            m.addItem (3, "Split here", beat > c->beat + 0.1 && beat < c->beat + c->lengthBeats - 0.1);
            m.addItem (4, "Duplicate after it");
            m.addItem (5, "Delete");
            m.addSeparator();
        }
        else
        {
            juce::PopupMenu add;
            for (int d = 0; d < 7; ++d)
            {
                const auto chord = h::diatonic (d);
                add.addItem (100 + d, chords::numeralText (chord, key) + "   " + juce::String::fromUTF8 (h::chordName (chord, key).c_str()));
            }
            m.addSubMenu ("Add a chord here", add);
            m.addSeparator();
        }
        m.addItem (7, changeBeat > 0.0 ? "Change the key from here..." : "Change the song key...");
        const auto* existing = h::keyChangeAt (studio.project(), changeBeat);
        m.addItem (8, "Remove the key change", existing != nullptr);
        m.addSeparator();
        m.addItem (6, "Hide the chord lane");
        auto* self = this;
        const juce::Component::SafePointer<ChordLane> safe (self);
        const auto existingId = existing != nullptr ? existing->id : model::invalidId;
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe, id, beat, changeBeat, existingId] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& st = safe->studio;
            switch (r)
            {
                case 1: st.selectChord (id); if (safe->onOpenChords) safe->onOpenChords(); break;
                case 2: if (const auto* ch = h::findChord (st.project(), id)) chords::audition (st, *ch); break;
                case 3: chords::split (st, id, safe->snapped (beat)); break;
                case 4: if (const auto copy = chords::duplicate (st, id); copy != model::invalidId) st.selectChord (copy); break;
                case 5: st.selectChord (id); chords::removeSelected (st); break;
                case 6: chords::setLaneShown (st, false); break;
                case 7: safe->openKeyPanel (changeBeat); break;
                case 8:
                    st.checkpoint();
                    if (h::removeKeyChange (st.project(), existingId, h::KeepMode::shape))
                    {
                        chords::finishEdit (st);
                        st.setMessage ("Removed the key change (chords keep their numbers)");
                    }
                    break;
                default:
                    if (r >= 100 && r < 107)
                    {
                        const auto at = std::floor (beat);
                        chords::addChordAt (st, h::diatonic (r - 100), std::max (0.0, at), chords::newChordLength (st));
                    }
                    break;
            }
        });
    }
}
