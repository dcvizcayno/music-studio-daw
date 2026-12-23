#pragma once

#include "ViewUtils.h"

#include <ms/model/SignalChains.h>

#include <array>

namespace ms::app
{
    /** Changes the chain of one channel (ADR-0215): its instrument, role, preset and version, the
        channel before and after, and Apply or Cancel. Everything shown is worked out on a copy of
        the song, so nothing changes until Apply, which is one undo step. On a return the app made,
        it offers the versions of that return and names every channel that uses it. */
    class ChainSwitchPanel final : public juce::Component,
                                   private Studio::Listener
    {
    public:
        explicit ChainSwitchPanel (Studio&);
        ~ChainSwitchPanel() override;

        /** True when the panel has something to offer for this channel. */
        [[nodiscard]] static bool worksOn (const model::Project&, int channel);
        void open (int channel);
        [[nodiscard]] int channel() const noexcept { return target; }
        std::function<void()> onClose;
        /** The channel that was changed, which may have a new number (a return before it went). */
        std::function<void (int)> onApplied;

        /** The user's own chain for the role, from their chains file. */
        static constexpr const char* ownChain = "own";
        /** Picks as the menus do; for tests and screenshots. */
        void choose (const std::string& chainId, const std::string& variantId = {}, const std::string& choiceId = {});
        enum Part { both, chainOnly, routingOnly };
        void setPart (Part);
        void chooseKey (const std::string& roleId, int channel);
        [[nodiscard]] bool canApply() const { return applyButton.isEnabled(); }
        void apply() { if (applyButton.isEnabled()) doApply(); }   // what the Apply button does
        /** Everything the panel says, one line each. */
        [[nodiscard]] juce::String spokenText() const;

        void paint (juce::Graphics&) override;
        void lookAndFeelChanged() override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;
        void visibilityChanged() override { if (isVisible()) refresh(); }

    private:
        struct Line { juce::String text; int style = 0; };   // 0 plain, 1 heading, 2 faint, 3 changed
        class Body;

        void projectChanged() override { if (isVisible()) refresh(); }
        void fillPresets();
        void fillVersions();
        void refresh();
        void doApply();
        void close();
        [[nodiscard]] bool isReturn() const;
        [[nodiscard]] const model::chains::Chain* chain() const;
        [[nodiscard]] const std::vector<model::chains::Variant>* variants() const;
        [[nodiscard]] model::chains::Options options() const;
        [[nodiscard]] std::vector<Line> describe (const model::Project&, int channel) const;

        Studio& studio;
        int target = -1;
        std::string chainId, variantId, choiceId;
        Part part = both;
        std::map<std::string, int> keys;
        std::vector<std::string> presetIds;                 ///< by menu id - 1
        std::vector<std::string> keyRoles;
        std::vector<Line> before, after, notes;
        juce::String facts, status;

        juce::Label presetLabel, versionLabel, choiceLabel, partLabel;
        juce::ComboBox presetBox, versionBox, choiceBox;
        ui::Segmented partSwitch;
        std::array<juce::Label, 2> keyLabels;
        std::array<juce::ComboBox, 2> keyBoxes;
        juce::Viewport view;
        std::unique_ptr<Body> body;
        juce::TextButton applyButton { "Apply" }, cancelButton { "Cancel" };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChainSwitchPanel)
    };
}
