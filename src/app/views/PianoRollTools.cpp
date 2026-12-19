// Piano roll tools (ADR-0068): the Tools menu, the tool panels with a live preview, note
// properties, note colours, the chord stamp and MIDI export. The note maths lives in
// model::notes (NoteTools.h); this file only gathers settings and applies them.

#include "MidiImportDialog.h"
#include "PianoRollView.h"

#include "../MidiExport.h"

#include <ms/model/Controls.h>
#include <ms/model/Scales.h>

#include <cmath>

namespace ms::app
{
    using namespace ui;
    using model::notes::Property;

    namespace
    {
        juce::String keyName (int key)
        {
            static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            return juce::String (names[((key % 12) + 12) % 12]) + juce::String (key / 12 - 1);
        }

        /** A rhythm for the chopper, in snap steps. */
        struct ChopRhythm
        {
            const char* name;
            std::vector<double> steps;
        };

        const std::vector<ChopRhythm>& chopRhythms()
        {
            static const std::vector<ChopRhythm> list {
                { "Even", { 1.0 } }, { "Long, short (3+1)", { 3.0, 1.0 } }, { "Short, long (1+3)", { 1.0, 3.0 } },
                { "Gallop (2+1+1)", { 2.0, 1.0, 1.0 } }, { "Reverse gallop (1+1+2)", { 1.0, 1.0, 2.0 } },
                { "Dotted (3+3+2)", { 3.0, 3.0, 2.0 } }, { "Triplets", { 2.0 / 3.0 } }, { "Stutter (1+1+2+4)", { 1.0, 1.0, 2.0, 4.0 } } };
            return list;
        }

        /** Lengths in beats offered by the tools (arpeggio step, randomize grid, LFO period). */
        struct Length
        {
            const char* name;
            double beats;
        };

        const std::vector<Length>& stepLengths()
        {
            static const std::vector<Length> list { { "1/32", 0.125 }, { "1/16 triplet", 1.0 / 6.0 }, { "1/16", 0.25 }, { "1/8 triplet", 1.0 / 3.0 },
                                                    { "1/8", 0.5 }, { "1/4", 1.0 }, { "1/2", 2.0 }, { "1 bar", 4.0 } };
            return list;
        }

        const std::vector<Length>& lfoPeriods()
        {
            static const std::vector<Length> list { { "1/16", 0.25 }, { "1/8", 0.5 }, { "1/4", 1.0 }, { "1/2", 2.0 }, { "1 bar", 4.0 },
                                                    { "2 bars", 8.0 }, { "4 bars", 16.0 } };
            return list;
        }

        juce::StringArray names (const std::vector<Length>& list)
        {
            juce::StringArray out;
            for (const auto& l : list)
                out.add (l.name);
            return out;
        }

        int nearestLength (const std::vector<Length>& list, double beats)
        {
            int best = 0;
            for (size_t i = 0; i < list.size(); ++i)
                if (std::abs (list[i].beats - beats) < std::abs (list[static_cast<size_t> (best)].beats - beats))
                    best = static_cast<int> (i);
            return best;
        }

        juce::StringArray propertyNames()
        {
            juce::StringArray out;
            for (int p = 0; p < model::notes::propertyCount; ++p)
                out.add (model::notes::propertyName (static_cast<Property> (p)));
            return out;
        }
    }

    // =================================================================================
    /** A tool's settings in a call-out next to the Tools button. Every change is previewed on
        the notes at once (from a copy taken when it opened); Accept keeps the result as one undo
        step, Cancel, Escape or a click outside puts the notes back. */
    class NoteToolPanel final : public juce::Component
    {
    public:
        struct Param
        {
            enum class Kind { slider, choice, toggle };
            juce::String name;
            Kind kind = Kind::slider;
            double min = 0.0, max = 1.0, step = 0.01, value = 0.0;
            juce::StringArray choices;
            std::function<juce::String (double)> text;   ///< slider value as shown
            juce::String hint;

            static Param slider (juce::String n, double lo, double hi, double st, double v, std::function<juce::String (double)> t)
            {
                Param p;
                p.name = std::move (n);
                p.min = lo;
                p.max = hi;
                p.step = st;
                p.value = v;
                p.text = std::move (t);
                return p;
            }
            static Param choice (juce::String n, juce::StringArray c, int index)
            {
                Param p;
                p.name = std::move (n);
                p.kind = Kind::choice;
                p.choices = std::move (c);
                p.value = index;
                return p;
            }
            static Param toggle (juce::String n, bool on)
            {
                Param p;
                p.name = std::move (n);
                p.kind = Kind::toggle;
                p.value = on ? 1.0 : 0.0;
                return p;
            }
        };

        using Values = std::vector<double>;
        /** Applies the tool to the view's live notes; returns how many changed (-1 refuses). */
        using Apply = std::function<int (PianoRollView&, const Values&)>;

        NoteToolPanel (PianoRollView& v, juce::String heading, juce::String about, std::vector<Param> ps, Apply fn)
            : view (&v), title (std::move (heading)), description (std::move (about)), params (std::move (ps)), apply (std::move (fn)),
              before (v.studio.project()), patternId (v.studio.selectedPattern()), instrumentId (v.studio.selectedInstrument())
        {
            setWantsKeyboardFocus (true);
            if (const auto* p = v.pattern())
            {
                if (const auto it = p->notes.find (instrumentId); it != p->notes.end())
                    notesBefore = it->second;
                if (const auto it = p->controls.find (instrumentId); it != p->controls.end())
                    controlsBefore = it->second;
                lengthBefore = p->lengthSteps;
            }
            selectionBefore = v.selection;

            for (auto& p : params)
            {
                auto row = std::make_unique<Row>();
                row->label.setText (p.name, juce::dontSendNotification);
                row->label.setFont (font (type::label, Weight::medium));
                row->label.setColour (juce::Label::textColourId, colour::textDim);
                addAndMakeVisible (row->label);
                if (p.kind == Param::Kind::slider)
                {
                    row->slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    row->slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 22);
                    row->slider.setRange (p.min, p.max, p.step);
                    row->slider.setValue (p.value, juce::dontSendNotification);
                    row->slider.setDoubleClickReturnValue (true, p.value);
                    if (p.text)
                        row->slider.textFromValueFunction = p.text;
                    row->slider.updateText();
                    row->slider.onValueChange = [this] { preview(); };
                    addAndMakeVisible (row->slider);
                }
                else if (p.kind == Param::Kind::choice)
                {
                    row->box.addItemList (p.choices, 1);
                    row->box.setSelectedItemIndex (static_cast<int> (p.value), juce::dontSendNotification);
                    row->box.onChange = [this] { preview(); };
                    addAndMakeVisible (row->box);
                }
                else
                {
                    row->toggle.setButtonText (p.hint.isNotEmpty() ? p.hint : juce::String ("On"));
                    row->toggle.setToggleState (p.value > 0.5, juce::dontSendNotification);
                    row->toggle.onClick = [this] { preview(); };
                    addAndMakeVisible (row->toggle);
                }
                rows.push_back (std::move (row));
            }

            for (auto* b : { &resetButton, &cancelButton, &acceptButton })
                addAndMakeVisible (*b);
            acceptButton.setColour (juce::TextButton::buttonColourId, colour::accent);
            acceptButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
            resetButton.onClick = [this] { reset(); };
            cancelButton.onClick = [this] { close (false); };
            acceptButton.onClick = [this] { close (true); };

            const auto rowsHeight = static_cast<int> (params.size()) * rowHeight;
            setSize (440, headerHeight + rowsHeight + footerHeight);
            preview();
        }

