#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** The take editor: the selected track's takes as lanes over their range, with the
        comp on top. Drag across a take (swipe) to play that take there; double-click a
        take's name to use it everywhere. Loop or punch recordings fill it. */
    class TakesView final : public juce::Component,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        explicit TakesView (Studio&);
        ~TakesView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;

        /** Height of one take lane, also used by the comp lane. */
        static constexpr int laneHeight = 44;

    private:
        void projectChanged() override { refresh(); }
        void selectionChanged() override { refresh(); }
        void refresh();
        void timerCallback() override;
        void showTakeMenu (size_t takeIndex);
        void showGroupMenu();

        [[nodiscard]] model::Track* track() const;
        [[nodiscard]] model::TakeGroup* group() const;
        [[nodiscard]] juce::Rectangle<int> lanesArea() const;
        [[nodiscard]] juce::Rectangle<int> namesArea() const;
        [[nodiscard]] double xToBeat (float x) const;
        [[nodiscard]] float beatToX (double beat) const;
        /** -1 for the comp lane, otherwise the take index; -2 outside the lanes. */
        [[nodiscard]] int laneAt (int y) const;
        [[nodiscard]] juce::Colour takeColour (size_t index) const;
        void applyComp (double from, double to, size_t takeIndex);

        Studio& studio;
        Snap snap = Snap::beat;
        model::Id groupId = model::invalidId;
        juce::ComboBox snapBox, groupBox;
        juce::Label trackLabel;
        ui::IconButton flattenButton { "Keep the comp as ordinary clips and remove the takes", ui::icons::takes() };
        juce::String emptyText;

        int dragLane = -2;
        double dragFrom = 0.0, dragTo = 0.0;
        bool dragging = false;
        double lastPlayhead = -1.0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TakesView)
    };
}
