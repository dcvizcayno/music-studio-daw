#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Channel strips for every mixer channel and the master: effects (built-in or
        VST3 / CLAP / AU / LV2), sends, output routing to the master or a bus, pan, mute,
        solo, fader and meter. The master shows EBU R 128 loudness. */
    class MixerView final : public juce::Component,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        explicit MixerView (Studio&);
        ~MixerView() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Runs one UI refresh immediately (headless screenshots). */
        void tick() { timerCallback(); }
        void visibilityChanged() override { if (isShowing()) rebuild(); }

    private:
        class Strip;
        class StripRow;

        void projectChanged() override;
        void selectionChanged() override;
        void timerCallback() override;
        void rebuild();
        /** Adds an empty channel named "Bus N" for sends and routing. Returns it, or -1 if full. */
        /** "+ Channel": a new channel, a channel for each audio track, or remove the unused ones. */
        void showChannelMenu();
        int createBus();
        /** A bus with one built-in effect fully wet ("Reverb bus"). Returns it, or -1 if full. */
        int createEffectsBus (const std::string& type, const std::string& label);

        Studio& studio;
        std::unique_ptr<StripRow> row;
        std::unique_ptr<Strip> master;
        juce::Viewport viewport;
        ui::IconButton addChannelButton { "Channels: add one, give each audio track its own, or remove unused ones", ui::icons::plus() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerView)
    };
}
