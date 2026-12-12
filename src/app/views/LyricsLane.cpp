#include "LyricsLane.h"

namespace ms::app
{
    using namespace ui;
    namespace ly = model::lyrics;

    namespace
    {
        constexpr float edgeGrab = 6.0f;
        juce::String text (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
    }

    LyricsLane::LyricsLane (Studio& s, std::function<double (double)> b2x, std::function<double (double)> x2b, std::function<double()> grid)
        : studio (s), beatToX (std::move (b2x)), xToBeat (std::move (x2b)), gridStep (std::move (grid))
    {
        setWantsKeyboardFocus (true);
        setTitle ("Lyrics lane");
        setDescription ("The song's lyrics over their bars. Double-click to write a line; Enter goes on to the next.");
        editor.setMultiLine (false);
        editor.setReturnKeyStartsNewLine (false);
        editor.setFont (font (type::body));
        editor.setIndents (6, 0);
        editor.setJustification (juce::Justification::centredLeft);
        editor.setTextToShowWhenEmpty ("Type the line, Enter for the next, Esc to stop", colour::textFaint);
        editor.addListener (this);
        addChildComponent (editor);
        studio.addListener (this);
    }

    LyricsLane::~LyricsLane()
    {
        editor.removeListener (this);
        studio.removeListener (this);
    }

    void LyricsLane::setShown (Studio& studio, bool shown)
    {
        if (studio.project().lyricsLaneShown == shown)
            return;
        studio.project().lyricsLaneShown = shown;
        studio.changed();
    }

    void LyricsLane::projectChanged()
    {
        if (editing != model::invalidId && ly::findLine (studio.project(), editing) == nullptr)
        {
            editing = model::invalidId;   // undone or removed under the editor
            editor.setVisible (false);
        }
        if (ly::findLine (studio.project(), selected) == nullptr)
            selected = model::invalidId;
        placeEditor();
        repaint();
    }

    double LyricsLane::snapped (double beat) const
    {
        const auto step = gridStep ? gridStep() : 0.0;
        const auto s = step >= 1.0 ? step : 1.0;
        return std::max (0.0, std::round (beat / s) * s);
    }

    juce::Rectangle<float> LyricsLane::lineBounds (double beat, double length) const
    {
        const auto left = static_cast<float> (size::trackHeaderWidth);
        const auto x0 = left + static_cast<float> (beatToX (beat));
        const auto x1 = left + static_cast<float> (beatToX (beat + length));
        return { x0 + 1.0f, 4.0f, std::max (2.0f, x1 - x0 - 2.0f), static_cast<float> (getHeight() - 8) };
    }

    const model::LyricLine* LyricsLane::lineAtX (int x) const
    {
        if (x < size::trackHeaderWidth)
            return nullptr;
        return ly::lineAt (studio.project(), xToBeat (x - size::trackHeaderWidth));
    }

    void LyricsLane::resized()
    {
        placeEditor();
    }

    void LyricsLane::placeEditor()
    {
        const auto* l = ly::findLine (studio.project(), editing);
        if (l == nullptr)
            return;
        auto r = lineBounds (l->beat, l->lengthBeats).toNearestInt();
        r.setWidth (std::max (r.getWidth(), 260));   // room to type even on a short line
        editor.setBounds (r);
    }

