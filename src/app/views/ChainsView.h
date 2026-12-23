#pragma once

#include "ChainSwitchPanel.h"
#include "ViewUtils.h"

#include <ms/model/SignalChains.h>

namespace ms::app
{
    /** Signal chains (ADR-0093): a mode of the mixer, like Stage and Frequency. A list of the roles
        that have a starting chain; the picked one's inserts in order, its bus, pan, level and
        sends; the four default buses with how many channels feed each and the switch that loads
        chains on new channels; and what the selected mixer channel is taken for. The picked chain's
        inserts can be added, moved, switched and removed here, or taken from the selected channel
        (ADR-0099); every edit is saved to the user's signal chains file at once. */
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
        /** Selects a mixer channel: a changed channel keeps the selection when its number changes. */
        std::function<void (int)> onSelectChannel;
        /** The switch changed, to save it. */
        std::function<void (bool)> onAutoChainsChanged;

        /** "New factory routing" was switched on or off (ADR-0215), to save it. */
        std::function<void (bool)> onFactoryRoutingChanged;
        /** Opens the panel that changes the selected channel's chain, over the rest of the view. */
        void openSwitchPanel();
        void closeSwitchPanel();
        [[nodiscard]] ChainSwitchPanel& switchPanel() noexcept { return panel; }

        /** Picks a role in the list by its id ("leadVocal"); for screenshots and tests. */
        void showRole (const std::string& roleId);

        // Editing the picked chain (ADR-0099). Each saves the user's file and returns the status line.
        juce::String addStep (const std::string& effectId);
        juce::String moveStep (int index, int delta);
        juce::String toggleStep (int index);
        juce::String removeStep (int index);
        juce::String takeFromChannel (int channel);
        /** Brings the buttons and the panel up to date with the song and the selected channel. */
        void refresh();

    private:
        void projectChanged() override;
        void selectionChanged() override;
        [[nodiscard]] juce::Rectangle<int> listArea() const;
        [[nodiscard]] const model::chains::Chain* picked() const;
        void paintList (juce::Graphics&, juce::Rectangle<int>);
        void paintChain (juce::Graphics&, juce::Rectangle<int>);
        void paintBuses (juce::Graphics&, juce::Rectangle<int>);
        void paintChannel (juce::Graphics&, juce::Rectangle<int>);
        juce::String editPicked (const std::function<bool (model::chains::Chain&)>&, const juce::String& done);
        void showStepMenu (int index);
        void showAddMenu();

        Studio& studio;
        int pickedIndex = 0;
        int firstRow = 0;   ///< the list scrolls by whole rows
        juce::Rectangle<int> busesCard, channelCard;
        std::vector<juce::Rectangle<int>> insertCards;   ///< where each insert of the picked chain was drawn
        ChainSwitchPanel panel;
        ui::PillToggle factoryToggle { "New factory routing", ui::colour::accent };
        juce::TextButton switchButton { "Change its chain..." };
        ui::PillToggle autoToggle { "Load on new channels", ui::colour::accent };
        juce::TextButton setUpButton { "Set up the song now" }, busesOnlyButton { "Buses only" },
                         editButton { "Edit the chains file..." }, reloadButton { "Reload" }, thisChannelButton { "Load on this channel" },
                         addStepButton { "+ Add effect" }, takeButton { "Take from this channel" };

        static constexpr int listWidth = 220, rowHeight = 28;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChainsView)
    };
}
