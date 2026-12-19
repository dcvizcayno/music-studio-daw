#include "FloatingStrip.h"
#include "EffectEditor.h"
#include "EffectPicker.h"

#include <ms/dsp/Effects.h>
#include <ms/model/TrackGroups.h>

#include <map>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr double minDb = -60.0, maxDb = 6.0;
        constexpr int rowHeight = 22, rowGap = 2, pad = 10;

        double gainToDb (float gain) { return gain <= 0.001f ? minDb : juce::jlimit (minDb, maxDb, static_cast<double> (juce::Decibels::gainToDecibels (gain))); }
        float dbToGain (double db) { return db <= minDb + 0.01 ? 0.0f : juce::Decibels::decibelsToGain (static_cast<float> (db)); }

        juce::String effectName (const model::Effect& e)
        {
            if (e.isPlugin())
                return juce::File (juce::String::fromUTF8 (e.pluginPath.c_str())).getFileNameWithoutExtension();
            if (const auto* retired = model::retiredNativeEffectDisplayName (e.type))
                return juce::String (retired);
            if (const auto t = dsp::effectTypeFromString (e.type))
                return dsp::displayName (*t);
            return juce::String::fromUTF8 (e.type.c_str());
        }

        juce::String channelName (const model::Project& song, int c)
        {
            if (c <= 0)
                return "Master";
            if (c >= static_cast<int> (song.mixer.size()))
                return {};
            const auto n = juce::String::fromUTF8 (song.mixer[static_cast<size_t> (c)].name.c_str());
            return n.isNotEmpty() ? n : "Channel " + juce::String (c);
        }

        /** The window around a strip: it stays above the app while pinned. */
        class StripWindow final : public juce::DocumentWindow
        {
        public:
            StripWindow (const juce::String& title, std::unique_ptr<FloatingStrip> strip)
                : juce::DocumentWindow (title, colour::panel, juce::DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                const auto h = strip->preferredHeight();
                setContentOwned (strip.release(), false);
                setResizable (true, false);
                setResizeLimits (FloatingStrip::width, 260, FloatingStrip::width * 2, 1000);
                setSize (FloatingStrip::width, h);
                setAlwaysOnTop (true);
            }

            void closeButtonPressed() override;
        };

        std::map<int, std::unique_ptr<StripWindow>>& windows()
        {
            static std::map<int, std::unique_ptr<StripWindow>> w;
            return w;
        }

        void StripWindow::closeButtonPressed()
        {
            auto& all = windows();
            for (auto it = all.begin(); it != all.end(); ++it)
                if (it->second.get() == this)
                {
                    // Deleting the window from inside its own callback is not safe: do it next.
                    auto owned = std::move (it->second);
                    all.erase (it);
                    owned->setVisible (false);
                    juce::MessageManager::callAsync ([w = std::shared_ptr<StripWindow> (owned.release())] {});
                    return;
                }
        }
    }

    // =================================================================================
    void FloatingStrip::show (Studio& studio, int channel)
    {
        if (channel < 0 || channel >= static_cast<int> (studio.project().mixer.size()))
            return;
        auto& all = windows();
        if (const auto it = all.find (channel); it != all.end())
        {
            it->second->setVisible (true);
            it->second->toFront (true);
            return;
        }
        const auto title = (channel == 0 ? juce::String ("Master") : "Ch " + juce::String (channel) + "  " + channelName (studio.project(), channel))
                           + "  (on top)";
        auto window = std::make_unique<StripWindow> (title, std::make_unique<FloatingStrip> (studio, channel));
        // Centre on the active monitor with a small cascade step so several strips stay readable.
        centreWindowOnActiveMonitor (*window, nullptr, static_cast<int> (all.size()));
        window->setVisible (true);
        window->toFront (true);
        all[channel] = std::move (window);
    }

    void FloatingStrip::closeAll()
    {
        windows().clear();
    }

    std::vector<int> FloatingStrip::openChannels()
    {
        std::vector<int> out;
        for (const auto& [ch, w] : windows())
            out.push_back (ch);
        return out;
    }

    FloatingStrip::FloatingStrip (Studio& s, int ch) : studio (s), channel (ch)
    {
        fader.setSliderStyle (juce::Slider::LinearVertical);
        fader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        fader.setRange (minDb, maxDb, 0.0);
        fader.setSkewFactorFromMidPoint (-12.0);
        fader.setDoubleClickReturnValue (true, 0.0);
        fader.setTooltip ("Volume (double-click for 0 dB)");
        fader.onDragStart = [this]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::volume, channel, model::invalidId, {}, true);
        };
        fader.onDragEnd = [this] { studio.automationGesture (model::AutomationTarget::volume, channel, model::invalidId, {}, false); };
        fader.onValueChange = [this]
        {
            if (auto* m = mixerChannel(); m != nullptr && ! refreshing)
            {
                const auto old = m->volume;
                m->volume = dbToGain (fader.getValue());
                (void) model::groups::moveLinkedVolume (studio.project(), channel, old, m->volume);   // linked group (ADR-0090)
                studio.changed();
            }
        };
        addAndMakeVisible (fader);

        pan.setTooltip ("Pan (double-click centres)");
        pan.onDragStart = [this]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::pan, channel, model::invalidId, {}, true);
        };
        pan.onDragEnd = [this] { studio.automationGesture (model::AutomationTarget::pan, channel, model::invalidId, {}, false); };
        pan.onValueChange = [this]
        {
            if (auto* m = mixerChannel(); m != nullptr && ! refreshing)
            {
                m->pan = static_cast<float> (pan.getValue());
                studio.changed();
            }
        };
        if (channel > 0)
            addAndMakeVisible (pan);

        muteButton.setTooltip ("Mute");
        muteButton.onClick = [this] { edit ([] (model::MixerChannel& m) { m.muted = ! m.muted; }); };
        soloButton.setTooltip ("Solo");
        soloButton.onClick = [this] { edit ([] (model::MixerChannel& m) { m.solo = ! m.solo; }); };
        if (channel > 0)
        {
            addAndMakeVisible (muteButton);
            addAndMakeVisible (soloButton);
        }

        pinButton.setTooltip ("Pinned: stays above the app. Off: behaves like any window");
        pinButton.setClickingTogglesState (true);
        pinButton.setToggleState (true, juce::dontSendNotification);
        pinButton.onClick = [this]
        {
            if (auto* w = findParentComponentOfClass<juce::DocumentWindow>())
                w->setAlwaysOnTop (pinButton.getToggleState());
        };
        addAndMakeVisible (pinButton);

        mixerButton.setFlat (true);
        mixerButton.onClick = [this] { if (onShowInMixer) onShowInMixer (channel); };
        addAndMakeVisible (mixerButton);

        addAndMakeVisible (meter);
        setSize (width, preferredHeight());
        studio.addListener (this);
        refresh();
        startTimerHz (20);
    }

    FloatingStrip::~FloatingStrip()
    {
        studio.removeListener (this);
    }

    model::MixerChannel* FloatingStrip::mixerChannel()
    {
        auto& mixer = studio.project().mixer;
        return channel >= 0 && channel < static_cast<int> (mixer.size()) ? &mixer[static_cast<size_t> (channel)] : nullptr;
    }

    template <typename Fn>
    void FloatingStrip::edit (Fn&& fn)
    {
        if (auto* m = mixerChannel())
        {
            studio.checkpoint();
            fn (*m);
            studio.changed();
        }
    }

    int FloatingStrip::preferredHeight() const
    {
        const auto& mixer = studio.project().mixer;
        if (channel >= static_cast<int> (mixer.size()))
            return 300;
        const auto& m = mixer[static_cast<size_t> (channel)];
        const auto fx = static_cast<int> (m.effects.size()) + 1;
        const auto sends = static_cast<int> (m.sends.size());
        return effectsTop() + 20 + fx * (rowHeight + rowGap) + (sends > 0 ? 28 + sends * (rowHeight + rowGap) : 0) + pad;
    }

    int FloatingStrip::sendsTop() const
    {
        const auto& mixer = studio.project().mixer;
        const auto fx = channel < static_cast<int> (mixer.size()) ? static_cast<int> (mixer[static_cast<size_t> (channel)].effects.size()) : 0;
        return effectsTop() + 20 + (fx + 1) * (rowHeight + rowGap) + 8;
    }

    juce::Rectangle<int> FloatingStrip::effectRow (int index) const
    {
        return { pad, effectsTop() + 20 + index * (rowHeight + rowGap), getWidth() - 2 * pad, rowHeight };
    }

    juce::Rectangle<int> FloatingStrip::sendRow (int index) const
    {
        return { pad, sendsTop() + 20 + index * (rowHeight + rowGap), getWidth() - 2 * pad, rowHeight };
    }

    void FloatingStrip::resized()
    {
        // Top block: fader and meter on the left, name, pan and switches on the right.
        auto top = juce::Rectangle<int> (pad, 36, getWidth() - 2 * pad, effectsTop() - 36 - 8);
        auto left = top.removeFromLeft (56);
        meter.setBounds (left.removeFromRight (12));
        left.removeFromRight (4);
        fader.setBounds (left);
        top.removeFromLeft (pad);
        auto row = top.removeFromTop (48);
        pan.setBounds (row.removeFromLeft (48));
        row.removeFromLeft (6);
        auto switches = row.withSizeKeepingCentre (row.getWidth(), 20);
        muteButton.setBounds (switches.removeFromLeft (30));
        switches.removeFromLeft (4);
        soloButton.setBounds (switches.removeFromLeft (30));
        top.removeFromTop (22);   // the level readout
        auto bottom = top.removeFromTop (22);
        pinButton.setBounds (bottom.removeFromLeft (44));
        bottom.removeFromLeft (6);
        mixerButton.setBounds (bottom.removeFromLeft (28));

        const auto* m = studio.project().mixer.size() > static_cast<size_t> (channel) ? &studio.project().mixer[static_cast<size_t> (channel)] : nullptr;
        const auto sends = m != nullptr ? m->sends.size() : 0;
        for (size_t i = 0; i < sendLevels.size() && i < sends; ++i)
            sendLevels[i]->setBounds (sendRow (static_cast<int> (i)).withTrimmedLeft (getWidth() / 2 - pad).reduced (0, 3));
    }

    void FloatingStrip::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const auto& song = studio.project();
        if (channel >= static_cast<int> (song.mixer.size()))
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            g.drawText ("This channel is gone", getLocalBounds(), juce::Justification::centred);
            return;
        }
        const auto& m = song.mixer[static_cast<size_t> (channel)];
        const auto part = partColour (song, channel, colour::accent);

        // Header: the part colour, the channel number and name.
        auto header = getLocalBounds().removeFromTop (30);
        g.setColour (part);
        g.fillRect (header.removeFromLeft (4));
        header.removeFromLeft (pad - 4);
        g.setColour (colour::textDim);
        g.setFont (monoFont (type::caption));
        g.drawText (channel == 0 ? juce::String ("M") : juce::String (channel), header.removeFromLeft (26), juce::Justification::centredLeft);
        g.setColour (colour::text);
        g.setFont (font (type::label, Weight::semibold));
        g.drawText (channelName (song, channel), header.withTrimmedRight (pad), juce::Justification::centredLeft, true);
        g.setColour (colour::hairline);
        g.fillRect (0, 30, getWidth(), 1);

        // Volume readout under the switches.
        g.setColour (colour::textDim);
        g.setFont (monoFont (type::caption));
        const auto db = gainToDb (m.volume);
        g.drawText (db <= minDb + 0.01 ? juce::String ("-inf dB") : juce::String (db, 1) + " dB",
                    juce::Rectangle<int> (pad + 56 + pad, 36 + 48 + 4, 100, 14), juce::Justification::centredLeft);

        // Effects: every slot, then "+ Effect".
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::semibold));
        g.drawText (juce::String ("EFFECTS") + (m.effectsOn ? "" : "  (switched off)"),
                    juce::Rectangle<int> (pad, effectsTop(), getWidth() - 2 * pad, 16), juce::Justification::centredLeft);
        const auto count = static_cast<int> (m.effects.size());
        for (int i = 0; i <= count && i < model::MixerChannel::maxEffects; ++i)
        {
            const auto slot = effectRow (i).toFloat();
            g.setColour (i < count ? colour::control : colour::canvas);
            g.fillRoundedRectangle (slot, size::radiusSmall);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (slot.reduced (0.5f), size::radiusSmall, 1.0f);
            if (i == count)
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText ("+ Effect", slot, juce::Justification::centred);
                continue;
            }
            const auto& e = m.effects[static_cast<size_t> (i)];
            const bool retired = e.isRetiredNative();
            const bool running = ! retired && ! e.bypassed && m.effectsOn;
            g.setColour (retired ? colour::warning : running ? colour::success : colour::textFaint);
            g.fillEllipse (slot.getX() + 6.0f, slot.getCentreY() - 3.0f, 6.0f, 6.0f);
            g.setColour (running ? colour::text : colour::textFaint);
            g.setFont (font (type::caption, Weight::medium));
            g.drawText (effectName (e), slot.withTrimmedLeft (18.0f).withTrimmedRight (6.0f), juce::Justification::centredLeft, true);
        }

        // Sends: target name, then a level slider.
        if (! m.sends.empty())
        {
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText ("SENDS", juce::Rectangle<int> (pad, sendsTop(), getWidth() - 2 * pad, 16), juce::Justification::centredLeft);
            for (size_t i = 0; i < m.sends.size(); ++i)
            {
                const auto r = sendRow (static_cast<int> (i));
                const auto& sd = m.sends[i];
                g.setColour (sd.muted ? colour::textFaint : colour::text);
                g.setFont (font (type::caption));
                g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92 ")) + channelName (song, sd.target) + (sd.preFader ? " (pre)" : ""),
                            r.withWidth (r.getWidth() / 2 - 4), juce::Justification::centredLeft, true);
            }
        }
    }

    void FloatingStrip::refresh()
    {
        const auto* m = mixerChannel();
        if (m == nullptr)
        {
            repaint();
            return;
        }
        const juce::ScopedValueSetter<bool> guard (refreshing, true);
        if (! fader.isMouseButtonDown())
            fader.setValue (gainToDb (m->volume), juce::dontSendNotification);
        if (! pan.isMouseButtonDown())
            pan.setValue (m->pan, juce::dontSendNotification);
        muteButton.setToggleState (m->muted, juce::dontSendNotification);
        soloButton.setToggleState (m->solo, juce::dontSendNotification);

        // One level slider per send.
        while (sendLevels.size() > m->sends.size())
            sendLevels.pop_back();
        while (sendLevels.size() < m->sends.size())
        {
            auto slider = std::make_unique<juce::Slider> (juce::Slider::LinearBar, juce::Slider::NoTextBox);
            const auto index = sendLevels.size();
            slider->setRange (minDb, static_cast<double> (model::Send::maxLevelDb), 0.0);
            slider->setSkewFactorFromMidPoint (-12.0);
            slider->setDoubleClickReturnValue (true, 0.0);
            slider->setTooltip ("Send level (double-click for 0 dB, right-click for more)");
            slider->onDragStart = [this] { studio.checkpoint(); };
            slider->onValueChange = [this, index]
            {
                auto* mc = mixerChannel();
                if (refreshing || mc == nullptr || index >= mc->sends.size())
                    return;
                mc->sends[index].level = dbToGain (sendLevels[index]->getValue());
                studio.changed();
            };
            addAndMakeVisible (*slider);
            sendLevels.push_back (std::move (slider));
        }
        for (size_t i = 0; i < sendLevels.size(); ++i)
            if (! sendLevels[i]->isMouseButtonDown())
                sendLevels[i]->setValue (gainToDb (m->sends[i].level), juce::dontSendNotification);

        // Grow or shrink the window with the effect and send lists.
        if (auto* w = findParentComponentOfClass<juce::DocumentWindow>(); w != nullptr && getHeight() < preferredHeight())
            w->setSize (w->getWidth(), w->getHeight() + preferredHeight() - getHeight());
        resized();
        repaint();
    }

    void FloatingStrip::projectChanged() { refresh(); }

    void FloatingStrip::timerCallback()
    {
        if (channel >= static_cast<int> (studio.project().mixer.size()))
            return;
        const auto peak = studio.player().readChannelPeak (channel);
        meter.setLevels (peak.left, peak.right);
        if (const auto v = studio.automatedValue (model::AutomationTarget::volume, channel); v && ! fader.isMouseButtonDown())
            fader.setValue (gainToDb (*v), juce::dontSendNotification);
    }

    void FloatingStrip::mouseDown (const juce::MouseEvent& e)
    {
        const auto* m = mixerChannel();
        if (m == nullptr)
            return;
        const auto count = static_cast<int> (m->effects.size());
        for (int i = 0; i <= count && i < model::MixerChannel::maxEffects; ++i)
        {
            if (! effectRow (i).contains (e.getPosition()))
                continue;
            if (i == count)
            {
                openEffectPicker();
                return;
            }
            if (e.mods.isPopupMenu())
                showEffectMenu (i);
            else if (e.x < effectRow (i).getX() + 18)   // the dot: bypass
                edit ([i] (model::MixerChannel& mc) { auto& fx = mc.effects[static_cast<size_t> (i)]; fx.bypassed = ! fx.bypassed; });
            return;
        }
        for (int i = 0; i < static_cast<int> (m->sends.size()); ++i)
            if (sendRow (i).contains (e.getPosition()) && e.mods.isPopupMenu())
                showSendMenu (i);
    }

    void FloatingStrip::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto* m = mixerChannel();
        if (m == nullptr)
            return;
        for (int i = 0; i < static_cast<int> (m->effects.size()); ++i)
            if (effectRow (i).contains (e.getPosition()) && e.x >= effectRow (i).getX() + 18)
            {
                EffectEditor::open (studio, m->effects[static_cast<size_t> (i)].id, *this);
                return;
            }
    }

    void FloatingStrip::showEffectMenu (int index)
    {
        const auto* m = mixerChannel();
        if (m == nullptr || index >= static_cast<int> (m->effects.size()))
            return;
        const auto& fx = m->effects[static_cast<size_t> (index)];
        const auto id = fx.id;
        const auto count = static_cast<int> (m->effects.size());
        juce::PopupMenu menu;
        if (fx.isRetiredNative())
        {
            menu.addItem ("Mr. Vocal Studio (legacy built-in, unavailable)", false, false, nullptr);
            menu.addItem ("Replace with effect or plugin...", [safe = juce::Component::SafePointer<FloatingStrip> (this), index, id]
            {
                if (safe == nullptr)
                    return;
                EffectPicker::open (*safe, safe->effectRow (index), [safe, id] (EffectPicker::Choice c)
                {
                    if (safe == nullptr)
                        return;
                    auto* mc = safe->mixerChannel();
                    if (mc == nullptr)
                        return;
                    auto it = std::find_if (mc->effects.begin(), mc->effects.end(), [id] (const model::Effect& x) { return x.id == id; });
                    if (it == mc->effects.end())
                        return;
                    if (! c.builtIn && c.pluginPath.isEmpty())
                    {
                        safe->studio.setMessage ("To replace with a plugin file, choose it in the mixer or browser.");
                        return;
                    }
                    safe->studio.checkpoint();
                    model::Effect replacement;
                    replacement.id = safe->studio.project().newId();
                    if (c.builtIn)
                    {
                        replacement.type = dsp::toString (*c.builtIn);
                        if (replacement.type == "mrAutoPitch")
                            replacement.params["followSongKey"] = 1.0f;
                    }
                    else
                    {
                        replacement.type = "plugin";
                        replacement.pluginPath = c.pluginPath.toStdString();
                    }
                    const auto nextId = replacement.id;
                    *it = std::move (replacement);
                    safe->studio.project().pruneAutomation();
                    safe->studio.changed();
                    if (c.builtIn)
                        EffectEditor::open (safe->studio, nextId, *safe);
                }, &safe->studio.pluginCatalog(), &safe->studio.pluginPolicy());
            });
        }
        else
        {
            menu.addItem (fx.isPlugin() ? "Show plugin window" : "Edit...", [this, id] { EffectEditor::open (studio, id, *this); });
        }
        menu.addItem (fx.bypassed ? "Turn on" : "Bypass", [this, index] { edit ([index] (model::MixerChannel& mc) { auto& f = mc.effects[static_cast<size_t> (index)]; f.bypassed = ! f.bypassed; }); });
        menu.addItem ("Move up", index > 0, false, [this, index] { edit ([index] (model::MixerChannel& mc) { std::swap (mc.effects[static_cast<size_t> (index)], mc.effects[static_cast<size_t> (index - 1)]); }); });
        menu.addItem ("Move down", index < count - 1, false, [this, index] { edit ([index] (model::MixerChannel& mc) { std::swap (mc.effects[static_cast<size_t> (index)], mc.effects[static_cast<size_t> (index + 1)]); }); });
        menu.addSeparator();
        menu.addItem ("Remove", [this, id]
        {
            if (mixerChannel() == nullptr)
                return;
            studio.checkpoint();
            auto& list = mixerChannel()->effects;
            list.erase (std::remove_if (list.begin(), list.end(), [id] (const model::Effect& x) { return x.id == id; }), list.end());
            studio.project().pruneAutomation();
            studio.changed();
        });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (effectRow (index))));
    }

    void FloatingStrip::showSendMenu (int index)
    {
        juce::PopupMenu menu;
        menu.addItem ("Level 0 dB", [this, index] { edit ([index] (model::MixerChannel& mc) { if (static_cast<size_t> (index) < mc.sends.size()) mc.sends[static_cast<size_t> (index)].level = 1.0f; }); });
        menu.addItem ("Level -6 dB", [this, index] { edit ([index] (model::MixerChannel& mc) { if (static_cast<size_t> (index) < mc.sends.size()) mc.sends[static_cast<size_t> (index)].level = dbToGain (-6.0); }); });
        menu.addItem ("Mute or unmute", [this, index] { edit ([index] (model::MixerChannel& mc) { if (static_cast<size_t> (index) < mc.sends.size()) mc.sends[static_cast<size_t> (index)].muted = ! mc.sends[static_cast<size_t> (index)].muted; }); });
        menu.addItem ("Pre-fader", [this, index] { edit ([index] (model::MixerChannel& mc) { if (static_cast<size_t> (index) < mc.sends.size()) mc.sends[static_cast<size_t> (index)].preFader = ! mc.sends[static_cast<size_t> (index)].preFader; }); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (sendRow (index))));
    }

    void FloatingStrip::openEffectPicker()
    {
        const auto* m = mixerChannel();
        if (m == nullptr)
            return;
        const auto count = static_cast<int> (m->effects.size());
        if (count >= model::MixerChannel::maxEffects)
        {
            studio.setMessage ("A channel holds up to " + juce::String (model::MixerChannel::maxEffects) + " effects.");
            return;
        }
        EffectPicker::open (*this, effectRow (count), [safe = juce::Component::SafePointer<FloatingStrip> (this)] (EffectPicker::Choice c)
        {
            if (safe == nullptr)
                return;
            auto& st = safe->studio;
            if (c.builtIn)
            {
                st.checkpoint();
                const auto id = st.project().addEffect (safe->channel, dsp::toString (*c.builtIn));
                st.changed();
                if (id != model::invalidId && safe != nullptr)
                    EffectEditor::open (st, id, *safe);
            }
            else if (c.pluginPath.isNotEmpty())
                st.setMessage (st.addPluginEffect (safe->channel, c.pluginPath).message);
            else
                st.setMessage ("To add a plugin file, drop it on the channel in the mixer or pick it in the browser");
        }, &studio.pluginCatalog(), &studio.pluginPolicy());
    }
}