    void LyricsLane::paint (juce::Graphics& g)
    {
        const auto& song = studio.project();
        g.fillAll (colour::panel);
        g.setColour (colour::hairline);
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
        g.fillRect (size::trackHeaderWidth - 1, 0, 1, getHeight());

        auto header = juce::Rectangle<int> (0, 0, size::trackHeaderWidth - 1, getHeight()).reduced (space::md, space::xs);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::medium));
        g.drawText ("LYRICS", header.removeFromTop (14), juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        g.drawText (song.lyrics.empty() ? juce::String ("Double-click to write")
                                        : juce::String (static_cast<int> (song.lyrics.size())) + (song.lyrics.size() == 1 ? " line" : " lines"),
                    header, juce::Justification::centredLeft, true);
        if (hasKeyboardFocus (false))
        {
            g.setColour (colour::accent);
            g.drawRect (getLocalBounds().withWidth (size::trackHeaderWidth - 1), 1);
        }

        const auto left = size::trackHeaderWidth;
        g.reduceClipRegion (left, 0, getWidth() - left, getHeight());
        const auto bar = song.beatsPerBar();
        for (auto b = std::floor (xToBeat (0.0) / bar) * bar;; b += bar)
        {
            const auto x = left + beatToX (b);
            if (x > getWidth())
                break;
            g.setColour (colour::gridBar);
            g.fillRect (static_cast<float> (x), 0.0f, 1.0f, static_cast<float> (getHeight()));
        }

        auto drawLine = [&] (const model::LyricLine& l, double beat, double length, bool ghost)
        {
            const auto r = lineBounds (beat, length);
            if (r.getRight() < static_cast<float> (left) || r.getX() > static_cast<float> (getWidth()))
                return;
            const bool isSelected = l.id == selected;
            g.setColour (ghost ? colour::accentSoft : colour::raised);
            g.fillRoundedRectangle (r, size::radiusSmall);
            g.setColour (isSelected || ghost ? colour::accent : colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), size::radiusSmall, isSelected ? 1.5f : 1.0f);
            if (l.id == editing)
                return;
            auto inner = r.reduced (6.0f, 0.0f);
            const auto count = ly::syllables (l.text);
            if (count > 0 && inner.getWidth() > 60.0f)
            {
                g.setColour (colour::textFaint);
                g.setFont (monoFont (type::caption));
                g.drawText (juce::String (count), inner.removeFromRight (22.0f), juce::Justification::centredRight);
            }
            g.setColour (l.text.empty() ? colour::textFaint : colour::text);
            g.setFont (font (type::body));
            g.drawText (l.text.empty() ? juce::String ("(empty)") : text (l.text), inner, juce::Justification::centredLeft, true);
        };

        for (const auto& l : song.lyrics)
        {
            if (l.id == dragId && drag != Drag::none && dragMoved)
                continue;
            drawLine (l, l.beat, l.lengthBeats, false);
        }
        if (drag != Drag::none && dragMoved)
            if (const auto* l = ly::findLine (song, dragId))
                drawLine (*l, ghostBeat, ghostLength, true);

