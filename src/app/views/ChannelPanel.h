#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** The mixer's channel panel (ADR-0069): the selected channel's own controls after its effect
        slots, as in FL Studio's mixer track properties. An effects switch, a 3-band EQ you drag on
        its curve, polarity, stereo separation, swapped sides, track delay with the automatic delay
        compensation it gets, where the strip docks, and saving or loading the channel's state. */
    class ChannelPanel final : public juce::Component
    {
    public:
        explicit ChannelPanel (Studio&);
        ~ChannelPanel() override;

        /** Shows a channel (0 = master). Refreshes from the song. */
        void setChannel (int channel);
        [[nodiscard]] int channel() const noexcept { return shown; }
        void refresh();

        void paint (juce::Graphics&) override;
        void resized() override;

        static constexpr int preferredWidth = 236;

        /** File > Save and Load channel state, also used by the strip menus. */
        static void saveState (Studio&, int channel, juce::Component& anchor);
        static void loadState (Studio&, int channel, juce::Component& anchor);

    private:
        class EqGraph;

        [[nodiscard]] model::MixerChannel* mixerChannel();
        template <typename Fn> void edit (Fn&&);
        [[nodiscard]] juce::String separationText (float) const;

        Studio& studio;
        int shown = 1;
        std::unique_ptr<EqGraph> eq;
        ui::PillToggle effectsButton { "Effects on", ui::colour::success };
        ui::Knob separation { -1.0, 1.0, 0.0, ui::colour::accent };
        ui::PillToggle swapButton { "Swap L/R", ui::colour::accent }, invertButton { "Invert", ui::colour::accent };
        ui::DragNumber delay { 0.0, model::MixerChannel::maxDelayMs, 0.1, 1 };
        ui::PillToggle dockLeft { "Left", ui::colour::accent }, dockMiddle { "Middle", ui::colour::accent }, dockRight { "Right", ui::colour::accent };
        ui::IconButton saveButton { "Save channel state: keeps this channel's effects, EQ and fader in a file", ui::icons::save() };
        ui::IconButton loadButton { "Load channel state: load a channel state from a file into this channel", ui::icons::folder() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChannelPanel)
    };
}
