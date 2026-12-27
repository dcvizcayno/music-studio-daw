#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Edits an automation clip's curve (ADR-0085). Opens as a call-out from the arrangement
        (double-click an automation clip, or its menu). Click empty space to add a point, drag a
        point to move it (Shift moves freely, otherwise beats snap to 1/16), double-click a point
        to remove it, right-click a point for its segment's shape. The curve's length is set in
        bars. Every clip that shares the curve follows; each gesture is one undo step. */
    class AutomationClipEditor final : public juce::Component, private Studio::Listener
    {
    public:
        AutomationClipEditor (Studio&, model::Id curveId, model::Id clipId);
        ~AutomationClipEditor() override;

        static void open (Studio&, juce::Component& anchor, juce::Rectangle<int> areaInAnchor, model::Id clipId);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;

    private:
        void projectChanged() override { repaint(); refreshLength(); }
        [[nodiscard]] const model::AutomationClip* curve() const;
        [[nodiscard]] model::AutomationClip* curve();
        [[nodiscard]] juce::Rectangle<float> plot() const;
        [[nodiscard]] juce::Point<float> toScreen (const model::AutomationPoint&) const;
        [[nodiscard]] double beatAtX (float x) const;
        [[nodiscard]] float valueAtY (float y) const;
        [[nodiscard]] int pointAt (juce::Point<float>) const;
        void refreshLength();
        void showPointMenu (int index);

        Studio& studio;
        model::Id curveId, clipId;
        int dragIndex = -1;
        int bendIndex = -1;       ///< segment whose tension is being dragged
        float bendStart = 0.0f;
        int hoverIndex = -1;
        bool dragged = false;
        juce::Label title;
        juce::ComboBox lengthBox;
    };
}
