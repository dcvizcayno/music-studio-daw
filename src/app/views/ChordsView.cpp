#include "ChordsView.h"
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

        lengthLabel.setText ("New chord", juce::dontSendNotification);
        lengthLabel.setFont (font (type::caption));
        lengthLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (lengthLabel);
        for (const auto& c : lengthChoices)
            lengthBox.addItem (c.label, c.id);
        lengthBox.setSelectedId (1, juce::dontSendNotification);
        lengthBox.setTooltip ("How long a chord added from a pad or key is");
        lengthBox.onChange = [this]
        {
            for (const auto& c : lengthChoices)
                if (c.id == lengthBox.getSelectedId())
                    chords::newChordBeats() = c.beats;
        };
        addAndMakeVisible (lengthBox);

        typeSwitch.onChange = [this] (int i) { sevenths = i == 1; layoutPads(); repaint(); };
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
        bassBox.setTooltip ("Play another note in the bass (a slash chord, e.g. C/E)");
        bassBox.onChange = [this]
        {
            const auto id = bassBox.getSelectedId();
            if (id > 0) chords::editSelected (studio, [id] (model::ChordSymbol& c) { c.bass = id == 1 ? -1 : id - 2; });
        };
        targetBox.setTooltip ("Make it the dominant (V) of another degree: a secondary dominant pulls towards that chord");
        targetBox.onChange = [this]
        {
            const auto id = targetBox.getSelectedId();
            if (id > 0) chords::editSelected (studio, [id] (model::ChordSymbol& c) { c.secondaryOf = id == 1 ? -1 : id; });
        };
        borrowBox.setTooltip ("Take the chord from a scale that shares the key's tonic (a borrowed chord)");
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
        const auto chord = h::parseChord (text.trim().toStdString(), h::laneKey (studio.project()));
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
        const auto key = h::laneKey (song);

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
        layoutPads();
        repaint();
    }

    void ChordsView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidth + 28);
        makePartButton.setBounds (bar.removeFromRight (110));
        bar.removeFromRight (space::xs);
        updateButton.setBounds (bar.removeFromRight (124));
        bar.removeFromRight (space::md);
        lengthBox.setBounds (bar.removeFromRight (104));
        bar.removeFromRight (space::xs);
        lengthLabel.setBounds (bar.removeFromRight (72));

        inspectorArea = r.removeFromRight (std::min (inspectorWidth, r.getWidth() / 2));
        paletteArea = r;

        // Palette: heading row with the triads/sevenths switch and the chord box.
        auto p = paletteArea.reduced (space::lg, space::md);
        auto head = p.removeFromTop (28);
        typeBox.setBounds (head.removeFromRight (std::min (260, head.getWidth() / 2)));
        head.removeFromRight (space::md);
        typeSwitch.setBounds (head.removeFromRight (132));
        keyRowLabel = head.toFloat();
        p.removeFromTop (space::sm);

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
    }

    void ChordsView::layoutPads()
    {
        padList.clear();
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
        const auto key = h::laneKey (song);
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});

        // Palette
        const auto keyName = juce::String::fromUTF8 (model::scale::songKeyName (key).c_str());
        drawHeading (g, keyRowLabel, "Chords in " + keyName + (model::scale::songKeyOf (song) ? "" : " (no key set)"));
        drawIcon (g, icons::search(), typeBox.getBounds().removeFromLeft (28).toFloat().withSizeKeepingCentre (14.0f, 14.0f), colour::textFaint);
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
        g.drawText ("Click adds after the selected chord and plays it; right-click replaces the selected chord. Keys 1-7, Shift for sevenths, Alt for borrowed.",
                    hintArea.toNearestInt(), juce::Justification::centredLeft, true);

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
        const auto key = h::laneKey (song);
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
            const auto* before = h::chordBefore (song, c->beat);
            std::vector<int> prev;
            if (before != nullptr && c->beat - (before->beat + before->lengthBeats) < bar + 1.0e-9)
                prev = h::voice (*before, key, 60);
            const auto keys = h::voice (*c, key, 60, prev.empty() ? nullptr : &prev);
            if (keys.empty())
                return;
            const auto low = keys.front() - keys.front() % 12;
            const auto span = std::max (24, ((keys.back() - low) / 12 + 1) * 12);
            auto kb = keyboardArea.toFloat();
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
                if (hit)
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
        const bool overChip = chipAt (e.position) >= 0 && selected() != nullptr;
        setMouseCursor (i >= 0 || overChip ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        if (i != hoverPad)
        {
            hoverPad = i;
            repaint();
        }
    }

    void ChordsView::mouseExit (const juce::MouseEvent&)
    {
        if (hoverPad >= 0)
        {
            hoverPad = -1;
            repaint();
        }
    }

    bool ChordsView::keyPressed (const juce::KeyPress& key)
    {
        return chords::handleKey (studio, key);
    }
}
