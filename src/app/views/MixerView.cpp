#include <ms/model/Roles.h>
#include "MixerView.h"
#include "FloatingStrip.h"
#include "../ui/InstrumentIcons.h"
#include "ChainsView.h"
#include "FrequencyView.h"
#include "StageView.h"

#include "EffectEditor.h"
#include "EffectPicker.h"
#include "ChannelPanel.h"
#include "ControlRoomDialog.h"
#include "PhaseAlignDialog.h"

#include <ms/model/Routing.h>
#include <ms/model/TrackGroups.h>
#include "LoudnessPanel.h"

#include <algorithm>
#include <map>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int slotHeight = 22;
        constexpr int compactSlotHeight = 18;   // the send row height, used when ten full slots do not fit
        constexpr int tightSlotHeight = 12;     // the smallest slot, so a short mixer still lists every effect (ADR-0087)
        constexpr int faderHeightNormal = 96, minFaderHeight = 72;   // the lower one only on a very low dock
        constexpr int controlsHeight = 28 + 4 + 20 + 8;   // pan/mute/solo row, gap, mono/arm row, gap
        constexpr int sendHeight = 18;
        constexpr double minDb = -60.0, maxDb = 6.0;

        double gainToDb (float gain) { return gain <= 0.001f ? minDb : juce::jlimit (minDb, maxDb, static_cast<double> (juce::Decibels::gainToDecibels (gain))); }
        float dbToGain (double db) { return db <= minDb + 0.01 ? 0.0f : juce::Decibels::decibelsToGain (static_cast<float> (db)); }
    }

    // =================================================================================
    class MixerView::Strip final : public juce::Component, public juce::DragAndDropTarget, public juce::SettableTooltipClient, public tooltip::Titled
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
                // FL: with several channels selected, moving one selected fader moves them all.
                groupStart.clear();
                if (owner.isSelected (channel) && owner.selectedChannels().size() > 1)
                {
                    const auto& mixer = owner.studio.project().mixer;
                    for (const auto ch : owner.selectedChannels())
                        if (ch < static_cast<int> (mixer.size()))
                            groupStart[ch] = gainToDb (mixer[static_cast<size_t> (ch)].volume);
                }
            };
            fader.onDragEnd = [this]
            {
                owner.studio.automationGesture (model::AutomationTarget::volume, channel, model::invalidId, {}, false);
                groupStart.clear();
            };
            fader.onValueChange = [this]
            {
                if (auto* m = mixerChannel())
                {
                    const auto old = m->volume;
                    m->volume = dbToGain (fader.getValue());
                    if (groupStart.size() <= 1
                        && model::groups::moveLinkedVolume (owner.studio.project(), channel, old, m->volume) > 0)   // linked group (ADR-0090)
                        for (int ch = 1; ch < static_cast<int> (owner.studio.project().mixer.size()); ++ch)
                            if (auto* other = owner.stripFor (ch); other != nullptr && other != this)
                                other->refresh();
                    if (const auto own = groupStart.find (channel); own != groupStart.end() && groupStart.size() > 1)
                    {
                        // Each selected fader keeps its distance in dB; one at -inf stays there.
                        const auto delta = fader.getValue() - own->second;
                        auto& mixer = owner.studio.project().mixer;
                        for (const auto& [ch, startDb] : groupStart)
                            if (ch != channel && ch < static_cast<int> (mixer.size()) && startDb > minDb + 0.01)
                                mixer[static_cast<size_t> (ch)].volume = dbToGain (juce::jlimit (minDb, maxDb, startDb + delta));
                        owner.studio.changed();
                        for (const auto& [ch, startDb] : groupStart)
                            if (auto* other = owner.stripFor (ch); other != nullptr && other != this)
                                other->refresh();
                        return;
                    }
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

            muteButton.setTooltip ("Mute. Right-click or Ctrl-click: solo this channel (again: unsolo). Ctrl+right-click: unmute all.");
            soloButton.setTooltip ("Solo (Ctrl-click: exclusive). Buses and sends on the soloed path keep playing.");
            muteButton.addMouseListener (&muteClicks, false);
            muteButton.onClick = [this] { muteClicked (muteClicks.mods); };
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
            armButton.setTooltip ("Record arm: arm for recording the first track that plays through this channel");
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

        /** FL's mute switch (Mixer page of the public manual): click mutes; right-click, Ctrl-click or
            Alt-click solos the channel alone (again: unsolo); Ctrl+right-click unmutes every channel. */
        void muteClicked (juce::ModifierKeys mods)
        {
            auto& mixer = owner.studio.project().mixer;
            if (channel >= static_cast<int> (mixer.size()))
                return;
            owner.studio.checkpoint();
            if (mods.isPopupMenu() && mods.isCommandDown())
            {
                for (auto& m : mixer)
                    m.muted = false;
                owner.studio.setMessage ("Every channel unmuted");
            }
            else if (channel > 0 && (mods.isPopupMenu() || mods.isCommandDown() || mods.isAltDown()))
            {
                auto& self = mixer[static_cast<size_t> (channel)];
                const bool alone = self.solo && std::none_of (mixer.begin() + 1, mixer.end(),
                                                              [&self] (const model::MixerChannel& m) { return &m != &self && m.solo; });
                for (auto& m : mixer)
                    m.solo = false;
                self.solo = ! alone;
                self.muted = false;
                owner.studio.setMessage (self.solo ? "Solo: " + juce::String::fromUTF8 (self.name.c_str()) + " (and what it feeds and is fed by)"
                                                   : juce::String ("Solo off"));
            }
            else
                mixer[static_cast<size_t> (channel)].muted = ! mixer[static_cast<size_t> (channel)].muted;
            owner.studio.changed();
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

            if (auto* m = mixerChannel(); m != nullptr && channel > 0)
            {
                bool anySendAutomated = false;
                for (const auto& sd : m->sends)
                    if (owner.studio.automatedValue (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, sd.target))
                    {
                        anySendAutomated = true;
                        break;
                    }
                if (anySendAutomated)
                    repaint (rackBounds());
                bool isOutput = false;
                if (routeState (isOutput) >= 0
                    && owner.studio.automatedValue (model::AutomationTarget::sendLevel, owner.currentChannel(), model::invalidId, {}, channel))
                    repaint (routeBounds());
            }

            const auto peak = owner.studio.player().readChannelPeak (channel);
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
                repaint (rackBounds());
            repaint (readoutBounds());
            if (channel == 0)
                repaint (loudnessBounds());
        }

        juce::Colour channelColour() const
        {
            if (channel == 0)
                return colour::accent;
            return partColour (owner.studio.project(), channel, colour::textFaint);
        }

        bool isHighlighted() const
        {
            if (owner.isSelected (channel))
                return true;
            const auto* inst = owner.studio.project().findInstrument (owner.studio.selectedInstrument());
            return inst != nullptr && inst->mixerChannel == channel && channel > 0;
        }

        /** What the current channel does into this one: -2 nothing to show, -1 no link yet,
            0.. its send index; `isOutput` when the current channel's output is this channel. */
        int routeState (bool& isOutput) const
        {
            isOutput = false;
            const auto& mixer = owner.studio.project().mixer;
            const auto from = owner.currentChannel();
            if (channel <= 0 || from <= 0 || from == channel || from >= static_cast<int> (mixer.size()))
                return -2;
            const auto& src = mixer[static_cast<size_t> (from)];
            isOutput = src.output == channel && src.directOut == 0;
            for (size_t i = 0; i < src.sends.size(); ++i)
                if (src.sends[i].target == channel)
                    return static_cast<int> (i);
            return -1;
        }

        // ------------------------------------------------------------------ layout
        // From the bottom up: readout, routing, a fader of one height on every strip, then pan and
        // mute. Effects and sends share the room left above (the rack) and scroll when they need
        // more, so a long chain never squeezes the fader (ADR-0224).
        static constexpr int rackTop = 44, comfortableRack = 100, smallestRack = 28;
        static constexpr int masterReserve = 82, channelReserve = 78;
        static constexpr int fixedHeight = rackTop + 8 + controlsHeight + masterReserve;   // all but rack and fader
        static constexpr int fullRack = model::MixerChannel::maxEffects * (slotHeight + 2) - 2 + 6 + 2 * (sendHeight + 2) - 2;
        /** A dock lower than this cuts strips off at the bottom instead of squeezing the fader. */
        int stripHeight() const { return std::max (getHeight(), fixedHeight + smallestRack + minFaderHeight); }
        /** Depends on the mixer's height only, never on what the channel holds. */
        int faderHeight() const
        {
            const auto spare = stripHeight() - fixedHeight;
            return std::max (spare - fullRack, std::clamp (spare - comfortableRack, minFaderHeight, faderHeightNormal));
        }
        juce::Rectangle<int> rackBounds() const { return { 6, rackTop, getWidth() - 12, controlsTop() - 8 - rackTop }; }
        int sendsHeight() const { return sendRows() > 0 ? 6 + sendRows() * (sendHeight + 2) - 2 : 0; }
        int fxSpace() const { return rackBounds().getHeight() - sendsHeight() + 2; }
        int rackOverflow() const { return std::max (0, fxRows() * (fxSlotHeight() + 2) - 2 + sendsHeight() - rackBounds().getHeight()); }
        int rackOffset() const { return std::clamp (rackScroll, 0, rackOverflow()); }
        int effectCount() const
        {
            const auto& mixer = owner.studio.project().mixer;
            return channel < static_cast<int> (mixer.size()) ? static_cast<int> (mixer[static_cast<size_t> (channel)].effects.size()) : 0;
        }
        /** Rows every used slot and the add slot need (ADR-0087: a short mixer shows every effect). */
        int fxRowsNeeded() const { return std::clamp (effectCount() + 1, 1, model::MixerChannel::maxEffects); }
        /** Full-height slots when all ten fit; otherwise the tallest compact height at which every
            used slot shows, down to the tightest one (the rack then scrolls). */
        int fxSlotHeight() const
        {
            const auto space = fxSpace();
            if (space >= model::MixerChannel::maxEffects * (slotHeight + 2))
                return slotHeight;
            const auto needed = fxRowsNeeded();
            for (const auto h : { compactSlotHeight, tightSlotHeight + 2 })
                if (space >= needed * (h + 2))
                    return h;
            return tightSlotHeight;
        }
        int fxRows() const
        {
            const int fit = fxSpace() / (fxSlotHeight() + 2);
            return std::clamp (std::max (fit, fxRowsNeeded()), 1, model::MixerChannel::maxEffects);
        }
        /** True when the last row stands for the effects that do not fit (and for adding more). */
        bool fxOverflow (int count) const
        {
            const auto rows = fxRows();
            return count > rows || (count == rows && count < model::MixerChannel::maxEffects);
        }
        int sendRows() const { return channel == 0 ? 0 : 2; }
        juce::Rectangle<int> nameBounds() const { return { 0, 6, getWidth(), 34 }; }
        juce::Rectangle<int> fxBounds() const { return { 6, rackTop - rackOffset(), getWidth() - 12, fxRows() * (fxSlotHeight() + 2) - 2 }; }
        juce::Rectangle<int> fxSlot (int i) const { const auto r = fxBounds(); return { r.getX(), r.getY() + i * (fxSlotHeight() + 2), r.getWidth(), fxSlotHeight() }; }
        juce::Rectangle<int> sendsBounds() const { return { 6, fxBounds().getBottom() + 6, getWidth() - 12, sendRows() * (sendHeight + 2) - 2 }; }
        juce::Rectangle<int> sendSlot (int i) const { const auto r = sendsBounds(); return { r.getX(), r.getY() + i * (sendHeight + 2), r.getWidth(), sendHeight }; }
        int controlsTop() const { return stripHeight() - bottomReserve() - faderHeight() - controlsHeight; }
        juce::Rectangle<int> readoutBounds() const { return { 4, stripHeight() - 26, getWidth() - 8, 20 }; }
        juce::Rectangle<int> outputBounds() const { return { 6, readoutBounds().getY() - 24, getWidth() - 12, 20 }; }
        /** "From" cell (ADR-0069): routes the current channel into this one, as FL's send switch. */
        juce::Rectangle<int> routeBounds() const { return { 6, outputBounds().getY() - 20, getWidth() - 12, 18 }; }
        /** The effects switch, right of the channel number. */
        juce::Rectangle<int> fxSwitchBounds() const { return { getWidth() - 20, 7, 12, 12 }; }
        juce::Rectangle<int> loudnessBounds() const { return { 4, readoutBounds().getY() - 52, getWidth() - 8, 48 }; }
        int bottomReserve() const { return channel == 0 ? masterReserve : channelReserve; }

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
            const auto numberRow = name.removeFromTop (14);
            g.drawText (channel == 0 ? juce::String ("MASTER") : juce::String (channel), numberRow, juce::Justification::centred);
            if (channel > 0)   // the part's instrument icon (ADR-0097), left of the number
                ui::drawInstrumentIcon (g, model::icons::forChannel (owner.studio.project(), channel), numberRow.withWidth (14).toFloat());
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (channel == 0 ? juce::String ("Out 1/2") : juce::String::fromUTF8 (m->name.c_str()), name, juce::Justification::centred, true);

            paintFxSwitch (g, *m);
            {
                juce::Graphics::ScopedSaveState inRack (g);
                g.reduceClipRegion (rackBounds());
                paintEffects (g, *m);
                if (channel > 0)
                    paintSends (g, *m);
            }
            paintRackBar (g);
            if (channel > 0)
            {
                paintRoute (g);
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

        /** Beside a rack that scrolls: which part of it shows. */
        void paintRackBar (juce::Graphics& g) const
        {
            const auto over = rackOverflow();
            if (over == 0)
                return;
            const auto track = rackBounds().toFloat().withX (static_cast<float> (getWidth()) - 5.5f).withWidth (2.5f);
            const auto content = track.getHeight() + static_cast<float> (over);
            const auto thumb = std::max (10.0f, track.getHeight() * track.getHeight() / content);
            const auto y = track.getY() + (track.getHeight() - thumb) * static_cast<float> (rackOffset()) / static_cast<float> (over);
            g.setColour (colour::textDim);
            g.fillRoundedRectangle (track.withY (y).withHeight (thumb), 1.25f);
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
                    const bool retired = e.isRetiredNative();
                    const bool running = ! retired && ! e.bypassed && m.effectsOn;
                    g.setColour (retired ? colour::warning : running ? colour::success : colour::textFaint);
                    g.fillEllipse (slot.getX() + 5.0f, slot.getCentreY() - 2.5f, 5.0f, 5.0f);
                    g.setColour (running ? colour::text : colour::textFaint);
                    auto label = effectName (e);
                    if (e.sidechain > 0) label << " \xe2\x86\x90" << e.sidechain;   // "<-N": keyed by channel N
                    g.drawText (label, slot.withTrimmedLeft (14.0f).withTrimmedRight (4.0f), juce::Justification::centredLeft, true);
                    const auto gr = reduction[static_cast<size_t> (i)];
                    if (! retired && gr < -0.3f && ! e.bypassed)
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
            if (dragFx >= 0 && dropFx >= 0 && dropFx != dragFx)
            {
                // Where the dragged effect lands: above the slot it is over, below it when moving down.
                const auto slot = fxSlot (dropFx).toFloat();
                const auto y = dropFx > dragFx ? slot.getBottom() + 1.0f : slot.getY() - 1.0f;
                g.setColour (colour::accent);
                g.fillRect (slot.getX(), y - 1.0f, slot.getWidth(), 2.0f);
            }
        }

        void paintFxSwitch (juce::Graphics& g, const model::MixerChannel& m)
        {
            const auto r = fxSwitchBounds().toFloat().reduced (1.5f);
            g.setColour (m.effectsOn ? colour::success : colour::textFaint);
            if (m.effectsOn)
                g.fillEllipse (r.reduced (2.0f));
            g.drawEllipse (r, 1.2f);
        }

        void paintRoute (juce::Graphics& g)
        {
            bool isOutput = false;
            const auto index = routeState (isOutput);
            if (index == -2)
                return;
            const auto from = owner.currentChannel();
            const auto r = routeBounds().toFloat();
            const auto& src = owner.studio.project().mixer[static_cast<size_t> (from)];
            const bool hovered = hover == Hover { Region::route, 0 };
            const auto arrow = juce::String::fromUTF8 ("\xe2\x86\x90 ");   // "<- N": fed by channel N
            if (index >= 0 || isOutput)
            {
                paintSlotFrame (g, r, true, hovered);
                g.setFont (font (type::caption, Weight::medium));
                g.setColour (colour::text);
                auto text = r.reduced (5.0f, 0.0f);
                if (index >= 0)
                {
                    const auto& sd = src.sends[static_cast<size_t> (index)];
                    const auto liveLevel = (! (draggingRoute && dragged))
                        ? owner.studio.automatedValue (model::AutomationTarget::sendLevel, from, model::invalidId, {}, channel).value_or (sd.level)
                        : sd.level;
                    const auto db = gainToDb (liveLevel);
                    const auto fill = static_cast<float> ((db - minDb) / (maxDb - minDb));
                    g.setColour (colour::accentSoft);
                    g.fillRoundedRectangle (r.withWidth (r.getWidth() * juce::jlimit (0.0f, 1.0f, fill)), size::radiusSmall);
                    g.setColour (colour::text);
                    g.setFont (monoFont (type::caption));
                    g.drawText (db <= minDb + 0.01 ? juce::String ("-inf") : juce::String (juce::roundToInt (db)), text.removeFromRight (22.0f),
                                juce::Justification::centredRight);
                    g.setFont (font (type::caption, Weight::medium));
                }
                g.drawText (arrow + juce::String (from) + (isOutput ? " out" : ""), text, juce::Justification::centredLeft, true);
                return;
            }
            const bool possible = owner.studio.project().canRoute (from, channel);
            paintSlotFrame (g, r, false, hovered && possible);
            g.setFont (font (type::caption));
            g.setColour (possible ? colour::textDim : colour::textFaint);
            g.drawText (possible ? "+ from " + juce::String (from) : juce::String ("loop"), r, juce::Justification::centred, true);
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
                    const auto liveLevel = (! (dragSend == i && dragged))
                        ? owner.studio.automatedValue (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, sd.target).value_or (sd.level)
                        : sd.level;
                    const auto db = gainToDb (liveLevel);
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
            if (const auto* retired = model::retiredNativeEffectDisplayName (e.type))
                return juce::String (retired);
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
            auto r = getLocalBounds().withHeight (stripHeight()).reduced (6, 0);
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
        enum class Region { none, fx, send, output, loudness, route, fxSwitch, name };
        struct Hover
        {
            Region region = Region::none;
            int index = -1;
            bool operator== (const Hover& o) const noexcept { return region == o.region && index == o.index; }
        };

        Hover hitTest (juce::Point<int> p) const
        {
            if (rackBounds().contains (p))   // scrolled-away rows do not take clicks
            {
                for (int i = 0; i < fxRows(); ++i)
                    if (fxSlot (i).contains (p)) return { Region::fx, i };
                for (int i = 0; i < sendRows(); ++i)
                    if (sendSlot (i).contains (p)) return { Region::send, i };
            }
            if (channel > 0 && outputBounds().contains (p)) return { Region::output, 0 };
            if (channel == 0 && loudnessBounds().contains (p)) return { Region::loudness, 0 };
            bool isOutput = false;
            if (channel > 0 && routeBounds().contains (p) && routeState (isOutput) != -2) return { Region::route, 0 };
            if (fxSwitchBounds().expanded (3).contains (p)) return { Region::fxSwitch, 0 };
            if (nameBounds().contains (p)) return { Region::name, 0 };
            return {};
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto h = hitTest (e.getPosition());
            if (! (h == hover))
            {
                hover = h;
                bool isOutput = false;
                const bool levelDrag = (h.region == Region::send && h.index < sendCount()) || (h.region == Region::route && routeState (isOutput) >= 0);
                setMouseCursor (levelDrag ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
                setTooltip (tooltipFor (h));
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hover = {};
            repaint();
        }

        juce::String tooltipFor (Hover h)
        {
            const auto* m = mixerChannel();
            switch (h.region)
            {
                case Region::fx:
                    if (m != nullptr && h.index >= static_cast<int> (m->effects.size()))
                        return "Click to choose a built-in effect or a plugin, or drop a plugin here.";
                    return "Click to edit, right-click for options. Drag to move, Alt-drag to copy. Drop a plugin here to add it.";
                case Region::send:
                    if (m != nullptr && h.index >= static_cast<int> (m->sends.size()))
                        return "Click to send some of this channel to a bus, for a shared reverb or delay.";
                    return "Drag left or right to set the send level. Click for options.";
                case Region::output:   return "Where this channel goes: the master or a bus. Click to change it.";
                case Region::loudness: return "How loud the whole song is (EBU R 128). Click for momentary, range, target and Reset.";
                case Region::route:    return "Click to send the selected channel here (again to remove). Drag for the level. "
                                              "Right-click to route it here only.";
                case Region::fxSwitch: return "Turns all of this channel's effects off or on.";
                case Region::name:
                    return (channel == 0 ? juce::String ("The master: every channel ends here. ") : "Mixer channel " + juce::String (channel) + ". ")
                         + "Click to select (Ctrl or Shift adds). F2 renames, Alt+Left/Right moves, right-click for more.";
                case Region::none:     break;
            }
            return {};
        }

        /** What the mouse is over, by the name the song gives it: "Open hat", "Mr Reverb", "Send to Reverb bus". */
        juce::String getTooltipTitle() override
        {
            const auto* m = mixerChannel();
            if (m == nullptr)
                return {};
            const auto index = static_cast<size_t> (std::max (0, hover.index));
            switch (hover.region)
            {
                case Region::fx:
                    if (hover.index == fxRows() - 1 && fxOverflow (static_cast<int> (m->effects.size())))
                        return "More effects";
                    return index < m->effects.size() ? effectName (m->effects[index]) : juce::String ("Add an effect");
                case Region::send:
                    if (hover.index == sendRows() - 1 && static_cast<int> (m->sends.size()) > sendRows())
                        return "More sends";
                    return index < m->sends.size() ? "Send to " + channelName (m->sends[index].target) : juce::String ("Add a send");
                case Region::output:   return "Output";
                case Region::loudness: return "Master loudness";
                case Region::route:    return "Send to " + channelName (channel);
                case Region::fxSwitch: return "Effects switch";
                case Region::name:     return channelName (channel);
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
            owner.grabKeyboardFocus();   // F2 and Alt+Left/Right work on the selection

            for (const auto& i : owner.studio.project().instruments)
                if (i.mixerChannel == channel && channel > 0)
                {
                    owner.studio.selectInstrument (i.id);
                    break;
                }

            const auto h = hitTest (e.getPosition());
            dragSend = -1;
            dragFx = dropFx = -1;
            draggingRoute = false;
            dragged = false;
            const bool adding = e.mods.isCommandDown() || e.mods.isShiftDown();
            if (h.region != Region::route && h.region != Region::fxSwitch && ! (h.region == Region::name && e.mods.isPopupMenu() && owner.isSelected (channel)))
                owner.selectChannel (channel, adding && (h.region == Region::name || h.region == Region::none));

            switch (h.region)
            {
                case Region::fx:
                {
                    const auto count = static_cast<int> (m->effects.size());
                    const bool overflowRow = h.index == fxRows() - 1 && fxOverflow (count);
                    if (! e.mods.isPopupMenu() && h.index < count && ! overflowRow)
                    {
                        dragFx = dropFx = h.index;   // a click edits it on release; a drag moves it
                        return;
                    }
                    clickEffect (h.index, e.mods.isPopupMenu());
                    return;
                }
                case Region::fxSwitch: toggleEffects(); return;
                case Region::route:
                    if (e.mods.isPopupMenu())
                        showRouteMenu();
                    else
                    {
                        draggingRoute = true;
                        bool isOutput = false;
                        if (const auto index = routeState (isOutput); index >= 0)
                        {
                            const auto from = owner.currentChannel();
                            const auto& sd = owner.studio.project().mixer[static_cast<size_t> (from)].sends[static_cast<size_t> (index)];
                            routeStartLevel = owner.studio.automatedValue (model::AutomationTarget::sendLevel, from, model::invalidId, {}, channel).value_or (sd.level);
                        }
                    }
                    return;
                case Region::output:   showOutputMenu(); return;
                case Region::loudness: LoudnessPanel::open (owner.studio, *this, loudnessBounds()); return;
                case Region::send:
                    if (h.index < sendCount() && ! (h.index == sendRows() - 1 && sendCount() > sendRows()) && ! e.mods.isPopupMenu())
                    {
                        dragSend = h.index;
                        const auto& sd = m->sends[static_cast<size_t> (h.index)];
                        const auto startLvl = owner.studio.automatedValue (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, sd.target).value_or (sd.level);
                        dragStartDb = gainToDb (startLvl);
                    }
                    else
                        clickSend (h.index);
                    return;
                case Region::name:
                case Region::none:
                    if (e.mods.isPopupMenu())
                        showChannelMenu();
                    return;
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (e.getDistanceFromDragStart() < 3)
                return;
            auto* m = mixerChannel();
            if (m == nullptr)
                return;

            if (dragFx >= 0)
            {
                dragged = true;
                const auto count = std::min (static_cast<int> (m->effects.size()), fxRows() - (fxOverflow (static_cast<int> (m->effects.size())) ? 1 : 0));
                const auto row = (e.y - fxBounds().getY()) / (fxSlotHeight() + 2);
                dropFx = std::clamp (row, 0, std::max (0, count - 1));
                if (! rackBounds().contains (rackBounds().getX(), e.y))   // on past the edge: bring the rest into view
                    rackScroll = rackOffset() + (e.y < rackTop ? -8 : 8);
                repaint (rackBounds().expanded (2));
                return;
            }

            if (draggingRoute)
            {
                bool isOutput = false;
                const auto index = routeState (isOutput);
                if (index < 0)
                    return;
                if (! dragged)
                {
                    owner.studio.checkpoint();
                    dragged = true;
                    routeDragSource = owner.currentChannel();
                    owner.studio.automationGesture (model::AutomationTarget::sendLevel, routeDragSource, model::invalidId, {}, true, channel);
                }
                const auto delta = (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) * (e.mods.isShiftDown() ? 0.05 : 0.3);
                auto& sd = owner.studio.project().mixer[static_cast<size_t> (owner.currentChannel())].sends[static_cast<size_t> (index)];
                sd.level = dbToGain (juce::jlimit (minDb, static_cast<double> (model::Send::maxLevelDb), gainToDb (routeStartLevel) + delta));
                owner.studio.changed();
                return;
            }

            if (dragSend < 0 || dragSend >= static_cast<int> (m->sends.size()))
                return;
            if (! dragged)
            {
                owner.studio.checkpoint();
                dragged = true;
                m = mixerChannel();
                if (m != nullptr && dragSend < static_cast<int> (m->sends.size()))
                {
                    dragSendTarget = m->sends[static_cast<size_t> (dragSend)].target;
                    owner.studio.automationGesture (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, true, dragSendTarget);
                }
            }
            const auto delta = (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) * (e.mods.isShiftDown() ? 0.05 : 0.3);
            m->sends[static_cast<size_t> (dragSend)].level = dbToGain (juce::jlimit (minDb, static_cast<double> (model::Send::maxLevelDb), dragStartDb + delta));
            owner.studio.changed();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (dragFx >= 0)
            {
                const auto from = dragFx, to = dropFx;
                dragFx = dropFx = -1;
                if (dragged && to >= 0 && e.mods.isAltDown())
                    copyEffect (from, to > from ? to + 1 : to);   // Alt-drag copies (ADR-0088)
                else if (dragged && to >= 0 && to != from)
                    moveEffect (from, to);
                else if (! dragged)
                    clickEffect (from, false);
                repaint();
            }
            else if (draggingRoute && ! dragged)
                routeClick();
            else if (dragSend >= 0 && ! dragged)
                clickSend (dragSend);
            if (dragSendTarget > 0)
            {
                owner.studio.automationGesture (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, false, dragSendTarget);
                dragSendTarget = -1;
            }
            if (routeDragSource > 0)
            {
                owner.studio.automationGesture (model::AutomationTarget::sendLevel, routeDragSource, model::invalidId, {}, false, channel);
                routeDragSource = -1;
            }
            dragSend = -1;
            draggingRoute = false;
            dragged = false;
        }

        /** The wheel scrolls effects and sends that do not fit. FL: Shift+wheel over an effect moves
            it up or down the chain. */
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            const auto h = hitTest (e.getPosition());
            if (e.mods.isShiftDown() && h.region == Region::fx && mixerChannel() != nullptr
                && h.index < static_cast<int> (mixerChannel()->effects.size()) && wheel.deltaY != 0.0f)
            {
                const auto to = h.index + (wheel.deltaY > 0.0f ? -1 : 1);
                if (to >= 0 && to < static_cast<int> (mixerChannel()->effects.size()))
                    moveEffect (h.index, to);
                return;
            }
            if (! e.mods.isShiftDown() && wheel.deltaY != 0.0f && rackOverflow() > 0 && rackBounds().contains (e.getPosition()))
            {
                const auto step = std::max (8, juce::roundToInt (std::abs (wheel.deltaY) * 100.0f));
                rackScroll = std::clamp (rackOffset() + (wheel.deltaY > 0.0f ? -step : step), 0, rackOverflow());
                hover = hitTest (e.getPosition());
                setTooltip (tooltipFor (hover));
                repaint();
                return;
            }
            juce::Component::mouseWheelMove (e, wheel);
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
        void moveEffect (int from, int to)
        {
            editFlag ([from, to] (model::MixerChannel& mc)
            {
                if (from < 0 || to < 0 || from >= static_cast<int> (mc.effects.size()) || to >= static_cast<int> (mc.effects.size()))
                    return;
                auto fx = std::move (mc.effects[static_cast<size_t> (from)]);
                mc.effects.erase (mc.effects.begin() + from);
                mc.effects.insert (mc.effects.begin() + to, std::move (fx));
            });
        }

        void copyEffect (int from, int to)
        {
            if (mixerChannel() == nullptr)
                return;
            if (static_cast<int> (mixerChannel()->effects.size()) >= model::MixerChannel::maxEffects)
            {
                owner.studio.setMessage ("A channel holds up to " + juce::String (model::MixerChannel::maxEffects) + " effects.");
                return;
            }
            owner.studio.checkpoint();
            if (model::routing::copyEffect (owner.studio.project(), channel, from, to) != model::invalidId)
                owner.studio.setMessage ("Effect copied. Alt-drag copies, a plain drag moves.");
            owner.studio.changed();
        }

        /** The effects switch; with this channel among several selected, it sets them all alike. */
        void toggleEffects()
        {
            auto* m = mixerChannel();
            if (m == nullptr)
                return;
            const bool on = ! m->effectsOn;
            owner.studio.checkpoint();
            auto& mixer = owner.studio.project().mixer;
            if (owner.isSelected (channel) && owner.selectedChannels().size() > 1)
            {
                for (const auto c : owner.selectedChannels())
                    if (c < static_cast<int> (mixer.size()))
                        mixer[static_cast<size_t> (c)].effectsOn = on;
            }
            else
                mixer[static_cast<size_t> (channel)].effectsOn = on;
            owner.studio.changed();
            owner.studio.setMessage (on ? "Effects on" : "Effects off (each effect keeps its own bypass)");
        }

        // ---- the "from" cell: the current channel (or every selected one) into this channel
        std::vector<int> routeSources() const
        {
            const auto from = owner.currentChannel();
            std::vector<int> sources;
            if (owner.isSelected (from) && owner.selectedChannels().size() > 1)
            {
                for (const auto c : owner.selectedChannels())
                    if (c > 0 && c != channel)
                        sources.push_back (c);
            }
            else if (from > 0 && from != channel)
                sources.push_back (from);
            return sources;
        }

        static void removeSendTo (model::MixerChannel& m, int target)
        {
            m.sends.erase (std::remove_if (m.sends.begin(), m.sends.end(), [target] (const model::Send& sd) { return sd.target == target; }), m.sends.end());
        }

        void routeClick()
        {
            bool isOutput = false;
            const auto index = routeState (isOutput);
            if (index == -2)
                return;
            auto& song = owner.studio.project();
            const auto sources = routeSources();
            if (index < 0 && isOutput && sources.size() == 1)
            {
                owner.studio.setMessage ("Channel " + juce::String (sources.front()) + " already plays into this channel as its output");
                return;
            }
            owner.studio.checkpoint();
            int done = 0;
            for (const auto src : sources)
            {
                if (index >= 0)
                    removeSendTo (song.mixer[static_cast<size_t> (src)], channel);
                else if (model::routing::addSend (song, src, channel, 1.0f))
                    ++done;
            }
            if (index >= 0)
                song.pruneAutomation();
            owner.studio.changed();
            if (index < 0 && done < static_cast<int> (sources.size()))
                owner.studio.setMessage (done == 0 ? juce::String ("That send would make a loop")
                                                   : juce::String (done) + " of " + juce::String (static_cast<int> (sources.size())) + " channels sent here; the rest would make a loop");
        }

        void showRouteMenu()
        {
            bool isOutput = false;
            const auto index = routeState (isOutput);
            if (index == -2)
                return;
            const auto sources = routeSources();
            const auto what = sources.size() == 1 ? "channel " + juce::String (sources.front()) : juce::String (static_cast<int> (sources.size())) + " selected channels";
            juce::PopupMenu menu;
            menu.addSectionHeader ("From " + what);
            menu.addItem ("Route here only (as its output)", [this, sources]
            {
                owner.studio.checkpoint();
                auto& song = owner.studio.project();
                int refused = 0;
                for (const auto src : sources)
                {
                    removeSendTo (song.mixer[static_cast<size_t> (src)], channel);
                    if (! model::routing::setOutput (song, src, channel))
                        ++refused;
                }
                song.pruneAutomation();
                owner.studio.changed();
                if (refused > 0)
                    owner.studio.setMessage (juce::String (refused) + (refused == 1 ? " route" : " routes") + " would make a loop and stayed as they were");
            });
            menu.addItem ("Send here (keeps its output)", index < 0, false, [this] { routeClick(); });
            if (index >= 0)
            {
                const auto from = owner.currentChannel();
                const auto& sd = owner.studio.project().mixer[static_cast<size_t> (from)].sends[static_cast<size_t> (index)];
                menu.addItem ("Pre-fader", true, sd.preFader, [this, from, index]
                {
                    owner.studio.checkpoint();
                    auto& send = owner.studio.project().mixer[static_cast<size_t> (from)].sends[static_cast<size_t> (index)];
                    send.preFader = ! send.preFader;
                    owner.studio.changed();
                });
                menu.addItem ("Remove send", [this] { routeClick(); });
            }
            showMenu (menu);
        }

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
            EffectPicker::open (*this, fxSlot (index).constrainedWithin (rackBounds()), [safe = juce::Component::SafePointer<Strip> (this)] (EffectPicker::Choice c)
            {
                if (safe == nullptr)
                    return;
                if (c.builtIn)
                    safe->addBuiltIn (*c.builtIn);
                else if (c.pluginPath.isNotEmpty())
                    safe->addPluginEffect (c.pluginPath);
                else
                    safe->choosePlugin();
            }, &owner.studio.pluginCatalog(), &owner.studio.pluginPolicy());
        }

        juce::PopupMenu effectMenu (int index)
        {
            auto* m = mixerChannel();
            const auto& e = m->effects[static_cast<size_t> (index)];
            const auto id = e.id;
            const auto count = static_cast<int> (m->effects.size());
            juce::PopupMenu menu;
            if (e.isRetiredNative())
            {
                menu.addItem ("Mr. Vocal Studio (legacy built-in, unavailable)", false, false, nullptr);
                menu.addItem ("Replace with effect or plugin...", [safe = juce::Component::SafePointer<Strip> (this), index]
                {
                    if (safe != nullptr)
                        safe->openReplaceEffectPicker (index);
                });
            }
            else
            {
                menu.addItem (e.isPlugin() ? "Show plugin window" : "Edit...", [this, id] { EffectEditor::open (owner.studio, id, *this); });
            }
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

        void openReplaceEffectPicker (int index)
        {
            const auto* m = mixerChannel();
            if (m == nullptr || index < 0 || index >= static_cast<int> (m->effects.size()))
                return;
            const auto slotId = m->effects[static_cast<size_t> (index)].id;
            EffectPicker::open (*this, fxSlot (index).constrainedWithin (rackBounds()), [safe = juce::Component::SafePointer<Strip> (this), slotId] (EffectPicker::Choice c)
            {
                if (safe == nullptr)
                    return;
                if (c.builtIn)
                    safe->replaceEffectSlot (slotId, dsp::toString (*c.builtIn), {});
                else if (c.pluginPath.isNotEmpty())
                    safe->replaceEffectSlot (slotId, "plugin", c.pluginPath);
                else
                    safe->chooseReplacementPlugin (slotId);
            }, &owner.studio.pluginCatalog(), &owner.studio.pluginPolicy());
        }

        void chooseReplacementPlugin (model::Id slotId)
        {
            auto chooser = std::make_shared<juce::FileChooser> ("Choose a replacement effect plugin", juce::File(), "*.vst3;*.clap;*.component;*.lv2");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::canSelectDirectories,
                                  [safe = juce::Component::SafePointer<Strip> (this), chooser, slotId] (const juce::FileChooser& fc)
                                  {
                                      if (safe != nullptr && fc.getResult() != juce::File())
                                          safe->replaceEffectSlot (slotId, "plugin", fc.getResult().getFullPathName());
                                  });
        }

        void replaceEffectSlot (model::Id slotId, const std::string& nextType, const juce::String& pluginPath)
        {
            auto* m = mixerChannel();
            if (m == nullptr)
                return;
            auto it = std::find_if (m->effects.begin(), m->effects.end(), [slotId] (const model::Effect& x) { return x.id == slotId; });
            if (it == m->effects.end())
                return;
            owner.studio.checkpoint();
            model::Effect replacement;
            replacement.id = owner.studio.project().newId();
            replacement.type = nextType;
            replacement.pluginPath = pluginPath.toStdString();
            if (replacement.type == "mrAutoPitch")
                replacement.params["followSongKey"] = 1.0f;
            const auto nextId = replacement.id;
            *it = std::move (replacement);
            owner.studio.project().pruneAutomation();
            owner.studio.changed();
            if (nextType != "plugin")
                EffectEditor::open (owner.studio, nextId, *this);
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
            const auto sendTarget = sd.target;
            const bool hasLane = owner.studio.project().findLaneFor (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, sendTarget) != nullptr;
            menu.addItem (hasLane ? "Send level automated" : "Automate send level", ! hasLane, hasLane, [this, sendTarget]
            {
                auto& song = owner.studio.project();
                if (song.findLaneFor (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, sendTarget) != nullptr)
                    return;
                owner.studio.checkpoint();
                if (song.addAutomationLane (model::AutomationTarget::sendLevel, channel, model::invalidId, {}, sendTarget) != model::invalidId)
                    owner.studio.setMessage ("Send automation lane added in the arrangement.");
                owner.studio.changed();
            });
            menu.addSeparator();
            menu.addItem ("Remove send", [this, index]
            {
                if (mixerChannel() == nullptr || index >= static_cast<int> (mixerChannel()->sends.size()))
                    return;
                owner.studio.checkpoint();
                auto& sends = mixerChannel()->sends;
                sends.erase (sends.begin() + index);
                owner.studio.project().pruneAutomation();
                owner.studio.changed();
            });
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
            addEffectsBusItems (effectsBus, &owner.studio.pluginCatalog(),
                                [this, choose] (std::string type, std::string label)
                                {
                                    const auto bus = owner.createEffectsBus (type, label);
                                    if (bus > 0)
                                        choose (bus);
                                },
                                [this, choose] (juce::String path, juce::String name)
                                {
                                    const auto bus = owner.createBus();
                                    if (bus <= 0)
                                        return;
                                    owner.studio.project().mixer[static_cast<size_t> (bus)].name = (name + " bus").toStdString();
                                    owner.studio.setMessage (owner.studio.addPluginEffect (bus, path).message);
                                    choose (bus);
                                }, &owner.studio.pluginPolicy());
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
            auto* m = mixerChannel();
            if (m == nullptr)
                return;
            const auto layout = owner.studio.keyLayout();
            auto label = [layout] (const juce::String& text, keys::Action a)
            {
                const auto key = keys::keyFor (layout, keys::Scope::mixer, a);
                return key.isEmpty() ? text : text + "  (" + key + ")";
            };
            // On one of several selected channels, the moves are for all of them (ADR-0224).
            const auto canMove = [this] (int direction)
            {
                return model::routing::canMoveChannels (owner.studio.project(), owner.isSelected (channel) ? owner.channelsToMove() : std::vector<int> { channel }, direction);
            };
            const auto move = [this] (int direction)
            {
                if (! owner.isSelected (channel))
                    owner.selectChannel (channel);
                owner.moveCurrent (direction);
            };
            juce::PopupMenu menu;
            menu.addItem ("Strip on top (stays over every view)", [this] { FloatingStrip::show (owner.studio, channel); });
            if (channel > 0)
            {
                menu.addItem (label ("Rename...", keys::Action::renameMixerChannel), [this] { rename(); });
                menu.addItem (label ("Move left", keys::Action::moveMixerChannelLeft), canMove (-1), false, [move] { move (-1); });
                menu.addItem (label ("Move right", keys::Action::moveMixerChannelRight), canMove (1), false, [move] { move (1); });
                juce::PopupMenu dock;
                for (const auto& [d, text] : { std::pair { model::MixerDock::left, "Left" }, std::pair { model::MixerDock::middle, "Middle" },
                                               std::pair { model::MixerDock::right, "Right" } })
                    dock.addItem (text, true, m->dock == d, [this, d = d] { editFlag ([d] (model::MixerChannel& mc) { mc.dock = d; }); });
                menu.addSubMenu ("Dock to", dock);
                // Role (ADR-0077): guessed from the name and what plays here; picking one fixes it.
                const auto current = model::roles::channelRole (owner.studio.project(), channel);
                juce::PopupMenu role;
                role.addItem (current.guessed ? juce::String ("Guess (") + (current.role == model::roles::Role::none ? "none" : model::roles::info (current.role).name) + ")"
                                              : juce::String ("Guess from name and sound"),
                              true, current.guessed, [this] { editFlag ([] (model::MixerChannel& mc) { mc.role.clear(); }); });
                role.addSeparator();
                for (const auto& r : model::roles::all())
                    role.addItem (r.name, true, ! current.guessed && current.role == r.role,
                                  [this, id = std::string (r.id)] { editFlag ([id] (model::MixerChannel& mc) { mc.role = id; }); });
                menu.addSubMenu ("Role", role);
            }
            if (channel > 0)
            {
                menu.addItem ("Vocal Rider...", [this]
                {
                    model::Id riderId = model::invalidId;
                    if (const auto* ch = mixerChannel())
                        for (const auto& fx : ch->effects)
                            if (fx.type == "mrVocalRider") { riderId = fx.id; break; }
                    if (riderId == model::invalidId)
                    {
                        owner.studio.checkpoint();
                        riderId = owner.studio.project().addEffect (channel, "mrVocalRider");
                        owner.studio.changed();
                    }
                    if (riderId != model::invalidId)
                        EffectEditor::open (owner.studio, riderId, *this);
                });
                menu.addItem ("Phase Align (two mics)...", [this]
                {
                    model::Id refTrack = model::invalidId;
                    for (const auto& t : owner.studio.project().tracks)
                        if (t.kind == model::TrackKind::audio && t.mixerChannel == channel)
                        {
                            refTrack = t.id;
                            break;
                        }
                    PhaseAlignDialog::open (owner.studio, refTrack);
                });
            }
            menu.addItem (m->effectsOn ? "Turn all effects off" : "Turn all effects on", [this] { toggleEffects(); });
            menu.addSeparator();
            menu.addItem ("Save channel state...", [this] { ChannelPanel::saveState (owner.studio, channel, *this); });
            menu.addItem ("Load channel state...", [this] { ChannelPanel::loadState (owner.studio, channel, *this); });
            menu.addSeparator();
            menu.addItem ("Reset fader and pan", [this] { editFlag ([] (model::MixerChannel& mc) { mc.volume = 0.8f; mc.pan = 0.0f; }); });
            showMenu (menu);
        }

    public:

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

    private:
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
        int dragSendTarget = -1;
        double dragStartDb = 0.0;
        bool dragged = false;
        float heldPeak = 0.0f;
        std::array<float, model::MixerChannel::maxEffects> reduction {};
        struct ModsGrabber final : juce::MouseListener
        {
            juce::ModifierKeys mods;
            void mouseDown (const juce::MouseEvent& e) override { mods = e.mods; }
        } muteClicks;
        std::map<int, double> groupStart;   // fader dB of each selected channel when a group move began
        int rackScroll = 0;                 // how far the effects and sends are scrolled (see rackOffset)
        int dragFx = -1, dropFx = -1;       // effect being dragged to a new slot, and where it would land
        bool draggingRoute = false;
        int routeDragSource = -1;
        float routeStartLevel = 0.0f;
    };

    // =================================================================================
    class MixerView::StripRow final : public juce::Component
    {
    public:
        StripRow (MixerView& o, model::MixerDock d) : owner (o), dock (d) {}

        /** Channels docked here, in channel order. */
        std::vector<int> channels() const
        {
            std::vector<int> list;
            const auto& mixer = owner.studio.project().mixer;
            for (int c = 1; c < static_cast<int> (mixer.size()); ++c)
                if (mixer[static_cast<size_t> (c)].dock == dock)
                    list.push_back (c);
            return list;
        }

        /** Width the row needs for its strips. */
        int naturalWidth() const
        {
            const auto n = static_cast<int> (strips.size());
            return n == 0 ? 0 : n * (size::stripWidth + 2) + space::sm;
        }

        void rebuild (int height)
        {
            const auto list = channels();
            if (list != shown)
            {
                strips.clear();
                for (const auto c : list)
                {
                    strips.push_back (std::make_unique<Strip> (owner, c));
                    addAndMakeVisible (*strips.back());
                }
                shown = list;
            }
            for (auto& s : strips)
                s->refresh();
            if (dock == model::MixerDock::middle)
                setSize (std::max (owner.viewport.getMaximumVisibleWidth(), naturalWidth()), owner.viewport.getMaximumVisibleHeight());
            else
                setSize (naturalWidth(), height);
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

        Strip* find (int channel) const
        {
            for (size_t i = 0; i < shown.size(); ++i)
                if (shown[i] == channel)
                    return strips[i].get();
            return nullptr;
        }

        /** Scrolls the middle row so a channel's strip is in view. */
        int stripX (int channel) const
        {
            for (size_t i = 0; i < shown.size(); ++i)
                if (shown[i] == channel)
                    return space::sm + static_cast<int> (i) * (size::stripWidth + 2);
            return -1;
        }

    private:
        MixerView& owner;
        model::MixerDock dock;
        std::vector<int> shown;
        std::vector<std::unique_ptr<Strip>> strips;
    };

    // =================================================================================
    MixerView::MixerView (Studio& s) : studio (s)
    {
        row = std::make_unique<StripRow> (*this, model::MixerDock::middle);
        leftRow = std::make_unique<StripRow> (*this, model::MixerDock::left);
        rightRow = std::make_unique<StripRow> (*this, model::MixerDock::right);
        master = std::make_unique<Strip> (*this, 0);
        panel = std::make_unique<ChannelPanel> (studio);
        viewport.setViewedComponent (row.get(), false);
        viewport.setScrollBarsShown (false, true);
        viewport.setScrollBarThickness (10);
        addAndMakeVisible (viewport);
        addAndMakeVisible (*leftRow);
        addAndMakeVisible (*rightRow);
        addAndMakeVisible (*master);
        addAndMakeVisible (*panel);
        setWantsKeyboardFocus (true);

        addChannelButton.setLabel ("Channel");
        addChannelButton.setFlat (true);
        addChannelButton.onClick = [this] { showChannelMenu(); };
        addAndMakeVisible (addChannelButton);

        stage = std::make_unique<StageView> (studio);
        stage->currentChannel = [this] { return current; };
        stage->onSelect = [this] (int c) { selectChannel (c); };
        addChildComponent (*stage);
        stageButton.setLabel ("Stage");
        stageButton.setFlat (true);
        stageButton.onClick = [this] { setMode (viewMode == Mode::stage ? Mode::strips : Mode::stage); };
        addAndMakeVisible (stageButton);
        frequency = std::make_unique<FrequencyView> (studio);
        frequency->currentChannel = [this] { return current; };
        addChildComponent (*frequency);
        frequencyButton.setLabel ("Frequency");
        frequencyButton.setFlat (true);
        frequencyButton.onClick = [this] { setMode (viewMode == Mode::frequency ? Mode::strips : Mode::frequency); };
        addAndMakeVisible (frequencyButton);

        controlRoomButton.setLabel ("Monitor");
        controlRoomButton.setFlat (true);
        controlRoomButton.onClick = [this] { ControlRoomDialog::open (studio); };
        addAndMakeVisible (controlRoomButton);

        snapshotsButton.setLabel ("Snapshots");
        snapshotsButton.setFlat (true);
        snapshotsButton.onClick = [this] { showSnapshotsMenu(); };
        addAndMakeVisible (snapshotsButton);

        chains = std::make_unique<ChainsView> (studio);
        chains->currentChannel = [this] { return current; };
        chains->onSelectChannel = [this] (int c) { if (c != current) selectChannel (c); };
        chains->onAutoChainsChanged = [this] (bool on) { if (onAutoChainsChanged) onAutoChainsChanged (on); };
        chains->onFactoryRoutingChanged = [this] (bool on) { if (onFactoryRoutingChanged) onFactoryRoutingChanged (on); };
        addChildComponent (*chains);
        chainsButton.setLabel ("Chains");
        chainsButton.setFlat (true);
        chainsButton.onClick = [this] { setMode (viewMode == Mode::chains ? Mode::strips : Mode::chains); };
        addAndMakeVisible (chainsButton);

        panelButton.setLabel ("Panel");
        panelButton.setFlat (true);
        panelButton.setClickingTogglesState (false);
        panelButton.onClick = [this] { setPanelVisible (! panelShown); };
        addAndMakeVisible (panelButton);

        current = studio.project().mixer.size() > 1 ? 1 : 0;
        selection = { current };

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
        // Signal chains and default buses (ADR-0093).
        m.addSectionHeader ("Signal chains");
        m.addItem (10, "Set up chains and buses for the whole song");
        m.addItem (11, "Default buses only (no effects)");
        m.addItem (12, "Load chains on new channels", true, studio.autoChainsOn());
        m.addItem (13, "Edit the signal chains file...");
        m.addItem (14, "Reload the signal chains file");
        if (studio.factoryRoutingOn() && studio.project().roleRules != model::RoleRules::catalog)
            m.addItem (15, "Try the new instrument roles on a copy...");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addChannelButton), [this] (int r)
        {
            auto& p = studio.project();
            if (r == 10 || r == 11)
            {
                model::chains::Options options;
                options.loadChains = r == 10;
                studio.setUpSignalChains (options);
                return;
            }
            if (r == 12)
            {
                studio.setAutoChains (! studio.autoChainsOn());
                if (onAutoChainsChanged)
                    onAutoChainsChanged (studio.autoChainsOn());
                studio.setMessage (studio.autoChainsOn() ? "New channels get their role's signal chain and default bus"
                                                         : "New channels stay empty; use Set up chains and buses when you want them");
                return;
            }
            if (r == 13)
            {
                const auto file = signalChains::ensureUserFile (studio.signalChainsFolder());
                file.revealToUser();
                studio.setMessage ("Your copy: " + file.getFullPathName() + ". Edit it, then choose Reload the signal chains file.");
                return;
            }
            if (r == 15)
            {
                // A song keeps the roles it was made with (ADR-0215), so this only ever makes a copy.
                const auto file = studio.file();
                if (! file.existsAsFile())
                {
                    studio.setMessage ("Save the song first, then try the new roles on a copy.");
                    return;
                }
                auto changes = studio.newRoleChanges();
                const auto count = changes.size();
                if (count > 12)
                {
                    changes.removeRange (12, count - 12);
                    changes.add ("and " + juce::String (count - 12) + " more");
                }
                const auto target = file.getSiblingFile (file.getFileNameWithoutExtension() + " (new roles)" + file.getFileExtension()).getNonexistentSibling();
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Try the new roles on a copy",
                    (count == 0 ? juce::String ("No channel changes role.") : changes.joinIntoString ("\n"))
                        + "\n\nThe copy is saved as " + target.getFileName() + ". Effects and routing stay the same, and this song is not changed.",
                    "Save the copy", "Cancel", nullptr,
                    juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MixerView> (this), target] (int ok)
                    {
                        if (ok != 1 || safe == nullptr)
                            return;
                        if (const auto saved = safe->studio.saveCopyWithNewRoles (target); ! saved.ok())
                            safe->studio.setMessage (juce::String::fromUTF8 (saved.message().c_str()));
                    }));
                return;
            }
            if (r == 14)
            {
                studio.reloadSignalChains();
                if (! signalChains::userFile (studio.signalChainsFolder()).existsAsFile())
                    studio.setMessage ("No file of your own yet: the built-in signal chains are in use");
                else if (studio.lastMessage().isEmpty() || ! studio.lastMessage().startsWith ("Your signal chains file has"))
                    studio.setMessage ("Signal chains reloaded: " + juce::String (studio.signalChains().chains.size()) + " chains");
                return;
            }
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

    void MixerView::showSnapshotsMenu()
    {
        const auto& song = studio.project();
        const bool full = song.mixSnapshots.size() >= model::Project::maxMixSnapshots;

        juce::PopupMenu m;
        m.addItem (full ? "Capture snapshot... (limit reached)" : "Capture snapshot...", ! full, false, [this]
        {
            const auto nextNum = static_cast<int> (studio.project().mixSnapshots.size()) + 1;
            auto* w = new juce::AlertWindow ("Capture mix snapshot", "Save current faders, pan, mutes, EQ, sends and effect bypass states:", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", "Mix " + juce::String (nextNum));
            w->addButton ("Capture", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MixerView> (this), w] (int result)
            {
                if (safe != nullptr && result == 1)
                    safe->studio.captureMixSnapshot (w->getTextEditorContents ("name"));
            }), true);
        });

        if (song.mixSnapshots.empty())
        {
            m.addSeparator();
            m.addItem ("No snapshots captured yet", false, false, [] {});
        }
        else
        {
            m.addSeparator();
            m.addSectionHeader ("Recall snapshot (A/B)");
            for (const auto& snap : song.mixSnapshots)
            {
                const auto id = snap.id;
                const auto label = juce::String::fromUTF8 (snap.name.c_str());
                m.addItem (label, [this, id] { studio.recallMixSnapshot (id); });
            }

            m.addSeparator();
            juce::PopupMenu manage;
            for (const auto& snap : song.mixSnapshots)
            {
                const auto id = snap.id;
                const auto label = juce::String::fromUTF8 (snap.name.c_str());
                juce::PopupMenu sub;
                sub.addItem ("Recall", [this, id] { studio.recallMixSnapshot (id); });
                sub.addItem ("Rename...", [this, id, label]
                {
                    auto* w = new juce::AlertWindow ("Rename mix snapshot", {}, juce::MessageBoxIconType::NoIcon);
                    w->addTextEditor ("name", label);
                    w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
                    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MixerView> (this), w, id] (int result)
                    {
                        if (safe != nullptr && result == 1)
                            safe->studio.renameMixSnapshot (id, w->getTextEditorContents ("name"));
                    }), true);
                });
                sub.addSeparator();
                sub.addItem ("Delete", [this, id] { studio.deleteMixSnapshot (id); });
                manage.addSubMenu (label, sub);
            }
            m.addSubMenu ("Manage snapshots", manage);
        }

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&snapshotsButton));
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
        const auto bus = makeEffectsBus (studio.project(), type, label);
        studio.changed();
        return bus;
    }

    MixerView::Strip* MixerView::stripFor (int channel) const
    {
        if (channel == 0)
            return master.get();
        for (const auto* r : { row.get(), leftRow.get(), rightRow.get() })
            if (auto* strip = r->find (channel))
                return strip;
        return nullptr;
    }

    void MixerView::selectChannel (int channel, bool adding)
    {
        const auto n = static_cast<int> (studio.project().mixer.size());
        if (channel < 0 || channel >= n)
            return;
        if (adding)
        {
            if (selection.count (channel) != 0 && selection.size() > 1)
            {
                selection.erase (channel);
                if (current == channel)
                    current = *selection.begin();
            }
            else
            {
                selection.insert (channel);
                current = channel;
            }
        }
        else
        {
            selection = { channel };
            current = channel;
        }
        panel->setChannel (current);
        for (const auto* r : { row.get(), leftRow.get(), rightRow.get() })
            const_cast<StripRow*> (r)->repaintStrips();
        master->repaint();
        if (stage != nullptr)
        {
            stage->resized();   // refreshes the buttons for the new channel
            stage->repaint();
        }
        if (frequency != nullptr)
        {
            frequency->resized();
            frequency->repaint();
        }
        if (chains != nullptr)
            chains->refresh();   // its buttons are about the selected channel
    }

    std::vector<int> MixerView::channelsToMove() const
    {
        if (selection.count (current) == 0)
            return { current };
        return { selection.begin(), selection.end() };
    }

    void MixerView::moveCurrent (int direction)
    {
        auto& song = studio.project();
        const auto channels = channelsToMove();
        if (! model::routing::canMoveChannels (song, channels, direction))
        {
            if (channels.size() > 1)
                studio.setMessage (direction < 0 ? "The selected channels are already at the left end" : "The selected channels are already at the right end");
            return;
        }
        studio.checkpoint();
        model::routing::moveChannels (song, channels, direction);
        // The selection follows the channels it named; the master stays where it is.
        std::set<int> moved;
        for (const auto c : channels)
            moved.insert (c > 0 ? c + direction : c);
        selection = std::move (moved);
        current += current > 0 ? direction : 0;
        studio.changed();
        panel->setChannel (current);
        const auto x = row->stripX (current);
        if (x >= 0)
            viewport.setViewPosition (std::clamp (x - viewport.getWidth() / 2, 0, std::max (0, row->getWidth() - viewport.getWidth())), 0);
    }

    void MixerView::renameCurrent()
    {
        if (auto* strip = stripFor (current); strip != nullptr && current > 0)
            strip->rename();
    }

    void MixerView::setPanelVisible (bool shown)
    {
        panelShown = shown;
        panelButton.setToggleState (shown, juce::dontSendNotification);
        resized();
    }

    bool MixerView::keyPressed (const juce::KeyPress& key)
    {
        if (studio.typingKey (key))   // the typing keyboard plays in every view (ADR-0072)
            return true;
        const auto action = studio.keyAction (keys::Scope::mixer, key);
        if (! action)
            return false;
        switch (*action)
        {
            case keys::Action::renameMixerChannel:    renameCurrent(); return true;
            case keys::Action::moveMixerChannelLeft:  moveCurrent (-1); return true;
            case keys::Action::moveMixerChannelRight: moveCurrent (1); return true;
            case keys::Action::selectAll:
            {
                const auto n = static_cast<int> (studio.project().mixer.size());
                selection.clear();
                for (int c = 0; c < n; ++c)
                    selection.insert (c);
                selectionChanged();
                master->repaint();
                studio.setMessage ("Every channel selected: faders and effects switches now move together");
                return true;
            }
            default: break;
        }
        return false;
    }

    void MixerView::rebuild()
    {
        // The selection may point past the end after channels were removed.
        const auto n = static_cast<int> (studio.project().mixer.size());
        for (auto it = selection.begin(); it != selection.end();)
            it = *it >= n ? selection.erase (it) : std::next (it);
        if (current >= n)
            current = n > 1 ? 1 : 0;
        if (selection.empty())
            selection = { current };

        const auto height = viewport.getHeight();
        leftRow->rebuild (height);
        rightRow->rebuild (height);
        row->rebuild (height);
        master->refresh();
        panel->setChannel (current);
        panel->refresh();
        layoutRows();
        // The middle row fills the viewport once the docked rows have taken their room.
        row->setSize (std::max (viewport.getMaximumVisibleWidth(), row->naturalWidth()), viewport.getMaximumVisibleHeight());
        leftRow->layout();
        rightRow->layout();
        if (chains != nullptr && chains->isShowing())
            chains->refresh();   // the selection may have moved above, after the view last looked
    }

    void MixerView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        g.setColour (colour::hairline);
        g.fillRect (master->getX() - space::sm, headerBarHeight, 1, getHeight() - headerBarHeight);
        if (viewMode != Mode::strips)
            return;
        if (leftRow->getWidth() > 0)
            g.fillRect (leftRow->getRight(), headerBarHeight, 1, getHeight() - headerBarHeight);
        if (rightRow->getWidth() > 0)
            g.fillRect (rightRow->getX() - 1, headerBarHeight, 1, getHeight() - headerBarHeight);
    }

    void MixerView::layoutRows()
    {
        auto r = getLocalBounds();
        r.removeFromTop (headerBarHeight);
        // The Stage and Frequency views need the width; their side columns replace the channel panel.
        const auto strips = viewMode == Mode::strips;
        panel->setVisible (panelShown && strips);
        if (panelShown && strips)
            panel->setBounds (r.removeFromRight (ChannelPanel::preferredWidth));
        master->setBounds (r.removeFromRight (size::stripWidth + 34).reduced (space::sm, space::sm));
        r.removeFromRight (space::sm);
        // Docked rows keep their strips in view; when they would leave the middle under two
        // strips wide, they give way (and scroll inside themselves is not offered: undock instead).
        const auto minMiddle = 2 * (size::stripWidth + 2);
        auto leftWidth = leftRow->naturalWidth(), rightWidth = rightRow->naturalWidth();
        const auto room = std::max (0, r.getWidth() - minMiddle);
        if (leftWidth + rightWidth > room)
        {
            const auto scale = static_cast<double> (room) / std::max (1, leftWidth + rightWidth);
            leftWidth = static_cast<int> (leftWidth * scale);
            rightWidth = static_cast<int> (rightWidth * scale);
        }
        stage->setBounds (r);
        stage->setVisible (viewMode == Mode::stage);
        frequency->setBounds (r);
        frequency->setVisible (viewMode == Mode::frequency);
        chains->setBounds (r);
        chains->setVisible (viewMode == Mode::chains);
        for (juce::Component* c : { static_cast<juce::Component*> (leftRow.get()), static_cast<juce::Component*> (rightRow.get()),
                                    static_cast<juce::Component*> (&viewport) })
            c->setVisible (strips);
        leftRow->setBounds (r.removeFromLeft (leftWidth).withHeight (r.getHeight()));
        rightRow->setBounds (r.removeFromRight (rightWidth));
        viewport.setBounds (r);
    }

    void MixerView::setMode (Mode m)
    {
        viewMode = m;
        stageButton.setToggleState (m == Mode::stage, juce::dontSendNotification);
        frequencyButton.setToggleState (m == Mode::frequency, juce::dontSendNotification);
        chainsButton.setToggleState (m == Mode::chains, juce::dontSendNotification);
        panelButton.setEnabled (m == Mode::strips);   // the modes' own side columns replace the channel panel
        layoutRows();
        repaint();
    }

    void MixerView::resized()
    {
        auto bar = getLocalBounds().removeFromTop (headerBarHeight).reduced (space::sm, 4);
        addChannelButton.setBounds (bar.removeFromRight (90));
        bar.removeFromRight (space::xs);
        panelButton.setBounds (bar.removeFromRight (78));
        panelButton.setToggleState (panelShown, juce::dontSendNotification);
        bar.removeFromRight (space::xs);
        stageButton.setBounds (bar.removeFromRight (80));
        bar.removeFromRight (space::xs);
        frequencyButton.setBounds (bar.removeFromRight (108));
        bar.removeFromRight (space::xs);
        controlRoomButton.setBounds (bar.removeFromRight (92));
        bar.removeFromRight (space::xs);
        snapshotsButton.setBounds (bar.removeFromRight (102));
        bar.removeFromRight (space::xs);
        chainsButton.setBounds (bar.removeFromRight (88));
        layoutRows();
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
        leftRow->repaintStrips();
        rightRow->repaintStrips();
    }

    void MixerView::timerCallback()
    {
        if (! isShowing())
            return;
        row->updateMeters();
        leftRow->updateMeters();
        rightRow->updateMeters();
        master->updateMeter();
    }

    void MixerView::openMasterLoudness()
    {
        if (master != nullptr && master->isShowing())
            LoudnessPanel::open (studio, *master, master->getLocalBounds().withHeight (juce::jmin (120, master->getHeight())));
    }
}
