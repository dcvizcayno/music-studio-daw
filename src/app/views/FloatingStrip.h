#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** "Mixer on top" (ADR-0087): one mixer channel in a small window that stays above the app,
        so its level, pan, mute, solo, every effect and its sends can be changed from Routing,
        the arrangement or any other view without switching to the mixer. Several can be open,
        one per channel. Edits go through Studio, so they undo like the mixer's. */
    class FloatingStrip final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        FloatingStrip (Studio&, int channel);
        ~FloatingStrip() override;

        /** Opens (or brings forward) the strip of `channel`. */
        static void show (Studio&, int channel);
        /** Closes every strip (when the song is replaced or the app quits). */
        static void closeAll();
        /** Channels whose strip is open, in no particular order. */
        [[nodiscard]] static std::vector<int> openChannels();

        /** Asked to show the channel in the mixer (the strip's "Mixer" button). */
        static inline std::function<void (int channel)> onShowInMixer;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;

        static constexpr int width = 232;
        [[nodiscard]] int preferredHeight() const;

        /** Runs one refresh now (headless screenshots). */
        void tick() { timerCallback(); }

    private:
        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::MixerChannel* mixerChannel();
        template <typename Fn> void edit (Fn&& fn);
        [[nodiscard]] juce::Rectangle<int> effectRow (int index) const;
        [[nodiscard]] juce::Rectangle<int> sendRow (int index) const;
        [[nodiscard]] int effectsTop() const { return 150; }
        [[nodiscard]] int sendsTop() const;
        void showEffectMenu (int index);
        void openEffectPicker();
        void showSendMenu (int index);

        Studio& studio;
        const int channel;
        juce::Slider fader;
        ui::Knob pan { -1.0, 1.0, 0.0 };
        ui::PillToggle muteButton { "M", ui::colour::mute };
        ui::PillToggle soloButton { "S", ui::colour::solo };
        ui::PillToggle pinButton { "Pin", ui::colour::accent };
        ui::IconButton mixerButton { "Show in the mixer", ui::icons::mixer() };
        ui::LevelMeter meter;
        std::vector<std::unique_ptr<juce::Slider>> sendLevels;
        bool refreshing = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FloatingStrip)
    };
}
