#include "MixerView.h"

#include "EffectEditor.h"
#include "EffectPicker.h"

#include <ms/model/Routing.h>
#include "LoudnessPanel.h"

#include <algorithm>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int slotHeight = 22;
        constexpr int compactSlotHeight = 18;   // the send row height, used when ten full slots do not fit
        constexpr int minFxRows = 3;
        constexpr int minFaderHeight = 96;
        constexpr int controlsHeight = 28 + 4 + 20 + 8;   // pan/mute/solo row, gap, mono/arm row, gap
        constexpr int sendHeight = 18;
        constexpr double minDb = -60.0, maxDb = 6.0;

        double gainToDb (float gain) { return gain <= 0.001f ? minDb : juce::jlimit (minDb, maxDb, static_cast<double> (juce::Decibels::gainToDecibels (gain))); }
        float dbToGain (double db) { return db <= minDb + 0.01 ? 0.0f : juce::Decibels::decibelsToGain (static_cast<float> (db)); }
    }

    // =================================================================================
    class MixerView::Strip final : public juce::Component, public juce::DragAndDropTarget, public juce::SettableTooltipClient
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
            fader.setTooltip ("Volume (double-click for 0 dB; double-click the number below to type a level)");
            fader.onDragStart = [this]
            {
                owner.studio.checkpoint();
                owner.studio.automationGesture (model::AutomationTarget::volume, channel, model::invalidId, {}, true);
            };
            fader.onDragEnd = [this] { owner.studio.automationGesture (model::AutomationTarget::volume, channel, model::invalidId, {}, false); };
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
            pan.onDragStart = [this]
            {
                owner.studio.checkpoint();
                owner.studio.automationGesture (model::AutomationTarget::pan, channel, model::invalidId, {}, true);
            };
            pan.onDragEnd = [this] { owner.studio.automationGesture (model::AutomationTarget::pan, channel, model::invalidId, {}, false); };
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
            soloButton.setTooltip ("Solo (Ctrl-click: exclusive). Buses and sends on the soloed path keep playing.");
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
            addAndMakeVisible (muteButton);
            if (channel > 0)
                addAndMakeVisible (soloButton);

            monoButton.setTooltip ("Mono: sum left and right after the effects, before pan");
            monoButton.onClick = [this] { editFlag ([] (model::MixerChannel& m) { m.mono = ! m.mono; }); };
            addAndMakeVisible (monoButton);
            armButton.setTooltip ("Arm for recording the first track that plays through this channel");
            armButton.onClick = [this]
            {
                auto& song = owner.studio.project();
                auto* first = armTarget();
                if (first == nullptr)
                    return;
                owner.studio.checkpoint();
                const bool newState = ! anyArmed();
                const auto id = first->id;
                for (auto& t : song.tracks)
                    t.armed = false;   // one armed track at a time, as in the track header
                song.findTrack (id)->armed = newState;
                owner.studio.changed();
            };
            if (channel > 0)
                addChildComponent (armButton);

            meter.setInterceptsMouseClicks (true, false);
            addAndMakeVisible (meter);
            refresh();
        }

        /** The first clip-holding track that plays through this channel (armed by the strip's R). */
        model::Track* armTarget()
        {
            for (auto& t : owner.studio.project().tracks)
                if (t.holdsClips() && t.mixerChannel == channel)
                    return &t;
            return nullptr;
        }

        bool anyArmed()
        {
            for (const auto& t : owner.studio.project().tracks)
                if (t.mixerChannel == channel && t.armed)
                    return true;
            return false;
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
                if (! fader.isMouseButtonDown()) fader.setValue (gainToDb (m->volume), juce::dontSendNotification);
                if (! pan.isMouseButtonDown()) pan.setValue (m->pan, juce::dontSendNotification);
                muteButton.setToggleState (m->muted, juce::dontSendNotification);
                soloButton.setToggleState (m->solo, juce::dontSendNotification);
                monoButton.setToggleState (m->mono, juce::dontSendNotification);
                if (channel > 0)
                {
                    armButton.setVisible (armTarget() != nullptr);
                    armButton.setToggleState (anyArmed(), juce::dontSendNotification);
                }
            }
            repaint();
        }

        void updateMeter()
        {
            // Faders and pan knobs follow their automation while it plays (Read, or Touch
            // and Latch when not being written), so both views show what you hear.
            if (const auto v = owner.studio.automatedValue (model::AutomationTarget::volume, channel); v && ! fader.isMouseButtonDown())
                fader.setValue (gainToDb (*v), juce::dontSendNotification);
            if (const auto v = owner.studio.automatedValue (model::AutomationTarget::pan, channel); v && ! pan.isMouseButtonDown())
                pan.setValue (*v, juce::dontSendNotification);

            const auto peak = owner.studio.player().takeChannelPeak (channel);
            meter.setLevels (peak.left, peak.right);
            const auto level = std::max (peak.left, peak.right);
            heldPeak = std::max (level, heldPeak * 0.97f);

            // Gain reduction of dynamics effects, shown under their slot.
            bool anyDynamics = false;
            if (auto* m = mixerChannel())
                for (size_t i = 0; i < m->effects.size() && i < reduction.size(); ++i)
                {
                    float gr = 0.0f;
                    if (const auto* fx = owner.studio.player().builtInEffect (m->effects[i].id))
                        gr = fx->gainReductionDb();
                    anyDynamics = anyDynamics || gr < -0.1f || reduction[i] < -0.1f;
                    reduction[i] = gr < reduction[i] ? gr : reduction[i] + (gr - reduction[i]) * 0.25f;
                }
            if (anyDynamics)
                repaint (fxBounds());
            repaint (readoutBounds());
            if (channel == 0)
                repaint (loudnessBounds());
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

        // ------------------------------------------------------------------ layout
        /** Insert slot rows that fit: all ten on a tall mixer, at least three on a short one,
            keeping room for a usable fader. Effects past the last row sit behind "+N more". */
        int fxSpace() const
        {
            const int sends = sendRows() > 0 ? 6 + sendRows() * (sendHeight + 2) - 2 : 0;
            const int fixed = nameBounds().getBottom() + 4 + sends + 8 + controlsHeight + bottomReserve() + minFaderHeight;
            return getHeight() - fixed + 2;
        }
        /** Full-height slots when all ten fit, otherwise the compact height so more rows show. */
        int fxSlotHeight() const
        {
            return fxSpace() >= model::MixerChannel::maxEffects * (slotHeight + 2) ? slotHeight : compactSlotHeight;
        }
        int fxRows() const
        {
            const int fit = fxSpace() / (fxSlotHeight() + 2);
            return std::clamp (fit, minFxRows, model::MixerChannel::maxEffects);
        }
        /** True when the last row stands for the effects that do not fit (and for adding more). */
        bool fxOverflow (int count) const
        {
            const auto rows = fxRows();
            return count > rows || (count == rows && count < model::MixerChannel::maxEffects);
        }
        int sendRows() const { return channel == 0 ? 0 : 2; }
        juce::Rectangle<int> nameBounds() const { return { 0, 6, getWidth(), 34 }; }
        juce::Rectangle<int> fxBounds() const { return { 6, 44, getWidth() - 12, fxRows() * (fxSlotHeight() + 2) - 2 }; }
        juce::Rectangle<int> fxSlot (int i) const { const auto r = fxBounds(); return { r.getX(), r.getY() + i * (fxSlotHeight() + 2), r.getWidth(), fxSlotHeight() }; }
        juce::Rectangle<int> sendsBounds() const { return { 6, fxBounds().getBottom() + 6, getWidth() - 12, sendRows() * (sendHeight + 2) - 2 }; }
        juce::Rectangle<int> sendSlot (int i) const { const auto r = sendsBounds(); return { r.getX(), r.getY() + i * (sendHeight + 2), r.getWidth(), sendHeight }; }
        int controlsTop() const { return (channel == 0 ? fxBounds() : sendsBounds()).getBottom() + 8; }
        juce::Rectangle<int> readoutBounds() const { return { 4, getHeight() - 26, getWidth() - 8, 20 }; }
        juce::Rectangle<int> outputBounds() const { return { 6, readoutBounds().getY() - 24, getWidth() - 12, 20 }; }
        juce::Rectangle<int> loudnessBounds() const { return { 4, readoutBounds().getY() - 52, getWidth() - 8, 48 }; }
        int bottomReserve() const { return channel == 0 ? 82 : 56; }

        // ------------------------------------------------------------------ painting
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

            auto name = nameBounds().reduced (6, 0);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption));
            g.drawText (channel == 0 ? juce::String ("MASTER") : juce::String (channel), name.removeFromTop (14), juce::Justification::centred);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (channel == 0 ? juce::String ("Out 1/2") : juce::String::fromUTF8 (m->name.c_str()), name, juce::Justification::centred, true);

            paintEffects (g, *m);
            if (channel > 0)
            {
                paintSends (g, *m);
                paintOutput (g, *m);
            }
            else
                paintLoudness (g);

            const auto db = gainToDb (m->volume);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (readoutBounds().toFloat(), 3.0f);
            g.setFont (monoFont (type::caption));
            g.setColour (heldPeak > 1.0f ? colour::meterHigh : colour::textDim);
            g.drawText (db <= minDb + 0.01 ? juce::String ("-inf") : (db > 0.05 ? "+" : "") + juce::String (db, 1),
                        readoutBounds(), juce::Justification::centred);
        }

        void paintSlotFrame (juce::Graphics& g, juce::Rectangle<float> slot, bool filled, bool hovered) const
        {
            g.setColour (filled ? colour::control : colour::canvas);
            g.fillRoundedRectangle (slot, size::radiusSmall);
            g.setColour (hovered ? colour::lineStrong : colour::hairline);
            g.drawRoundedRectangle (slot.reduced (0.5f), size::radiusSmall, 1.0f);
        }

        void paintEffects (juce::Graphics& g, const model::MixerChannel& m)
        {
            const auto count = static_cast<int> (m.effects.size());
            const auto rows = fxRows();
            for (int i = 0; i < rows; ++i)
            {
                const auto slot = fxSlot (i).toFloat();
                const bool overflow = i == rows - 1 && fxOverflow (count);
                const bool filled = i < count;
                paintSlotFrame (g, slot, filled, hover == Hover { Region::fx, i });
                g.setFont (font (type::caption, filled ? Weight::medium : Weight::regular));

                if (overflow)
                {
                    g.setColour (colour::textDim);
                    g.drawText ("+" + juce::String (count - rows + 1) + " more", slot, juce::Justification::centred);
                }
                else if (filled)
                {
                    const auto& e = m.effects[static_cast<size_t> (i)];
                    g.setColour (e.bypassed ? colour::textFaint : colour::success);
                    g.fillEllipse (slot.getX() + 5.0f, slot.getCentreY() - 2.5f, 5.0f, 5.0f);
                    g.setColour (e.bypassed ? colour::textFaint : colour::text);
                    auto label = effectName (e);
                    if (e.sidechain > 0) label << " \xe2\x86\x90" << e.sidechain;   // "<-N": keyed by channel N
                    g.drawText (label, slot.withTrimmedLeft (14.0f).withTrimmedRight (4.0f), juce::Justification::centredLeft, true);
                    const auto gr = reduction[static_cast<size_t> (i)];
                    if (gr < -0.3f && ! e.bypassed)
                    {
                        const auto w = (slot.getWidth() - 8.0f) * juce::jlimit (0.0f, 1.0f, -gr / 18.0f);
                        g.setColour (colour::warning);
                        g.fillRect (slot.getRight() - 4.0f - w, slot.getBottom() - 3.0f, w, 2.0f);
                    }
                }
                else if (i == count)
                {
                    g.setColour (colour::textFaint);
                    g.drawText ("+ Effect", slot, juce::Justification::centred);
                }
            }
        }

        void paintSends (juce::Graphics& g, const model::MixerChannel& m)
        {
            const auto count = static_cast<int> (m.sends.size());
            for (int i = 0; i < sendRows(); ++i)
            {
                const auto slot = sendSlot (i).toFloat();
                const bool overflow = i == sendRows() - 1 && count > sendRows();
                const bool filled = i < count;
                paintSlotFrame (g, slot, filled, hover == Hover { Region::send, i });
                g.setFont (font (type::caption, Weight::regular));
                if (overflow)
                {
                    g.setColour (colour::textDim);
                    g.drawText ("+" + juce::String (count - sendRows() + 1) + " sends", slot, juce::Justification::centred);
                }
                else if (filled)
                {
                    const auto& sd = m.sends[static_cast<size_t> (i)];
                    const auto db = gainToDb (sd.level);
                    const auto fill = static_cast<float> ((db - minDb) / (maxDb - minDb));
                    g.setColour (colour::accentSoft);
                    g.fillRoundedRectangle (slot.withWidth (slot.getWidth() * juce::jlimit (0.0f, 1.0f, fill)), size::radiusSmall);
                    g.setColour (colour::text);
                    auto text = slot.reduced (5.0f, 0.0f);
                    g.setFont (monoFont (type::caption));
                    g.drawText (db <= minDb + 0.01 ? juce::String ("-inf") : juce::String (juce::roundToInt (db)), text.removeFromRight (22.0f), juce::Justification::centredRight);
                    g.setFont (font (type::caption, Weight::medium));
                    g.drawText ((sd.preFader ? "pre " : "") + channelName (sd.target), text, juce::Justification::centredLeft, true);
                }
                else if (i == count)
                {
                    g.setColour (colour::textFaint);
                    g.drawText ("+ Send", slot, juce::Justification::centred);
                }
            }
        }

        void paintOutput (juce::Graphics& g, const model::MixerChannel& m)
        {
            const auto r = outputBounds().toFloat();
            const bool special = m.output > 0 || m.directOut != 0;
            paintSlotFrame (g, r, special, hover == Hover { Region::output, 0 });
            g.setColour (m.directOut < 0 ? colour::warning : special ? colour::text : colour::textDim);
            g.setFont (font (type::caption, special ? Weight::medium : Weight::regular));
            const auto where = m.directOut < 0 ? juce::String ("None")
                             : m.directOut > 0 ? "Out " + juce::String (m.directOut * 2 - 1) + "/" + juce::String (m.directOut * 2)
                             : m.output > 0 ? channelName (m.output) : juce::String ("Master");
            g.drawText (juce::String::fromUTF8 ("\xe2\x86\x92 ") + where, r.reduced (5.0f, 0.0f), juce::Justification::centred, true);
        }

        void paintLoudness (juce::Graphics& g)
        {
            const auto reading = owner.studio.player().loudnessReading();
            auto r = loudnessBounds().toFloat();
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, size::radiusSmall);
            r = r.reduced (6.0f, 3.0f);
            const auto lineHeight = r.getHeight() / 3.0f;
            auto line = [&] (const char* label, float value, const char* unit, juce::Colour valueColour)
            {
                auto row = r.removeFromTop (lineHeight);
                g.setFont (font (type::caption));
                g.setColour (colour::textFaint);
                g.drawText (label, row, juce::Justification::centredLeft);
                g.setFont (monoFont (type::caption));
                g.setColour (valueColour);
                g.drawText ((value <= -69.9f ? juce::String ("--") : juce::String (value, 1)) + " " + unit, row, juce::Justification::centredRight);
            };
            line ("S", reading.shortTerm, "LUFS", colour::text);
            line ("I", reading.integrated, "LUFS", colour::text);
            const auto tpColour = reading.truePeakDb > 0.0f ? colour::danger
                                : reading.truePeakDb >= LoudnessPanel::truePeakLimit ? colour::warning : colour::text;
            line ("TP", reading.truePeakDb < -69.9f ? -70.0f : reading.truePeakDb, "dBTP", tpColour);
        }

        juce::String effectName (const model::Effect& e) const
        {
            if (e.isPlugin())
                return juce::File (juce::String::fromUTF8 (e.pluginPath.c_str())).getFileNameWithoutExtension();
            if (const auto t = dsp::effectTypeFromString (e.type))
                return dsp::displayName (*t);
            return juce::String::fromUTF8 (e.type.c_str());
        }

        juce::String channelName (int c) const
        {
            const auto& mixer = owner.studio.project().mixer;
            if (c <= 0 || c >= static_cast<int> (mixer.size()))
                return "Master";
            const auto n = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str());
            return n.isNotEmpty() ? n : juce::String (c);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (6, 0);
            r.removeFromTop (controlsTop());
            auto controls = r.removeFromTop (28);
            pan.setBounds (controls.removeFromLeft (28));
            controls.removeFromLeft (4);
            if (channel > 0)
            {
                const auto w = (controls.getWidth() - 3) / 2;
                muteButton.setBounds (controls.removeFromLeft (w).withSizeKeepingCentre (w, 20));
                controls.removeFromLeft (3);
                soloButton.setBounds (controls.withSizeKeepingCentre (controls.getWidth(), 20));
            }
            else
                muteButton.setBounds (controls.removeFromLeft (40).withSizeKeepingCentre (40, 20));
            r.removeFromTop (4);
            auto second = r.removeFromTop (20);
            if (channel > 0)
            {
                const auto w = (second.getWidth() - 3) / 2;
                monoButton.setBounds (second.removeFromLeft (w));
                second.removeFromLeft (3);
                armButton.setBounds (second);
            }
            else
                monoButton.setBounds (second.removeFromLeft (second.getWidth()));
            r.removeFromTop (8);
            r.removeFromBottom (bottomReserve());
            const auto meterWidth = channel == 0 ? 34 : 14;
            auto faderArea = r;
            meter.setBounds (faderArea.removeFromRight (meterWidth));
            faderArea.removeFromRight (2);
            fader.setBounds (faderArea);
        }

        // ------------------------------------------------------------------ interaction
        enum class Region { none, fx, send, output, loudness };
        struct Hover
        {
            Region region = Region::none;
            int index = -1;
            bool operator== (const Hover& o) const noexcept { return region == o.region && index == o.index; }
        };

        Hover hitTest (juce::Point<int> p) const
        {
            for (int i = 0; i < fxRows(); ++i)
                if (fxSlot (i).contains (p)) return { Region::fx, i };
            for (int i = 0; i < sendRows(); ++i)
                if (sendSlot (i).contains (p)) return { Region::send, i };
            if (channel > 0 && outputBounds().contains (p)) return { Region::output, 0 };
            if (channel == 0 && loudnessBounds().contains (p)) return { Region::loudness, 0 };
            return {};
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto h = hitTest (e.getPosition());
            if (! (h == hover))
            {
                hover = h;
                setMouseCursor (h.region == Region::send && h.index < sendCount() ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
                setTooltip (tooltipFor (h));
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hover = {};
            repaint();
        }

        juce::String tooltipFor (Hover h) const
        {
            switch (h.region)
            {
                case Region::fx:       return "Click to edit, right-click for options. Drop a plugin here to add it.";
                case Region::send:     return "Drag left or right to set the send level. Click for options.";
                case Region::output:   return "Where this channel goes: the master or a bus";
                case Region::loudness: return "Master loudness (EBU R 128). Click for momentary, range, target and Reset.";
                case Region::none:     break;
            }
            return {};
        }

        int sendCount() { return mixerChannel() != nullptr ? static_cast<int> (mixerChannel()->sends.size()) : 0; }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* m = mixerChannel();
            if (m == nullptr)
                return;

            for (const auto& i : owner.studio.project().instruments)
                if (i.mixerChannel == channel && channel > 0)
                {
                    owner.studio.selectInstrument (i.id);
                    break;
                }

            const auto h = hitTest (e.getPosition());
            dragSend = -1;
            switch (h.region)
            {
                case Region::fx:       clickEffect (h.index, e.mods.isPopupMenu()); return;
                case Region::output:   showOutputMenu(); return;
                case Region::loudness: LoudnessPanel::open (owner.studio, *this, loudnessBounds()); return;
                case Region::send:
                    if (h.index < sendCount() && ! (h.index == sendRows() - 1 && sendCount() > sendRows()) && ! e.mods.isPopupMenu())
                    {
                        dragSend = h.index;
                        dragStartDb = gainToDb (m->sends[static_cast<size_t> (h.index)].level);
                        dragged = false;
                    }
                    else
                        clickSend (h.index);
                    return;
                case Region::none: break;
            }

            if (nameBounds().contains (e.getPosition()) && e.mods.isPopupMenu() && channel > 0)
                showChannelMenu();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragSend < 0 || e.getDistanceFromDragStart() < 3)
                return;
            auto* m = mixerChannel();
            if (m == nullptr || dragSend >= static_cast<int> (m->sends.size()))
                return;
            if (! dragged)
            {
                owner.studio.checkpoint();
                dragged = true;
                m = mixerChannel();
            }
            const auto delta = (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) * (e.mods.isShiftDown() ? 0.05 : 0.3);
            m->sends[static_cast<size_t> (dragSend)].level = dbToGain (juce::jlimit (minDb, static_cast<double> (model::Send::maxLevelDb), dragStartDb + delta));
            owner.studio.changed();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragSend >= 0 && ! dragged)
                clickSend (dragSend);
            dragSend = -1;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto h = hitTest (e.getPosition());
            if (h.region == Region::send && h.index < sendCount())
            {
                editFlag ([i = h.index] (model::MixerChannel& m) { m.sends[static_cast<size_t> (i)].level = dbToGain (-6.0); });
                return;
            }
            if (nameBounds().contains (e.getPosition()) && channel > 0)
                rename();
            if (readoutBounds().contains (e.getPosition()))
                editVolumeText();
        }

        /** Type an exact level into the readout: "-6", "-6 dB", "0", "-inf". */
        void editVolumeText()
        {
            auto* m = mixerChannel();
            if (m == nullptr)
                return;
            dbEditor = std::make_unique<juce::TextEditor>();
            dbEditor->setFont (monoFont (type::caption));
            dbEditor->setJustification (juce::Justification::centred);
            dbEditor->setText (juce::String (gainToDb (m->volume), 1), false);
            dbEditor->setBounds (readoutBounds());
            dbEditor->setSelectAllWhenFocused (true);
            auto finish = [this] (bool apply)
            {
                if (dbEditor == nullptr || ! dbEditing)
                    return;
                dbEditing = false;
                const auto text = dbEditor->getText().trim().toLowerCase().upToFirstOccurrenceOf ("db", false, true).trim();
                juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<juce::Component> (this), this] { if (safe != nullptr) dbEditor.reset(); });
                if (! apply || text.isEmpty())
                    return;
                const auto db = text.startsWith ("-inf") ? minDb : juce::jlimit (minDb, maxDb, text.getDoubleValue());
                if (! text.startsWith ("-inf") && ! text.containsAnyOf ("0123456789"))
                    return;
                editFlag ([db] (model::MixerChannel& ch) { ch.volume = dbToGain (db); });
                owner.studio.setMessage ("Volume set to " + (db <= minDb ? juce::String ("-inf") : juce::String (db, 1) + " dB"));
            };
            dbEditing = true;
            dbEditor->onReturnKey = [finish] { finish (true); };
            dbEditor->onEscapeKey = [finish] { finish (false); };
            dbEditor->onFocusLost = [finish] { finish (true); };
            addAndMakeVisible (*dbEditor);
            dbEditor->grabKeyboardFocus();
        }

        bool isInterestedInDragSource (const SourceDetails& d) override { return drag::kindOf (d.description) == "plugin"; }
        void itemDropped (const SourceDetails& d) override { addPluginEffect (drag::payloadOf (d.description)); }

    private:
        template <typename Fn>
        void editFlag (Fn&& fn)
        {
            if (mixerChannel() != nullptr)
            {
                owner.studio.checkpoint();
                if (auto* m = mixerChannel())
                    fn (*m);
                owner.studio.changed();
            }
        }

        // ---- effects
        void clickEffect (int index, bool popup)
        {
            auto* m = mixerChannel();
            const auto count = static_cast<int> (m->effects.size());
            if (index == fxRows() - 1 && fxOverflow (count))
            {
                juce::PopupMenu all;
                for (int i = index; i < count; ++i)
                    all.addSubMenu (effectName (m->effects[static_cast<size_t> (i)]), effectMenu (i));
                all.addSeparator();
                all.addItem ("Add effect (" + juce::String (count) + " of " + juce::String (model::MixerChannel::maxEffects) + " used)...",
                             count < model::MixerChannel::maxEffects, false,
                             [safe = juce::Component::SafePointer<Strip> (this), index] { if (safe != nullptr) safe->openEffectPicker (index); });
                showMenu (all);
                return;
            }
            if (index < count)
            {
                if (popup)
                    showMenu (effectMenu (index));
                else
                    EffectEditor::open (owner.studio, m->effects[static_cast<size_t> (index)].id, *this);
                return;
            }
            openEffectPicker (index);
        }

        void openEffectPicker (int index)
        {
            const auto* m = mixerChannel();
            if (m == nullptr)
                return;
            if (static_cast<int> (m->effects.size()) >= model::MixerChannel::maxEffects)
            {
                owner.studio.setMessage ("A channel holds up to " + juce::String (model::MixerChannel::maxEffects) + " effects.");
                return;
            }
            EffectPicker::open (*this, fxSlot (index), [safe = juce::Component::SafePointer<Strip> (this)] (EffectPicker::Choice c)
            {
                if (safe == nullptr)
                    return;
                if (c.builtIn)
                    safe->addBuiltIn (*c.builtIn);
                else if (c.pluginPath.isNotEmpty())
                    safe->addPluginEffect (c.pluginPath);
                else
                    safe->choosePlugin();
            }, &owner.studio.pluginCatalog());
        }

        juce::PopupMenu effectMenu (int index)
        {
            auto* m = mixerChannel();
            const auto& e = m->effects[static_cast<size_t> (index)];
            const auto id = e.id;
            const auto count = static_cast<int> (m->effects.size());
            juce::PopupMenu menu;
            menu.addItem (e.isPlugin() ? "Show plugin window" : "Edit...", [this, id] { EffectEditor::open (owner.studio, id, *this); });
            menu.addItem (e.bypassed ? "Turn on" : "Bypass", [this, index] { editFlag ([index] (model::MixerChannel& mc) { auto& fx = mc.effects[static_cast<size_t> (index)]; fx.bypassed = ! fx.bypassed; }); });
            menu.addItem ("Move up", index > 0, false, [this, index] { editFlag ([index] (model::MixerChannel& mc) { std::swap (mc.effects[static_cast<size_t> (index)], mc.effects[static_cast<size_t> (index - 1)]); }); });
            menu.addItem ("Move down", index < count - 1, false, [this, index] { editFlag ([index] (model::MixerChannel& mc) { std::swap (mc.effects[static_cast<size_t> (index)], mc.effects[static_cast<size_t> (index + 1)]); }); });
            menu.addSeparator();
            menu.addItem ("Remove", [this, id]
            {
                if (mixerChannel() == nullptr)
                    return;
                owner.studio.checkpoint();
                auto& fx = mixerChannel()->effects;
                fx.erase (std::remove_if (fx.begin(), fx.end(), [id] (const model::Effect& x) { return x.id == id; }), fx.end());
                owner.studio.project().pruneAutomation();   // lanes that drove this effect go with it
                owner.studio.changed();
            });
            return menu;
        }

        void addBuiltIn (dsp::EffectType t)
        {
            owner.studio.checkpoint();
            const auto id = owner.studio.project().addEffect (channel, dsp::toString (t));
            owner.studio.changed();
            if (id != model::invalidId)
                EffectEditor::open (owner.studio, id, *this);
        }

        void choosePlugin()
        {
            auto chooser = std::make_shared<juce::FileChooser> ("Choose an effect plugin", juce::File(), "*.vst3;*.clap;*.component;*.lv2");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::canSelectDirectories,
                                  [safe = juce::Component::SafePointer<Strip> (this), chooser] (const juce::FileChooser& fc)
                                  {
                                      if (safe != nullptr && fc.getResult() != juce::File())
                                          safe->addPluginEffect (fc.getResult().getFullPathName());
                                  });
        }

        void addPluginEffect (const juce::String& path)
        {
            const auto result = owner.studio.addPluginEffect (channel, path);
            owner.studio.setMessage (result.message);
        }

        // ---- sends and routing
        void clickSend (int index)
        {
            auto* m = mixerChannel();
            const auto count = static_cast<int> (m->sends.size());
            if (index == sendRows() - 1 && count > sendRows())
            {
                juce::PopupMenu all;
                for (int i = index; i < count; ++i)
                    all.addSubMenu (channelName (m->sends[static_cast<size_t> (i)].target), sendMenu (i));
                showMenu (all);
            }
            else if (index < count)
                showMenu (sendMenu (index));
            else if (count >= model::MixerChannel::maxSends)
                owner.studio.setMessage ("A channel holds up to " + juce::String (model::MixerChannel::maxSends) + " sends.");
            else
                showMenu (targetMenu ([this] (int target)
                {
                    editFlag ([target] (model::MixerChannel& mc) { mc.sends.push_back ({ target, dbToGain (-6.0), false }); });
                }, "Send to"));
        }

        juce::PopupMenu sendMenu (int index)
        {
            const auto& sd = mixerChannel()->sends[static_cast<size_t> (index)];
            juce::PopupMenu menu;
            menu.addItem ("Pre-fader", true, sd.preFader, [this, index] { editFlag ([index] (model::MixerChannel& mc) { auto& s = mc.sends[static_cast<size_t> (index)]; s.preFader = ! s.preFader; }); });
            menu.addItem ("Level 0 dB", [this, index] { editFlag ([index] (model::MixerChannel& mc) { mc.sends[static_cast<size_t> (index)].level = 1.0f; }); });
            menu.addItem ("Level -6 dB", [this, index] { editFlag ([index] (model::MixerChannel& mc) { mc.sends[static_cast<size_t> (index)].level = dbToGain (-6.0); }); });
            menu.addItem ("Level -12 dB", [this, index] { editFlag ([index] (model::MixerChannel& mc) { mc.sends[static_cast<size_t> (index)].level = dbToGain (-12.0); }); });
            menu.addItem ("Level max (+6 dB)", [this, index] { editFlag ([index] (model::MixerChannel& mc) { mc.sends[static_cast<size_t> (index)].level = model::Send::maxLevel; }); });
            menu.addSeparator();
            menu.addItem ("Mute send", true, sd.muted, [this, index] { editFlag ([index] (model::MixerChannel& mc) { auto& s = mc.sends[static_cast<size_t> (index)]; s.muted = ! s.muted; }); });
            menu.addItem ("Invert polarity", true, sd.inverted, [this, index] { editFlag ([index] (model::MixerChannel& mc) { auto& s = mc.sends[static_cast<size_t> (index)]; s.inverted = ! s.inverted; }); });
            menu.addSeparator();
            menu.addItem ("Remove send", [this, index] { editFlag ([index] (model::MixerChannel& mc) { mc.sends.erase (mc.sends.begin() + index); }); });
            return menu;
        }

        /** Channels this one can feed without a loop, plus "New bus". */
        juce::PopupMenu targetMenu (std::function<void (int)> choose, const juce::String& heading, bool includeMaster = false)
        {
            auto& song = owner.studio.project();
            auto* m = mixerChannel();
            juce::PopupMenu menu;
            menu.addSectionHeader (heading);
            if (includeMaster)
                menu.addItem ("Master", true, m->output == 0 && m->directOut == 0, [choose] { choose (0); });
            for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
            {
                if (c == channel)
                    continue;
                bool already = false;
                for (const auto& sd : m->sends) already = already || sd.target == c;
                auto test = song;
                test.mixer[static_cast<size_t> (channel)].output = 0;
                const bool ok = test.canRoute (channel, c) && (includeMaster || ! already);
                menu.addItem (juce::String (c) + "  " + channelName (c), ok, includeMaster && m->output == c && m->directOut == 0, [choose, c] { choose (c); });
            }
            menu.addSeparator();
            menu.addItem ("New bus", [this, choose]
            {
                const auto bus = owner.createBus();
                if (bus > 0)
                    choose (bus);
            });
            juce::PopupMenu effectsBus;
            for (const auto& [type, label] : effectsBusKinds())
                effectsBus.addItem (label, [this, choose, type = type, label = label]
                {
                    const auto bus = owner.createEffectsBus (type, label);
                    if (bus > 0)
                        choose (bus);
                });
            menu.addSubMenu ("New effects bus", effectsBus);
            return menu;
        }

        void showOutputMenu()
        {
            auto menu = targetMenu ([this] (int target)
            {
                if (mixerChannel() == nullptr)
                    return;
                owner.studio.checkpoint();
                if (! model::routing::setOutput (owner.studio.project(), channel, target))
                    owner.studio.setMessage ("That route would make a loop");
                owner.studio.changed();
            }, "Output to", true);
            const auto direct = mixerChannel()->directOut;
            menu.addSeparator();
            menu.addSectionHeader ("Past the master");
            const auto pairs = std::max (2, owner.studio.player().deviceOutputPairs());
            for (int pair = 2; pair <= std::min (pairs, 4); ++pair)
                menu.addItem ("Device outputs " + juce::String (pair * 2 - 1) + "/" + juce::String (pair * 2)
                                  + (pair > owner.studio.player().deviceOutputPairs() ? " (not on this device)" : ""),
                              true, direct == pair, [this, pair] { setDirect (pair); });
            menu.addItem ("None (silent)", true, direct < 0, [this] { setDirect (-1); });
            showMenu (menu);
        }

        void setDirect (int pair)
        {
            owner.studio.checkpoint();
            model::routing::setDirectOut (owner.studio.project(), channel, pair);
            owner.studio.changed();
        }

        void showMenu (juce::PopupMenu menu)
        {
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
        }

        void showChannelMenu()
        {
            juce::PopupMenu menu;
            menu.addItem ("Rename...", [this] { rename(); });
            menu.addItem ("Reset fader and pan", [this] { editFlag ([] (model::MixerChannel& m) { m.volume = 0.8f; m.pan = 0.0f; }); });
            showMenu (menu);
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
        PillToggle monoButton { "Mono", colour::accent }, armButton { "R", colour::record };
        LevelMeter meter;
        std::unique_ptr<juce::TextEditor> dbEditor;
        bool dbEditing = false;
        Hover hover;
        int dragSend = -1;
        double dragStartDb = 0.0;
        bool dragged = false;
        float heldPeak = 0.0f;
        std::array<float, model::MixerChannel::maxEffects> reduction {};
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
        addChannelButton.onClick = [this] { showChannelMenu(); };
        addAndMakeVisible (addChannelButton);

        studio.addListener (this);
        rebuild();
        startTimerHz (30);
    }

    MixerView::~MixerView()
    {
        studio.removeListener (this);
    }

    void MixerView::showChannelMenu()
    {
        const auto& song = studio.project();
        const bool full = static_cast<int> (song.mixer.size()) >= model::Project::maxMixerChannels;
        int tracksOnMaster = 0;
        for (const auto& t : song.tracks)
            tracksOnMaster += t.kind == model::TrackKind::audio && t.mixerChannel == 0 ? 1 : 0;
        juce::StringArray unused;
        for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
            if (model::routing::isUnused (song, c))
                unused.add (juce::String::fromUTF8 (song.mixer[static_cast<size_t> (c)].name.c_str()));

        juce::PopupMenu m;
        m.addItem (1, full ? "New channel (the mixer is full)" : "New channel", ! full);
        m.addItem (2, tracksOnMaster == 0 ? juce::String ("A channel for each audio track (all have one)")
                                          : "A channel for each audio track (" + juce::String (tracksOnMaster) + " on the master)",
                   tracksOnMaster > 0 && ! full);
        m.addSeparator();
        m.addItem (3, unused.isEmpty() ? juce::String ("Remove unused channels (none)")
                                       : "Remove unused channels: " + unused.joinIntoString (", "),
                   ! unused.isEmpty());
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addChannelButton), [this] (int r)
        {
            auto& p = studio.project();
            if (r == 1)
            {
                if (static_cast<int> (p.mixer.size()) >= model::Project::maxMixerChannels)
                    return;
                studio.checkpoint();
                p.mixer.push_back ({ "Audio " + std::to_string (p.mixer.size()), 0.8f, 0.0f, false, false, {}, {}, 0 });
                studio.changed();
            }
            else if (r == 2)
            {
                studio.checkpoint();
                const auto n = model::routing::giveEveryTrackAChannel (p);
                studio.changed();
                int left = 0;
                for (const auto& t : p.tracks)
                    left += t.kind == model::TrackKind::audio && t.mixerChannel == 0 ? 1 : 0;
                studio.setMessage (juce::String (n) + (n == 1 ? " track has" : " tracks have") + " a channel of its own"
                                   + (left > 0 ? ". " + juce::String (left) + " still play to the master: the mixer is full" : juce::String()));
            }
            else if (r == 3)
            {
                studio.checkpoint();
                int n = 0;
                for (int c = static_cast<int> (p.mixer.size()) - 1; c > 0; --c)
                    n += model::routing::removeChannelIfUnused (p, c) ? 1 : 0;
                studio.changed();
                studio.setMessage ("Removed " + juce::String (n) + (n == 1 ? " unused channel" : " unused channels") + " (Ctrl+Z brings them back)");
            }
        });
    }

    int MixerView::createBus()
    {
        if (static_cast<int> (studio.project().mixer.size()) >= model::Project::maxMixerChannels)
        {
            studio.setMessage ("This version has " + juce::String (model::Project::maxMixerChannels - 1) + " mixer channels plus the master.");
            return -1;
        }
        studio.checkpoint();
        const auto bus = model::routing::addBus (studio.project());
        studio.changed();
        return bus;
    }

    int MixerView::createEffectsBus (const std::string& type, const std::string& label)
    {
        if (static_cast<int> (studio.project().mixer.size()) >= model::Project::maxMixerChannels)
        {
            studio.setMessage ("This version has " + juce::String (model::Project::maxMixerChannels - 1) + " mixer channels plus the master.");
            return -1;
        }
        studio.checkpoint();
        const auto bus = model::routing::addEffectsBus (studio.project(), type, label);
        studio.changed();
        return bus;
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
