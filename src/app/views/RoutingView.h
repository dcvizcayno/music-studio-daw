#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Where every mixer channel goes, in two forms (ADR-0044).

        Graph: one node per channel, the master and the extra device outputs. Output cables are
        solid, sends dashed with their level, sidechain keys dotted. Drag from a jack to patch,
        drag a cable to re-plug it, drop on empty space to make a bus. Nodes can be moved and
        their places are saved with the song.

        Matrix: one row per channel, its output as a choice of columns and its sends as levels.

        Every edit goes through model::routing, so the mixer, this view and the co-producer
        refuse the same loops. */
    class RoutingView final : public juce::Component,
                              private Studio::Listener,
                              private juce::Timer
    {
    public:
        explicit RoutingView (Studio&);
        ~RoutingView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void visibilityChanged() override;

        /** Graph (false) or matrix (true). */
        void setMatrixMode (bool matrix);
        /** Places every node automatically again (clears saved positions) and zooms to fit. */
        void autoLayout();
        /** Runs one UI refresh immediately (headless screenshots). */
        void tick() { timerCallback(); }

        /** Asked to show a channel's strip in the mixer. */
        std::function<void (int channel)> onShowInMixer;

    private:
        class Graph;
        class Matrix;

        void projectChanged() override;
        void timerCallback() override;

        Studio& studio;
        std::unique_ptr<Graph> graph;
        std::unique_ptr<Matrix> matrix;
        juce::Viewport matrixViewport;
        ui::Segmented modeSwitch { { { "Graph", ui::icons::routing(), "Nodes and cables: drag from a jack to patch" },
                                     { "Matrix", ui::icons::steps(), "Every output and send as a grid" } } };
        ui::IconButton layoutButton { "Arrange the nodes automatically", ui::icons::arrange() };
        ui::IconButton fitButton { "Zoom to fit every node", ui::icons::search() };
        ui::IconButton busButton { "Add a bus", ui::icons::plus() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RoutingView)
    };
}
