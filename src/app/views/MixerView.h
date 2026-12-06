#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Channel strips (inserts, pan, mute, solo, fader, meter) for every mixer channel
        and the master. Insert slots host VST3 / CLAP / AU / LV2 effects. */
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

        Studio& studio;
        std::unique_ptr<StripRow> row;
        std::unique_ptr<Strip> master;
        juce::Viewport viewport;
        ui::IconButton addChannelButton { "Add mixer channel (for audio tracks)", ui::icons::plus() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerView)
    };
}
