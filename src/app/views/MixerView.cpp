#include "MixerView.h"

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int maxInserts = 4;
        constexpr int slotHeight = 22;
        constexpr double minDb = -60.0, maxDb = 6.0;

        double gainToDb (float gain) { return gain <= 0.001f ? minDb : juce::jlimit (minDb, maxDb, static_cast<double> (juce::Decibels::gainToDecibels (gain))); }
        float dbToGain (double db) { return db <= minDb + 0.01 ? 0.0f : juce::Decibels::decibelsToGain (static_cast<float> (db)); }
    }

    // =================================================================================
    class MixerView::Strip final : public juce::Component, public juce::DragAndDropTarget
    {
    public:
        void restyle() { fader.setColour (juce::Slider::trackColourId, channel == 0 ? colour::accent : colour::textFaint); }
        void lookAndFeelChanged() override { restyle(); }

        Strip (MixerView& o, int c) : owner (o), channel (c), meter (c == 0)
        {
            fader.setSliderStyle (juce::Slider::LinearVertical);
            fader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            fader.setRange (minDb, maxDb, 0.0);
            fader.setSkewFactorFromMidPoint (-12.0);
            fader.setDoubleClickReturnValue (true, 0.0);
            restyle();
            fader.setTooltip ("Volume (double-click for 0 dB)");
            fader.onDragStart = [this] { owner.studio.checkpoint(); };
            fader.onValueChange = [this]
            {
                if (auto* m = mixerChannel())
                {
                    m->volume = dbToGain (fader.getValue());
                    owner.studio.changed();
                }
            };
            addAndMakeVisible (fader);

            pan.setTooltip ("Pan (double-click centres)");
            pan.onDragStart = [this] { owner.studio.checkpoint(); };
            pan.onValueChange = [this]
            {
                if (auto* m = mixerChannel())
                {
                    m->pan = static_cast<float> (pan.getValue());
                    owner.studio.changed();
                }
            };
            addAndMakeVisible (pan);

            muteButton.setTooltip ("Mute");
            soloButton.setTooltip ("Solo (Ctrl-click: exclusive)");
            muteButton.onClick = [this] { editFlag ([] (model::MixerChannel& m) { m.muted = ! m.muted; }); };
            soloButton.onClick = [this]
            {
                const bool exclusive = juce::ModifierKeys::currentModifiers.isCommandDown();
                owner.studio.checkpoint();
                auto& mixer = owner.studio.project().mixer;
                const bool newState = ! mixer[static_cast<size_t> (channel)].solo;
                if (exclusive)
                    for (auto& m : mixer)
                        m.solo = false;
                mixer[static_cast<size_t> (channel)].solo = newState;
                owner.studio.changed();
            };
            if (channel > 0)
            {
                addAndMakeVisible (muteButton);
                addAndMakeVisible (soloButton);
            }
            else
            {
                addAndMakeVisible (muteButton);
            }

            meter.setInterceptsMouseClicks (true, false);
            addAndMakeVisible (meter);
            refresh();
        }

        model::MixerChannel* mixerChannel()
        {
            auto& mixer = owner.studio.project().mixer;
            return channel < static_cast<int> (mixer.size()) ? &mixer[static_cast<size_t> (channel)] : nullptr;
        }

        void refresh()
        {
            if (auto* m = mixerChannel())
            {
                fader.setValue (gainToDb (m->volume), juce::dontSendNotification);
                pan.setValue (m->pan, juce::dontSendNotification);
                muteButton.setToggleState (m->muted, juce::dontSendNotification);
                soloButton.setToggleState (m->solo, juce::dontSendNotification);
            }
            repaint();
        }

        void updateMeter()
        {
            const auto peak = owner.studio.player().takeChannelPeak (channel);
            meter.setLevels (peak.left, peak.right);
            const auto level = std::max (peak.left, peak.right);
            heldPeak = std::max (level, heldPeak * 0.97f);
            repaint (readoutBounds());
        }

        juce::Colour channelColour() const
        {
            if (channel == 0)
                return colour::accent;
            auto& song = owner.studio.project();
            for (const auto& i : song.instruments)
                if (i.mixerChannel == channel)
                    return contentColour (i.colour);
            for (const auto& t : song.tracks)
                if (t.mixerChannel == channel)
                    return contentColour (t.colour);
            return colour::textFaint;
        }

        bool isHighlighted() const
        {
            const auto* inst = owner.studio.project().findInstrument (owner.studio.selectedInstrument());
            return inst != nullptr && inst->mixerChannel == channel && channel > 0;
        }

        juce::Rectangle<int> nameBounds() const { return { 0, 6, getWidth(), 34 }; }
        juce::Rectangle<int> insertsBounds() const { return { 6, 44, getWidth() - 12, maxInserts * slotHeight + (maxInserts - 1) * 2 }; }
        juce::Rectangle<int> slotBounds (int i) const
        {
            const auto r = insertsBounds();
            return { r.getX(), r.getY() + i * (slotHeight + 2), r.getWidth(), slotHeight };
        }
        juce::Rectangle<int> readoutBounds() const { return { 4, getHeight() - 26, getWidth() - 8, 20 }; }

        void paint (juce::Graphics& g) override
        {
            auto* m = mixerChannel();
            if (m == nullptr)
                return;
            const auto r = getLocalBounds().toFloat().reduced (2.0f, 0.0f);
            const auto c = channelColour();
            const bool highlighted = isHighlighted();

            g.setColour (channel == 0 ? colour::raised.brighter (0.03f) : highlighted ? colour::control.withAlpha (0.7f) : colour::raised);
            g.fillRoundedRectangle (r, size::radius);
            g.setColour (highlighted ? c.withAlpha (0.6f) : colour::hairline);
            g.drawRoundedRectangle (r.reduced (0.5f), size::radius, 1.0f);
            g.setColour (c);
            g.fillRoundedRectangle (r.withHeight (3.0f).reduced (6.0f, 0.0f), 1.5f);

            // Number and name
            auto name = nameBounds().reduced (6, 0);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption));
            g.drawText (channel == 0 ? juce::String ("MASTER") : juce::String (channel), name.removeFromTop (14), juce::Justification::centred);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (channel == 0 ? juce::String ("Out 1/2") : juce::String::fromUTF8 (m->name.c_str()), name, juce::Justification::centred, true);

            // Insert slots
            for (int i = 0; i < maxInserts; ++i)
            {
                const auto slot = slotBounds (i).toFloat();
                const bool filled = i < static_cast<int> (m->inserts.size()) && ! m->inserts[static_cast<size_t> (i)].empty();
                const bool isNext = i == static_cast<int> (m->inserts.size());
                g.setColour (filled ? colour::control : colour::canvas);
                g.fillRoundedRectangle (slot, 3.0f);
                g.setColour (i == hoverSlot ? colour::lineStrong : colour::hairline);
                g.drawRoundedRectangle (slot.reduced (0.5f), 3.0f, 1.0f);

                g.setFont (font (type::caption, filled ? Weight::medium : Weight::regular));
                if (filled)
                {
                    const juce::File f (juce::String::fromUTF8 (m->inserts[static_cast<size_t> (i)].c_str()));
                    g.setColour (colour::success);
                    g.fillEllipse (slot.getX() + 5.0f, slot.getCentreY() - 2.5f, 5.0f, 5.0f);
                    g.setColour (colour::text);
                    g.drawText (f.getFileNameWithoutExtension(), slot.withTrimmedLeft (14.0f).withTrimmedRight (4.0f), juce::Justification::centredLeft, true);
                }
                else if (isNext)
                {
                    g.setColour (colour::textFaint);
                    g.drawText ("+ Insert", slot, juce::Justification::centred);
                }
            }

            // Readout
            const auto db = gainToDb (m->volume);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (readoutBounds().toFloat(), 3.0f);
            g.setFont (monoFont (type::caption));
            g.setColour (heldPeak > 1.0f ? colour::meterHigh : colour::textDim);
            g.drawText (db <= minDb + 0.01 ? juce::String ("-inf") : (db > 0.05 ? "+" : "") + juce::String (db, 1),
                        readoutBounds(), juce::Justification::centred);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (6, 0);
            r.removeFromTop (insertsBounds().getBottom() + 6);
            pan.setBounds (r.removeFromTop (36).withSizeKeepingCentre (34, 34));
            r.removeFromTop (4);
            auto buttons = r.removeFromTop (20);
            if (channel > 0)
            {
                const auto w = (buttons.getWidth() - 4) / 2;
                muteButton.setBounds (buttons.removeFromLeft (w));
                buttons.removeFromLeft (4);
                soloButton.setBounds (buttons);
            }
            else
            {
                muteButton.setBounds (buttons.withSizeKeepingCentre (40, 20));
            }
            r.removeFromTop (8);
            r.removeFromBottom (32);
            const auto meterWidth = channel == 0 ? 34 : 14;
            auto faderArea = r;
            meter.setBounds (faderArea.removeFromRight (meterWidth));
            faderArea.removeFromRight (2);
            fader.setBounds (faderArea);
        }

        int slotAt (juce::Point<int> p) const
        {
            for (int i = 0; i < maxInserts; ++i)
                if (slotBounds (i).contains (p))
                    return i;
            return -1;
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto s = slotAt (e.getPosition());
            if (s != hoverSlot)
            {
                hoverSlot = s;
                repaint (insertsBounds());
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hoverSlot = -1;
            repaint (insertsBounds());
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* m = mixerChannel();
            if (m == nullptr)
                return;

            // Selecting a strip selects the first instrument that plays through it.
            for (const auto& i : owner.studio.project().instruments)
                if (i.mixerChannel == channel && channel > 0)
                {
                    owner.studio.selectInstrument (i.id);
                    break;
                }

            const auto slot = slotAt (e.getPosition());
            if (slot >= 0)
            {
                const bool filled = slot < static_cast<int> (m->inserts.size());
                if (e.mods.isPopupMenu() && filled)
                    showSlotMenu (slot);
                else if (filled)
                    showPluginEditor (owner.studio.player().insertPlugin (channel, slot),
                                      juce::File (juce::String::fromUTF8 (m->inserts[static_cast<size_t> (slot)].c_str())).getFileNameWithoutExtension());
                else
                    chooseInsert();
                return;
            }

            if (nameBounds().contains (e.getPosition()) && e.mods.isPopupMenu() && channel > 0)
                showChannelMenu();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (nameBounds().contains (e.getPosition()) && channel > 0)
                rename();
        }

        bool isInterestedInDragSource (const SourceDetails& d) override { return drag::kindOf (d.description) == "plugin"; }
        void itemDropped (const SourceDetails& d) override { addInsert (drag::payloadOf (d.description)); }

    private:
        template <typename Fn>
        void editFlag (Fn&& fn)
        {
            if (auto* m = mixerChannel())
            {
                owner.studio.checkpoint();
                fn (*m);
                owner.studio.changed();
            }
        }

        void chooseInsert()
        {
            auto chooser = std::make_shared<juce::FileChooser> ("Choose an effect plugin", juce::File(), "*.vst3;*.clap;*.component;*.lv2");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::canSelectDirectories,
                                  [safe = juce::Component::SafePointer<Strip> (this), chooser] (const juce::FileChooser& fc)
                                  {
                                      if (safe != nullptr && fc.getResult() != juce::File())
                                          safe->addInsert (fc.getResult().getFullPathName());
                                  });
        }

        void addInsert (const juce::String& path)
        {
            auto* m = mixerChannel();
            if (m == nullptr || static_cast<int> (m->inserts.size()) >= maxInserts)
                return;
            owner.studio.checkpoint();
            m->inserts.push_back (path.toStdString());
            owner.studio.changed();
            if (owner.studio.player().insertPlugin (channel, static_cast<int> (m->inserts.size()) - 1) == nullptr)
            {
                const auto problems = owner.studio.player().problems();
                owner.studio.setMessage ("Effect did not load"
                                         + (problems.empty() ? juce::String() : ": " + juce::String::fromUTF8 (problems.back().c_str())));
            }
        }

        void showSlotMenu (int slot)
        {
            juce::PopupMenu menu;
            menu.addItem (1, "Show plugin window");
            menu.addItem (2, "Remove");
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, slot] (int r)
            {
                auto* m = mixerChannel();
                if (m == nullptr || slot >= static_cast<int> (m->inserts.size()))
                    return;
                if (r == 1)
                    showPluginEditor (owner.studio.player().insertPlugin (channel, slot), "Effect");
                else if (r == 2)
                {
                    owner.studio.checkpoint();
                    m->inserts.erase (m->inserts.begin() + slot);
                    owner.studio.changed();
                }
            });
        }

        void showChannelMenu()
        {
            juce::PopupMenu menu;
            menu.addItem (1, "Rename...");
            menu.addItem (2, "Reset fader and pan");
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this] (int r)
            {
                if (r == 1)
                    rename();
                else if (r == 2)
                    editFlag ([] (model::MixerChannel& m) { m.volume = 0.8f; m.pan = 0.0f; });
            });
        }

        void rename()
        {
            auto* m = mixerChannel();
            if (m == nullptr)
                return;
            auto* w = new juce::AlertWindow ("Rename channel", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", juce::String::fromUTF8 (m->name.c_str()));
            w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<Strip> (this), w] (int result)
            {
                if (safe != nullptr && result == 1)
                    safe->editFlag ([text = w->getTextEditorContents ("name").toStdString()] (model::MixerChannel& ch) { ch.name = text; });
            }), true);
        }

        MixerView& owner;
        int channel;
        juce::Slider fader;
        Knob pan { -1.0, 1.0, 0.0, colour::solo };
        PillToggle muteButton { "M", colour::mute }, soloButton { "S", colour::solo };
        LevelMeter meter;
        int hoverSlot = -1;
        float heldPeak = 0.0f;
    };

    // =================================================================================
    class MixerView::StripRow final : public juce::Component
    {
    public:
        explicit StripRow (MixerView& o) : owner (o) {}

        void rebuild()
        {
            const auto count = static_cast<int> (owner.studio.project().mixer.size()) - 1;
            if (count != static_cast<int> (strips.size()))
            {
                strips.clear();
                for (int c = 1; c <= count; ++c)
                {
                    strips.push_back (std::make_unique<Strip> (owner, c));
                    addAndMakeVisible (*strips.back());
                }
            }
            for (auto& s : strips)
                s->refresh();
            setSize (std::max (owner.viewport.getMaximumVisibleWidth(), count * (size::stripWidth + 2) + space::sm),
                     std::max (360, owner.viewport.getMaximumVisibleHeight()));
            layout();
        }

        void layout()
        {
            for (size_t i = 0; i < strips.size(); ++i)
                strips[i]->setBounds (space::sm + static_cast<int> (i) * (size::stripWidth + 2), space::sm, size::stripWidth,
                                      getHeight() - space::sm * 2);
        }

        void resized() override { layout(); }

        void updateMeters()
        {
            for (auto& s : strips)
                s->updateMeter();
        }

        void repaintStrips()
        {
            for (auto& s : strips)
                s->repaint();
        }

    private:
        MixerView& owner;
        std::vector<std::unique_ptr<Strip>> strips;
    };

    // =================================================================================
    MixerView::MixerView (Studio& s) : studio (s)
    {
        row = std::make_unique<StripRow> (*this);
        master = std::make_unique<Strip> (*this, 0);
        viewport.setViewedComponent (row.get(), false);
        viewport.setScrollBarsShown (false, true);
        viewport.setScrollBarThickness (10);
        addAndMakeVisible (viewport);
        addAndMakeVisible (*master);

        addChannelButton.setLabel ("Channel");
        addChannelButton.setFlat (true);
        addChannelButton.onClick = [this]
        {
            auto& song = studio.project();
            if (static_cast<int> (song.mixer.size()) >= model::Project::maxMixerChannels)
            {
                studio.setMessage ("This version has 16 mixer channels plus the master.");
                return;
            }
            studio.checkpoint();
            song.mixer.push_back ({ "Audio " + std::to_string (song.mixer.size()), 0.8f, 0.0f, false, false, {} });
            studio.changed();
        };
        addAndMakeVisible (addChannelButton);

        studio.addListener (this);
        rebuild();
        startTimerHz (30);
    }

    MixerView::~MixerView()
    {
        studio.removeListener (this);
    }

    void MixerView::rebuild()
    {
        row->rebuild();
        master->refresh();
    }

    void MixerView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        g.setColour (colour::hairline);
        g.fillRect (master->getX() - space::sm, headerBarHeight, 1, getHeight() - headerBarHeight);
    }

    void MixerView::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (headerBarHeight).reduced (space::sm, 4);
        addChannelButton.setBounds (bar.removeFromRight (90));
        master->setBounds (r.removeFromRight (size::stripWidth + 34).reduced (space::sm, space::sm));
        r.removeFromRight (space::sm);
        viewport.setBounds (r);
        rebuild();
    }

    void MixerView::projectChanged()
    {
        if (! isShowing())
            return;
        rebuild();
    }

    void MixerView::selectionChanged()
    {
        row->repaintStrips();
    }

    void MixerView::timerCallback()
    {
        if (! isShowing())
            return;
        row->updateMeters();
        master->updateMeter();
    }
}
