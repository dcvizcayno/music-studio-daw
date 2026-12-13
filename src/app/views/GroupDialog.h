#pragma once

#include "ViewUtils.h"

#include <ms/model/TrackGroups.h>

#include <array>
#include <vector>

namespace ms::app
{
    /** Ctrl+G (ADR-0090): asks what a new track group does (sum to a bus, link controls, link
        edits, fold under a header) and its name, then groups the tracks as one undo step. */
    class GroupDialog final : public juce::Component
    {
    public:
        GroupDialog (Studio&, std::vector<model::Id> tracks);

        /** Opens the dialog in a modal window. Fewer than two tracks shows why instead. */
        static void show (Studio&, std::vector<model::Id> tracks);

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        [[nodiscard]] model::groups::Options currentOptions() const;
        /** Groups with the current options and closes the window. */
        core::Result confirm();

    private:
        void close();

        Studio& studio;
        std::vector<model::Id> tracks;
        juce::TextEditor name;
        std::array<ui::PillToggle, 4> parts { ui::PillToggle { "Sum to a group bus", ui::colour::accent },
                                              ui::PillToggle { "Link controls", ui::colour::accent },
                                              ui::PillToggle { "Link edits", ui::colour::accent },
                                              ui::PillToggle { "Fold under a header", ui::colour::accent } };
        ui::IconButton groupButton { "Group", ui::icons::plus() };
        ui::IconButton cancelButton { "Cancel", ui::icons::stop() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GroupDialog)
    };
}
