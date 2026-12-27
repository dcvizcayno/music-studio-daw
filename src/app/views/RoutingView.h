#pragma once

#include "ViewUtils.h"
#include <ms/model/RoutingLayout.h>

#include <optional>
#include <string>

namespace ms::app
{
    namespace lanes { class LanesView; }

    /** Where every mixer channel goes, in three forms (ADR-0044, v5.1 Routing Workspace).

        Lanes: one lane per channel, left to right, with the shared return and the master
        docked below. Right-click anything to edit it, and drag a send's level. Which form is
        showing is not saved for it.

        Graph: one node per channel, movable Master and device output pairs in an Outputs Rack,
        optional role-family frames and collapsible manual visual groups. Output cables are solid,
        sends dashed with compact collision-avoiding level badges, sidechain keys dotted.
        Visual layout edits and their undo/redo never rebuild the audio playback snapshot.

        Matrix: one row per channel, its output as a choice of columns and its sends as levels,
        clipped to the visible viewport with O(1) reachability checks and zero idle repaints. */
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

        /** Graph (false) or matrix (true). Leaves Lanes. */
        void setMatrixMode (bool matrix);
        [[nodiscard]] bool isMatrixMode() const noexcept;
        /** Shows Lanes. Changes nothing in the song, its saved Graph or Matrix choice included. */
        void showLanes();
        [[nodiscard]] bool isLanesMode() const noexcept { return lanesMode; }

        /** Width-aware arrangement of unlocked nodes (layout-only history, zero engine rebuilds). */
        void autoLayout();
        /** Arranges unlocked nodes using available viewport width (optionally preserving manual pins). */
        void arrangeLayout (bool respectManualPins);
        /** One column per step of the signal, few crossings, shaped to the window. One undo step. */
        void tidyLayout();
        /** Resets saved node/rack coordinates, pins, locks and visual groups (visual-only undo step). */
        void resetLayoutConfirmed();

        /** Send level badge visibility mode (Auto / Always / On focus). */
        void setLabelMode (model::RoutingLabelMode mode);
        [[nodiscard]] model::RoutingLabelMode labelMode() const noexcept;

        /** Toggle automatic visual role-family grouping (never mutates MixerChannel::role). */
        void setGroupByRole (bool on);
        [[nodiscard]] bool isGroupByRole() const noexcept;

        /** Camera-only Fit actions (never rewrite node coordinates or push undo). */
        void fitAll();
        void fitSelection();
        void fitGroup (const std::string& groupId);
        [[nodiscard]] float currentZoom() const noexcept;

        /** Creates a manual visual group from the current channel selection (visual-only undo). */
        bool createVisualGroupFromSelection (const juce::String& name = {});
        bool toggleVisualGroupCollapsed (const std::string& groupId);
        bool collapseAllVisualGroups (bool collapsed);

        /** Maximize / Restore state reflected on the toolbar button. */
        void setMaximized (bool on);
        [[nodiscard]] bool isMaximized() const noexcept { return maximized; }

        /** Runs one UI refresh immediately (headless screenshots and benchmarks). */
        void tick() { timerCallback(); }
        /** Forces an immediate Graph or Matrix repaint pass (benchmarks / tests). */
        void refreshNow();

        /** Asked to show a channel's strip in the mixer. */
        std::function<void (int channel)> onShowInMixer;
        /** Asked to maximize or restore the Routing workspace in MainComponent. */
        std::function<void (bool maximize)> onToggleMaximize;

        // Focused test / QA inspection helpers (no production overhead)
        [[nodiscard]] lanes::LanesView& lanesView() noexcept { return *lanesPanel; }
        [[nodiscard]] int visibleSendBadgeCount() const;
        [[nodiscard]] juce::Rectangle<float> sendBadgeBounds (int fromChannel, int toChannel) const;
        [[nodiscard]] juce::Rectangle<float> nodeScreenBounds (int nodeId) const;
        [[nodiscard]] juce::Point<float> nodeWorldPosition (int nodeId) const;
        [[nodiscard]] juce::Rectangle<float> outputRackHeaderBounds() const;
        void setSelectedNodesForTest (const std::vector<int>& nodeIds);
        void dispatchWheelAt (juce::Point<float> graphLocalPos, float deltaY, float deltaX = 0.0f, juce::ModifierKeys mods = {});
        void dispatchMatrixWheelAt (int row, int sendTargetChannel, float deltaY, juce::ModifierKeys mods = {});
        void startAndCommitNodeMove (int nodeId, juce::Point<float> worldDelta);
        void startAndCommitRackMove (juce::Point<float> worldDelta);
        void simulateSendDrag (int fromChannel, int toChannel, float newLevel, bool finish = true);

    private:
        class Graph;
        class Matrix;

        void projectChanged() override;
        void routingLayoutChanged() override;
        void timerCallback() override;

        /** Three lanes, each a source and its path. Its own shape: Arrange beside it has the staggered bars. */
        [[nodiscard]] static juce::Path lanesIcon()
        {
            juce::Path p;
            for (const float y : { 3.0f, 10.0f, 17.0f })
            {
                p.addRoundedRectangle (2.0f, y, 4.0f, 4.0f, 1.0f);
                p.addRoundedRectangle (9.0f, y, 13.0f, 4.0f, 1.0f);
            }
            return p;
        }
        void setPanel (bool showLanesPanel, bool showMatrix);
        [[nodiscard]] bool refuseInLanes (const char* what);
        void syncToolbarState();
        void showArrangeMenu (juce::Component* target);
        void showLabelsMenu (juce::Component* target);
        void showFitMenu (juce::Component* target);
        void showOverflowMenu (juce::Component* target);
        void promptResetLayout();

        Studio& studio;
        std::unique_ptr<Graph> graph;
        std::unique_ptr<Matrix> matrix;
        juce::Viewport matrixViewport;
        std::unique_ptr<lanes::LanesView> lanesPanel;
        bool lanesMode = false;
        std::optional<juce::Point<int>> matrixScrollLeft;     ///< where Matrix was when Lanes replaced it
        bool maximized = false;
        int lastLoadedSongGen = -1;

        ui::Segmented modeSwitch { { { "Lanes", lanesIcon(), "One lane per channel, read left to right. Right-click anything to edit it" },
                                     { "Graph", ui::icons::routing(), "Nodes and cables: drag from a jack to patch" },
                                     { "Matrix", ui::icons::steps(), "Every output and send as a grid" } } };
        ui::IconButton roleGroupButton { "Group by role: group channels visually by role family", ui::icons::folder() };
        ui::IconButton layoutButton { "Arrange routing nodes", ui::icons::arrange() };
        ui::IconButton labelsButton { "Send level badge visibility (Auto / Always / On focus)", ui::icons::details() };
        ui::IconButton fitButton { "Zoom to fit nodes (camera only)", ui::icons::search() };
        ui::IconButton busButton { "Add a bus", ui::icons::plus() };
        ui::IconButton overflowButton { "More routing workspace tools", ui::icons::details() };
        ui::IconButton maximizeButton { "Full-size Routing: maximize or restore Routing workspace", ui::icons::range() };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RoutingView)
    };
}
