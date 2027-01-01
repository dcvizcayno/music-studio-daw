// The piano roll's Note controls (ADR-0230). The note maths lives in model::notes::shape
// (NoteShape.h); this file is the panel and its undo steps.

#include "PianoRollNoteControls.h"

#include "../ui/TablerIcons.h"

#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int lineHeight = 24, captionHeight = 24, nameWidth = 66, valueWidth = 48;

        struct Grid
        {
            const char* name;
            double beats;
        };
        constexpr Grid grids[] { { "1/32", 0.125 }, { "1/16 triplet", 1.0 / 6.0 }, { "1/16", 0.25 }, { "1/8 triplet", 1.0 / 3.0 },
                                 { "1/8", 0.5 }, { "1/4 triplet", 2.0 / 3.0 }, { "1/4", 1.0 }, { "1/2", 2.0 } };
        constexpr int sixteenth = 2;

        /** Where the length slider starts for each style. Legato and Portato measure up to the next
            note; Staccato shortens what is written, so a note before a rest does not become long. */
        struct Style
        {
            const char* name;
            bool untilNext;
            double length;
        };
        constexpr Style styles[] { { "As written", false, 1.0 }, { "Legato", true, 1.0 }, { "Portato", true, 0.8 }, { "Staccato", false, 0.4 } };

        juce::String noteCount (int n) { return juce::String (n) + (n == 1 ? " note" : " notes"); }
        int toMidi (float velocity) { return juce::jlimit (1, 127, juce::roundToInt (velocity * 127.0f)); }
    }

    /** The scrolling part: it holds the controls and passes the wheel on to the viewport. */
    struct PianoRollView::NoteControls::Body final : juce::Component
    {
    };

    struct PianoRollView::NoteControls::FoldButton final : juce::Button
    {
        FoldButton() : juce::Button ("Note controls") {}
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            if (over || down)
            {
                g.setColour (down ? colour::controlDown : colour::controlHover);
                g.fillRoundedRectangle (getLocalBounds().toFloat(), size::radiusSmall);
            }
            if (hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), size::radiusSmall, 1.5f);
            }
            tabler::draw (g, folded ? tabler::Icon::chevronRight : tabler::Icon::chevronLeft,
                          getLocalBounds().toFloat().withSizeKeepingCentre (14.0f, 14.0f), colour::textDim);
        }
        bool folded = false;
    };

    PianoRollView::NoteControls::NoteControls (PianoRollView& o)
        : owner (o), body (std::make_unique<Body>()), foldButton (std::make_unique<FoldButton>())
    {
        setComponentID ("noteControls");
        foldButton->setComponentID ("noteControlsFold");
        foldButton->onClick = [this] { if (onFold) onFold(); };
        foldButton->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (*foldButton);

        viewport.setViewedComponent (body.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);
        addAndMakeVisible (scopeLabel);

        auto caption = [this] (juce::Label& l, const juce::String& text)
        {
            l.setText (text, juce::dontSendNotification);
            l.setBorderSize ({});
            body->addAndMakeVisible (l);
        };
        caption (velocityTitle, "Velocity");
        caption (timeTitle, "Time");
        caption (lengthTitle, "Articulation");

        slider (velocity, velocityName, "Level", "Velocity: how hard the notes play, 1 to 127. Drag to move them together and keep their differences; "
                                                 "the number starts at their average", 1.0, 127.0, 1.0, 100.0);
        slider (strength, strengthName, "Strength", "Time strength: how far each note moves to the grid. 0% leaves it as played, 100% puts it exactly on the grid",
                0.0, 1.0, 0.01, 0.0);
        slider (swing, swingName, "Swing", "Swing: moves every second grid step later. 50% is straight, 67% is a triplet feel, 75% is hard swing",
                0.5, 0.75, 0.01, 0.5);
        slider (length, lengthName, "Length", "Note length: a part of the written length, or of the way to the next note for Legato and Portato",
                0.1, 2.0, 0.01, 1.0);
        slider (gap, gapName, "Gap", "Gap: ends each note at least this long before the next one starts. 0 ms is no gap",
                0.0, 0.25, 0.005, 0.0);
        slider (variation, variationName, "Variation", "Length variation: shortens each note by a random part, for a less even feel",
                0.0, 1.0, 0.01, 0.0);
        const auto percent = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + "%"; };
        const auto fromPercent = [] (const juce::String& t) { return t.retainCharacters ("0123456789.,").replaceCharacter (',', '.').getDoubleValue() / 100.0; };
        for (auto* s : { &strength, &swing, &length, &variation })
        {
            s->textFromValueFunction = percent;
            s->valueFromTextFunction = fromPercent;
            s->updateText();
        }
        gap.textFromValueFunction = [this] (double beats)
        { return juce::String (juce::roundToInt (beats * 60000.0 / std::max (1.0, owner.studio.project().bpm))) + " ms"; };
        gap.valueFromTextFunction = [this] (const juce::String& t)
        { return t.retainCharacters ("0123456789.,").replaceCharacter (',', '.').getDoubleValue() * std::max (1.0, owner.studio.project().bpm) / 60000.0; };
        gap.updateText();
        velocity.setComponentID ("noteVelocity");
        strength.setComponentID ("noteStrength");
        swing.setComponentID ("noteSwing");
        length.setComponentID ("noteLength");
        gap.setComponentID ("noteGap");
        variation.setComponentID ("noteVariation");

        auto name = [this] (juce::Label& l, const juce::String& text)
        {
            l.setText (text, juce::dontSendNotification);
            l.setBorderSize ({});
            body->addAndMakeVisible (l);
        };
        name (gridName, "Grid");
        name (styleName, "Style");
        name (techniqueName, "Technique");
        name (laneName, "Lane");
        name (snapName, "Snap");
        laneName.setVisible (false);
        snapName.setVisible (false);

        for (const auto& g : grids)
            gridBox.addItem (g.name, gridBox.getNumItems() + 1);
        gridBox.setSelectedItemIndex (sixteenth, juce::dontSendNotification);
        gridBox.setTooltip ("Time grid: the steps that Strength and Swing work on. The Snap box does not change it");
        gridBox.setComponentID ("noteGrid");
        gridBox.onChange = [this] { changedByUser ("Time"); };
        for (const auto& s : styles)
            styleBox.addItem (s.name, styleBox.getNumItems() + 1);
        styleBox.setSelectedItemIndex (0, juce::dontSendNotification);
        styleBox.setTooltip ("Note style: Legato joins each note to the next, Portato nearly joins them, Staccato makes them short. Length then adjusts it");
        styleBox.setComponentID ("noteStyle");
        styleBox.onChange = [this] { chooseStyle(); };
        for (auto* b : { &gridBox, &styleBox })
            body->addAndMakeVisible (*b);

        evenButton.setTooltip ("Make even: gives every note the same velocity, the one the slider shows");
        evenButton.setComponentID ("noteEven");
        evenButton.onClick = [this] { even = true; changedByUser ("Velocity"); refreshTexts(); };
        seedButton.setTooltip ("New variation: another random pattern for the note lengths");
        seedButton.setComponentID ("noteSeed");
        seedButton.onClick = [this] { ++seed; changedByUser ("Length"); };
        stopAtNext.setTooltip ("Stop at the next note: shortens notes that run over the next one, so chords change cleanly");
        stopAtNext.setComponentID ("noteStopAtNext");
        stopAtNext.onClick = [this] { changedByUser ("Length"); };
        resetButton.setTooltip ("Reset note controls: puts these notes back to how they were before the controls changed them");
        resetButton.setComponentID ("noteReset");
        resetButton.onClick = [this]
        {
            showAtRest();
            changedByUser ("Reset");
            refreshTexts();
        };
        techniqueButton.setTooltip ("Playing technique: what the sound library plays for the selected notes, such as Tremolo or Pizzicato. "
                                    "Needs an instrument with an articulation map");
        techniqueButton.setComponentID ("noteTechnique");
        techniqueButton.onClick = [this] { showTechniques(); };
        for (auto* b : { &evenButton, &seedButton, &techniqueButton })
            body->addAndMakeVisible (*b);
        body->addAndMakeVisible (stopAtNext);
        addAndMakeVisible (resetButton);

        // A click never takes the keys away from the notes; Tab still reaches every control.
        for (juce::Component* c : std::initializer_list<juce::Component*> { &gridBox, &styleBox, &evenButton, &seedButton, &stopAtNext, &resetButton, &techniqueButton })
            c->setMouseClickGrabsKeyboardFocus (false);

        lookAndFeelChanged();
        setFolded (false);
        rebase();
    }

    PianoRollView::NoteControls::~NoteControls() { viewport.setViewedComponent (nullptr, false); }

    void PianoRollView::NoteControls::slider (juce::Slider& s, juce::Label& l, const juce::String& text, const juce::String& tip,
                                              double lo, double hi, double step, double rest)
    {
        l.setText (text, juce::dontSendNotification);
        l.setBorderSize ({});
        body->addAndMakeVisible (l);
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, valueWidth, lineHeight - 4);
        s.setRange (lo, hi, step);
        s.setValue (rest, juce::dontSendNotification);
        s.setDoubleClickReturnValue (true, rest);
        s.setTooltip (tip);
        s.setTitle (tip.upToFirstOccurrenceOf (":", false, false));
        s.setScrollWheelEnabled (false);   // the wheel scrolls the panel and never changes notes by accident
        s.setWantsKeyboardFocus (true);
        s.setMouseClickGrabsKeyboardFocus (false);
        const auto what = &s == &velocity ? "Velocity" : &s == &strength ? "Time" : &s == &swing ? "Swing" : "Length";
        s.onDragStart = [this] { beginGesture(); dragging = true; };
        s.onValueChange = [this, what] { changedByUser (what); };
        s.onDragEnd = [this, what] { dragging = false; endGesture (what); };
        body->addAndMakeVisible (s);
    }

    model::notes::NoteShape PianoRollView::NoteControls::currentShape() const
    {
        model::notes::NoteShape s;
        const auto moved = static_cast<int> (velocity.getValue()) - restVelocity;
        if (even)
            s.velocityAll = static_cast<float> (velocity.getValue()) / 127.0f;
        else
            s.velocityOffset = static_cast<float> (moved) / 127.0f;
        s.gridBeats = grids[std::max (0, gridBox.getSelectedItemIndex())].beats;
        s.strength = strength.getValue();
        s.swing = swing.getValue();
        s.untilNext = styles[std::max (0, styleBox.getSelectedItemIndex())].untilNext;
        s.length = length.getValue();
        s.gapBeats = gap.getValue();
        s.stopAtNext = stopAtNext.getToggleState();
        s.variation = variation.getValue();
        s.seed = seed;
        if (const auto* p = owner.pattern())
            s.endBeat = p->lengthBeats();
        return s;
    }

    bool PianoRollView::NoteControls::sameSelection() const
    {
        return patternId == owner.studio.selectedPattern() && instrumentId == owner.studio.selectedInstrument() && ids == owner.selection;
    }

    bool PianoRollView::NoteControls::sameNotes() const
    {
        const auto* list = owner.notes();
        return sameSelection() && (list != nullptr ? *list == shown : shown.empty());
    }

    void PianoRollView::NoteControls::syncSelection()
    {
        if (! sameSelection())
            rebase();
    }

    void PianoRollView::NoteControls::sync()
    {
        if (! sameNotes())
            rebase();
    }

    void PianoRollView::NoteControls::rebase()
    {
        if (dragging && ! lost)
        {
            lost = true;   // the notes changed under the mouse: this drag does nothing more
            // What the drag did so far stays, as its own undo step below any step added meanwhile.
            // After an undo the history has moved back past the drag, so nothing is added.
            const auto* p = owner.studio.project().findPattern (patternId);
            const auto it = p != nullptr ? p->notes.find (instrumentId) : decltype (p->notes.end()) {};
            const bool untouched = p != nullptr && it != p->notes.end() && it->second == shown;
            const auto now = owner.studio.undoPosition();
            if (before && shown != gestureStart && (now > undoPosition || (now == undoPosition && untouched)))
                owner.studio.checkpointAt (std::move (*before), undoPosition);
            before.reset();
        }
        const auto* list = owner.notes();
        base = list != nullptr ? *list : std::vector<model::Note> {};
        shown = base;
        ids = owner.selection;
        patternId = owner.studio.selectedPattern();
        instrumentId = owner.studio.selectedInstrument();
        showAtRest();
        refreshTexts();
    }

    void PianoRollView::NoteControls::showAtRest()
    {
        const juce::ScopedValueSetter<bool> guard (updating, true);
        const auto range = model::notes::velocityRange (base, ids);
        restVelocity = range.count > 0 ? toMidi (range.average) : 100;
        even = false;
        velocity.setValue (restVelocity, juce::dontSendNotification);
        velocity.setDoubleClickReturnValue (true, restVelocity);
        strength.setValue (0.0, juce::dontSendNotification);
        swing.setValue (0.5, juce::dontSendNotification);
        styleBox.setSelectedItemIndex (0, juce::dontSendNotification);
        length.setValue (1.0, juce::dontSendNotification);
        length.setDoubleClickReturnValue (true, 1.0);
        gap.setValue (0.0, juce::dontSendNotification);
        gap.updateText();   // in ms at the song's tempo now
        variation.setValue (0.0, juce::dontSendNotification);
        stopAtNext.setToggleState (false, juce::dontSendNotification);
    }

    void PianoRollView::NoteControls::refreshTexts()
    {
        const auto range = model::notes::velocityRange (shown, ids);
        scopeLabel.setText (range.count == 0 ? juce::String ("No notes")
                            : ids.empty() ? (range.count == 1 ? juce::String ("1 note") : "All " + noteCount (range.count))
                                          : juce::String (range.count) + " selected",
                            juce::dontSendNotification);
        const auto lo = toMidi (range.lowest), hi = toMidi (range.highest);
        velocityTitle.setText (range.count > 1 && lo != hi ? "Velocity  " + juce::String (lo) + " to " + juce::String (hi) : juce::String ("Velocity"),
                               juce::dontSendNotification);
        const bool any = range.count > 0;
        for (juce::Component* c : std::initializer_list<juce::Component*> { &velocity, &strength, &swing, &length, &gap, &variation, &gridBox, &styleBox, &stopAtNext })
            c->setEnabled (any);
        evenButton.setEnabled (any && lo != hi);
        seedButton.setEnabled (any && variation.getValue() > 0.0);
        resetButton.setEnabled (base != shown);

        juce::String technique = "No map";
        if (const auto* inst = owner.studio.project().findInstrument (instrumentId); inst != nullptr && inst->articulationMap)
        {
            technique = "Choose";
            std::optional<std::string> id;
            bool same = true;
            for (const auto& n : shown)
                if (ids.count (n.id) > 0)
                {
                    same = same && (! id || *id == n.articulation);
                    id = n.articulation;
                }
            if (id && ! same)
                technique = "Mixed";
            else if (id)
                for (const auto& a : inst->articulationMap->articulations)
                    if (a.id == *id)
                        technique = juce::String::fromUTF8 (a.label.c_str());
        }
        techniqueButton.setButtonText (technique);
    }

    void PianoRollView::NoteControls::beginGesture()
    {
        sync();
        lost = false;
        before = owner.studio.project();
        undoPosition = owner.studio.undoPosition();
        gestureStart = shown;
    }

    void PianoRollView::NoteControls::changedByUser (const juce::String& what)
    {
        if (updating || lost)
            return;
        const bool single = ! dragging;   // typed, clicked or an arrow key: its own undo step
        if (single)
        {
            // The control has moved already, so a fresh start here would only put it back.
            if (! sameNotes())
            {
                rebase();
                return;
            }
            beginGesture();
        }
        if (auto* list = owner.notes(); list != nullptr && sameNotes())
        {
            auto shaped = base;
            model::notes::shape (shaped, ids, currentShape());
            if (shaped != *list)
            {
                shown = shaped;
                *list = std::move (shaped);
                owner.studio.changed();
            }
            refreshTexts();
        }
        if (single)
        {
            endGesture (what);
            giveFocusBack();
        }
    }

    void PianoRollView::NoteControls::endGesture (const juce::String& what)
    {
        if (before && ! lost && shown != gestureStart)
        {
            int count = 0;
            for (size_t i = 0; i < shown.size() && i < gestureStart.size(); ++i)
                count += shown[i] == gestureStart[i] ? 0 : 1;
            owner.studio.checkpointAt (std::move (*before), undoPosition);
            owner.studio.setMessage (what + ": " + noteCount (count) + " changed");
        }
        if (lost)   // the mouse moved the slider on after the drag was dropped
        {
            showAtRest();
            refreshTexts();
        }
        before.reset();
        gestureStart.clear();
        lost = false;
    }

    void PianoRollView::NoteControls::chooseStyle()
    {
        if (updating)
            return;
        {
            const juce::ScopedValueSetter<bool> guard (updating, true);
            const auto& s = styles[std::max (0, styleBox.getSelectedItemIndex())];
            length.setValue (s.length, juce::dontSendNotification);
            length.setDoubleClickReturnValue (true, s.length);
        }
        changedByUser (styleBox.getText());
    }

    void PianoRollView::NoteControls::showTechniques()
    {
        const auto* inst = owner.studio.project().findInstrument (owner.studio.selectedInstrument());
        if (inst == nullptr || ! inst->articulationMap)
        {
            owner.studio.setMessage ("This instrument has no articulation map. Load one in the Rack: the instrument's menu, Articulation map");
            return;
        }
        if (owner.selection.empty())
        {
            owner.studio.setMessage ("Select the notes that should use the technique first (Ctrl+A selects all)");
            return;
        }
        juce::Component::SafePointer<PianoRollView> safe (&owner);
        owner.articulationMenu (*inst->articulationMap)
            .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&techniqueButton), [safe] (int r)
        {
            if (safe != nullptr && r > 0)
                safe->applyArticulation (r);
        });
    }

    void PianoRollView::NoteControls::giveFocusBack()
    {
        // After typing a value the keys belong to the notes again. A control reached with Tab keeps them.
        if (dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) == nullptr)
            return;
        juce::Component::SafePointer<juce::Component> target (owner.gridComponent());
        juce::MessageManager::callAsync ([target] { if (target != nullptr && target->isShowing()) target->grabKeyboardFocus(); });
    }

    void PianoRollView::NoteControls::setFolded (bool shouldFold)
    {
        folded = shouldFold;
        foldButton->folded = folded;
        foldButton->setTooltip (folded ? "Note controls: show the sliders for velocity, time and articulation" : "Note controls: fold this panel away");
        foldButton->repaint();
        viewport.setVisible (! folded);
        scopeLabel.setVisible (! folded);
        resetButton.setVisible (! folded);
        resized();
        repaint();
    }

    void PianoRollView::NoteControls::hostHeaderControls (Hosted wanted)
    {
        if (hosted != wanted)
        {
            hosted = wanted;
            const auto place = [this] (bool here, std::initializer_list<juce::Component*> controls)
            {
                juce::Component& parent = here ? static_cast<juce::Component&> (*body) : owner;
                for (auto* c : controls)
                    if (c->getParentComponent() != &parent)
                        parent.addAndMakeVisible (*c);
            };
            place (hosted.lane, { &owner.laneBox, &owner.typingButton, &owner.stepButton });
            place (hosted.actions, { &owner.scaleButton, &owner.quantizeButton });
            place (hosted.snap, { &owner.snapBox });
            laneName.setVisible (hosted.lane);
            snapName.setVisible (hosted.snap);
        }
        layoutBody();
    }

    void PianoRollView::NoteControls::lookAndFeelChanged()
    {
        for (auto* l : { &velocityTitle, &timeTitle, &lengthTitle, &scopeLabel })
        {
            l->setFont (font (type::label, Weight::semibold));
            l->setColour (juce::Label::textColourId, colour::text);
        }
        for (auto* l : { &velocityName, &strengthName, &swingName, &lengthName, &gapName, &variationName, &gridName, &styleName, &techniqueName, &laneName, &snapName })
        {
            l->setFont (font (type::label, Weight::medium));
            l->setColour (juce::Label::textColourId, colour::textDim);
        }
    }

    void PianoRollView::NoteControls::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        g.setColour (colour::hairline);
        g.fillRect (getWidth() - 1, 0, 1, getHeight());
        if (folded)
        {
            g.saveState();
            g.setColour (colour::textDim);
            g.setFont (font (type::caption, Weight::semibold));
            g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi)
                                .translated (0.0f, static_cast<float> (std::min (getHeight(), 150))));
            g.drawText ("Note controls", 0, 0, std::min (getHeight(), 150) - 30, getWidth() - 1, juce::Justification::centredRight);
            g.restoreState();
        }
        else
            g.fillRect (0, 27, getWidth(), 1);
    }

    void PianoRollView::NoteControls::resized()
    {
        auto r = getLocalBounds().withTrimmedRight (1);
        if (folded)
        {
            foldButton->setBounds (r.removeFromTop (26).reduced (1));
            return;
        }
        auto top = r.removeFromTop (28).reduced (0, 2);
        foldButton->setBounds (top.removeFromRight (24));
        top.removeFromLeft (space::sm);
        resetButton.setBounds (top.removeFromRight (56));
        top.removeFromRight (space::xs);
        scopeLabel.setBounds (top);
        viewport.setBounds (r);
        layoutBody();
    }

    void PianoRollView::NoteControls::layoutBody()
    {
        const auto width = std::max (1, viewport.getWidth());
        const auto lay = [this] (int w)
        {
            int y = 2;
            const auto row = [&y, w] (int h)
            {
                const juce::Rectangle<int> r (space::sm, y, w - space::sm - space::xs, h);
                y += h;
                return r;
            };
            const auto line = [&row] (juce::Label& name, juce::Component& c)
            {
                auto r = row (lineHeight);
                name.setBounds (r.removeFromLeft (nameWidth));
                c.setBounds (r.reduced (0, 1));
            };
            auto r = row (captionHeight);
            evenButton.setBounds (r.removeFromRight (78).reduced (0, 1));
            velocityTitle.setBounds (r);
            line (velocityName, velocity);
            timeTitle.setBounds (row (captionHeight));
            line (gridName, gridBox);
            line (strengthName, strength);
            line (swingName, swing);
            lengthTitle.setBounds (row (captionHeight));
            line (styleName, styleBox);
            line (lengthName, length);
            line (gapName, gap);
            r = row (lineHeight);
            variationName.setBounds (r.removeFromLeft (nameWidth));
            seedButton.setBounds (r.removeFromRight (40).reduced (0, 1));
            variation.setBounds (r.reduced (0, 1));
            stopAtNext.setBounds (row (lineHeight).withTrimmedLeft (nameWidth - 4));
            line (techniqueName, techniqueButton);
            if (hosted.lane)
            {
                r = row (lineHeight);
                laneName.setBounds (r.removeFromLeft (nameWidth));
                owner.stepButton.setBounds (r.removeFromRight (lineHeight).reduced (0, 1));
                r.removeFromRight (2);
                owner.typingButton.setBounds (r.removeFromRight (lineHeight).reduced (0, 1));
                r.removeFromRight (space::xs);
                owner.laneBox.setBounds (r.reduced (0, 1));
            }
            if (hosted.snap)
                line (snapName, owner.snapBox);
            if (hosted.actions)
            {
                r = row (lineHeight + 2).withTrimmedTop (2);
                owner.scaleButton.setBounds (r.removeFromLeft (r.getWidth() / 2 - 2).reduced (0, 1));
                owner.quantizeButton.setBounds (r.withTrimmedLeft (4).reduced (0, 1));
            }
            return y + 4;
        };
        auto height = lay (width);
        if (height > viewport.getHeight())   // the scroll bar takes some room
            height = lay (width - viewport.getScrollBarThickness());
        body->setSize (height > viewport.getHeight() ? width - viewport.getScrollBarThickness() : width, height);
    }
}
