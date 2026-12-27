#include "ChannelPanel.h"

#include "../ProjectFile.h"

#include <ms/dsp/ChannelStrip.h>
#include <ms/model/Routing.h>

#include <algorithm>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr double graphMinHz = 20.0, graphMaxHz = 20000.0, graphRangeDb = 18.0;

        dsp::ChannelEqSettings toDsp (const model::ChannelEq& e)
        {
            return { e.lowFreq, e.lowGain, e.midFreq, e.midGain, e.midWidth, e.highFreq, e.highGain };
        }

        juce::String hzText (float hz)
        {
            return hz >= 1000.0f ? juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz";
        }

        juce::String dbText (float db) { return (db > 0.05f ? "+" : "") + juce::String (db, 1) + " dB"; }

        juce::File lastStateFolder()
        {
            return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        }
    }

    // =================================================================================
    /** The EQ curve with a handle per band. Drag a handle: left and right set its frequency, up
        and down its gain. Right-drag the middle band left and right to set its width (as FL's
        right-drag sets bandwidth). Double-click a handle to put its gain back to 0 dB. */
    class ChannelPanel::EqGraph final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit EqGraph (ChannelPanel& o) : owner (o)
        {
            setTooltip ("EQ bands: drag a band: sideways for frequency, up or down for gain. Right-drag the middle band sideways for its width. "
                        "Double-click a band for 0 dB.");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            drawSunkenField (g, r);
            const auto* m = owner.mixerChannel();
            if (m == nullptr)
                return;

            // Grid: 0 dB, +-9 dB, and 100 Hz, 1 kHz, 10 kHz.
            g.setColour (colour::hairline);
            for (const auto db : { -9.0, 0.0, 9.0 })
                g.drawHorizontalLine (juce::roundToInt (yFor (db)), r.getX() + 1.0f, r.getRight() - 1.0f);
            g.setFont (monoFont (type::caption - 1.0f));
            for (const auto hz : { 100.0, 1000.0, 10000.0 })
            {
                const auto x = xFor (hz);
                g.setColour (colour::hairline);
                g.drawVerticalLine (juce::roundToInt (x), r.getY() + 1.0f, r.getBottom() - 1.0f);
                g.setColour (colour::textFaint);
                g.drawText (hz >= 1000.0 ? juce::String (juce::roundToInt (hz / 1000.0)) + "k" : juce::String (juce::roundToInt (hz)),
                            juce::Rectangle<float> (x + 2.0f, r.getBottom() - 13.0f, 26.0f, 12.0f), juce::Justification::centredLeft);
            }

            // The curve.
            const auto settings = toDsp (m->eq);
            const bool on = m->eq.active();
            juce::Path curve;
            for (int px = 0; px <= getWidth(); px += 2)
            {
                const auto hz = hzFor (static_cast<float> (px));
                const auto y = static_cast<float> (yFor (dsp::ChannelEq::responseDb (settings, sampleRate, hz)));
                if (px == 0) curve.startNewSubPath (static_cast<float> (px), y);
                else curve.lineTo (static_cast<float> (px), y);
            }
            g.setColour (on ? colour::accent : colour::textFaint);
            g.strokePath (curve, juce::PathStrokeType (1.5f));

            // Handles.
            for (int band = 0; band < 3; ++band)
            {
                const auto p = handle (*m, band);
                const bool hot = band == active || band == hovered;
                g.setColour (hot ? colour::accent : colour::raised);
                g.fillEllipse (p.x - 6.0f, p.y - 6.0f, 12.0f, 12.0f);
                g.setColour (hot ? colour::onAccent : colour::text);
                g.drawEllipse (p.x - 6.0f, p.y - 6.0f, 12.0f, 12.0f, 1.0f);
                g.setFont (font (type::caption - 2.0f, Weight::semibold));
                g.drawText (juce::String::charToString ("LMH"[band]), juce::Rectangle<float> (p.x - 6.0f, p.y - 6.0f, 12.0f, 12.0f),
                            juce::Justification::centred);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto h = hit (e.position);
            if (h != hovered)
            {
                hovered = h;
                repaint();
            }
        }
        void mouseExit (const juce::MouseEvent&) override { hovered = -1; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            active = hit (e.position);
            if (active < 0)
                return;
            owner.studio.checkpoint();
            widthMode = e.mods.isPopupMenu() && active == 1;
            if (const auto* m = owner.mixerChannel())
                startWidth = m->eq.midWidth;
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            auto* m = owner.mixerChannel();
            if (active < 0 || m == nullptr)
                return;
            auto& eq = m->eq;
            const auto pos = getLocalBounds().toFloat().getConstrainedPoint (e.position);
            if (widthMode)
            {
                // Right is narrower, as Q goes up.
                eq.midWidth = startWidth * std::pow (2.0f, static_cast<float> (e.getDistanceFromDragStartX()) / 60.0f);
            }
            else
            {
                const auto hz = static_cast<float> (hzFor (pos.x));
                const auto db = static_cast<float> (dbFor (pos.y));
                if (active == 0) { eq.lowFreq = hz; eq.lowGain = db; }
                if (active == 1) { eq.midFreq = hz; eq.midGain = db; }
                if (active == 2) { eq.highFreq = hz; eq.highGain = db; }
            }
            eq.clamp();
            owner.studio.changed();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            active = -1;
            widthMode = false;
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto band = hit (e.position);
            if (band < 0)
                return;
            owner.edit ([band] (model::MixerChannel& m)
            {
                (band == 0 ? m.eq.lowGain : band == 1 ? m.eq.midGain : m.eq.highGain) = 0.0f;
            });
        }

        double sampleRate = 48000.0;

    private:
        [[nodiscard]] float xFor (double hz) const
        {
            return static_cast<float> (std::log (hz / graphMinHz) / std::log (graphMaxHz / graphMinHz)) * static_cast<float> (getWidth());
        }
        [[nodiscard]] double hzFor (float x) const
        {
            return graphMinHz * std::pow (graphMaxHz / graphMinHz, juce::jlimit (0.0, 1.0, static_cast<double> (x) / std::max (1, getWidth())));
        }
        [[nodiscard]] double yFor (double db) const
        {
            const auto h = static_cast<double> (getHeight()) - 16.0;   // room for the frequency labels
            return 4.0 + (1.0 - (juce::jlimit (-graphRangeDb, graphRangeDb, db) + graphRangeDb) / (2.0 * graphRangeDb)) * (h - 4.0);
        }
        [[nodiscard]] double dbFor (float y) const
        {
            const auto h = static_cast<double> (getHeight()) - 16.0;
            const auto t = juce::jlimit (0.0, 1.0, (static_cast<double> (y) - 4.0) / std::max (1.0, h - 4.0));
            const auto db = graphRangeDb - t * 2.0 * graphRangeDb;
            return std::abs (db) < 0.4 ? 0.0 : db;   // a little catch at 0 dB
        }
        [[nodiscard]] juce::Point<float> handle (const model::MixerChannel& m, int band) const
        {
            const auto& e = m.eq;
            const auto hz = band == 0 ? e.lowFreq : band == 1 ? e.midFreq : e.highFreq;
            const auto db = band == 0 ? e.lowGain : band == 1 ? e.midGain : e.highGain;
            return { xFor (hz), static_cast<float> (yFor (db)) };
        }
        [[nodiscard]] int hit (juce::Point<float> p) const
        {
            const auto* m = owner.mixerChannel();
            if (m == nullptr)
                return -1;
            int best = -1;
            float bestDistance = 12.0f;
            for (int band = 0; band < 3; ++band)
                if (const auto d = handle (*m, band).getDistanceFrom (p); d < bestDistance)
                {
                    best = band;
                    bestDistance = d;
                }
            return best;
        }

        ChannelPanel& owner;
        int active = -1, hovered = -1;
        bool widthMode = false;
        float startWidth = 1.0f;
    };

    // =================================================================================
    ChannelPanel::ChannelPanel (Studio& s) : studio (s)
    {
        eq = std::make_unique<EqGraph> (*this);
        addAndMakeVisible (*eq);

        effectsButton.setTooltip ("Effects switch: turns every effect slot of this channel off or on at once (each keeps its own bypass)");
        effectsButton.onClick = [this] { edit ([] (model::MixerChannel& m) { m.effectsOn = ! m.effectsOn; }); };
        addAndMakeVisible (effectsButton);

        separation.setTooltip ("Stereo separation: left widens, right narrows to mono, centre leaves it (double-click)");
        separation.onDragStart = [this] { studio.checkpoint(); };
        separation.onValueChange = [this]
        {
            if (auto* m = mixerChannel())
            {
                m->separation = static_cast<float> (separation.getValue());
                studio.changed();
            }
        };
        addAndMakeVisible (separation);

        swapButton.setTooltip ("Swap the left and right sides");
        swapButton.onClick = [this] { edit ([] (model::MixerChannel& m) { m.swapSides = ! m.swapSides; }); };
        addAndMakeVisible (swapButton);
        invertButton.setTooltip ("Invert polarity (phase)");
        invertButton.onClick = [this] { edit ([] (model::MixerChannel& m) { m.invertPolarity = ! m.invertPolarity; }); };
        addAndMakeVisible (invertButton);

        delay.setCaption ("Track delay");
        delay.setSuffix (" ms");
        delay.setTooltip ("Track delay: shifts this channel later, on top of the automatic delay compensation. Drag or click to type.");
        delay.onGestureStart = [this] { studio.checkpoint(); };
        delay.onChange = [this] (double v)
        {
            if (auto* m = mixerChannel())
            {
                m->delayMs = static_cast<float> (v);
                studio.changed();
            }
        };
        addAndMakeVisible (delay);

        auto dockButton = [this] (PillToggle& b, model::MixerDock d, const char* tip)
        {
            b.setTooltip (tip);
            b.onClick = [this, d] { edit ([d] (model::MixerChannel& m) { m.dock = d; }); };
            addAndMakeVisible (b);
        };
        dockButton (dockLeft, model::MixerDock::left, "Dock this strip on the left: it stays in view while the middle scrolls");
        dockButton (dockMiddle, model::MixerDock::middle, "Dock this strip in the middle, which scrolls");
        dockButton (dockRight, model::MixerDock::right, "Dock this strip on the right, next to the master");

        saveButton.setLabel ("Save state");
        saveButton.setFlat (true);
        saveButton.onClick = [this] { saveState (studio, shown, saveButton); };
        addAndMakeVisible (saveButton);
        loadButton.setLabel ("Load state");
        loadButton.setFlat (true);
        loadButton.onClick = [this] { loadState (studio, shown, loadButton); };
        addAndMakeVisible (loadButton);
        refresh();
    }

    ChannelPanel::~ChannelPanel() = default;

    model::MixerChannel* ChannelPanel::mixerChannel()
    {
        auto& mixer = studio.project().mixer;
        return shown >= 0 && shown < static_cast<int> (mixer.size()) ? &mixer[static_cast<size_t> (shown)] : nullptr;
    }

    template <typename Fn>
    void ChannelPanel::edit (Fn&& fn)
    {
        if (mixerChannel() == nullptr)
            return;
        studio.checkpoint();
        if (auto* m = mixerChannel())
            fn (*m);
        studio.changed();
    }

    void ChannelPanel::setChannel (int channel)
    {
        if (channel != shown)
        {
            shown = channel;
            refresh();
        }
    }

    juce::String ChannelPanel::separationText (float v) const
    {
        if (std::abs (v) < 0.005f)
            return "Off";
        return (v > 0.0f ? "Narrower " : "Wider ") + juce::String (juce::roundToInt (std::abs (v) * 100.0f)) + "%";
    }

    void ChannelPanel::refresh()
    {
        const auto* m = mixerChannel();
        const bool valid = m != nullptr;
        for (auto* c : std::initializer_list<juce::Component*> { eq.get(), &effectsButton, &separation, &swapButton, &invertButton, &delay,
                                                                   &dockLeft, &dockMiddle, &dockRight, &saveButton, &loadButton })
            c->setEnabled (valid);
        if (! valid)
        {
            repaint();
            return;
        }
        effectsButton.setToggleState (m->effectsOn, juce::dontSendNotification);
        if (! separation.isMouseButtonDown())
            separation.setValue (m->separation, juce::dontSendNotification);
        swapButton.setToggleState (m->swapSides, juce::dontSendNotification);
        invertButton.setToggleState (m->invertPolarity, juce::dontSendNotification);
        if (! delay.isEditing())
            delay.setValue (m->delayMs);
        const bool master = shown == 0;
        for (auto* b : { &dockLeft, &dockMiddle, &dockRight })
            b->setVisible (! master);
        dockLeft.setToggleState (m->dock == model::MixerDock::left, juce::dontSendNotification);
        dockMiddle.setToggleState (m->dock == model::MixerDock::middle, juce::dontSendNotification);
        dockRight.setToggleState (m->dock == model::MixerDock::right, juce::dontSendNotification);
        eq->sampleRate = studio.player().sampleRateInUse() > 0.0 ? studio.player().sampleRateInUse() : 48000.0;
        eq->repaint();
        repaint();
    }

    void ChannelPanel::paint (juce::Graphics& g)
    {
        const auto r = getLocalBounds();
        g.setColour (colour::panel);
        g.fillRect (r);
        g.setColour (colour::hairline);
        g.fillRect (0, 0, 1, getHeight());

        const auto* m = mixerChannel();
        auto area = r.reduced (space::md, space::sm);
        auto title = area.removeFromTop (34);
        g.setColour (colour::textFaint);
        g.setFont (monoFont (type::caption));
        g.drawText (shown == 0 ? juce::String ("MASTER") : "CHANNEL " + juce::String (shown), title.removeFromTop (14), juce::Justification::centredLeft);
        g.setColour (colour::text);
        g.setFont (font (type::title, Weight::medium));
        g.drawText (m == nullptr ? juce::String ("No channel") : shown == 0 ? juce::String ("Master")
                                                                     : juce::String::fromUTF8 (m->name.c_str()),
                    title, juce::Justification::centredLeft, true);
        if (m == nullptr)
            return;

        auto caption = [&g] (juce::Rectangle<int> where, const juce::String& text, juce::Colour c = colour::textDim)
        {
            g.setColour (c);
            g.setFont (font (type::caption));
            g.drawText (text, where, juce::Justification::centredLeft, true);
        };

        // Section labels sit just above their controls (positions from resized()).
        caption ({ area.getX(), eq->getY() - 16, area.getWidth(), 14 }, "EQ");
        // Band read-out under the graph.
        const auto bands = juce::Rectangle<int> (area.getX(), eq->getBottom() + 4, area.getWidth(), 14);
        const auto w = bands.getWidth() / 3;
        g.setFont (monoFont (type::caption - 1.0f));
        const std::array<std::pair<float, float>, 3> values { { { m->eq.lowFreq, m->eq.lowGain }, { m->eq.midFreq, m->eq.midGain }, { m->eq.highFreq, m->eq.highGain } } };
        for (int i = 0; i < 3; ++i)
        {
            const auto cell = bands.withX (bands.getX() + i * w).withWidth (w);
            g.setColour (values[static_cast<size_t> (i)].second != 0.0f ? colour::text : colour::textFaint);
            g.drawText (hzText (values[static_cast<size_t> (i)].first), cell.withHeight (7 + 6), juce::Justification::centredLeft, true);
            g.drawText (dbText (values[static_cast<size_t> (i)].second), cell.translated (0, 13), juce::Justification::centredLeft, true);
        }

        caption ({ area.getX(), separation.getY() - 16, area.getWidth(), 14 }, "Stereo");
        caption ({ separation.getRight() + space::sm, separation.getY(), area.getRight() - separation.getRight() - space::sm, 16 }, "Separation");
        caption ({ separation.getRight() + space::sm, separation.getY() + 16, area.getRight() - separation.getRight() - space::sm, 16 },
                 separationText (m->separation), m->separation != 0.0f ? colour::text : colour::textFaint);

        const auto latency = studio.player().channelLatencySamples (shown);
        const auto rate = studio.player().sampleRateInUse() > 0.0 ? studio.player().sampleRateInUse() : 48000.0;
        caption ({ area.getX(), delay.getBottom() + 2, area.getWidth(), 14 },
                 latency > 0 ? "Effects latency " + juce::String (latency) + " samples (" + juce::String (latency * 1000.0 / rate, 1) + " ms), compensated"
                             : juce::String ("No effects latency to compensate"),
                 colour::textFaint);

        if (shown > 0)
            caption ({ area.getX(), dockLeft.getY() - 16, area.getWidth(), 14 }, "Dock");
        caption ({ area.getX(), saveButton.getY() - 16, area.getWidth(), 14 }, "Channel state");
    }

    void ChannelPanel::resized()
    {
        auto area = getLocalBounds().reduced (space::md, space::sm);
        area.removeFromTop (34 + space::sm);
        effectsButton.setBounds (area.removeFromTop (22).removeFromLeft (100));
        area.removeFromTop (space::md + 16);
        eq->setBounds (area.removeFromTop (118));
        area.removeFromTop (4 + 28 + space::md + 16);
        auto stereo = area.removeFromTop (36);
        separation.setBounds (stereo.removeFromLeft (36));
        area.removeFromTop (space::sm);
        auto toggles = area.removeFromTop (22);
        const auto half = (toggles.getWidth() - space::xs) / 2;
        swapButton.setBounds (toggles.removeFromLeft (half));
        toggles.removeFromLeft (space::xs);
        invertButton.setBounds (toggles);
        area.removeFromTop (space::md);
        delay.setBounds (area.removeFromTop (34));
        area.removeFromTop (16 + space::md + 16);
        auto docks = area.removeFromTop (22);
        const auto third = (docks.getWidth() - 2 * space::xs) / 3;
        dockLeft.setBounds (docks.removeFromLeft (third));
        docks.removeFromLeft (space::xs);
        dockMiddle.setBounds (docks.removeFromLeft (third));
        docks.removeFromLeft (space::xs);
        dockRight.setBounds (docks);
        area.removeFromTop (space::md + 16);
        auto state = area.removeFromTop (26);
        saveButton.setBounds (state.removeFromLeft (half));
        state.removeFromLeft (space::xs);
        loadButton.setBounds (state);
    }

    // ---------------------------------------------------------------------------------
    void ChannelPanel::saveState (Studio& studio, int channel, juce::Component& anchor)
    {
        const auto& mixer = studio.project().mixer;
        if (channel < 0 || channel >= static_cast<int> (mixer.size()))
            return;
        studio.syncPluginStates();   // plugins' current settings into the song first
        const auto snapshot = studio.project().mixer[static_cast<size_t> (channel)];
        auto name = juce::File::createLegalFileName (juce::String::fromUTF8 (snapshot.name.c_str()));
        if (name.isEmpty())
            name = channel == 0 ? "Master" : "Channel " + juce::String (channel);
        auto chooser = std::make_shared<juce::FileChooser> ("Save channel state", lastStateFolder().getChildFile (name + channelStateExtension),
                                                            juce::String ("*") + channelStateExtension);
        juce::Component::SafePointer<juce::Component> safe (&anchor);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [&studio, snapshot, chooser, safe] (const juce::FileChooser& fc)
                              {
                                  auto file = fc.getResult();
                                  if (file == juce::File() || safe == nullptr)
                                      return;
                                  file = file.withFileExtension (channelStateExtension);
                                  const auto result = saveChannelState (snapshot, file);
                                  studio.setMessage (! result.failed() ? "Saved the channel state to " + file.getFileName()
                                                                 : juce::String::fromUTF8 (result.message().c_str()));
                              });
    }

    void ChannelPanel::loadState (Studio& studio, int channel, juce::Component& anchor)
    {
        auto chooser = std::make_shared<juce::FileChooser> ("Load channel state", lastStateFolder(), juce::String ("*") + channelStateExtension);
        juce::Component::SafePointer<juce::Component> safe (&anchor);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [&studio, channel, chooser, safe] (const juce::FileChooser& fc)
                              {
                                  const auto file = fc.getResult();
                                  if (file == juce::File() || safe == nullptr)
                                      return;
                                  model::MixerChannel loaded;
                                  if (const auto result = loadChannelState (file, loaded); result.failed())
                                  {
                                      studio.setMessage (juce::String::fromUTF8 (result.message().c_str()));
                                      return;
                                  }
                                  auto& song = studio.project();
                                  if (channel < 0 || channel >= static_cast<int> (song.mixer.size()))
                                      return;
                                  studio.checkpoint();
                                  model::routing::applyChannelState (song, channel, std::move (loaded));
                                  studio.changed();
                                  studio.setMessage ("Loaded " + file.getFileNameWithoutExtension() + " into "
                                                     + (channel == 0 ? juce::String ("the master") : "channel " + juce::String (channel)));
                              });
    }
}