        ~NoteToolPanel() override
        {
            if (! accepted)
                restore (true);
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().reduced (space::md, space::sm);
            g.setColour (colour::text);
            g.setFont (currentLook().editorialHeadings ? displayFont (22.0f) : font (type::title, Weight::semibold));
            g.drawText (title, r.removeFromTop (28), juce::Justification::centredLeft);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawFittedText (description, r.removeFromTop (34), juce::Justification::topLeft, 2);
            g.setColour (colour::textFaint);
            g.drawText (status, getLocalBounds().reduced (space::md, 0).removeFromBottom (footerHeight).removeFromTop (18),
                        juce::Justification::centredLeft);
            g.setColour (colour::hairline);
            g.fillRect (space::md, getHeight() - footerHeight + 18, getWidth() - 2 * space::md, 1);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::md, space::sm);
            r.removeFromTop (headerHeight - space::sm);
            for (auto& row : rows)
            {
                auto line = r.removeFromTop (rowHeight).reduced (0, 3);
                row->label.setBounds (line.removeFromLeft (132));
                for (juce::Component* c : { static_cast<juce::Component*> (&row->slider), static_cast<juce::Component*> (&row->box),
                                            static_cast<juce::Component*> (&row->toggle) })
                    c->setBounds (line);
            }
            auto footer = getLocalBounds().reduced (space::md, space::sm).removeFromBottom (32);
            acceptButton.setBounds (footer.removeFromRight (96));
            footer.removeFromRight (space::sm);
            cancelButton.setBounds (footer.removeFromRight (88));
            resetButton.setBounds (footer.removeFromLeft (80));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey)
            {
                close (true);
                return true;
            }
            if (k == juce::KeyPress::escapeKey)
            {
                close (false);
                return true;
            }
            return false;
        }

    private:
        struct Row
        {
            juce::Label label;
            juce::Slider slider;
            juce::ComboBox box;
            juce::ToggleButton toggle;
        };

        static constexpr int headerHeight = 76, rowHeight = 34, footerHeight = 64;

        Values values() const
        {
            Values out;
            for (size_t i = 0; i < params.size(); ++i)
            {
                const auto& p = params[i];
                const auto& row = *rows[i];
                out.push_back (p.kind == Param::Kind::slider ? row.slider.getValue()
                             : p.kind == Param::Kind::choice ? static_cast<double> (std::max (0, row.box.getSelectedItemIndex()))
                             : (row.toggle.getToggleState() ? 1.0 : 0.0));
            }
            return out;
        }

        /** Puts the notes, controllers and pattern length back as they were when the panel opened. */
        void restore (bool notify)
        {
            if (view == nullptr)
                return;
            auto* p = view->studio.project().findPattern (patternId);
            if (p == nullptr)
                return;
            p->notes[instrumentId] = notesBefore;
            if (controlsBefore.empty())
                p->controls.erase (instrumentId);
            else
                p->controls[instrumentId] = controlsBefore;
            p->lengthSteps = lengthBefore;
            for (auto& [inst, lane] : p->steps)
                lane.resize (static_cast<size_t> (p->lengthSteps), 0);
            view->selection = selectionBefore;
            if (notify)
                view->studio.changed();
        }

        void preview()
        {
            if (view == nullptr || view->studio.selectedPattern() != patternId || view->studio.selectedInstrument() != instrumentId)
            {
                status = "The piano roll shows other notes now; close and open the tool again.";
                repaint();
                return;
            }
            restore (false);
            const auto count = apply (*view, values());
            if (auto* list = view->notes())
            {
                double end = 0.0;
                for (const auto& n : *list)
                    end = std::max (end, n.startBeat + n.lengthBeats);
                view->extendPatternToFit (end);
                // Keep the preview in sight: if no note is within the visible keys, centre on them.
                const auto top = view->yToKey (0), bottom = view->yToKey (view->gridComponent()->getHeight());
                const auto inSight = std::any_of (list->begin(), list->end(), [&] (const model::Note& n) { return n.key <= top && n.key >= bottom; });
                if (count > 0 && ! list->empty() && ! inSight)
                {
                    const auto start = view->viewStart;
                    view->centreOnNotes();
                    view->viewStart = start;
                    view->updateScrollBars();
                }
            }
            view->studio.changed();
            changedCount = count;
            status = count < 0 ? juce::String ("Not possible: some notes would leave the MIDI range.")
                   : count == 0 ? juce::String ("Nothing changes with these settings.")
                   : "Preview: " + juce::String (count) + (count == 1 ? " note" : " notes") + ". Accept keeps it.";
            repaint();
        }

        void reset()
        {
            for (size_t i = 0; i < params.size(); ++i)
            {
                const auto& p = params[i];
                auto& row = *rows[i];
                if (p.kind == Param::Kind::slider) row.slider.setValue (p.value, juce::dontSendNotification);
                else if (p.kind == Param::Kind::choice) row.box.setSelectedItemIndex (static_cast<int> (p.value), juce::dontSendNotification);
                else row.toggle.setToggleState (p.value > 0.5, juce::dontSendNotification);
            }
            preview();
        }

        void close (bool keep)
        {
            if (view != nullptr)
            {
                if (keep && changedCount > 0)
                {
                    accepted = true;
                    view->studio.checkpointFrom (before);
                    view->studio.setMessage (title + ": " + juce::String (changedCount) + (changedCount == 1 ? " note" : " notes"));
                }
                else if (! keep)
                    view->studio.setMessage (title + ": cancelled, notes unchanged");
            }
            if (! accepted)
                restore (true);
            accepted = true;   // restored already: the destructor leaves the notes alone
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
        }

        juce::Component::SafePointer<PianoRollView> view;
        juce::String title, description, status;
        std::vector<Param> params;
        std::vector<std::unique_ptr<Row>> rows;
        Apply apply;
        const model::Project before;
        const model::Id patternId, instrumentId;
        std::vector<model::Note> notesBefore;
        std::map<int, std::vector<model::ControlPoint>> controlsBefore;
        std::set<model::Id> selectionBefore;
        int lengthBefore = 16;
        int changedCount = 0;
        bool accepted = false;
        juce::TextButton resetButton { "Reset" }, cancelButton { "Cancel" }, acceptButton { "Accept" };
    };

    // =================================================================================
    /** Double-click a note: its properties (applied to every selected note when it is one of
        them). Changes show at once; closing keeps them as one undo step. */
    class NotePropertiesPanel final : public juce::Component
    {
    public:
        NotePropertiesPanel (PianoRollView& v, model::Id note) : view (&v), before (v.studio.project()), noteId (note)
        {
            const auto* n = find();
            if (n == nullptr)
                return;
            targets = v.selection.count (note) > 0 ? v.selection : std::set<model::Id> { note };
            for (int p = 0; p < model::notes::propertyCount; ++p)
            {
                const auto prop = static_cast<Property> (p);
                auto& s = sliders[static_cast<size_t> (p)];
                s.setSliderStyle (juce::Slider::LinearHorizontal);
                s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 22);
                s.setRange (0.0, 1.0, 1.0 / 254.0);
                s.setValue (model::notes::get (*n, prop), juce::dontSendNotification);
                s.setDoubleClickReturnValue (true, model::notes::propertyDefault (prop));
                s.textFromValueFunction = [prop] (double x) { return juce::String (model::notes::propertyText (prop, static_cast<float> (x))); };
                s.updateText();
                s.onValueChange = [this, prop, &s] { set ([prop, &s] (model::Note& m) { model::notes::set (m, prop, static_cast<float> (s.getValue())); }); };
                addAndMakeVisible (s);
                auto& l = labels[static_cast<size_t> (p)];
                l.setText (model::notes::propertyName (prop), juce::dontSendNotification);
                styleLabel (l);
                addAndMakeVisible (l);
            }
            for (int g = 0; g < model::noteGroups; ++g)
                colourBox.addItem ("Colour " + juce::String (g + 1) + (g == 0 ? " (instrument)" : ""), g + 1);
            colourBox.setSelectedId (n->group + 1, juce::dontSendNotification);
            colourBox.onChange = [this] { set ([g = colourBox.getSelectedId() - 1] (model::Note& m) { m.group = static_cast<std::uint8_t> (std::max (0, g)); }); };
            addAndMakeVisible (colourBox);
            colourLabel.setText ("Colour (MIDI channel)", juce::dontSendNotification);
            styleLabel (colourLabel);
            addAndMakeVisible (colourLabel);
            slide.setButtonText ("Slide: glide the note under it here");
            slide.setToggleState (n->slide, juce::dontSendNotification);
            slide.onClick = [this] { set ([on = slide.getToggleState()] (model::Note& m) { m.slide = on; }); };
            porta.setButtonText ("Portamento: glide in from the note before");
            porta.setToggleState (n->porta, juce::dontSendNotification);
            porta.onClick = [this] { set ([on = porta.getToggleState()] (model::Note& m) { m.porta = on; }); };
            for (auto* b : { &slide, &porta })
                addAndMakeVisible (*b);
            heading = targets.size() > 1 ? juce::String (static_cast<int> (targets.size())) + " selected notes" : keyName (n->key) + " note";
            setSize (420, 72 + 8 * 32 + 24);
        }

        ~NotePropertiesPanel() override
        {
            if (view != nullptr && edited)
            {
                view->studio.checkpointFrom (before);
                view->studio.setMessage ("Note properties changed for " + heading);
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::text);
            g.setFont (currentLook().editorialHeadings ? displayFont (22.0f) : font (type::title, Weight::semibold));
            g.drawText (heading, getLocalBounds().reduced (space::md, space::sm).removeFromTop (28), juce::Justification::centredLeft);
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawText ("Pan, fine pitch, mod X/Y, slides and portamento play on the built-in synth and sampler",
                        getLocalBounds().reduced (space::md, space::sm).withTrimmedTop (28).removeFromTop (20), juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::md, space::sm).withTrimmedTop (56);
            for (size_t i = 0; i < sliders.size(); ++i)
            {
                auto line = r.removeFromTop (32).reduced (0, 3);
                labels[i].setBounds (line.removeFromLeft (132));
                sliders[i].setBounds (line);
            }
            auto line = r.removeFromTop (32).reduced (0, 3);
            colourLabel.setBounds (line.removeFromLeft (132));
            colourBox.setBounds (line);
            slide.setBounds (r.removeFromTop (28));
            porta.setBounds (r.removeFromTop (28));
        }

    private:
        static void styleLabel (juce::Label& l)
        {
            l.setFont (font (type::label, Weight::medium));
            l.setColour (juce::Label::textColourId, colour::textDim);
        }

        const model::Note* find() const
        {
            if (view == nullptr)
                return nullptr;
            if (const auto* list = view->notes())
                for (const auto& n : *list)
                    if (n.id == noteId)
                        return &n;
            return nullptr;
        }

        void set (const std::function<void (model::Note&)>& fn)
        {
            if (view == nullptr)
                return;
            if (auto* list = view->notes())
                for (auto& n : *list)
                    if (targets.count (n.id) > 0)
                        fn (n);
            edited = true;
            view->studio.changed();
        }

        juce::Component::SafePointer<PianoRollView> view;
        const model::Project before;
        model::Id noteId;
        std::set<model::Id> targets;
        juce::String heading;
        std::array<juce::Slider, model::notes::propertyCount> sliders;
        std::array<juce::Label, model::notes::propertyCount> labels;
        juce::ComboBox colourBox;
        juce::Label colourLabel;
        juce::ToggleButton slide, porta;
        bool edited = false;
    };

    // =================================================================================
    model::Note PianoRollView::newNote (double start, double length, int key, float velocity) const
    {
        model::Note n;
        n.startBeat = start;
        n.lengthBeats = length;
        n.key = key;
        n.velocity = velocity;
        n.group = static_cast<std::uint8_t> (noteGroup);
        n.slide = drawSlides;
        n.porta = drawPorta;
        return n;
    }

    double PianoRollView::toolGrid() const
    {
        return snap == Snap::off ? 0.25 : snapBeats (snap, barBeats());
    }

    std::pair<double, double> PianoRollView::toolRange() const
    {
        const auto bpb = barBeats();
        const auto* p = pattern();
        const auto length = p != nullptr ? p->lengthBeats() : bpb;
        if (selection.empty())
            return { 0.0, length };
        double from = 1.0e18, to = 0.0;
        if (const auto* list = notes())
            for (const auto& n : *list)
                if (selection.count (n.id) > 0)
                {
                    from = std::min (from, n.startBeat);
                    to = std::max (to, n.startBeat + n.lengthBeats);
                }
        if (to <= from)
            return { 0.0, length };
        from = std::floor (from / bpb + 1.0e-9) * bpb;
        to = std::max (from + bpb, std::ceil (to / bpb - 1.0e-9) * bpb);
        return { from, to };
    }

    std::optional<Property> PianoRollView::laneProperty() const
    {
        if (lane >= 0)
            return std::nullopt;
        return static_cast<Property> (std::clamp (-lane - 1, 0, model::notes::propertyCount - 1));
    }

    void PianoRollView::refreshColourButton()
    {
        juce::String text = "Colour " + juce::String (noteGroup + 1);
        if (drawSlides) text << ", slides";
        if (drawPorta) text << ", porta";
        colourButton.setTooltip ("New notes: " + text + ". Each colour is a MIDI channel for plugins (colour 1 on the instrument's channel). "
                                 "Click for colours, slide and portamento notes (Alt+C colours the selection, Shift+C selects a colour)");
        colourButton.setToggleState (drawSlides || drawPorta || noteGroup != 0, juce::dontSendNotification);
    }

    void PianoRollView::cycleLane (int direction)
    {
        // Note properties, then the controllers that already hold data, round and round.
        std::vector<int> order;
        for (int p = 0; p < model::notes::propertyCount; ++p)
            order.push_back (-1 - p);
        if (const auto* p = pattern())
            if (const auto it = p->controls.find (studio.selectedInstrument()); it != p->controls.end())
                for (const auto& [number, points] : it->second)
                    if (! points.empty())
                        order.push_back (number);
        auto at = std::find (order.begin(), order.end(), lane);
        auto index = at == order.end() ? 0 : static_cast<int> (at - order.begin()) + direction;
        index = (index % static_cast<int> (order.size()) + static_cast<int> (order.size())) % static_cast<int> (order.size());
        showLane (order[static_cast<size_t> (index)]);
        studio.setMessage ("Lane: " + laneBox.getText());
    }

    void PianoRollView::applyColourToSelection()
    {
        auto* list = notes();
        if (list == nullptr || list->empty())
            return;
        const auto group = static_cast<std::uint8_t> (noteGroup);
        transform ("Colour " + juce::String (noteGroup + 1) + ":", [group] (auto& l, const auto& ids)
        {
            int count = 0;
            for (auto& n : l)
                if ((ids.empty() || ids.count (n.id) > 0) && n.group != group)
                {
                    n.group = group;
                    ++count;
                }
            return count;
        });
    }

    void PianoRollView::selectByColour()
    {
        selection.clear();
        if (const auto* list = notes())
            for (const auto& n : *list)
                if (n.group == noteGroup)
                    selection.insert (n.id);
        studio.setMessage ("Selected " + juce::String (static_cast<int> (selection.size())) + " notes of colour " + juce::String (noteGroup + 1));
        repaintNotes();
    }

    void PianoRollView::stampAt (double beat, int key)
    {
        auto* p = pattern();
        if (p == nullptr || studio.selectedInstrument() == model::invalidId)
            return;
        std::vector<int> keys;
        juce::String name;
        if (stampShape < 0)
        {
            const auto k = activeKey();
            if (! k)
            {
                studio.setMessage ("The key chords need a song key: set one with the Scale button, or pick a fixed chord in Tools > Chord stamp");
                return;
            }
            const auto count = stampShape == -2 ? 4 : 3;
            const auto root = model::scale::snapToKey (key, *k, false);
            const auto degree = model::scale::degreeOf (root, *k);
            keys = model::scale::chordOnDegree (degree, *k, root, count);
            if (stampTopDown && ! keys.empty())
                for (auto& n : keys)
                    n -= keys.back() - root >= 12 ? 12 : 0;
            name = juce::String (model::scale::chordNameOnDegree (degree, *k, count));
        }
        else
        {
            const auto& shapes = model::notes::chordShapes();
            const auto& shape = shapes[static_cast<size_t> (std::clamp (stampShape, 0, static_cast<int> (shapes.size()) - 1))];
            keys = model::notes::stampKeys (shape, key, stampTopDown);
            name = keyName (stampTopDown ? keys.front() : key).dropLastCharacters (1).trimCharactersAtEnd ("0123456789-") + " " + shape.name;
        }
        studio.checkpoint();
        selection.clear();
        for (const auto n : keys)
            selection.insert (studio.project().addNote (p->id, studio.selectedInstrument(), newNote (beat, lastLength, n)));
        extendPatternToFit (beat + lastLength);
        studio.changed();
        studio.setMessage ("Stamped " + name.trim());
        for (const auto n : keys)
            studio.player().previewNote (studio.selectedInstrument(), n, 0.7f, true);
        juce::Component::SafePointer<PianoRollView> safe (this);
        const auto inst = studio.selectedInstrument();
        juce::Timer::callAfterDelay (350, [safe, keys, inst]
        {
            if (safe != nullptr)
                for (const auto n : keys)
                    safe->studio.player().previewNote (inst, n, 0.0f, false);
        });
        if (stampOnce)
            setTool (Tool::draw);
    }

    void PianoRollView::exportMidi()
    {
        const auto* p = pattern();
        const auto* inst = studio.project().findInstrument (studio.selectedInstrument());
        if (p == nullptr || inst == nullptr)
        {
            studio.setMessage ("Select a pattern and an instrument to export its notes as MIDI");
            return;
        }
        const auto folder = studio.file().existsAsFile() ? studio.file().getParentDirectory()
                                                         : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        const auto name = juce::File::createLegalFileName (juce::String::fromUTF8 (p->name.c_str()) + " - " + juce::String::fromUTF8 (inst->name.c_str()));
        midiChooser = std::make_unique<juce::FileChooser> ("Export instrument as MIDI", folder.getChildFile (name + ".mid"), "*.mid;*.midi");
        juce::Component::SafePointer<PianoRollView> safe (this);
        const auto patternId = p->id, instrumentId = inst->id;
        midiChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [safe, patternId, instrumentId] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || fc.getResult() == juce::File())
                return;
            auto target = fc.getResult();
            if (! isMidiFileExtension (target))
                target = target.withFileExtension ("mid");
            const auto result = exportPianoRollMidi (safe->studio.project(), patternId, instrumentId, target);
            safe->studio.setMessage (result.ok() ? "Exported " + target.getFileName() : juce::String::fromUTF8 (result.message().c_str()));
        });
    }

    void PianoRollView::exportPatternMidi()
    {
        const auto* p = pattern();
        if (p == nullptr)
        {
            studio.setMessage ("Select a pattern to export the entire pattern as MIDI");
            return;
        }
        const auto plan = planPatternMidiExport (studio.project(), p->id);
        if (! plan.valid)
        {
            const juce::String msg = plan.blockers.empty()
                                         ? "This pattern has no playable MIDI data to export."
                                         : juce::String::fromUTF8 (plan.blockers.front().c_str());
            studio.setMessage (msg);
            return;
        }

        const auto folder = studio.file().existsAsFile() ? studio.file().getParentDirectory()
                                                         : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        const auto name = juce::File::createLegalFileName (juce::String::fromUTF8 (p->name.c_str()) + " (Pattern)");
        midiChooser = std::make_unique<juce::FileChooser> ("Export entire pattern as MIDI (Type 1)", folder.getChildFile (name + ".mid"), "*.mid;*.midi");
        juce::Component::SafePointer<PianoRollView> safe (this);
        const auto patternId = p->id;
        midiChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [safe, patternId] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || fc.getResult() == juce::File())
                return;
            auto target = fc.getResult();
            if (! isMidiFileExtension (target))
                target = target.withFileExtension ("mid");
            PatternMidiExportPlan outPlan;
            const auto result = ms::app::exportPatternMidi (safe->studio.project(), patternId, target, {}, &outPlan);
            if (result.failed())
            {
                safe->studio.setMessage (juce::String::fromUTF8 (result.message().c_str()));
                return;
            }
            juce::String msg = "Exported " + target.getFileName() + " (" + juce::String (static_cast<int> (outPlan.tracks.size()))
                             + " tracks, " + juce::String (outPlan.totalNotes + outPlan.totalStepNotes) + " notes)";
            if (! outPlan.warnings.empty())
                msg << " · " << juce::String::fromUTF8 (outPlan.warnings.front().c_str());
            safe->studio.setMessage (msg);
        });
    }

    void PianoRollView::importMidiFromChooser()
    {
        const auto folder = studio.file().existsAsFile() ? studio.file().getParentDirectory()
                                                         : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        midiChooser = std::make_unique<juce::FileChooser> ("Import MIDI into Piano Roll", folder, "*.mid;*.midi");
        juce::Component::SafePointer<PianoRollView> safe (this);
        midiChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || fc.getResult() == juce::File())
                return;
            safe->openMidiImportDialog (fc.getResult(), 0.0);
        });
    }

    void PianoRollView::openMidiImportDialog (const juce::File& file, double anchorBeat)
    {
        const auto patId = studio.selectedPattern();
        const auto instId = studio.selectedInstrument();
        model::Id activeClipId = model::invalidId;
        if (const auto selClip = studio.selectedClip(); selClip != model::invalidId)
        {
            if (const auto* c = studio.project().findClip (selClip);
                c != nullptr && c->kind == model::ClipKind::pattern && c->patternId == patId)
                activeClipId = selClip;
        }
        const double cursorBeat = stepRecord ? stepCursor : pasteBeat;
        juce::Component::SafePointer<PianoRollView> safe (this);
        MidiImportDialog::showForPianoRoll (studio, file, patId, instId, activeClipId,
                                            std::max (0.0, anchorBeat), cursorBeat,
                                            [safe] (const MidiImportResult& res)
        {
            if (safe == nullptr)
                return;
            safe->selection.clear();
            for (const auto id : res.addedNoteIds)
                safe->selection.insert (id);
            if (res.importedEndBeat > res.importedStartBeat)
                safe->viewStart = std::max (0.0, res.importedStartBeat - 1.0);
            safe->centreOnNotes();
            safe->updateScrollBars();
            safe->repaintNotes();
        });
    }

    void PianoRollView::showMidiMenu()
    {
        using A = keys::Action;
        const auto layout = studio.keyLayout();
        auto label = [layout] (const juce::String& text, A action) { return keys::withKey (text, layout, keys::Scope::pianoRoll, action); };
        const bool hasPattern = pattern() != nullptr;
        const bool hasInst = studio.project().findInstrument (studio.selectedInstrument()) != nullptr;

        juce::PopupMenu m;
        m.addSectionHeader ("MIDI file");
        m.addItem (static_cast<int> (A::importPatternMidi) + 1, label ("Import MIDI file...", A::importPatternMidi), true);
        m.addSeparator();
        m.addItem (static_cast<int> (A::exportMidi) + 1,
                   label (hasPattern && hasInst ? "Export instrument as MIDI..." : "Export instrument as MIDI... (select pattern & instrument)", A::exportMidi),
                   hasPattern && hasInst);
        m.addItem (static_cast<int> (A::exportPatternMidi) + 1,
                   label (hasPattern ? "Export entire pattern as MIDI..." : "Export entire pattern as MIDI... (select pattern)", A::exportPatternMidi),
                   hasPattern);

        juce::Component::SafePointer<PianoRollView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&midiButton), [safe] (int r)
        {
            if (safe != nullptr && r > 0)
                safe->runTool (static_cast<keys::Action> (r - 1));
        });
    }

    void PianoRollView::showNoteProperties (model::Id note)
    {
        auto panel = std::make_unique<NotePropertiesPanel> (*this, note);
        if (panel->getWidth() == 0)
            return;
        juce::Rectangle<int> area;
        if (const auto* list = notes())
            for (const auto& n : *list)
                if (n.id == note)
                    area = juce::Rectangle<int> (static_cast<int> (beatToX (n.startBeat)), keyToY (n.key),
                                                 std::max (8, static_cast<int> ((n.lengthBeats) * pxPerBeat)), rowHeight);
        presentPanel (std::move (panel), getTopLevelComponent()->getLocalArea (gridComponent(), area));
    }

    void PianoRollView::showColourMenu()
    {
        enum { colourBase = 1, slideItem = 100, portaItem, applyItem, selectItem };
        juce::PopupMenu m;
        m.addSectionHeader ("Colour of new notes (MIDI channel for plugins)");
        const auto* inst = studio.project().findInstrument (studio.selectedInstrument());
        const auto base = inst != nullptr ? std::clamp (inst->midiChannel, 1, 16) : 1;
        for (int g = 0; g < model::noteGroups; ++g)
        {
            juce::PopupMenu::Item item ("Colour " + juce::String (g + 1) + "   channel " + juce::String ((base - 1 + g) % 16 + 1)
                                        + (g == 0 ? "  (instrument colour)" : ""));
            item.itemID = colourBase + g;
            item.isTicked = g == noteGroup;
            auto swatch = std::make_unique<juce::DrawableRectangle>();
            swatch->setRectangle (juce::Parallelogram<float> (juce::Rectangle<float> (0.0f, 0.0f, 14.0f, 14.0f)));
            swatch->setCornerSize ({ 3.0f, 3.0f });
            swatch->setFill (g == 0 && inst != nullptr ? contentColour (inst->colour) : contentColour (model::noteGroupColour (g)));
            item.image = std::move (swatch);
            m.addItem (std::move (item));
            if (g == 7)
                m.addColumnBreak();
        }
        m.addSeparator();
        m.addItem (slideItem, "Draw slide notes (glide the note they overlap)", true, drawSlides);
        m.addItem (portaItem, "Draw portamento notes (glide in from the note before)", true, drawPorta);
        m.addSeparator();
        m.addItem (applyItem, keys::withKey (selection.empty() ? "Give every note this colour" : "Give the selected notes this colour",
                                             studio.keyLayout(), keys::Scope::pianoRoll, keys::Action::colourToSelection));
        m.addItem (selectItem, keys::withKey ("Select the notes of this colour", studio.keyLayout(), keys::Scope::pianoRoll, keys::Action::selectByColour));

        juce::Component::SafePointer<PianoRollView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&colourButton), [safe] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            auto& v = *safe;
            if (r >= colourBase && r < colourBase + model::noteGroups)
                v.noteGroup = r - colourBase;
            else if (r == slideItem)
                v.drawSlides = ! v.drawSlides;
            else if (r == portaItem)
                v.drawPorta = ! v.drawPorta;
            else if (r == applyItem)
                v.applyColourToSelection();
            else if (r == selectItem)
                v.selectByColour();
            v.refreshColourButton();
            if (r == slideItem && v.drawSlides)
                v.studio.setMessage ("Slide notes on: draw one over a held note to glide it there (built-in synth and sampler)");
        });
    }

    void PianoRollView::showToolsMenu()
    {
        using A = keys::Action;
        const auto layout = studio.keyLayout();
        auto label = [layout] (const juce::String& text, A action) { return keys::withKey (text, layout, keys::Scope::pianoRoll, action); };
        enum { stampBase = 1000, stampKeyTriad = 1999, stampKeySeventh = 1998, topDownItem = 2001, onceItem, flipUp, flipBack, legatoItem = 2010 };
        const juce::String scope = selection.empty() ? "all notes" : "selected notes";

        juce::PopupMenu m;
        m.addSectionHeader ("Tools for " + scope);
        m.addItem (static_cast<int> (A::quickLegato) + 1, label ("Quick legato", A::quickLegato));
        m.addItem (static_cast<int> (A::quickChop) + 1, label ("Quick chop (by the snap)", A::quickChop));
        m.addItem (static_cast<int> (A::chopTool) + 1, label ("Chop with a rhythm...", A::chopTool));
        m.addItem (static_cast<int> (A::glueNotes) + 1, label ("Glue touching notes", A::glueNotes));
        m.addSeparator();
        m.addItem (static_cast<int> (A::arpeggiateTool) + 1, label ("Arpeggiate...", A::arpeggiateTool));
        m.addItem (static_cast<int> (A::strumTool) + 1, label ("Strum...", A::strumTool));
        m.addItem (static_cast<int> (A::flamTool) + 1, label ("Flam...", A::flamTool));
        m.addSeparator();
        m.addItem (static_cast<int> (A::limitTool) + 1, label ("Limit to a key range...", A::limitTool));
        m.addItem (flipUp, "Flip upside down");
        m.addItem (flipBack, "Flip back to front");
        m.addItem (static_cast<int> (A::rotateLeft) + 1, label ("Rotate left", A::rotateLeft));
        m.addItem (static_cast<int> (A::rotateRight) + 1, label ("Rotate right", A::rotateRight));
        m.addSeparator();
        m.addItem (static_cast<int> (A::randomizeTool) + 1, label ("Randomize...", A::randomizeTool));
        m.addItem (static_cast<int> (A::scaleLevelsTool) + 1, label ("Scale levels...", A::scaleLevelsTool));
        m.addItem (static_cast<int> (A::lfoTool) + 1, label ("LFO...", A::lfoTool));
        m.addSeparator();

        juce::PopupMenu stamp;
        const bool hasKey = activeKey().has_value();
        stamp.addItem (stampKeyTriad, "Song key chord (triad on the clicked degree)", hasKey, stampShape == -1);
        stamp.addItem (stampKeySeventh, "Song key seventh chord", hasKey, stampShape == -2);
        stamp.addSeparator();
        const auto& shapes = model::notes::chordShapes();
        for (size_t i = 0; i < shapes.size(); ++i)
            stamp.addItem (stampBase + static_cast<int> (i), shapes[i].name, true, stampShape == static_cast<int> (i));
        stamp.addSeparator();
        stamp.addItem (topDownItem, "The clicked key is the top note", true, stampTopDown);
        stamp.addItem (onceItem, "Back to Draw after one chord", true, stampOnce);
        m.addSubMenu ("Chord stamp (picks the Stamp tool)", stamp);
        m.addItem (static_cast<int> (A::progressionTool) + 1, label ("Chord progression and riff...", A::progressionTool));
        m.addSeparator();
        {
            juce::PopupMenu midiSub;
            const bool hasPattern = pattern() != nullptr;
            const bool hasInst = studio.project().findInstrument (studio.selectedInstrument()) != nullptr;
            midiSub.addItem (static_cast<int> (A::importPatternMidi) + 1, label ("Import MIDI file...", A::importPatternMidi), true);
            midiSub.addSeparator();
            midiSub.addItem (static_cast<int> (A::exportMidi) + 1, label ("Export instrument as MIDI...", A::exportMidi), hasPattern && hasInst);
            midiSub.addItem (static_cast<int> (A::exportPatternMidi) + 1, label ("Export entire pattern as MIDI...", A::exportPatternMidi), hasPattern);
            m.addSubMenu ("MIDI", midiSub);
        }
        m.addItem (static_cast<int> (A::exportMidi) + 1, label ("Export as MIDI file...", A::exportMidi));

        juce::Component::SafePointer<PianoRollView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&toolsButton), [safe] (int r)
        {
            if (safe == nullptr || r <= 0)
                return;
            auto& v = *safe;
            if (r == flipUp)
                v.transform ("Flipped upside down:", [] (auto& l, const auto& ids) { return model::notes::flip (l, ids, true); });
            else if (r == flipBack)
                v.transform ("Flipped back to front:", [] (auto& l, const auto& ids) { return model::notes::flip (l, ids, false); });
            else if (r == topDownItem)
                v.stampTopDown = ! v.stampTopDown;
            else if (r == onceItem)
                v.stampOnce = ! v.stampOnce;
            else if (r == stampKeyTriad || r == stampKeySeventh || (r >= stampBase && r < stampBase + 100))
            {
                v.stampShape = r == stampKeyTriad ? -1 : r == stampKeySeventh ? -2 : r - stampBase;
                v.setTool (Tool::stamp);
            }
            else
                v.runTool (static_cast<keys::Action> (r - 1));
        });
    }

    bool PianoRollView::runTool (keys::Action action)
    {
        using A = keys::Action;
        const auto grid = toolGrid();
        const auto bpb = barBeats();
        switch (action)
        {
            case A::quickLegato:
                transform ("Legato on", [] (auto& l, const auto& ids) { return model::notes::legato (l, ids); });
                return true;
            case A::quickChop:
                transform ("Chopped into", [this, grid] (auto& l, const auto& ids)
                           { return model::notes::chop (l, ids, { grid }, true, [this] { return studio.project().newId(); }); });
                return true;
            case A::glueNotes:
                transform ("Glued", [] (auto& l, const auto& ids) { return model::notes::glue (l, ids); });
                return true;
            case A::rotateLeft: case A::rotateRight:
            {
                const auto steps = action == A::rotateLeft ? -1 : 1;
                transform (steps < 0 ? "Rotated left" : "Rotated right",
                           [grid, steps, bpb] (auto& l, const auto& ids) { return model::notes::rotate (l, ids, grid, steps, bpb); });
                return true;
            }
            case A::exportMidi:
                exportMidi();
                return true;
            case A::importPatternMidi:
                importMidiFromChooser();
                return true;
            case A::exportPatternMidi:
                exportPatternMidi();
                return true;
            case A::colourToSelection:
                applyColourToSelection();
                return true;
            case A::selectByColour:
                selectByColour();
                return true;
            case A::cycleLane:
                cycleLane (1);
                return true;
            case A::chopTool: case A::arpeggiateTool: case A::strumTool: case A::flamTool: case A::limitTool: case A::flipTool:
            case A::randomizeTool: case A::scaleLevelsTool: case A::lfoTool: case A::progressionTool:
                openToolPanel (action);
                return true;
            default:
                return false;
        }
    }

    void PianoRollView::openToolPanel (keys::Action action)
    {
        using A = keys::Action;
        using P = NoteToolPanel::Param;
        if (pattern() == nullptr || studio.selectedInstrument() == model::invalidId)
        {
            studio.setMessage ("Select a pattern and an instrument first");
            return;
        }
        const auto grid = toolGrid();
        const auto bpb = barBeats();
        const auto bpm = std::max (1.0, studio.project().bpm);
        const auto range = toolRange();
        const auto songKey = activeKey();
        auto idSource = [this] { return studio.project().newId(); };
        auto percent = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + "%"; };
        auto signedPercent = [] (double v) { const auto p = juce::roundToInt (v * 100.0); return (p > 0 ? "+" : "") + juce::String (p) + "%"; };
        auto beatsAsMs = [bpm] (double beats)
        {
            const auto ms = juce::roundToInt (beats * 60000.0 / bpm);
            return (ms > 0 ? "+" : "") + juce::String (ms) + " ms";
        };
        auto plainMs = [bpm] (double beats) { return juce::String (juce::roundToInt (beats * 60000.0 / bpm)) + " ms"; };
        auto count = [] (double v) { return juce::String (juce::roundToInt (v)); };
        auto ids = [] (PianoRollView& v) { return v.selection; };

        juce::String title, about;
        std::vector<P> params;
        NoteToolPanel::Apply apply;

        switch (action)
        {
            case A::chopTool:
            {
                title = "Chop";
                about = "Cuts notes into pieces that follow a rhythm, measured in snap steps (" + snapBox.getText() + ").";
                juce::StringArray rhythms;
                for (const auto& r : chopRhythms())
                    rhythms.add (r.name);
                params = { P::choice ("Rhythm", rhythms, 0), P::choice ("Step", { "Half the snap", "The snap", "Twice the snap", "Four snaps" }, 1),
                           P::toggle ("Follow the grid", true) };
                params[2].hint = "From the bar start (off: from each note's start)";
                apply = [grid, ids, idSource] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    const double scales[] { 0.5, 1.0, 2.0, 4.0 };
                    std::vector<double> pieces;
                    for (const auto s : chopRhythms()[static_cast<size_t> (x[0])].steps)
                        pieces.push_back (s * grid * scales[static_cast<size_t> (x[1])]);
                    return model::notes::chop (*v.notes(), ids (v), pieces, x[2] > 0.5, idSource);
                };
                break;
            }
            case A::arpeggiateTool:
            {
                title = "Arpeggiate";
                about = "Plays each chord (notes that start together) one note at a time over its length.";
                params = { P::choice ("Direction", { "Up", "Down", "Up and down", "Down and up", "Random", "As written" }, 0),
                           P::choice ("Step", names (stepLengths()), nearestLength (stepLengths(), grid)),
                           P::slider ("Octaves", 1, 4, 1, 1, count),
                           P::slider ("Gate", 0.05, 1.0, 0.01, 0.9, percent),
                           P::choice ("Runs", { "While any chord note holds", "Until the first chord note ends" }, 0),
                           P::slider ("Random seed", 1, 99, 1, 1, count) };
                apply = [ids, idSource] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    model::notes::ArpSettings s;
                    s.direction = static_cast<model::notes::ArpSettings::Direction> (static_cast<int> (x[0]));
                    s.stepBeats = stepLengths()[static_cast<size_t> (x[1])].beats;
                    s.octaves = static_cast<int> (x[2]);
                    s.gate = x[3];
                    s.untilChordEnds = x[4] < 0.5;
                    s.seed = static_cast<std::uint32_t> (x[5]);
                    return model::notes::arpeggiate (*v.notes(), ids (v), s, idSource);
                };
                break;
            }
            case A::strumTool:
            {
                title = "Strum";
                about = "Spreads the notes of each chord in time and level like a strummed guitar. Negative times strum down.";
                params = { P::slider ("Time", -0.5, 0.5, 0.005, 0.0625, beatsAsMs), P::slider ("Tension", -1.0, 1.0, 0.01, 0.0, signedPercent),
                           P::slider ("Velocity change", -1.0, 1.0, 0.01, 0.0, signedPercent), P::slider ("Velocity tension", -1.0, 1.0, 0.01, 0.0, signedPercent),
                           P::toggle ("Keep ends", false), P::slider ("End shift", -0.5, 0.5, 0.005, 0.0, beatsAsMs),
                           P::slider ("End tension", -1.0, 1.0, 0.01, 0.0, signedPercent), P::toggle ("Alternate", false) };
                params[4].hint = "Later notes get shorter instead of moving";
                params[7].hint = "Every other chord strums the other way";
                apply = [ids] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    model::notes::StrumSettings s;
                    s.timeBeats = x[0];
                    s.tension = x[1];
                    s.velocityStep = static_cast<float> (x[2]);
                    s.velocityTension = x[3];
                    s.preserveEnd = x[4] > 0.5;
                    s.endBeats = x[5];
                    s.endTension = x[6];
                    s.alternate = x[7] > 0.5;
                    return model::notes::strum (*v.notes(), ids (v), s);
                };
                break;
            }
            case A::flamTool:
            {
                title = "Flam";
                about = "Adds a quick, softer extra hit to each note, as a drummer's flam.";
                params = { P::slider ("Time", 1.0 / 128.0, 0.25, 1.0 / 256.0, 1.0 / 32.0, plainMs), P::slider ("Velocity", 0.0, 1.0, 0.01, 0.6, percent),
                           P::choice ("Grace note", { "Before the note", "On the beat (the note moves later)" }, 0) };
                apply = [ids, idSource] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    model::notes::FlamSettings s;
                    s.timeBeats = x[0];
                    s.velocity = static_cast<float> (x[1]);
                    s.before = x[2] < 0.5;
                    return model::notes::flam (*v.notes(), ids (v), s, idSource);
                };
                break;
            }
            case A::limitTool:
            {
                title = "Limit";
                about = "Keeps notes inside a key range, moving the ones outside by octaves" + juce::String (songKey ? ", and into the song key if you like." : ".");
                params = { P::slider ("Lowest key", 0, 127, 1, 48, [] (double k) { return keyName (juce::roundToInt (k)); }),
                           P::slider ("Highest key", 0, 127, 1, 72, [] (double k) { return keyName (juce::roundToInt (k)); }),
                           P::toggle ("Wrap", false), P::toggle ("Keep in the song key", false),
                           P::choice ("Off-key notes move", { "Down", "Up", "Alternately" }, 0) };
                params[2].hint = "Notes outside go to the lowest octave in range";
                params[3].hint = songKey ? juce::String (model::scale::songKeyName (*songKey)) : juce::String ("No song key set");
                apply = [ids, songKey] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    model::notes::LimitSettings s;
                    s.low = juce::roundToInt (x[0]);
                    s.high = juce::roundToInt (x[1]);
                    s.wrap = x[2] > 0.5;
                    if (x[3] > 0.5)
                        s.key = songKey;
                    s.snapDirection = static_cast<int> (x[4]);
                    return model::notes::limit (*v.notes(), ids (v), s);
                };
                break;
            }
            case A::flipTool:
            {
                title = "Flip";
                about = "Turns the notes upside down (round the middle of their range) or back to front.";
                params = { P::choice ("Flip", { "Upside down", "Back to front", "Both" }, 0) };
                apply = [ids] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    const auto how = static_cast<int> (x[0]);
                    int n = 0;
                    if (how != 1) n = model::notes::flip (*v.notes(), ids (v), true);
                    if (how != 0) n = std::max (n, model::notes::flip (*v.notes(), ids (v), false));
                    return n;
                };
                break;
            }
            case A::randomizeTool:
            {
                title = "Randomize";
                about = "Writes random notes in a scale over " + juce::String (range.second - range.first, 0) + " beats, and/or nudges note levels.";
                juce::StringArray tonics, scales;
                for (int i = 0; i < 12; ++i)
                    tonics.add (keyName (i).dropLastCharacters (2));
                for (int i = 0; i < model::notes::scaleKindCount; ++i)
                    scales.add (model::notes::scaleKindName (static_cast<model::notes::ScaleKind> (i)));
                const auto tonic = songKey ? songKey->tonic : 0;
                const auto scaleIndex = ! songKey ? 0
                                      : songKey->mode == model::scale::Mode::harmonicMinor ? 5
                                      : songKey->mode == model::scale::Mode::dorian ? 6
                                      : model::scale::hasMinorThird (songKey->mode) ? 1 : 0;
                params = { P::toggle ("Write notes", true), P::choice ("Key", tonics, tonic), P::choice ("Scale", scales, scaleIndex),
                           P::slider ("Octave", 1, 7, 1, 4, [] (double o) { return "from C" + juce::String (juce::roundToInt (o)); }),
                           P::slider ("Octaves", 1, 4, 1, 1, count),
                           P::choice ("Length", names (stepLengths()), nearestLength (stepLengths(), grid)),
                           P::slider ("Length variation", -1.0, 1.0, 0.01, 0.0, signedPercent), P::slider ("Population", 0.0, 1.0, 0.01, 0.5, percent),
                           P::slider ("Notes per step", 1, 4, 1, 1, count), P::toggle ("Merge same notes", false),
                           P::slider ("Seed", 1, 999, 1, 1, count), P::toggle ("Randomize levels", false),
                           P::slider ("Velocity", -1.0, 1.0, 0.01, 0.0, signedPercent), P::slider ("Pan", -1.0, 1.0, 0.01, 0.0, signedPercent),
                           P::slider ("Fine pitch", -1.0, 1.0, 0.01, 0.0, signedPercent), P::toggle ("Both ways", true),
                           P::slider ("Level seed", 1, 999, 1, 1, count) };
                params[0].hint = "Replaces the notes in the range";
                params[9].hint = "Joins neighbours of one key";
                params[11].hint = "Nudges velocity, pan and fine pitch";
                params[15].hint = "Levels move up and down";
                const auto from = range.first, to = range.second;
                apply = [ids, idSource, from, to] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    model::notes::RandomizeSettings s;
                    s.generate = x[0] > 0.5;
                    s.tonic = static_cast<int> (x[1]);
                    s.scale = static_cast<model::notes::ScaleKind> (static_cast<int> (x[2]));
                    s.octave = static_cast<int> (x[3]);
                    s.octaves = static_cast<int> (x[4]);
                    s.lengthBeats = stepLengths()[static_cast<size_t> (x[5])].beats;
                    s.variation = x[6];
                    s.population = x[7];
                    s.stack = static_cast<int> (x[8]);
                    s.mergeSame = x[9] > 0.5;
                    s.seed = static_cast<std::uint32_t> (x[10]);
                    s.levels = x[11] > 0.5;
                    s.amount[static_cast<int> (Property::velocity)] = static_cast<float> (x[12]);
                    s.amount[static_cast<int> (Property::pan)] = static_cast<float> (x[13]);
                    s.amount[static_cast<int> (Property::finePitch)] = static_cast<float> (x[14]);
                    s.bipolar = x[15] > 0.5;
                    s.levelSeed = static_cast<std::uint32_t> (x[16]);
                    s.fromBeat = from;
                    s.toBeat = to;
                    return model::notes::randomize (*v.notes(), ids (v), s, idSource);
                };
                break;
            }
            case A::scaleLevelsTool:
            {
                title = "Scale levels";
                about = "Multiplies, offsets, curves or inverts one property of the notes, keeping their differences.";
                const auto prop = laneProperty().value_or (Property::velocity);
                params = { P::choice ("Property", propertyNames(), static_cast<int> (prop)), P::slider ("Multiply", 0.0, 2.0, 0.01, 1.0, percent),
                           P::slider ("Offset", -1.0, 1.0, 0.01, 0.0, signedPercent), P::slider ("Tension", -1.0, 1.0, 0.01, 0.0, signedPercent),
                           P::toggle ("Invert", false) };
                params[4].hint = "Mirror the values first";
                apply = [ids] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    model::notes::LevelSettings s;
                    s.property = static_cast<Property> (static_cast<int> (x[0]));
                    s.multiply = static_cast<float> (x[1]);
                    s.offset = static_cast<float> (x[2]);
                    s.tension = static_cast<float> (x[3]);
                    s.invert = x[4] > 0.5;
                    return model::notes::scaleLevels (*v.notes(), ids (v), s);
                };
                break;
            }
            case A::lfoTool:
            {
                const auto prop = laneProperty();
                const auto controller = lane;
                const auto target = prop ? juce::String (model::notes::propertyName (*prop)) : laneBox.getText().upToFirstOccurrenceOf ("  (", false, false);
                title = "LFO";
                about = "Draws a wave into " + target + " (the lane below) over " + (selection.empty() ? juce::String ("the pattern") : juce::String ("the selected bars"))
                        + ". Pick another lane first to shape something else.";
                juce::StringArray shapes { "Sine", "Triangle", "Square", "Saw" };
                params = { P::choice ("Shape", shapes, 0), P::slider ("Centre", 0.0, 1.0, 0.01, 0.5, percent), P::slider ("Swing", 0.0, 1.0, 0.01, 0.5, percent),
                           P::choice ("Period", names (lfoPeriods()), 2), P::slider ("Phase", 0.0, 1.0, 0.01, 0.0, percent), P::toggle ("Glide to end values", false),
                           P::slider ("End centre", 0.0, 1.0, 0.01, 0.5, percent), P::slider ("End swing", 0.0, 1.0, 0.01, 0.5, percent),
                           P::choice ("End period", names (lfoPeriods()), 2) };
                const auto from = range.first, to = range.second;
                apply = [ids, prop, controller, from, to, grid] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    model::notes::LfoSettings s;
                    s.shape = static_cast<model::notes::LfoSettings::Shape> (static_cast<int> (x[0]));
                    s.value = static_cast<float> (x[1]);
                    s.range = static_cast<float> (x[2]);
                    s.periodBeats = lfoPeriods()[static_cast<size_t> (x[3])].beats;
                    s.phase = static_cast<float> (x[4]);
                    s.toEnd = x[5] > 0.5;
                    s.endValue = static_cast<float> (x[6]);
                    s.endRange = static_cast<float> (x[7]);
                    s.endPeriodBeats = lfoPeriods()[static_cast<size_t> (x[8])].beats;
                    s.fromBeat = from;
                    s.toBeat = to;
                    if (prop)
                        return model::notes::lfoNotes (*v.notes(), ids (v), *prop, s);
                    auto* p = v.pattern();
                    if (p == nullptr)
                        return 0;
                    auto points = model::notes::lfoPoints (s, std::max (1.0 / 32.0, grid / 2.0));
                    auto& lanePoints = p->controls[v.studio.selectedInstrument()][controller];
                    model::replaceControlRange (lanePoints, from, to, points);
                    return static_cast<int> (points.size());
                };
                break;
            }
            case A::progressionTool:
            {
                const auto key = songKey.value_or (model::scale::SongKey {});
                title = "Chord progression and riff";
                about = "Writes chords in " + juce::String (model::scale::songKeyName (key)) + (songKey ? "" : " (no song key set)")
                        + " from beat " + juce::String (range.first + 1.0, 0) + ", replacing this instrument's notes there; a riff can follow them.";
                juce::StringArray progs;
                for (const auto& p : model::notes::progressions())
                    progs.add (juce::String::fromUTF8 (p.name));
                const auto minorKey = songKey && model::scale::hasMinorThird (songKey->mode);
                params = { P::choice ("Progression", progs, minorKey ? 8 : 0), P::choice ("Chord length", { "Half a bar", "One bar", "Two bars" }, 1),
                           P::choice ("Chords", { "Triads", "Sevenths", "Ninths" }, 0), P::slider ("Octave", 2, 6, 1, 4, [] (double o) { return "C" + juce::String (juce::roundToInt (o)); }),
                           P::toggle ("Voice leading", true), P::toggle ("Bass note", false), P::toggle ("Add a riff", false),
                           P::choice ("Riff step", names (stepLengths()), 2), P::slider ("Riff density", 0.1, 1.0, 0.01, 0.6, percent),
                           P::slider ("Riff seed", 1, 999, 1, 1, count) };
                params[4].hint = "Each chord takes the nearest inversion";
                params[5].hint = "The root an octave below";
                params[6].hint = "A melody on chord tones, an octave up";
                const auto from = range.first;
                apply = [key, from, bpb, idSource] (PianoRollView& v, const NoteToolPanel::Values& x)
                {
                    const double lengths[] { 0.5, 1.0, 2.0 };
                    model::notes::ProgressionSettings s;
                    s.degrees = model::notes::progressions()[static_cast<size_t> (x[0])].degrees;
                    s.chordBeats = lengths[static_cast<size_t> (x[1])] * bpb;
                    s.notes = 3 + static_cast<int> (x[2]);
                    s.nearKey = (static_cast<int> (x[3]) + 1) * 12 + key.tonic;
                    s.voiceLead = x[4] > 0.5;
                    s.bass = x[5] > 0.5;
                    s.fromBeat = from;
                    auto chords = model::notes::progression (key, s, idSource);
                    const auto end = from + s.chordBeats * static_cast<double> (s.degrees.size());
                    auto& list = *v.notes();
                    list.erase (std::remove_if (list.begin(), list.end(), [from, end] (const model::Note& n)
                                                { return n.startBeat >= from - 1.0e-9 && n.startBeat < end - 1.0e-9; }), list.end());
                    int written = static_cast<int> (chords.size());
                    list.insert (list.end(), chords.begin(), chords.end());
                    if (x[6] > 0.5)
                    {
                        model::notes::RiffSettings r;
                        r.degrees = s.degrees;
                        r.fromBeat = from;
                        r.chordBeats = s.chordBeats;
                        r.stepBeats = stepLengths()[static_cast<size_t> (x[7])].beats;
                        r.density = x[8];
                        r.octave = static_cast<int> (x[3]) + 1;
                        r.seed = static_cast<std::uint32_t> (x[9]);
                        auto melody = model::notes::riff (key, r, idSource);
                        written += static_cast<int> (melody.size());
                        list.insert (list.end(), melody.begin(), melody.end());
                    }
                    return written;
                };
                break;
            }
            default:
                return;
        }

        auto panel = std::make_unique<NoteToolPanel> (*this, title, about, std::move (params), std::move (apply));
        presentPanel (std::move (panel), getTopLevelComponent()->getLocalArea (&toolsButton, toolsButton.getLocalBounds()));
    }

    void PianoRollView::presentPanel (std::unique_ptr<juce::Component> panel, juce::Rectangle<int> anchor)
    {
        auto* top = getTopLevelComponent();
        if (panelHook)
        {
            panelHook (*panel, anchor);
            return;   // the panel closes here: a tool panel cancels and restores the notes
        }
        juce::CallOutBox::launchAsynchronously (std::move (panel), anchor, top);
    }
}
