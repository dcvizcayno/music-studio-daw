#pragma once

#include "ViewUtils.h"

#include <ms/model/SignalChains.h>

namespace ms::app
{
    /** Signal chains (ADR-0093): a mode of the mixer, like Stage and Frequency. A list of the roles
        that have a starting chain; the picked one's inserts in order, its bus, pan, level and
        sends; the four default buses with how many channels feed each and the switch that loads
        chains on new channels; and what the selected mixer channel is taken for. Chains are edited
        in the signal chains file (the Edit file button), not here. */
    class ChainsView final : public juce::Component,
                             private Studio::Listener
    {
    public:
        explicit ChainsView (Studio&);
        ~ChainsView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void visibilityChanged() override;

        /** The selected mixer channel (the mixer's current one). */
        std::function<int()> currentChannel;
        /** The switch changed, to save it. */
        std::function<void (bool)> onAutoChainsChanged;

        /** Picks a role in the list by its id ("leadVocal"); for screenshots and tests. */
        void showRole (const std::string& roleId);

    private:
        void projectChanged() override;
        void selectionChanged() override;
        void refresh();
        [[nodiscard]] juce::Rectangle<int> listArea() const;
        [[nodiscard]] const model::chains::Chain* picked() const;
        void paintList (juce::Graphics&, juce::Rectangle<int>);
        void paintChain (juce::Graphics&, juce::Rectangle<int>);
        void paintBuses (juce::Graphics&, juce::Rectangle<int>);
        void paintChannel (juce::Graphics&, juce::Rectangle<int>);

        Studio& studio;
        int pickedIndex = 0;
        int firstRow = 0;   ///< the list scrolls by whole rows
        juce::Rectangle<int> busesCard, channelCard;
        ui::PillToggle autoToggle { "Load on new channels", ui::colour::accent };
        juce::TextButton setUpButton { "Set up the song now" }, busesOnlyButton { "Buses only" },
                         editButton { "Edit the chains file..." }, reloadButton { "Reload" }, thisChannelButton { "Load on this channel" };

        static constexpr int listWidth = 220, rowHeight = 28;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChainsView)
    };
}
