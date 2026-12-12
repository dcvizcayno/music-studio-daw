#pragma once

#include "ViewUtils.h"

#include <ms/model/Guides.h>

namespace ms::app
{
    /** Guides (ADR-0077): step-by-step workflows in a panel at the right of the window. The
        list shows every built-in guide with its progress; an open guide shows its steps. A
        step ticks itself when its check passes in the song, or by hand. "Show me" opens the
        view a step talks about and action buttons run app commands, as normal undoable
        edits. Nothing in a guide changes the song without a button press. */
    class GuidePanel final : public juce::Component,
                             private Studio::Listener
    {
    public:
        explicit GuidePanel (Studio&);
        ~GuidePanel() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Opens a guide by id (the list when it is unknown). */
        void openGuide (const std::string& id);
        void showList();
        [[nodiscard]] const std::string& openGuideId() const noexcept { return guideId; }
        /** Expands one step of the open guide (screenshots and tests). */
        void expandStep (int index);

        std::function<void (const std::string& view)> onShowMe;
        std::function<void (const std::string& action)> onAction;
        std::function<void()> onClose;

    private:
        class Content;
        class StepRow;
        class GuideCard;

        void projectChanged() override;
        void rebuild();
        [[nodiscard]] const model::guides::Guide* guide() const;

        Studio& studio;
        std::string guideId;
        int expanded = -1;   ///< the step shown open; -1 = the current (first not done) step
        ui::IconButton backButton { "All guides", ui::icons::guide() };
        ui::IconButton closeButton { "Close the guides", ui::icons::minus() };
        juce::Viewport viewport;
        std::unique_ptr<Content> content;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuidePanel)
    };
}
