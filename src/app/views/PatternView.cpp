#include "PatternView.h"

#include <ms/model/Routing.h>

#include <ms/core/Paths.h>
#include <ms/engine/SoundFonts.h>
#include <ms/model/GeneralMidi.h>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int rowHeight = size::rackRowHeight;
        constexpr int nameWidth = 132;
        constexpr int controlsWidth = 4 + 24 + nameWidth + 2 * 30 + 34 + 12;
        constexpr int stepWidth = 24;
        constexpr int stepGap = 3;
        constexpr int groupGap = 6;

        juce::Path iconFor (model::InstrumentKind k)
        {
            if (k == model::InstrumentKind::plugin) return icons::plug();
            if (k == model::InstrumentKind::synth) return icons::keys();
            return icons::drum();
        }

        int stepX (int step) { return step * (stepWidth + stepGap) + (step / 4) * groupGap; }
    }

    // =================================================================================
    class PatternView::Row final : public juce::Component
    {
    public:
        Row (PatternView& o, model::Id id) : owner (o), instrumentId (id)
        {
            muteButton.setTooltip ("Mute instrument");
            muteButton.onClick = [this] { edit ([] (model::Instrument& i) { i.muted = ! i.muted; }); };
            addAndMakeVisible (muteButton);

            volume.setTooltip ("Volume (double-click resets)");
            pan.setTooltip ("Pan (double-click centres)");
            for (auto* k : { &volume, &pan })
            {
                addAndMakeVisible (*k);
                k->onDragStart = [this] { owner.studio.checkpoint(); };
            }
            volume.onValueChange = [this] { liveEdit ([this] (model::Instrument& i) { i.volume = static_cast<float> (volume.getValue()); }); };
            pan.onValueChange = [this] { liveEdit ([this] (model::Instrument& i) { i.pan = static_cast<float> (pan.getValue()); }); };
            refresh();
        }

        void refresh()
        {
            const auto* inst = owner.studio.project().findInstrument (instrumentId);
            if (inst == nullptr)
                return;
            muteButton.setToggleState (! inst->muted, juce::dontSendNotification);
            volume.setValue (inst->volume, juce::dontSendNotification);
            pan.setValue (inst->pan, juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto& song = owner.studio.project();
            const auto* inst = song.findInstrument (instrumentId);
            const auto* pattern = song.findPattern (owner.studio.selectedPattern());
            if (inst == nullptr)
                return;

            const bool selected = owner.studio.selectedInstrument() == instrumentId;
            const auto c = contentColour (inst->colour);
            auto r = getLocalBounds();

            g.setColour (selected ? colour::control.withAlpha (0.55f) : colour::panel);
            g.fillRect (r);
            g.setColour (colour::hairline);
            g.fillRect (r.removeFromBottom (1));

            g.setColour (c);
            g.fillRect (r.removeFromLeft (4));

            // Name button
            auto nameArea = nameBounds().toFloat();
            g.setColour (selected ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (nameArea, size::radiusSmall);
            g.setColour (selected ? c.withAlpha (0.8f) : colour::hairline.brighter (0.1f));
            g.drawRoundedRectangle (nameArea.reduced (0.5f), size::radiusSmall, 1.0f);
            auto content = nameArea.reduced (6.0f, 0.0f);
            drawIcon (g, iconFor (inst->kind), content.removeFromLeft (14.0f).withSizeKeepingCentre (14.0f, 14.0f), c);
            content.removeFromLeft (6.0f);
            g.setColour (inst->muted ? colour::textFaint : colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (juce::String::fromUTF8 (inst->name.c_str()), content, juce::Justification::centredLeft, true);

            // Mixer channel
            auto chArea = juce::Rectangle<int> (volume.getRight() + 30 + 4, 0, 30, getHeight() - 1).reduced (0, 9);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (chArea.toFloat(), 3.0f);
            g.setColour (colour::textDim);
            g.setFont (monoFont (type::caption));
            g.drawText (inst->mixerChannel > 0 ? juce::String (inst->mixerChannel) : "M", chArea, juce::Justification::centred);

            if (pattern == nullptr)
                return;

            // Steps or note preview
            auto stepsArea = getLocalBounds().withTrimmedLeft (controlsWidth).withTrimmedBottom (1).reduced (0, 6);
            const auto notesIt = pattern->notes.find (instrumentId);
            const bool hasNotes = notesIt != pattern->notes.end() && ! notesIt->second.empty();

            if (hasNotes)
            {
                const auto width = stepX (pattern->lengthSteps) - groupGap;
                auto preview = stepsArea.withWidth (width).toFloat();
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (preview, size::radiusSmall);
                g.setColour (c.withAlpha (0.35f));
                g.drawRoundedRectangle (preview.reduced (0.5f), size::radiusSmall, 1.0f);

                int lo = 127, hi = 0;
                for (const auto& n : notesIt->second)
                {
                    lo = std::min (lo, n.key);
                    hi = std::max (hi, n.key);
                }
                const auto range = std::max (8, hi - lo + 1);
                const auto inner = preview.reduced (3.0f);
                const auto rowH = inner.getHeight() / static_cast<float> (range);
                const auto pxPerBeat = inner.getWidth() / static_cast<float> (pattern->lengthBeats());
                g.setColour (c.brighter (0.3f));
                for (const auto& n : notesIt->second)
                {
                    const auto x = inner.getX() + static_cast<float> (n.startBeat) * pxPerBeat;
                    const auto y = inner.getBottom() - (static_cast<float> (n.key - lo) + 1.0f + static_cast<float> (range - (hi - lo + 1)) * 0.5f) * rowH;
                    g.fillRoundedRectangle (x, y, std::max (2.0f, static_cast<float> (n.lengthBeats) * pxPerBeat - 1.0f), std::max (2.0f, rowH - 0.5f), 1.0f);
                }

                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText ("Piano roll", preview.reduced (6.0f, 0.0f), juce::Justification::topRight);
                return;
            }

            const auto laneIt = pattern->steps.find (instrumentId);
            for (int s = 0; s < pattern->lengthSteps; ++s)
            {
                const auto box = juce::Rectangle<int> (stepsArea.getX() + stepX (s), stepsArea.getY(), stepWidth, stepsArea.getHeight()).toFloat();
                const bool darkGroup = (s / 4) % 2 == 1;
                const auto velocity = laneIt != pattern->steps.end() && static_cast<size_t> (s) < laneIt->second.size()
                                          ? laneIt->second[static_cast<size_t> (s)] : 0;

                g.setColour (darkGroup ? colour::control.interpolatedWith (colour::accent, 0.10f) : colour::control);
                g.fillRoundedRectangle (box, 3.0f);

                if (velocity > 0)
                {
                    const auto amount = 0.45f + 0.55f * (static_cast<float> (velocity) / 127.0f);
                    g.setColour (c.withAlpha (amount));
                    g.fillRoundedRectangle (box, 3.0f);
                    // Velocity bar along the bottom
                    g.setColour (juce::Colours::white.withAlpha (0.55f));
                    g.fillRoundedRectangle (box.reduced (4.0f, 0.0f).removeFromBottom (3.0f).withTrimmedBottom (2.0f)
                                                .withWidth ((box.getWidth() - 8.0f) * static_cast<float> (velocity) / 127.0f), 1.0f);
                }

                if (s == owner.currentStep)
                {
                    g.setColour (colour::playhead);
                    g.drawRoundedRectangle (box.reduced (0.5f), 3.0f, 1.5f);
                }
            }
        }

        void resized() override
        {
            auto r = getLocalBounds().withTrimmedLeft (4).withTrimmedBottom (1);
            muteButton.setBounds (r.removeFromLeft (24).withSizeKeepingCentre (14, 14));
            r.removeFromLeft (nameWidth + 4);
            volume.setBounds (r.removeFromLeft (30).reduced (2, 4));
            pan.setBounds (r.removeFromLeft (30).reduced (2, 4));
        }

        juce::Rectangle<int> nameBounds() const { return { 28, 6, nameWidth, getHeight() - 13 }; }

        int stepAt (juce::Point<int> p) const
        {
            const auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (pattern == nullptr)
                return -1;
            const auto x = p.x - controlsWidth;
            for (int s = 0; s < pattern->lengthSteps; ++s)
                if (x >= stepX (s) && x < stepX (s) + stepWidth + stepGap)
                    return s;
            return -1;
        }

        bool hasNotesInPattern() const
        {
            const auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (pattern == nullptr)
                return false;
            const auto it = pattern->notes.find (instrumentId);
            return it != pattern->notes.end() && ! it->second.empty();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto& song = owner.studio.project();
            owner.studio.selectInstrument (instrumentId);

            if (nameBounds().contains (e.getPosition()))
            {
                if (e.mods.isPopupMenu())
                {
                    showMenu();
                    return;
                }
                previewKey = 60;
                owner.studio.player().previewNote (instrumentId, previewKey, 0.85f, true);
                return;
            }

            if (e.x < controlsWidth)
                return;

            if (hasNotesInPattern())
            {
                if (owner.onOpenPianoRoll)
                    owner.onOpenPianoRoll (instrumentId);
                return;
            }

            const auto step = stepAt (e.getPosition());
            auto* pattern = song.findPattern (owner.studio.selectedPattern());
            if (step < 0 || pattern == nullptr)
                return;

            owner.studio.checkpoint();
            auto& lane = pattern->steps[instrumentId];
            lane.resize (static_cast<size_t> (pattern->lengthSteps), 0);
            const bool turnOn = ! e.mods.isPopupMenu() && lane[static_cast<size_t> (step)] == 0;
            paintValue = turnOn ? static_cast<std::uint8_t> (100) : static_cast<std::uint8_t> (0);
            lane[static_cast<size_t> (step)] = paintValue;
            lastPaintedStep = step;
            painting = true;
            owner.studio.changed();
            if (turnOn)
            {
                owner.studio.player().previewNote (instrumentId, 60, 0.8f, true);
                owner.studio.player().previewNote (instrumentId, 60, 0.0f, false);
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! painting)
                return;
            const auto step = stepAt (e.getPosition());
            auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (step < 0 || step == lastPaintedStep || pattern == nullptr)
                return;
            auto& lane = pattern->steps[instrumentId];
            lane.resize (static_cast<size_t> (pattern->lengthSteps), 0);
            lane[static_cast<size_t> (step)] = paintValue;
            lastPaintedStep = step;
            owner.studio.changed();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            painting = false;
            if (previewKey >= 0)
            {
                owner.studio.player().previewNote (instrumentId, previewKey, 0.0f, false);
                previewKey = -1;
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (nameBounds().contains (e.getPosition()) && owner.onOpenPianoRoll)
                owner.onOpenPianoRoll (instrumentId);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const auto step = stepAt (e.getPosition());
            auto* pattern = owner.studio.project().findPattern (owner.studio.selectedPattern());
            if (step < 0 || pattern == nullptr)
            {
                Component::mouseWheelMove (e, w);
                return;
            }
            auto& lane = pattern->steps[instrumentId];
            lane.resize (static_cast<size_t> (pattern->lengthSteps), 0);
            auto& v = lane[static_cast<size_t> (step)];
            if (v == 0)
                return;
            owner.studio.checkpoint();
            v = static_cast<std::uint8_t> (juce::jlimit (1, 127, static_cast<int> (v) + (w.deltaY > 0 ? 8 : -8)));
            owner.studio.changed();
        }

    private:
        template <typename Fn>
        void edit (Fn&& fn)
        {
            if (auto* inst = owner.studio.project().findInstrument (instrumentId))
            {
                owner.studio.checkpoint();
                fn (*inst);
                owner.studio.changed();
            }
        }

        template <typename Fn>
        void liveEdit (Fn&& fn)
        {
            if (auto* inst = owner.studio.project().findInstrument (instrumentId))
            {
                fn (*inst);
                owner.studio.changed();
            }
        }

        void showMenu()
        {
            auto& song = owner.studio.project();
            const auto* inst = song.findInstrument (instrumentId);
            if (inst == nullptr)
                return;

            juce::PopupMenu m;
            m.addItem (1, "Rename...");
            if (inst->kind == model::InstrumentKind::synth)
            {
                juce::PopupMenu sounds;
                int id = 10;
                for (const auto* p : { "bass", "keys", "lead", "pad" })
                    sounds.addItem (id++, juce::String (p).substring (0, 1).toUpperCase() + juce::String (p).substring (1), true, inst->preset == p);
                m.addSubMenu ("Sound", sounds);
            }
            if (inst->kind == model::InstrumentKind::soundfont)
            {
                juce::PopupMenu sounds;
                addGeneralMidiItems (sounds, 1000, inst->bank, inst->program);
                sounds.addSeparator();
                sounds.addItem (30, "SoundFont file...");
                sounds.addItem (31, "Use the built-in General MIDI set", ! inst->soundFont.empty());
                m.addSubMenu ("Sound", sounds);
            }
            if (inst->kind == model::InstrumentKind::plugin)
                m.addItem (2, "Show plugin window", owner.studio.player().instrumentPlugin (instrumentId) != nullptr);
            if (inst->kind == model::InstrumentKind::soundfont || inst->kind == model::InstrumentKind::plugin)
                m.addItem (40, "Follow program changes in patterns", true, inst->followProgramChanges);
            if (inst->kind == model::InstrumentKind::plugin)
            {
                juce::PopupMenu channels;
                for (int ch = 1; ch <= 16; ++ch)
                    channels.addItem (60 + ch, "Channel " + juce::String (ch), true, inst->midiChannel == ch);
                m.addSubMenu ("MIDI channel to the plugin", channels);
            }
            m.addItem (3, "Open piano roll");
            if (! model::isDrum (inst->kind) && ! (inst->kind == model::InstrumentKind::soundfont && inst->bank == 128))
                m.addItem (5, "Split into left and right hands");

            juce::PopupMenu route;
            route.addItem (100, "Master", true, inst->mixerChannel == 0);
            for (size_t c = 1; c < song.mixer.size(); ++c)
                route.addItem (100 + static_cast<int> (c), "Ch " + juce::String (static_cast<int> (c)) + "  "
                               + juce::String::fromUTF8 (song.mixer[c].name.c_str()), true, inst->mixerChannel == static_cast<int> (c));
            m.addSubMenu ("Mixer channel", route);
            m.addSeparator();
            m.addItem (4, "Delete instrument");

            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this] (int r)
            {
                auto& s = owner.studio.project();
                auto* i = s.findInstrument (instrumentId);
                if (i == nullptr || r == 0)
                    return;
                if (r == 5)
                {
                    owner.studio.splitIntoHands (instrumentId);
                    return;
                }
                if (r == 1)
                {
                    auto* w = new juce::AlertWindow ("Rename instrument", {}, juce::MessageBoxIconType::NoIcon);
                    w->addTextEditor ("name", juce::String::fromUTF8 (i->name.c_str()));
                    w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
                    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int result)
                    {
                        if (result == 1)
                            edit ([text = w->getTextEditorContents ("name").toStdString()] (model::Instrument& target) { target.name = text; });
                    }), true);
                }
                else if (const auto gm = generalMidiChoice (r, 1000))
                {
                    // Keep a name the user typed; follow the sound when it still names the old one.
                    const bool autoName = i->name == model::gm::soundName (i->bank, i->program);
                    edit ([gm, autoName] (model::Instrument& target)
                    {
                        target.bank = gm->first;
                        target.program = gm->second;
                        if (autoName)
                            target.name = model::gm::soundName (target.bank, target.program);
                    });
                }
                else if (r == 30)
                {
                    auto chooser = std::make_shared<juce::FileChooser> ("Choose a SoundFont", juce::File(), "*.sf2");
                    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                          [safe = juce::Component::SafePointer<Row> (this), chooser] (const juce::FileChooser& fc)
                                          {
                                              const auto file = fc.getResult();
                                              if (safe == nullptr || file == juce::File())
                                                  return;
                                              auto& row = *safe;
                                              if (std::string error; ! engine::soundFontAvailable (file.getFullPathName().toStdString(), error))
                                              {
                                                  row.owner.studio.setMessage ("Cannot use " + file.getFileName() + ": " + juce::String (error));
                                                  return;
                                              }
                                              row.edit ([path = file.getFullPathName().toStdString()] (model::Instrument& target) { target.soundFont = path; });
                                          });
                }
                else if (r == 31)
                    edit ([] (model::Instrument& target) { target.soundFont.clear(); });
                else if (r >= 10 && r < 14)
                {
                    const char* names[] { "bass", "keys", "lead", "pad" };
                    edit ([p = names[r - 10]] (model::Instrument& target) { target.preset = p; });
                }
                else if (r == 40)
                {
                    const bool follow = ! i->followProgramChanges;
                    edit ([follow] (model::Instrument& target) { target.followProgramChanges = follow; });
                    owner.studio.setMessage (follow ? "Following program changes in patterns" : "Program changes ignored: the chosen sound stays");
                }
                else if (r > 60 && r <= 76)
                    edit ([ch = r - 60] (model::Instrument& target) { target.midiChannel = ch; });
                else if (r == 2)
                    showPluginEditor (owner.studio.player().instrumentPlugin (instrumentId), juce::String::fromUTF8 (i->name.c_str()));
                else if (r == 3 && owner.onOpenPianoRoll)
                    owner.onOpenPianoRoll (instrumentId);
                else if (r == 4)
                {
                    owner.studio.checkpoint();
                    if (model::routing::removeInstrument (s, instrumentId))   // its channel too when nothing else uses it
                        owner.studio.changed();
                }
                else if (r >= 100)
                    edit ([r] (model::Instrument& target) { target.mixerChannel = r - 100; });
            });
        }

        PatternView& owner;
        model::Id instrumentId;
        PillToggle muteButton { "", colour::success };
        Knob volume { 0.0, 1.25, 0.8 }, pan { -1.0, 1.0, 0.0, colour::solo };
        bool painting = false;
        std::uint8_t paintValue = 0;
        int lastPaintedStep = -1;
        int previewKey = -1;
    };

    // =================================================================================
    class PatternView::Rows final : public juce::Component
    {
    public:
        explicit Rows (PatternView& o) : owner (o) {}

        void rebuild()
        {
            auto& song = owner.studio.project();
            bool same = song.instruments.size() == ids.size();
            for (size_t i = 0; same && i < ids.size(); ++i)
                same = ids[i] == song.instruments[i].id;
            if (! same)
            {
                rows.clear();
                ids.clear();
                for (const auto& inst : song.instruments)
                {
                    rows.push_back (std::make_unique<Row> (owner, inst.id));
                    ids.push_back (inst.id);
                    addAndMakeVisible (*rows.back());
                }
            }
            for (auto& r : rows)
                r->refresh();

            const auto* pattern = song.findPattern (owner.studio.selectedPattern());
            const auto steps = pattern != nullptr ? pattern->lengthSteps : 16;
            const auto width = controlsWidth + stepX (steps) + space::lg;
            setSize (std::max (width, owner.viewport.getMaximumVisibleWidth()),
                     static_cast<int> (rows.size()) * rowHeight + 48);
            layout();
            repaint();
        }

        void layout()
        {
            for (size_t i = 0; i < rows.size(); ++i)
                rows[i]->setBounds (0, static_cast<int> (i) * rowHeight, getWidth(), rowHeight);
        }

        void resized() override { layout(); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            const auto bottom = static_cast<int> (rows.size()) * rowHeight;
            auto hint = getLocalBounds().withTop (bottom).withHeight (40).withTrimmedLeft (28).withWidth (360);
            g.setColour (colour::textFaint);
            g.setFont (font (type::label));
            g.drawText ("+  Add an instrument, or drop one from the browser", hint, juce::Justification::centredLeft);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.y > static_cast<int> (rows.size()) * rowHeight)
                owner.showAddInstrumentMenu (this);
        }

        void repaintRows()
        {
            for (auto& r : rows)
                r->repaint();
        }

    private:
        PatternView& owner;
        std::vector<std::unique_ptr<Row>> rows;
        std::vector<model::Id> ids;
    };

    // =================================================================================
    PatternView::PatternView (Studio& s) : studio (s)
    {
        rows = std::make_unique<Rows> (*this);
        viewport.setViewedComponent (rows.get(), false);
        viewport.setScrollBarsShown (true, true);
        viewport.setScrollBarThickness (10);
        addAndMakeVisible (viewport);

        patternBox.setTooltip ("Pattern being edited");
        patternBox.onChange = [this]
        {
            if (updatingHeader)
                return;
            const auto index = patternBox.getSelectedItemIndex();
            if (index >= 0 && index < static_cast<int> (studio.project().patterns.size()))
                studio.selectPattern (studio.project().patterns[static_cast<size_t> (index)].id);
        };
        addAndMakeVisible (patternBox);

        fillLengthBox (16);
        lengthBox.setTooltip ("Pattern length");
        lengthBox.onChange = [this]
        {
            if (updatingHeader)
                return;
            if (auto* p = studio.project().findPattern (studio.selectedPattern()))
            {
                studio.checkpoint();
                p->lengthSteps = lengthBox.getSelectedId();
                for (auto& [inst, lane] : p->steps)
                    lane.resize (static_cast<size_t> (p->lengthSteps), 0);
                studio.changed();
            }
        };
        addAndMakeVisible (lengthBox);

        newPatternButton.setLabel ("Pattern");
        newPatternButton.onClick = [this]
        {
            auto& song = studio.project();
            studio.checkpoint();
            const auto id = song.addPattern ("Pattern " + std::to_string (song.patterns.size() + 1));
            studio.selectPattern (id);
        };
        addInstrumentButton.setLabel ("Instrument");
        addInstrumentButton.onClick = [this] { showAddInstrumentMenu (&addInstrumentButton); };
        clearButton.setLabel ("Clear");
        clearButton.onClick = [this]
        {
            if (auto* p = studio.project().findPattern (studio.selectedPattern()))
            {
                studio.checkpoint();
                p->steps.clear();
                p->notes.clear();
                p->controls.clear();
                studio.changed();
            }
        };
        for (auto* b : { &newPatternButton, &addInstrumentButton, &clearButton })
        {
            b->setFlat (true);
            addAndMakeVisible (*b);
        }

        studio.addListener (this);
        refreshHeader();
        rows->rebuild();
        startTimerHz (30);
    }

    PatternView::~PatternView()
    {
        studio.removeListener (this);
    }

    void PatternView::paint (juce::Graphics& g)
    {
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
    }

    void PatternView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidth + 28);
        patternBox.setBounds (bar.removeFromLeft (170));
        bar.removeFromLeft (space::xs);
        lengthBox.setBounds (bar.removeFromLeft (90));
        bar.removeFromLeft (space::xs);
        newPatternButton.setBounds (bar.removeFromLeft (86));
        addInstrumentButton.setBounds (bar.removeFromRight (108));
        bar.removeFromRight (space::xs);
        clearButton.setBounds (bar.removeFromRight (70));
        viewport.setBounds (r);
        rows->rebuild();
    }

    void PatternView::refreshHeader()
    {
        const juce::ScopedValueSetter<bool> guard (updatingHeader, true);
        auto& song = studio.project();
        patternBox.clear (juce::dontSendNotification);
        int index = 0, selectedIndex = -1;
        for (const auto& p : song.patterns)
        {
            patternBox.addItem (juce::String::fromUTF8 (p.name.c_str()), ++index);
            if (p.id == studio.selectedPattern())
                selectedIndex = index - 1;
        }
        patternBox.setSelectedItemIndex (selectedIndex, juce::dontSendNotification);
        if (const auto* p = song.findPattern (studio.selectedPattern()))
        {
            fillLengthBox (p->lengthSteps);
            lengthBox.setSelectedId (p->lengthSteps, juce::dontSendNotification);
        }
    }

    void PatternView::projectChanged()
    {
        refreshHeader();
        rows->rebuild();
    }

    void PatternView::selectionChanged()
    {
        refreshHeader();
        rows->rebuild();
    }

    int PatternView::computePlayingStep() const
    {
        if (! studio.isPlaying())
            return -1;
        const auto& song = studio.project();
        const auto beat = studio.playhead();
        const auto* pattern = song.findPattern (studio.selectedPattern());
        if (pattern == nullptr)
            return -1;
        for (const auto& t : song.tracks)
            for (const auto& c : t.clips)
                if (c.kind == model::ClipKind::pattern && c.patternId == pattern->id
                    && beat >= c.startBeat && beat < c.startBeat + c.lengthBeats)
                {
                    const auto within = std::fmod (beat - c.startBeat, pattern->lengthBeats());
                    return static_cast<int> (within / model::beatsPerStep);
                }
        return -1;
    }

    void PatternView::timerCallback()
    {
        const auto step = computePlayingStep();
        if (step != currentStep)
        {
            currentStep = step;
            rows->repaintRows();
        }
    }

    void PatternView::showAddInstrumentMenu (juce::Component* target)
    {
        juce::PopupMenu drums;
        drums.addItem (1, "Kick");
        drums.addItem (2, "Snare");
        drums.addItem (3, "Clap");
        drums.addItem (4, "Closed hat");
        drums.addItem (5, "Open hat");
        drums.addItem (6, "Tom");
        juce::PopupMenu synths;
        synths.addItem (10, "Bass synth");
        synths.addItem (11, "Keys");
        synths.addItem (12, "Lead");
        synths.addItem (13, "Pad");
        juce::PopupMenu gmSounds;
        addGeneralMidiItems (gmSounds, 1000);
        juce::PopupMenu m;
        m.addSubMenu ("General MIDI sounds", gmSounds);
        m.addSubMenu ("Drums (built-in)", drums);
        m.addSubMenu ("Synth (built-in)", synths);
        m.addSeparator();
        m.addItem (20, "Plugin instrument from file...");

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target), [this] (int r)
        {
            static const std::map<int, const char*> specs {
                { 1, "kick" }, { 2, "snare" }, { 3, "clap" }, { 4, "hat" }, { 5, "openHat" }, { 6, "tom" },
                { 10, "synth:bass" }, { 11, "synth:keys" }, { 12, "synth:lead" }, { 13, "synth:pad" } };
            if (const auto gm = generalMidiChoice (r, 1000))
                addInstrument ("gm:" + juce::String (gm->first) + ":" + juce::String (gm->second));
            else if (const auto it = specs.find (r); it != specs.end())
                addInstrument (it->second);
            else if (r == 20)
            {
                auto chooser = std::make_shared<juce::FileChooser> ("Choose a plugin instrument", juce::File(), "*.vst3;*.clap;*.component;*.lv2");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                          | juce::FileBrowserComponent::canSelectDirectories,
                                      [this, chooser] (const juce::FileChooser& fc)
                                      {
                                          if (fc.getResult() != juce::File())
                                              addInstrument ("plugin:" + fc.getResult().getFullPathName());
                                      });
            }
        });
    }

    void PatternView::fillLengthBox (int currentSteps)
    {
        // The usual lengths, plus the current one when it is another (a long imported part, ADR-0061).
        const int usual[] { 16, 32, 64, 128, 256 };
        const bool other = std::find (std::begin (usual), std::end (usual), currentSteps) == std::end (usual) && currentSteps > 0;
        if (lengthBox.getNumItems() == (other ? 6 : 5) && (! other || lengthBox.indexOfItemId (currentSteps) >= 0))
            return;
        lengthBox.clear (juce::dontSendNotification);
        for (const auto steps : usual)
            lengthBox.addItem (steps == 16 ? juce::String ("1 bar") : juce::String (steps / 16) + " bars", steps);
        if (other)
        {
            const auto bars = currentSteps / 16.0;
            lengthBox.addItem ((currentSteps % 16 == 0 ? juce::String (currentSteps / 16) : juce::String (bars, 2)) + " bars", currentSteps);
        }
    }

    void PatternView::addInstrument (const juce::String& spec)
    {
        auto& song = studio.project();
        if (static_cast<int> (song.mixer.size()) >= model::Project::maxMixerChannels)
            studio.setMessage ("All " + juce::String (model::Project::maxMixerChannels - 1) + " mixer channels are used; the new instrument goes to the master.");

        studio.checkpoint();
        model::Id id = model::invalidId;
        if (spec.startsWith ("plugin:"))
        {
            const juce::File file (spec.fromFirstOccurrenceOf ("plugin:", false, false));
            id = song.addInstrument (file.getFileNameWithoutExtension().toStdString(), model::InstrumentKind::plugin,
                                     file.getFullPathName().toStdString());
            const auto problems = studio.player().problems();
            for (const auto& p : problems)
                if (juce::String::fromUTF8 (p.c_str()).startsWith (file.getFileNameWithoutExtension()))
                    studio.setMessage ("Plugin did not load: " + juce::String::fromUTF8 (p.c_str()));
        }
        else if (spec.startsWith ("gm:"))
        {
            const auto parts = juce::StringArray::fromTokens (spec.fromFirstOccurrenceOf ("gm:", false, false), ":", {});
            const auto bank = parts[0].getIntValue() == model::gm::drumBank ? model::gm::drumBank : 0;
            const auto program = juce::jlimit (0, 127, parts[1].getIntValue());
            id = song.addInstrument (model::gm::soundName (bank, program), model::InstrumentKind::soundfont);
            auto* inst = song.findInstrument (id);
            inst->bank = bank;
            inst->program = program;
            song.changed();
            if (std::string error; ! engine::soundFontAvailable ({}, error))
                studio.setMessage ("General MIDI sounds are not available (" + juce::String (error)
                                   + "). Put a .sf2 SoundFont in Music/Music Studio/Sounds.");
        }
        else if (spec.startsWith ("synth:"))
        {
            const auto preset = spec.fromFirstOccurrenceOf ("synth:", false, false);
            const auto name = preset == "bass" ? "Bass synth" : preset == "lead" ? "Lead" : preset == "pad" ? "Pad" : "Keys";
            id = song.addInstrument (name, model::InstrumentKind::synth);
            song.findInstrument (id)->preset = preset.toStdString();
            song.changed();
        }
        else if (const auto kind = model::instrumentKindFromString (spec.toStdString()))
        {
            static const std::map<model::InstrumentKind, const char*> names {
                { model::InstrumentKind::kick, "Kick" }, { model::InstrumentKind::snare, "Snare" },
                { model::InstrumentKind::clap, "Clap" }, { model::InstrumentKind::hat, "Closed hat" },
                { model::InstrumentKind::openHat, "Open hat" }, { model::InstrumentKind::tom, "Tom" } };
            const auto it = names.find (*kind);
            id = song.addInstrument (it != names.end() ? it->second : "Drum", *kind);
        }

        if (id != model::invalidId)
            studio.selectInstrument (id);
    }

    bool PatternView::isInterestedInDragSource (const SourceDetails& d)
    {
        const auto kind = drag::kindOf (d.description);
        return kind == "builtin" || kind == "plugin";
    }

    void PatternView::itemDropped (const SourceDetails& d)
    {
        const auto kind = drag::kindOf (d.description);
        const auto payload = drag::payloadOf (d.description);
        addInstrument (kind == "plugin" ? "plugin:" + payload : payload);
    }
}
