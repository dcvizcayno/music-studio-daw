#include "ChordsView.h"
#include "KeyPanel.h"
#include "ChordEditing.h"

namespace ms::app
{
    using namespace ui;
    namespace h = model::harmony;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int inspectorWidth = 372;
        constexpr int rowLabelWidth = 96;

        const h::Borrow borrowOrder[] { h::Borrow::parallel, h::Borrow::dorian, h::Borrow::phrygian, h::Borrow::lydian, h::Borrow::mixolydian };

        struct LengthChoice { int id; double beats; const char* label; };
        constexpr LengthChoice lengthChoices[] { { 1, 0.0, "1 bar" }, { 2, 0.5, "1/2 beat" }, { 3, 1.0, "1 beat" },
                                                 { 4, 2.0, "2 beats" }, { 5, 3.0, "3 beats" }, { 6, 4.0, "4 beats" },
                                                 { 7, 8.0, "8 beats" } };

        void drawRowLabel (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::medium));
            g.drawText (text, r.toNearestInt(), juce::Justification::centredLeft, true);
        }

        /** A small keyboard with `keys` lit in the accent colour (and named on the white keys
            when there is room). The keyboard spans whole octaves around the notes. */
        void drawKeys (juce::Graphics& g, juce::Rectangle<float> kb, const std::vector<int>& keys, bool names)
        {
            if (keys.empty() || kb.getWidth() < 20.0f || kb.getHeight() < 8.0f)
                return;
            const auto low = keys.front() - keys.front() % 12;
            const auto span = std::max (24, ((keys.back() - low) / 12 + 1) * 12);
            int whites = 0;
            for (int k = low; k < low + span; ++k)
                if (! juce::MidiMessage::isMidiNoteBlack (k)) ++whites;
            const auto ww = kb.getWidth() / static_cast<float> (whites);
            float x = kb.getX();
            std::vector<std::pair<int, float>> blacks;
            for (int k = low; k < low + span; ++k)
            {
                if (juce::MidiMessage::isMidiNoteBlack (k))
                {
                    blacks.push_back ({ k, x });
                    continue;
                }
                const bool hit = std::find (keys.begin(), keys.end(), k) != keys.end();
                const juce::Rectangle<float> wr (x, kb.getY(), ww - 1.0f, kb.getHeight());
                g.setColour (hit ? colour::accent : colour::pianoWhite);
                g.fillRect (wr);
                if (hit && names && ww >= 14.0f)
                {
                    g.setColour (colour::onAccent);
                    g.setFont (monoFont (9.0f));
                    g.drawText (juce::MidiMessage::getMidiNoteName (k, true, true, 4), wr.withTrimmedTop (wr.getHeight() - 12.0f).toNearestInt(), juce::Justification::centred);
                }
                x += ww;
            }
            for (const auto& [k, bx] : blacks)
            {
                const bool hit = std::find (keys.begin(), keys.end(), k) != keys.end();
                const juce::Rectangle<float> br (bx - ww * 0.3f, kb.getY(), ww * 0.6f, kb.getHeight() * 0.6f);
                g.setColour (hit ? colour::accent : colour::pianoBlack);
                g.fillRect (br);
            }
        }

        /** The card surface used by the Next, Voicings and Bass notes pages. */
        void drawCard (juce::Graphics& g, juce::Rectangle<float> r, bool hover, bool chosen)
        {
            g.setColour (hover ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (r, size::radius);
            g.setColour (chosen ? colour::accent : colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), size::radius, chosen ? 2.0f : 1.0f);
        }

        /** The notes the chord before plays, for smooth voicing (none after a gap of a bar). */
        std::vector<int> previousKeys (const model::Project& song, const model::ChordSymbol& c, model::scale::SongKey key)
        {
            const auto* before = h::chordBefore (song, c.beat);
            if (before != nullptr && c.beat - (before->beat + before->lengthBeats) < song.beatsPerBar() + 1.0e-9)
                return h::voice (*before, key, 60);
            return {};
        }

        constexpr const char* inversionNames[] { "Smooth", "Root", "1st", "2nd", "3rd" };
        constexpr const char* spreadNames[] { "Close", "Open", "Drop 2" };

        void drawHeading (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text)
        {
            if (currentLook().editorialHeadings)
            {
                g.setColour (colour::text);
                g.setFont (displayFont (type::title + 5.0f));
                g.drawText (text, r.toNearestInt(), juce::Justification::centredLeft, true);
                return;
            }
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (text.toUpperCase(), r.toNearestInt(), juce::Justification::centredLeft, true);
        }
    }

    /** The Progressions page's scrolling list (ADR-0073). */
    class ChordsView::ProgressionList final : public juce::Component
    {
    public:
        explicit ProgressionList (ChordsView& v) : owner (v) {}

        struct Row
        {
            h::Progression progression;
            bool fits = false;          ///< among the best fits after the chord before
            int savedIndex = -1;        ///< index in the saved list, -1 for the library
        };
        static constexpr int rowHeight = 52;
        static constexpr int maxShown = 8;

        void setRows (std::vector<Row> r, juce::String emptyText)
        {
            rows = std::move (r);
            empty = std::move (emptyText);
            hover = -1;
            setSize (getWidth(), std::max (rowHeight, static_cast<int> (rows.size()) * rowHeight));
            repaint();
        }
        [[nodiscard]] const std::vector<Row>& getRows() const noexcept { return rows; }

        void paint (juce::Graphics& g) override
        {
            const auto key = chords::workingKey (owner.studio);
            if (rows.empty())
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::body));
                g.drawFittedText (empty, getLocalBounds().reduced (space::sm, 0), juce::Justification::topLeft, 3);
                return;
            }
            const auto block = 50.0f, step = 54.0f;
            const auto textW = std::min (250.0f, static_cast<float> (getWidth()) * 0.3f);
            for (size_t i = 0; i < rows.size(); ++i)
            {
                const auto& row = rows[i];
                auto r = juce::Rectangle<float> (0.0f, static_cast<float> (i) * rowHeight, static_cast<float> (getWidth()), static_cast<float> (rowHeight)).reduced (0.0f, 2.0f);
                g.setColour (static_cast<int> (i) == hover ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (r, size::radius);
                auto inner = r.reduced (12.0f, 0.0f);
                auto text = inner.removeFromLeft (textW).reduced (0.0f, 6.0f);
                auto badge = inner.removeFromRight (84.0f);
                float x = inner.getX() + 4.0f;
                for (size_t c = 0; c < row.progression.chords.size() && c < maxShown; ++c)
                {
                    chords::paintChord (g, { x, r.getY() + 5.0f, block, r.getHeight() - 10.0f }, row.progression.chords[c], key, false, 15.0f);
                    x += step;
                }
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::semibold));
                g.drawText (juce::String::fromUTF8 (row.progression.name.c_str()), text.removeFromTop (text.getHeight() * 0.5f).toNearestInt(), juce::Justification::bottomLeft, true);
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                const auto feel = row.progression.feel.empty() ? juce::String::fromUTF8 (h::progressionText (row.progression, key).c_str())
                                                               : juce::String::fromUTF8 (row.progression.feel.c_str());
                g.drawText (feel, text.toNearestInt(), juce::Justification::topLeft, true);
                g.setFont (font (type::caption, Weight::semibold));
                if (row.fits)
                {
                    g.setColour (colour::text);
                    const auto w = static_cast<float> (juce::GlyphArrangement::getStringWidthInt (font (type::caption, Weight::semibold), "Fits here"));
                    g.drawText ("Fits here", badge.toNearestInt(), juce::Justification::centredRight);
                    g.setColour (colour::accent);
                    g.fillEllipse (juce::Rectangle<float> (badge.getRight() - w - 12.0f, badge.getCentreY() - 3.0f, 6.0f, 6.0f));
                }
                else if (row.savedIndex >= 0)
                {
                    g.setColour (colour::textFaint);
                    g.drawText ("Mine", badge.toNearestInt(), juce::Justification::centredRight);
                }
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto i = rowAt (e.y);
            setMouseCursor (i >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            if (i != hover) { hover = i; repaint(); }
        }
        void mouseExit (const juce::MouseEvent&) override { if (hover >= 0) { hover = -1; repaint(); } }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto i = rowAt (e.y);
            if (i < 0)
                return;
            const auto row = rows[static_cast<size_t> (i)];
            if (e.mods.isPopupMenu())
            {
                juce::PopupMenu m;
                m.addItem (1, "Add after the selected chord");
                if (row.savedIndex >= 0)
                    m.addItem (2, "Delete this saved progression");
                const juce::Component::SafePointer<ProgressionList> safe (this);
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [safe, row] (int r)
                {
                    if (safe == nullptr) return;
                    if (r == 1) safe->add (row);
                    if (r == 2) (void) safe->owner.studio.deleteSavedProgression (static_cast<std::size_t> (row.savedIndex));
                });
                return;
            }
            add (row);
        }

    private:
        int rowAt (int y) const
        {
            const auto i = y / rowHeight;
            return y >= 0 && i < static_cast<int> (rows.size()) ? i : -1;
        }

        void add (const Row& row)
        {
            auto& studio = owner.studio;
            chords::addChords (studio, row.progression.chords, chords::newChordLength (studio));
            if (! row.progression.chords.empty())
                chords::audition (studio, row.progression.chords.front());
            studio.setMessage ("Added " + juce::String::fromUTF8 (row.progression.name.c_str()) + ": "
                               + juce::String::fromUTF8 (h::progressionText (row.progression, chords::workingKey (studio)).c_str()));
        }

        ChordsView& owner;
        std::vector<Row> rows;
        juce::String empty;
        int hover = -1;
    };

    ChordsView::ChordsView (Studio& s) : studio (s)
    {
        setWantsKeyboardFocus (true);
        setTitle ("Chords");

        makePartButton.setLabel ("Make part");
        makePartButton.onClick = [this]
        {
            juce::PopupMenu m;
            m.addItem (1, "Chords on an instrument...");
            m.addItem (2, "Bass line (roots and slash basses) on an instrument...");
            const juce::Component::SafePointer<ChordsView> safe (this);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&makePartButton), [safe] (int r)
            {
                if (safe != nullptr && r != 0)
                    chords::makePart (safe->studio, &safe->makePartButton, r == 2 ? h::PartStyle::bassRoots : h::PartStyle::block);
            });
        };
        updateButton.setLabel ("Update parts");
        updateButton.onClick = [this]
        {
            if (studio.project().chordParts.empty())
            {
                studio.setMessage ("No parts yet: Make part writes one from the chords");
                return;
            }
            studio.checkpoint();
            const auto n = h::updateParts (studio.project(), true).rewritten;
            studio.changed();
            studio.setMessage ("Rewrote " + juce::String (n) + (n == 1 ? " part" : " parts") + " from the chords");
        };
        playButton.onClick = [this] { if (const auto* c = selected()) chords::audition (studio, *c); };
        deleteButton.onClick = [this] { chords::removeSelected (studio); };
        for (auto* b : { &makePartButton, &updateButton, &playButton, &deleteButton })
            addAndMakeVisible (*b);
        keyButton.setTooltip ("The key here: change the song key or the key from the selected chord on");
        keyButton.onClick = [this]
        {
            const auto* c = selected();
            KeyPanel::open (studio, keyButton, keyButton.getLocalBounds(), c != nullptr ? c->beat : 0.0);
        };
        addAndMakeVisible (keyButton);

        lengthLabel.setText ("New chord", juce::dontSendNotification);
        lengthLabel.setFont (font (type::caption));
        lengthLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (lengthLabel);
        for (const auto& c : lengthChoices)
            lengthBox.addItem (c.label, c.id);
        lengthBox.setSelectedId (1, juce::dontSendNotification);
        lengthBox.setTooltip ("Chord length: how long a chord added from a pad or key is");
        lengthBox.onChange = [this]
        {
            for (const auto& c : lengthChoices)
                if (c.id == lengthBox.getSelectedId())
                    chords::newChordBeats() = c.beats;
        };
        addAndMakeVisible (lengthBox);

        typeSwitch.onChange = [this] (int i) { sevenths = i == 1; refresh(); };
        addAndMakeVisible (typeSwitch);

        typeBox.setTextToShowWhenEmpty ("Type a chord: Cm7/G, Fadd9, E7", colour::textFaint);
        typeBox.setFont (font (type::body));
        typeBox.setIndents (28, 6);
        typeBox.setTitle ("Type a chord name");
        typeBox.onReturnKey = [this]
        {
            if (addTyped (typeBox.getText()))
                typeBox.clear();
        };
        typeBox.onEscapeKey = [this] { typeBox.clear(); grabKeyboardFocus(); };
        addAndMakeVisible (typeBox);

        // Inspector controls
        const char* qualities[] { "From the scale", "Major", "Minor", "Dominant", "Diminished", "Half-diminished", "Augmented", "Minor-major" };
        for (int i = 0; i < h::qualityCount; ++i)
            qualityBox.addItem (qualities[i], i + 1);
        qualityBox.setTooltip ("The chord's quality. From the scale stacks the scale's own thirds (I major, ii minor ...)");
        qualityBox.onChange = [this]
        {
            const auto q = qualityBox.getSelectedId() - 1;
            if (q >= 0) chords::editSelected (studio, [q] (model::ChordSymbol& c) { c.quality = q; });
        };
        sizeSwitch.onChange = [this] (int i) { chords::editSelected (studio, [i] (model::ChordSymbol& c) { c.notes = 3 + i; }); };
        inversionSwitch.onChange = [this] (int i) { chords::editSelected (studio, [i] (model::ChordSymbol& c) { c.inversion = i - 1; }); };
        bassBox.setTooltip ("Bass note: play another note in the bass (a slash chord, e.g. C/E)");
        bassBox.onChange = [this]
        {
            const auto id = bassBox.getSelectedId();
            if (id > 0) chords::editSelected (studio, [id] (model::ChordSymbol& c) { c.bass = id == 1 ? -1 : id - 2; });
        };
        targetBox.setTooltip ("Secondary dominant: makes it the dominant (V) of another degree, so it pulls towards that chord");
        targetBox.onChange = [this]
        {
            const auto id = targetBox.getSelectedId();
            if (id > 0) chords::editSelected (studio, [id] (model::ChordSymbol& c) { c.secondaryOf = id == 1 ? -1 : id; });
        };
        borrowBox.setTooltip ("Borrowed chord: take the chord from a scale that shares the key's tonic (a borrowed chord)");
        borrowBox.onChange = [this]
        {
            const auto id = borrowBox.getSelectedId();
            if (id > 0) chords::editSelected (studio, [id] (model::ChordSymbol& c) { c.borrow = id - 1; c.secondaryOf = -1; });
        };
        for (auto* c : std::initializer_list<juce::Component*> { &qualityBox, &sizeSwitch, &inversionSwitch, &bassBox, &targetBox, &borrowBox })
            addAndMakeVisible (*c);

        chips = { { h::sus2, "sus2", {} }, { h::sus4, "sus4", {} }, { h::add9, "add9", {} }, { h::add11, "add11", {} },
                  { h::add6, "6", {} }, { h::no3, "no 3rd", {} }, { h::no5, "no 5th", {} }, { h::flat5, "b5", {} },
                  { h::sharp5, "#5", {} }, { h::flat9, "b9", {} }, { h::sharp9, "#9", {} }, { h::sharp11, "#11", {} },
                  { h::flat13, "b13", {} } };

        pageSwitch.onChange = [this] (int i) { showPage (static_cast<Page> (std::clamp (i, 0, 4))); };
        addAndMakeVisible (pageSwitch);
        tagSwitch.onChange = [this] (int i) { progressionTag = i; refresh(); };
        addChildComponent (tagSwitch);
        saveProgressionButton.setLabel ("Save progression");
        saveProgressionButton.onClick = [this] { saveProgressionFromLane(); };
        addChildComponent (saveProgressionButton);
        countToggle.setTooltip ("Rank suggestions by the moves in your own songs (the songs folder from Setup > Files). Read on this computer only.");
        countToggle.onClick = [this] { studio.setCountYourSongs (countToggle.getToggleState()); };
        addChildComponent (countToggle);
        progressionList = std::make_unique<ProgressionList> (*this);
        progressionView.setViewedComponent (progressionList.get(), false);
        progressionView.setScrollBarsShown (true, false);
        progressionView.setScrollBarThickness (8);
        addChildComponent (progressionView);

        studio.addListener (this);
        refresh();
    }

    ChordsView::~ChordsView()
    {
        studio.removeListener (this);
    }

    const model::ChordSymbol* ChordsView::selected() const
    {
        return h::findChord (studio.project(), studio.selectedChord());
    }

    bool ChordsView::addTyped (const juce::String& text)
    {
        const auto chord = h::parseChord (text.trim().toStdString(), chords::workingKey (studio));
        if (! chord)
        {
            studio.setMessage ("\"" + text.trim() + "\" is not a chord name I can read. Try C, Dm7, Bb/D, F#m7b5, G7sus4 or Eadd9");
            return false;
        }
        chords::addChord (studio, *chord, chords::newChordLength (studio));
        chords::audition (studio, *chord);
        return true;
    }

    void ChordsView::refresh()
    {
        const auto& song = studio.project();
        const auto key = chords::workingKey (studio);

        // The borrow switch names the parallel scale ("C minor" in C major).
        const auto switchKey = juce::String::fromUTF8 (model::scale::songKeyText (key).c_str());
        if (borrowSwitch == nullptr || switchKey != borrowSwitchKey)
        {
            borrowSwitchKey = switchKey;
            const auto parallel = juce::String::fromUTF8 (h::borrowName (key, h::Borrow::parallel).c_str());
            borrowSwitch = std::make_unique<ui::Segmented> (std::vector<ui::Segmented::Item> {
                { parallel, {}, "The parallel scale: same tonic, the other mode" },
                { "Dorian", {}, "Minor with a raised 6th" }, { "Phrygian", {}, "Minor with a lowered 2nd" },
                { "Lydian", {}, "Major with a raised 4th" }, { "Mixolydian", {}, "Major with a lowered 7th" } });
            for (int i = 0; i < 5; ++i)
                if (borrowOrder[i] == borrowFrom)
                    borrowSwitch->setSelected (i);
            borrowSwitch->onChange = [this] (int i) { borrowFrom = borrowOrder[std::clamp (i, 0, 4)]; layoutPads(); repaint(); };
            addAndMakeVisible (*borrowSwitch);
            resized();
        }

        bassBox.clear (juce::dontSendNotification);
        bassBox.addItem ("Chord's own", 1);
        for (int pc = 0; pc < 12; ++pc)
            bassBox.addItem (juce::String::fromUTF8 (model::scale::pitchClassName (pc, key).c_str()), pc + 2);
        targetBox.clear (juce::dontSendNotification);
        targetBox.addItem ("None", 1);
        for (int d = 1; d <= 6; ++d)
            targetBox.addItem ("V of " + chords::numeralText (h::diatonic (d), key), d);
        borrowBox.clear (juce::dontSendNotification);
        for (int b = 0; b < h::borrowCount; ++b)
            borrowBox.addItem (b == 0 ? juce::String ("None (the key)") : juce::String::fromUTF8 (h::borrowName (key, static_cast<h::Borrow> (b)).c_str()), b + 1);

        const auto* c = selected();
        const bool has = c != nullptr;
        for (auto* comp : std::initializer_list<juce::Component*> { &qualityBox, &sizeSwitch, &inversionSwitch, &bassBox, &targetBox, &borrowBox, &playButton, &deleteButton })
            comp->setEnabled (has);
        if (has)
        {
            qualityBox.setSelectedId (std::clamp (c->quality, 0, h::qualityCount - 1) + 1, juce::dontSendNotification);
            sizeSwitch.setSelected (std::clamp (c->notes, 3, 7) - 3);
            inversionSwitch.setSelected (std::clamp (c->inversion, -1, 3) + 1);
            bassBox.setSelectedId (c->bass < 0 ? 1 : c->bass + 2, juce::dontSendNotification);
            targetBox.setSelectedId (c->secondaryOf < 1 ? 1 : c->secondaryOf, juce::dontSendNotification);
            borrowBox.setSelectedId (std::clamp (c->borrow, 0, h::borrowCount - 1) + 1, juce::dontSendNotification);
        }
        else
        {
            for (auto* box : { &qualityBox, &bassBox, &targetBox, &borrowBox })
                box->setSelectedId (0, juce::dontSendNotification);
        }
        updateButton.setEnabled (! song.chordParts.empty());
        keyButton.setButtonText ("Key  " + juce::String::fromUTF8 (model::scale::songKeyText (chords::workingKey (studio)).c_str()));

        // Ideas (ADR-0073): what could follow at the place a new chord would go.
        const auto ctx = chords::nextContext (studio);
        h::SuggestContext sc;
        sc.before = ctx.before;
        sc.twoBefore = ctx.twoBefore;
        sc.endsSection = ctx.endsSection;
        sc.notes = sevenths ? 4 : 3;
        sc.counts = studio.yourChordMoves();
        suggestions = h::suggestNext (key, sc);
        if (ctx.before != nullptr)
        {
            const auto barNumber = static_cast<int> (std::floor (ctx.beat / song.beatsPerBar() + 1.0e-9)) + 1;
            contextText = "After " + chords::numeralText (*ctx.before, key) + ", from bar " + juce::String (barNumber);
        }
        else
            contextText = song.chords.empty() ? "The song's first chord" : "A fresh start after a gap";
        if (ctx.endsSection)
            contextText << ". A section ends here, so cadences rank higher";
        countToggle.setToggleState (studio.countYourSongs(), juce::dontSendNotification);

        std::vector<ProgressionList::Row> rows;
        static constexpr unsigned tagBits[] { 0u, h::tagVerse, h::tagPreChorus, h::tagChorus, h::tagBridge, h::tagTurnaround };
        const auto& saved = studio.savedProgressions();
        for (size_t i = 0; i < saved.size(); ++i)
            if (progressionTag == 0 || progressionTag == 6)
                rows.push_back ({ saved[i], false, static_cast<int> (i) });
        if (progressionTag != 6)
        {
            std::vector<ProgressionList::Row> library;
            for (auto& prog : h::builtinProgressions (key))
                if (progressionTag == 0 || (prog.tags & tagBits[std::clamp (progressionTag, 0, 5)]) != 0)
                    library.push_back ({ std::move (prog), false, -1 });
            if (ctx.before != nullptr)
            {
                // Best fits first; the top three are marked.
                std::vector<std::pair<double, size_t>> order;
                for (size_t i = 0; i < library.size(); ++i)
                    order.push_back ({ h::progressionFit (library[i].progression, key, sc), i });
                std::stable_sort (order.begin(), order.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
                std::vector<ProgressionList::Row> sorted;
                for (size_t i = 0; i < order.size(); ++i)
                {
                    sorted.push_back (library[order[i].second]);
                    sorted.back().fits = i < 3;
                }
                library = std::move (sorted);
            }
            for (auto& row : library)
                rows.push_back (std::move (row));
        }
        progressionList->setRows (std::move (rows), progressionTag == 6
            ? "No saved progressions yet. Select the first chord of a progression on the chord lane and press Save progression."
            : "No progressions with this tag.");

        layoutPads();
        layoutPage();
        repaint();
    }

    void ChordsView::showPage (Page next)
    {
        currentPage = next;
        pageSwitch.setSelected (static_cast<int> (next));
        if (next == Page::next && studio.yourChordMoves() == nullptr)
            studio.refreshChordIndex();
        resized();
        refresh();
    }

    void ChordsView::saveProgressionFromLane()
    {
        const auto& song = studio.project();
        const auto key = chords::workingKey (studio);
        const auto* first = selected();
        if (first == nullptr)
        {
            studio.setMessage ("Select the first chord of the progression on the chord lane, then Save progression");
            return;
        }
        h::Progression prog;
        double end = first->beat;
        for (const auto& c : song.chords)
        {
            if (c.beat < first->beat - 1.0e-9)
                continue;
            if (prog.chords.size() >= 8 || c.beat - end > 1.0e-6)
                break;
            if (! prog.chords.empty() && std::any_of (song.markers.begin(), song.markers.end(), [&c] (const model::Marker& m) { return std::abs (m.beat - c.beat) < 1.0 / 32.0; }))
                break;   // a new section starts here
            prog.chords.push_back (c);
            end = c.beat + c.lengthBeats;
        }
        prog.name = h::progressionText (prog, key);
        const auto title = juce::String::fromUTF8 (song.info[model::SongField::title].c_str()).trim();
        prog.feel = title.isNotEmpty() ? ("From " + title).toStdString() : std::string ("Saved from the chord lane");
        prog.tags = h::tagVerse;
        const auto n = prog.chords.size();
        if (studio.saveProgression (prog))
            studio.setMessage ("Saved " + juce::String::fromUTF8 (prog.name.c_str()) + " (" + juce::String (static_cast<int> (n)) + " chords) to your progressions");
        else
            studio.setMessage ("Could not write your progressions file");
        progressionTag = 6;
        tagSwitch.setSelected (6);
        refresh();
    }

    void ChordsView::layoutPage()
    {
        cards.clear();
        hoverCard = -1;
        const auto key = chords::workingKey (studio);
        auto area = pageArea;
        if (area.isEmpty())
            return;

        if (currentPage == Page::next)
        {
            auto top = area.removeFromTop (24);
            countToggle.setBounds (top.removeFromRight (128).withSizeKeepingCentre (128, 24));
            top.removeFromRight (space::sm);
            statusLine = top.removeFromRight (std::min (240, top.getWidth() / 2)).toFloat();
            infoLine = top.toFloat();
            area.removeFromTop (space::sm);
            const auto cols = 3;
            const auto rowsN = static_cast<int> ((suggestions.size() + cols - 1) / cols);
            const auto gap = 8.0f;
            const auto w = (static_cast<float> (area.getWidth()) - gap * (cols - 1)) / cols;
            const auto hgt = std::min (104.0f, (static_cast<float> (area.getHeight()) - gap * static_cast<float> (std::max (0, rowsN - 1))) / static_cast<float> (std::max (1, rowsN)));
            for (size_t i = 0; i < suggestions.size(); ++i)
            {
                const auto col = static_cast<int> (i) % cols, row = static_cast<int> (i) / cols;
                cards.push_back ({ { static_cast<float> (area.getX()) + static_cast<float> (col) * (w + gap), static_cast<float> (area.getY()) + static_cast<float> (row) * (hgt + gap), w, hgt },
                                   suggestions[i].chord, static_cast<int> (i), 0 });
            }
            return;
        }
        if (currentPage == Page::progressions)
        {
            auto top = area.removeFromTop (28);
            saveProgressionButton.setBounds (top.removeFromRight (156));
            top.removeFromRight (space::md);
            tagSwitch.setBounds (top.removeFromLeft (std::min (480, top.getWidth())));
            area.removeFromTop (space::sm);
            progressionView.setBounds (area);
            progressionList->setSize (area.getWidth() - 10, progressionList->getHeight());
            return;
        }

        infoLine = area.removeFromTop (24).toFloat();
        area.removeFromTop (space::sm);
        const auto* c = selected();
        if (c == nullptr)
            return;
        const auto gap = 8.0f;
        if (currentPage == Page::voicings)
        {
            const auto cols = std::clamp (c->notes, 3, 7) >= 4 ? 5 : 4;
            const auto labelW = 64.0f;
            const auto w = (static_cast<float> (area.getWidth()) - labelW - gap * static_cast<float> (cols - 1)) / static_cast<float> (cols);
            const auto hgt = std::min (84.0f, (static_cast<float> (area.getHeight()) - gap * 2.0f) / 3.0f);
            for (int row = 0; row < h::spreadCount; ++row)
                for (int col = 0; col < cols; ++col)
                {
                    auto chord = *c;
                    chord.voicing = row;
                    chord.inversion = col - 1;
                    cards.push_back ({ { static_cast<float> (area.getX()) + labelW + static_cast<float> (col) * (w + gap),
                                         static_cast<float> (area.getY()) + static_cast<float> (row) * (hgt + gap), w, hgt },
                                       chord, row, col - 1 });
                }
            return;
        }
        if (currentPage == Page::bass)
        {
            std::vector<int> basses { -1 };
            const auto root = h::rootOf (*c, key);
            const auto own = h::scaleOf (key, h::Borrow::none);
            for (const auto step : own)
            {
                const auto pc = (key.tonic + step) % 12;
                if (pc != root)
                    basses.push_back (pc);
            }
            const auto cols = 4;
            const auto rowsN = static_cast<int> ((basses.size() + cols - 1) / cols);
            const auto w = (static_cast<float> (area.getWidth()) - gap * (cols - 1)) / cols;
            const auto hgt = std::min (96.0f, (static_cast<float> (area.getHeight()) - gap * static_cast<float> (rowsN - 1)) / static_cast<float> (rowsN));
            for (size_t i = 0; i < basses.size(); ++i)
            {
                auto chord = *c;
                chord.bass = basses[i];
                const auto col = static_cast<int> (i) % cols, row = static_cast<int> (i) / cols;
                cards.push_back ({ { static_cast<float> (area.getX()) + static_cast<float> (col) * (w + gap), static_cast<float> (area.getY()) + static_cast<float> (row) * (hgt + gap), w, hgt },
                                   chord, basses[i], 0 });
            }
        }
    }

    void ChordsView::paintNext (juce::Graphics& g)
    {
        const auto key = chords::workingKey (studio);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawText (contextText, infoLine.toNearestInt(), juce::Justification::centredLeft, true);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption));
        g.drawText (studio.chordIndexStatus(), statusLine.toNearestInt(), juce::Justification::centredRight, true);

        for (size_t i = 0; i < cards.size() && i < suggestions.size(); ++i)
        {
            const auto& card = cards[i];
            const auto& sug = suggestions[i];
            drawCard (g, card.bounds, static_cast<int> (i) == hoverCard, false);
            auto r = card.bounds.reduced (8.0f);
            const auto chordRect = r.removeFromLeft (std::min (88.0f, r.getWidth() * 0.32f));
            chords::paintChord (g, chordRect, sug.chord, key, false, chordRect.getHeight() >= 60.0f ? 24.0f : 18.0f);
            r.removeFromLeft (10.0f);

            auto top = r.removeFromTop (18.0f);
            const auto strength = juce::String (h::strengthName (sug.strength)).toUpperCase();
            g.setFont (font (type::caption, Weight::semibold));
            if (sug.strength == h::Strength::strong)
            {
                // Strong moves get an accent dot; the word itself stays in text colour for contrast.
                g.setColour (colour::accent);
                g.fillEllipse (top.removeFromLeft (12.0f).withSizeKeepingCentre (6.0f, 6.0f));
            }
            g.setColour (sug.strength == h::Strength::strong ? colour::text : colour::textDim);
            const auto sw = juce::GlyphArrangement::getStringWidthInt (font (type::caption, Weight::semibold), strength) + 8;
            g.drawText (strength, top.removeFromLeft (static_cast<float> (sw)).toNearestInt(), juce::Justification::centredLeft);
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawText (juce::String (h::functionName (h::functionOf (sug.chord, key))) + "  " + juce::String::fromUTF8 (h::chordName (sug.chord, key).c_str()),
                        top.toNearestInt(), juce::Justification::centredLeft, true);

            auto bottom = r.removeFromBottom (sug.yourCount > 0 ? 16.0f : 0.0f);
            if (sug.yourCount > 0)
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption, Weight::medium));
                g.drawText ("Your songs: " + juce::String (sug.yourCount) + juce::String::fromUTF8 ("\xc3\x97"), bottom.toNearestInt(), juce::Justification::centredLeft, true);
            }
            g.setColour (colour::text);
            g.setFont (font (type::body));
            g.drawFittedText (juce::String::fromUTF8 (sug.reason.c_str()), r.reduced (0.0f, 2.0f).toNearestInt(), juce::Justification::topLeft,
                              std::max (1, static_cast<int> (r.getHeight() / 17.0f)), 1.0f);
        }
        if (suggestions.empty())
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::body));
            g.drawText ("No suggestions here.", pageArea.withTrimmedTop (32), juce::Justification::topLeft);
        }
    }

    void ChordsView::paintVoicings (juce::Graphics& g)
    {
        const auto& song = studio.project();
        const auto key = chords::workingKey (studio);
        const auto* c = selected();
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        if (c == nullptr)
        {
            g.drawText ("Select a chord on the chord lane to see its voicings.", infoLine.toNearestInt(), juce::Justification::centredLeft, true);
            return;
        }
        g.drawText (juce::String::fromUTF8 (h::chordName (*c, key).c_str()) + " spread three ways in every inversion. Smooth picks the inversion nearest the chord before.",
                    infoLine.toNearestInt(), juce::Justification::centredLeft, true);
        const auto prev = previousKeys (song, *c, key);
        for (size_t i = 0; i < cards.size(); ++i)
        {
            const auto& card = cards[i];
            const bool chosen = c->voicing == card.index && c->inversion == card.extra;
            drawCard (g, card.bounds, static_cast<int> (i) == hoverCard, chosen);
            if (card.extra == -1)
                drawRowLabel (g, { static_cast<float> (pageArea.getX()), card.bounds.getY(), 60.0f, card.bounds.getHeight() }, spreadNames[std::clamp (card.index, 0, 2)]);
            auto r = card.bounds.reduced (8.0f, 6.0f);
            auto label = r.removeFromTop (16.0f);
            g.setColour (chosen ? colour::text : colour::textDim);
            g.setFont (font (type::caption, chosen ? Weight::semibold : Weight::medium));
            const auto keys = h::voice (card.chord, key, 60, card.extra < 0 && ! prev.empty() ? &prev : nullptr);
            juce::String notes;
            for (const auto k : keys)
                notes << (notes.isEmpty() ? "" : " ") << juce::MidiMessage::getMidiNoteName (k, true, false, 4);
            g.drawText (inversionNames[std::clamp (card.extra + 1, 0, 4)], label.toNearestInt(), juce::Justification::centredLeft);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption - 1.0f));
            g.drawText (notes, label.toNearestInt(), juce::Justification::centredRight, true);
            r.removeFromTop (4.0f);
            drawKeys (g, r, keys, false);
        }
    }

    void ChordsView::paintBass (juce::Graphics& g)
    {
        const auto key = chords::workingKey (studio);
        const auto* c = selected();
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        if (c == nullptr)
        {
            g.drawText ("Select a chord on the chord lane to put it over another bass note.", infoLine.toNearestInt(), juce::Justification::centredLeft, true);
            return;
        }
        g.drawText (juce::String::fromUTF8 (h::chordName (*c, key).c_str()) + " over each note of " + juce::String::fromUTF8 (model::scale::songKeyName (key).c_str()),
                    infoLine.toNearestInt(), juce::Justification::centredLeft, true);
        const auto root = h::rootOf (*c, key);
        const auto tones = h::intervals (*c, key);
        const auto toneName = [] (int semis) -> juce::String
        {
            switch (semis)
            {
                case 0: return "Root";
                case 2: return "2nd";
                case 3: case 4: return "3rd";
                case 5: return "4th";
                case 6: case 7: case 8: return "5th";
                case 9: return "6th";
                case 10: case 11: return "7th";
                case 13: case 14: case 15: return "9th";
                case 17: case 18: return "11th";
                case 20: case 21: return "13th";
                default: return "Chord tone";
            }
        };
        for (size_t i = 0; i < cards.size(); ++i)
        {
            const auto& card = cards[i];
            const auto bass = card.index;
            const bool chosen = c->bass == bass;
            drawCard (g, card.bounds, static_cast<int> (i) == hoverCard, chosen);
            auto r = card.bounds.reduced (10.0f, 8.0f);
            g.setColour (colour::text);
            g.setFont (monoFont (type::title));
            g.drawText (juce::String::fromUTF8 (h::chordName (card.chord, key).c_str()), r.removeFromTop (24.0f).toNearestInt(), juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawText (chords::numeralText (card.chord, key), r.removeFromTop (18.0f).toNearestInt(), juce::Justification::centredLeft, true);
            juce::String why;
            if (bass < 0)
                why = "The chord's own bass";
            else
            {
                const auto rel = ((bass - root) % 12 + 12) % 12;
                const auto at = std::find_if (tones.begin(), tones.end(), [rel] (int t) { return t % 12 == rel; });
                if (at != tones.end())
                    why = toneName (*at) + " in the bass: an inversion, for smooth bass lines";
                else
                    why = "Not in the chord: a pedal or passing bass";
                if (bass == root)
                    why = "The root";
            }
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawFittedText (why, r.toNearestInt(), juce::Justification::topLeft, 2, 1.0f);
        }
    }

    int ChordsView::cardAt (juce::Point<float> p) const
    {
        for (size_t i = 0; i < cards.size(); ++i)
            if (cards[i].bounds.contains (p))
                return static_cast<int> (i);
        return -1;
    }

    void ChordsView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        makePartButton.setBounds (bar.removeFromRight (110));
        bar.removeFromRight (space::xs);
        updateButton.setBounds (bar.removeFromRight (124));
        bar.removeFromRight (space::md);
        lengthBox.setBounds (bar.removeFromRight (104));
        bar.removeFromRight (space::xs);
        lengthLabel.setBounds (bar.removeFromRight (72));
        bar.removeFromRight (space::md);
        keyButton.setBounds (bar.removeFromRight (130));

        inspectorArea = r.removeFromRight (std::min (inspectorWidth, r.getWidth() / 2));
        paletteArea = r;

        // Palette: heading row with the triads/sevenths switch and the chord box.
        auto p = paletteArea.reduced (space::lg, space::md);
        auto head = p.removeFromTop (28);
        pageSwitch.setBounds (head.removeFromLeft (std::min (480, head.getWidth() * 56 / 100)));
        head.removeFromLeft (space::md);
        typeSwitch.setBounds (head.removeFromLeft (std::min (120, head.getWidth() / 3)));
        head.removeFromLeft (space::md);
        typeBox.setBounds (head);
        keyRowLabel = {};
        p.removeFromTop (space::sm);
        pageArea = p;

        const bool pads = currentPage == Page::pads;
        typeSwitch.setVisible (pads || currentPage == Page::next);
        if (borrowSwitch != nullptr)
            borrowSwitch->setVisible (pads);
        tagSwitch.setVisible (currentPage == Page::progressions);
        saveProgressionButton.setVisible (currentPage == Page::progressions);
        progressionView.setVisible (currentPage == Page::progressions);
        countToggle.setVisible (currentPage == Page::next);

        const auto rows = p;
        const auto avail = rows.getHeight() - 28 - 20 - 22 - space::sm * 3;
        const auto keyPadH = std::clamp (avail * 40 / 100, 44, 72);
        const auto otherPadH = std::clamp (avail * 30 / 100, 36, 56);

        auto keyRow = p.removeFromTop (keyPadH);
        p.removeFromTop (space::sm);
        auto borrowHead = p.removeFromTop (28);
        borrowRowLabel = borrowHead.removeFromLeft (110).toFloat();
        if (borrowSwitch != nullptr)
            borrowSwitch->setBounds (borrowHead.removeFromLeft (std::min (440, borrowHead.getWidth())));
        p.removeFromTop (space::xs);
        auto borrowRow = p.removeFromTop (otherPadH);
        p.removeFromTop (space::sm);
        secondaryRowLabel = p.removeFromTop (20).toFloat();
        auto secondaryRow = p.removeFromTop (otherPadH);
        p.removeFromTop (space::xs);
        hintArea = p.removeFromTop (22).toFloat();

        // Pad bounds are kept as rows and filled in layoutPads().
        labelRows[0] = keyRow;
        labelRows[1] = borrowRow;
        labelRows[2] = secondaryRow;

        // Inspector
        auto ins = inspectorArea.reduced (space::lg, space::md);
        titleArea = ins.removeFromTop (34);
        auto row = [&ins] { auto x = ins.removeFromTop (28); ins.removeFromTop (space::xs + 2); return x; };
        auto place = [] (juce::Rectangle<int> rr, juce::Component& comp) { rr.removeFromLeft (rowLabelWidth); comp.setBounds (rr); };
        labelRows[3] = row(); place (labelRows[3], qualityBox);
        labelRows[4] = row(); place (labelRows[4], sizeSwitch);
        // Shape chips: as many rows as the inspector width needs
        {
            auto chipArea = ins;
            labelRows[5] = chipArea.removeFromLeft (rowLabelWidth).withHeight (24);
            auto cx = static_cast<float> (chipArea.getX());
            auto cy = static_cast<float> (chipArea.getY());
            const auto right = static_cast<float> (chipArea.getRight());
            for (auto& chip : chips)
            {
                const auto w = juce::GlyphArrangement::getStringWidth (font (type::caption, Weight::medium), chip.label) + 18.0f;
                if (cx + w > right && cx > static_cast<float> (chipArea.getX()))
                {
                    cx = static_cast<float> (chipArea.getX());
                    cy += 28.0f;
                }
                chip.bounds = { cx, cy, w, 24.0f };
                cx += w + 4.0f;
            }
            ins.removeFromTop (static_cast<int> (cy) - ins.getY() + 24 + space::xs + 2);
        }
        labelRows[6] = row(); place (labelRows[6], inversionSwitch);
        auto pair = row();
        labelRows[7] = pair;
        {
            auto left = pair.removeFromLeft ((pair.getWidth() + rowLabelWidth) / 2);
            left.removeFromLeft (rowLabelWidth);
            bassBox.setBounds (left.withTrimmedRight (space::sm));
            pair.removeFromLeft (44);
            targetBox.setBounds (pair);
        }
        auto borrowLine = row();
        borrowLine.removeFromLeft (rowLabelWidth);
        borrowBox.setBounds (borrowLine);
        keyboardArea = ins.removeFromTop (std::min (46, std::max (0, ins.getHeight())));

        auto buttons = titleArea;
        deleteButton.setBounds (buttons.removeFromRight (28).withSizeKeepingCentre (28, 28));
        buttons.removeFromRight (space::xs);
        playButton.setBounds (buttons.removeFromRight (28).withSizeKeepingCentre (28, 28));

        layoutPads();
        layoutPage();
    }

    void ChordsView::layoutPads()
    {
        padList.clear();
        if (currentPage != Page::pads)
            return;
        const auto notes = sevenths ? 4 : 3;
        const auto gap = 6.0f;
        const auto rowOf = [&] (juce::Rectangle<int> rr, int slots)
        {
            std::vector<juce::Rectangle<float>> out;
            const auto w = (static_cast<float> (rr.getWidth()) - gap * 6.0f) / 7.0f;
            for (int i = 0; i < slots; ++i)
                out.push_back ({ static_cast<float> (rr.getX()) + static_cast<float> (i) * (w + gap), static_cast<float> (rr.getY()),
                                 w, static_cast<float> (rr.getHeight()) });
            return out;
        };
        const auto keyCells = rowOf (labelRows[0], 7);
        for (int d = 0; d < 7; ++d)
            padList.push_back ({ h::diatonic (d, notes), keyCells[static_cast<size_t> (d)], d + 1 });
        const auto borrowCells = rowOf (labelRows[1], 7);
        for (int d = 0; d < 7; ++d)
            padList.push_back ({ h::borrowed (d, borrowFrom, notes), borrowCells[static_cast<size_t> (d)], 0 });
        const auto secondaryCells = rowOf (labelRows[2], 5);
        for (int t = 1; t <= 5; ++t)
        {
            model::ChordSymbol c;
            c.secondaryOf = t;
            c.notes = notes;
            padList.push_back ({ c, secondaryCells[static_cast<size_t> (t - 1)], 0 });
        }
    }

    void ChordsView::paint (juce::Graphics& g)
    {
        const auto& song = studio.project();
        const auto key = chords::workingKey (studio);
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});

        // Palette
        const auto keyName = juce::String::fromUTF8 (model::scale::songKeyName (key).c_str());
        drawIcon (g, icons::search(), typeBox.getBounds().removeFromLeft (28).toFloat().withSizeKeepingCentre (14.0f, 14.0f), colour::textFaint);
        if (currentPage == Page::next) paintNext (g);
        else if (currentPage == Page::voicings) paintVoicings (g);
        else if (currentPage == Page::bass) paintBass (g);
        if (currentPage == Page::pads)
        {
            drawRowLabel (g, borrowRowLabel, "Borrowed from");
            drawRowLabel (g, secondaryRowLabel, "Secondary dominants: point at the next chord");

            const auto* sel = selected();
            for (size_t i = 0; i < padList.size(); ++i)
            {
                const auto& pad = padList[i];
                const bool matches = sel != nullptr && sel->sameChord ([&] { auto c = pad.chord; c.inversion = sel->inversion; c.bass = sel->bass; c.shape = sel->shape; return c; }());
                auto r = pad.bounds;
                if (static_cast<int> (i) == hoverPad)
                    r = r.translated (0.0f, -1.0f);
                chords::paintChord (g, r, pad.chord, key, matches, r.getHeight() >= 60.0f ? 28.0f : 22.0f);
                if (pad.keyNumber > 0)
                {
                    g.setColour (colour::onContent.withAlpha (0.7f));
                    g.setFont (monoFont (type::caption));
                    g.drawText (juce::String (pad.keyNumber), r.reduced (6.0f, 4.0f).removeFromTop (14.0f).toNearestInt(), juce::Justification::topRight);
                }
            }
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawText (keyName + (model::scale::songKeyOf (song) ? "" : " (no key set)")
                            + ". Click adds after the selected chord; right-click replaces it. Keys 1-7, Shift sevenths, Alt borrowed, [ ] length, I inversion.",
                        hintArea.toNearestInt(), juce::Justification::centredLeft, true);
        }

        // Inspector
        g.setColour (colour::raised);
        g.fillRect (inspectorArea);
        g.setColour (colour::hairline);
        g.fillRect (inspectorArea.getX(), inspectorArea.getY(), 1, inspectorArea.getHeight());
        paintInspector (g, inspectorArea);
    }

    void ChordsView::paintInspector (juce::Graphics& g, juce::Rectangle<int>)
    {
        const auto& song = studio.project();
        const auto key = chords::workingKey (studio);
        const auto* c = selected();
        auto title = titleArea.withTrimmedRight (64);
        if (c == nullptr)
        {
            drawHeading (g, title.toFloat(), "Chord");
            g.setColour (colour::textDim);
            g.setFont (font (type::body));
            g.drawFittedText ("Select a chord on the chord lane, or click a pad to add one.",
                              labelRows[3].getUnion (labelRows[4]).withTrimmedLeft (0), juce::Justification::topLeft, 3);
            return;
        }
        // Name in mono figures and the numeral beside it.
        g.setColour (colour::text);
        g.setFont (monoFont (type::title + 3.0f));
        const auto name = juce::String::fromUTF8 (h::chordName (*c, key).c_str());
        const auto nameWidth = juce::GlyphArrangement::getStringWidthInt (monoFont (type::title + 3.0f), name);
        g.drawText (name, title.removeFromLeft (nameWidth + 4), juce::Justification::centredLeft);
        title.removeFromLeft (space::sm);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        const auto bar = song.beatsPerBar();
        const auto barNumber = static_cast<int> (std::floor (c->beat / bar + 1.0e-9)) + 1;
        juce::String where = chords::numeralText (*c, key) + "   bar " + juce::String (barNumber);
        g.drawText (where, title, juce::Justification::centredLeft, true);

        const char* labels[] { "", "", "", "Quality", "Type", "Shape", "Inversion", "Bass" };
        for (int i = 3; i < 8; ++i)
            drawRowLabel (g, labelRows[static_cast<size_t> (i)].withWidth (rowLabelWidth).toFloat(), labels[i]);
        drawRowLabel (g, juce::Rectangle<int> (bassBox.getRight() + space::sm, labelRows[7].getY(), 40, 28).toFloat(), "V of");
        drawRowLabel (g, juce::Rectangle<int> (labelRows[7].getX(), borrowBox.getY(), rowLabelWidth, 28).toFloat(), "Borrowed");

        for (const auto& chip : chips)
        {
            const bool on = (c->shape & chip.bit) != 0;
            g.setColour (on ? colour::accentSoft : colour::control);
            g.fillRoundedRectangle (chip.bounds, chip.bounds.getHeight() * 0.5f);
            g.setColour (on ? colour::accent : colour::line);
            g.drawRoundedRectangle (chip.bounds.reduced (0.5f), chip.bounds.getHeight() * 0.5f, 1.0f);
            g.setColour (on ? colour::text : colour::textDim);
            g.setFont (font (type::caption, Weight::medium));
            g.drawText (chip.label, chip.bounds.toNearestInt(), juce::Justification::centred);
        }

        // The notes it plays, on two octaves from the C below the lowest note.
        if (keyboardArea.getHeight() >= 30)
        {
            const auto prev = previousKeys (song, *c, key);
            drawKeys (g, keyboardArea.toFloat(), h::voice (*c, key, 60, prev.empty() ? nullptr : &prev), true);
        }
    }

    int ChordsView::padAt (juce::Point<float> p) const
    {
        for (size_t i = 0; i < padList.size(); ++i)
            if (padList[i].bounds.contains (p))
                return static_cast<int> (i);
        return -1;
    }

    int ChordsView::chipAt (juce::Point<float> p) const
    {
        for (size_t i = 0; i < chips.size(); ++i)
            if (chips[i].bounds.contains (p))
                return static_cast<int> (i);
        return -1;
    }

    void ChordsView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        const auto pos = e.position;
        if (const auto i = cardAt (pos); i >= 0)
        {
            const auto card = cards[static_cast<size_t> (i)];
            if (currentPage == Page::next)
            {
                if (! e.mods.isPopupMenu() || ! chords::replaceSelected (studio, card.chord))
                    chords::addChord (studio, card.chord, chords::newChordLength (studio));
                chords::audition (studio, card.chord);
            }
            else
            {
                const auto chosen = card.chord;
                chords::editSelected (studio, [&chosen] (model::ChordSymbol& c)
                {
                    c.voicing = chosen.voicing;
                    c.inversion = chosen.inversion;
                    c.bass = chosen.bass;
                });
                if (const auto* c = selected())
                    chords::audition (studio, *c);
            }
            return;
        }
        if (const auto i = padAt (pos); i >= 0)
        {
            const auto chord = padList[static_cast<size_t> (i)].chord;
            if (e.mods.isPopupMenu())
            {
                if (! chords::replaceSelected (studio, chord))
                    chords::addChord (studio, chord, chords::newChordLength (studio));
            }
            else
                chords::addChord (studio, chord, chords::newChordLength (studio));
            chords::audition (studio, chord);
            return;
        }
        if (const auto i = chipAt (pos); i >= 0 && selected() != nullptr)
        {
            const auto bit = chips[static_cast<size_t> (i)].bit;
            chords::editSelected (studio, [bit] (model::ChordSymbol& c)
            {
                c.shape = static_cast<std::uint16_t> (c.shape ^ bit);
                // A chord is sus2 or sus4, a 5th flat or sharp, a 9th flat or sharp: choosing one clears the other.
                const std::pair<std::uint16_t, std::uint16_t> pairs[] { { h::flat5, h::sharp5 }, { h::flat9, h::sharp9 } };
                for (const auto& [a, b] : pairs)
                    if ((bit == a || bit == b) && (c.shape & bit))
                        c.shape = static_cast<std::uint16_t> (c.shape & ~(bit == a ? b : a));
            });
            if (const auto* c = selected())
                chords::audition (studio, *c);
        }
    }

    void ChordsView::mouseMove (const juce::MouseEvent& e)
    {
        const auto i = padAt (e.position);
        const auto card = cardAt (e.position);
        const bool overChip = chipAt (e.position) >= 0 && selected() != nullptr;
        setMouseCursor (i >= 0 || card >= 0 || overChip ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        if (i != hoverPad || card != hoverCard)
        {
            hoverPad = i;
            hoverCard = card;
            repaint();
        }
    }

    void ChordsView::mouseExit (const juce::MouseEvent&)
    {
        if (hoverPad >= 0 || hoverCard >= 0)
        {
            hoverPad = -1;
            hoverCard = -1;
            repaint();
        }
    }

    bool ChordsView::keyPressed (const juce::KeyPress& key)
    {
        return chords::handleKey (studio, key);
    }
}