        const auto px = left + beatToX (studio.playhead());
        if (px >= left && px <= getWidth())
        {
            g.setColour (colour::playhead);
            g.fillRect (static_cast<float> (px), 0.0f, 2.0f, static_cast<float> (getHeight()));
        }
    }

    void LyricsLane::mouseMove (const juce::MouseEvent& e)
    {
        const auto* l = lineAtX (e.x);
        const bool edge = l != nullptr && std::abs (lineBounds (l->beat, l->lengthBeats).getRight() - static_cast<float> (e.x)) <= edgeGrab;
        setMouseCursor (edge ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
    }

    void LyricsLane::mouseDown (const juce::MouseEvent& e)
    {
        if (editing != model::invalidId)
            commitEdit (false);
        grabKeyboardFocus();
        drag = Drag::none;
        dragMoved = false;
        const auto beat = xToBeat (e.x - size::trackHeaderWidth);
        const auto* l = lineAtX (e.x);
        if (l == nullptr)
            l = lineAtX (e.x - static_cast<int> (edgeGrab));
        if (e.x < size::trackHeaderWidth || e.mods.isPopupMenu())
        {
            if (l != nullptr) selected = l->id;
            if (e.mods.isPopupMenu())
                showMenu (e.x < size::trackHeaderWidth ? nullptr : l, std::max (0.0, beat));
            repaint();
            return;
        }
        selected = l != nullptr ? l->id : model::invalidId;
        repaint();
        if (l == nullptr)
            return;
        dragId = l->id;
        originalBeat = ghostBeat = l->beat;
        originalLength = ghostLength = l->lengthBeats;
        dragStartBeat = beat;
        drag = std::abs (lineBounds (l->beat, l->lengthBeats).getRight() - static_cast<float> (e.x)) <= edgeGrab ? Drag::resize : Drag::move;
    }

    void LyricsLane::mouseDrag (const juce::MouseEvent& e)
    {
        if (drag == Drag::none || e.getDistanceFromDragStart() < 3)
            return;
        dragMoved = true;
        const auto beat = xToBeat (e.x - size::trackHeaderWidth);
        if (drag == Drag::move)
            ghostBeat = snapped (originalBeat + (beat - dragStartBeat));
        else
            ghostLength = std::max (originalBeat + ly::minLength, snapped (beat)) - originalBeat;
        repaint();
    }

    void LyricsLane::mouseUp (const juce::MouseEvent&)
    {
        const auto was = drag;
        drag = Drag::none;
        if (was != Drag::none && dragMoved)
        {
            dragMoved = false;
            if (std::abs (ghostBeat - originalBeat) > 1.0e-9 || std::abs (ghostLength - originalLength) > 1.0e-9)
            {
                studio.checkpoint();
                if (ly::setLineTime (studio.project(), dragId, ghostBeat, ghostLength))
                    studio.changed();
            }
            repaint();
        }
        dragMoved = false;
    }

    void LyricsLane::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (e.x < size::trackHeaderWidth)
            return;
        const auto beat = xToBeat (e.x - size::trackHeaderWidth);
        if (const auto* l = lineAtX (e.x))
            editAt (l->beat);
        else
            editAt (std::floor (beat / studio.project().beatsPerBar() + 1.0e-9) * studio.project().beatsPerBar());
    }

    void LyricsLane::editAt (double beat)
    {
        auto& song = studio.project();
        beat = std::max (0.0, beat);
        if (const auto* l = ly::lineAt (song, beat))
        {
            editing = l->id;
            editingNew = false;
        }
        else
        {
            // A new line runs one bar, or up to the next line when that comes sooner.
            double length = song.beatsPerBar();
            for (const auto& l : song.lyrics)
                if (l.beat > beat + 1.0e-9)
                {
                    length = std::min (length, l.beat - beat);
                    break;
                }
            studio.checkpoint();
            editing = ly::placeLine (song, beat, length, {});
            editingNew = true;
            if (editing == model::invalidId)
            {
                studio.setMessage ("The lyrics lane is full");
                return;
            }
            song.lyricsLaneShown = true;
            studio.changed();
        }
        selected = editing;
        const auto* l = ly::findLine (song, editing);
        editor.setText (l != nullptr ? text (l->text) : juce::String(), false);
        placeEditor();
        editor.setVisible (true);
        editor.grabKeyboardFocus();
        editor.selectAll();
        repaint();
    }

    void LyricsLane::commitEdit (bool continueWithNext)
    {
        if (editing == model::invalidId || committing)
            return;
        committing = true;
        const auto id = editing;
        editing = model::invalidId;
        editor.setVisible (false);
        auto& song = studio.project();
        const auto typed = editor.getText().toStdString();
        const auto* l = ly::findLine (song, id);
        double next = -1.0;
        if (l != nullptr)
        {
            next = l->beat + l->lengthBeats;
            if (ly::cleanLine (typed).empty() && editingNew)
            {
                ly::removeLine (song, id);   // nothing typed: no empty line left behind
                studio.changed();
                next = -1.0;
            }
            else if (ly::cleanLine (typed) != l->text)
            {
                if (! editingNew)
                    studio.checkpoint();
                ly::setLineText (song, id, typed);
                studio.changed();
                studio.setMessage (juce::String (ly::syllables (typed)) + " syllables");
            }
        }
        committing = false;
        if (continueWithNext && next >= 0.0)
            editAt (ly::freeBeatFrom (song, next));
        else
            grabKeyboardFocus();
    }

    void LyricsLane::cancelEdit()
    {
        if (editing == model::invalidId)
            return;
        const auto id = editing;
        editing = model::invalidId;
        editor.setVisible (false);
        if (editingNew)
        {
            ly::removeLine (studio.project(), id);
            studio.changed();
        }
        grabKeyboardFocus();
    }

    void LyricsLane::textEditorReturnKeyPressed (juce::TextEditor&) { commitEdit (true); }
    void LyricsLane::textEditorEscapeKeyPressed (juce::TextEditor&) { commitEdit (false); }
    void LyricsLane::textEditorFocusLost (juce::TextEditor&)
    {
        juce::Component::SafePointer<LyricsLane> safe (this);
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr && ! safe->editor.hasKeyboardFocus (true)) safe->commitEdit (false); });
    }

    bool LyricsLane::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        {
            if (selected == model::invalidId)
                return false;
            studio.checkpoint();
            if (ly::removeLine (studio.project(), selected))
                studio.changed();
            selected = model::invalidId;
            return true;
        }
        if (key == juce::KeyPress::returnKey || key == juce::KeyPress::F2Key)
        {
            if (const auto* l = ly::findLine (studio.project(), selected))
                editAt (l->beat);
            else
            {
                const auto bar = studio.project().beatsPerBar();
                editAt (ly::freeBeatFrom (studio.project(), std::floor (studio.playhead() / bar + 1.0e-9) * bar));
            }
            return true;
        }
        if (key == juce::KeyPress ('v', juce::ModifierKeys::commandModifier, 0))
        {
            const auto bar = studio.project().beatsPerBar();
            pasteText (juce::SystemClipboard::getTextFromClipboard(), std::floor (studio.playhead() / bar + 1.0e-9) * bar);
            return true;
        }
        return false;
    }

    int LyricsLane::pasteText (const juce::String& t, double beat)
    {
        if (t.trim().isEmpty())
        {
            studio.setMessage ("The clipboard has no text to paste as lyrics");
            return 0;
        }
        studio.checkpoint();
        const auto n = ly::placeText (studio.project(), t.toStdString(), std::max (0.0, beat), 1);
        if (n > 0)
            studio.project().lyricsLaneShown = true;
        studio.changed();
        studio.setMessage ("Placed " + juce::String (n) + (n == 1 ? " line" : " lines") + " of lyrics, one per bar. Drag their edges to fit the melody.");
        return n;
    }

    void LyricsLane::showMenu (const model::LyricLine* l, double beat)
    {
        const auto bar = studio.project().beatsPerBar();
        const auto barBeat = std::floor (beat / bar + 1.0e-9) * bar;
        const auto id = l != nullptr ? l->id : model::invalidId;
        juce::PopupMenu m;
        if (l != nullptr)
        {
            m.addItem (1, "Edit the line");
            m.addItem (2, "Delete the line");
            m.addSeparator();
        }
        else
            m.addItem (3, "Write a line here");
        m.addItem (4, "Paste lyrics here (a line per bar)", juce::SystemClipboard::getTextFromClipboard().trim().isNotEmpty());
        m.addItem (5, "Copy all lyrics", ! studio.project().lyrics.empty());
        m.addSeparator();
        m.addItem (6, "Hide the lyrics lane");
        juce::Component::SafePointer<LyricsLane> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe, id, barBeat] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            auto& st = safe->studio;
            switch (r)
            {
                case 1: if (const auto* line = ly::findLine (st.project(), id)) safe->editAt (line->beat); break;
                case 2: st.checkpoint(); if (ly::removeLine (st.project(), id)) st.changed(); break;
                case 3: safe->editAt (barBeat); break;
                case 4: safe->pasteText (juce::SystemClipboard::getTextFromClipboard(), barBeat); break;
                case 5:
                    juce::SystemClipboard::copyTextToClipboard (text (ly::lyricsText (st.project())));
                    st.setMessage ("Copied the lyrics with section headings");
                    break;
                case 6: setShown (st, false); break;
                default: break;
            }
        });
    }
}
