#pragma once

#include "ViewUtils.h"

#include <ms/model/Stage.h>

namespace ms::app
{
    /** Stage (ADR-0079): the mix seen from the listener, as a half circle. Each channel that
        plays is a dot: left to right is its pan, front to back its depth (a little quieter, more
        Room bus, fewer highs further back). Drag a dot to move it; every move is one undo step
        of ordinary mixer settings. The side column shows the selected channel's numbers, places
        everything by role in one click and points out channels that crowd each other. Lives in
        the mixer, which keeps the master strip and channel panel beside it. */
    class StageView final : public juce::Component,
                            public juce::TooltipClient,
                            private Studio::Listener
    {
    public:
        explicit StageView (Studio&);
        ~StageView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        juce::String getTooltip() override;

        /** The selected channel (the mixer's current one). */
        std::function<int()> currentChannel;
        std::function<void (int channel)> onSelect;

        /** Where a placement is drawn, and the placement under a point (clamped to the stage). */
        [[nodiscard]] juce::Point<float> pointFor (model::stage::Placement) const;
        [[nodiscard]] model::stage::Placement placementAt (juce::Point<float>) const;

    private:
        void projectChanged() override { repaint(); }
        void selectionChanged() override { refreshButtons(); repaint(); }
        void refreshButtons();
        [[nodiscard]] int channelAt (juce::Point<float>) const;
        [[nodiscard]] juce::Colour channelColour (int channel) const;
        [[nodiscard]] juce::Rectangle<float> stageArea() const;
        void paintSide (juce::Graphics&, juce::Rectangle<int>);

        Studio& studio;
        juce::TextButton placeAllButton { "Place all by role" }, suggestButton { "Suggest" }, resetButton { "Front centre" },
                         templatesButton { "Stage templates" };
        void showTemplatesMenu();
        void applyTemplate (const model::stage::Template&);
        void saveTemplateAs();
        [[nodiscard]] juce::File templatesFolder() const;
        int dragging = -1, hover = -1;
        bool moved = false;
        model::Project dragStart;

        static constexpr int sideWidth = 230;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StageView)
    };
}
