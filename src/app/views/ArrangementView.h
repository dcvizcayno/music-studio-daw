#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** The song timeline: ruler with loop range, track headers, and lanes holding
        pattern clips and audio clips. Clips are moved, resized, duplicated and deleted
        here; patterns and audio files are dropped in from the browser or the desktop. */
    class ArrangementView final : public juce::Component,
                                  public juce::DragAndDropTarget,
                                  public juce::FileDragAndDropTarget,
                                  private Studio::Listener,
                                  private juce::ScrollBar::Listener,
                                  private juce::Timer
    {
    public:
        explicit ArrangementView (Studio&);
        ~ArrangementView() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragMove (const SourceDetails&) override;
        void itemDragExit (const SourceDetails&) override;
        void itemDropped (const SourceDetails&) override;

        bool isInterestedInFileDrag (const juce::StringArray&) override;
        void fileDragMove (const juce::StringArray&, int x, int y) override;
        void fileDragExit (const juce::StringArray&) override;
        void filesDropped (const juce::StringArray&, int x, int y) override;

        /** Removes the selected clip (Delete key). */
        bool deleteSelection();
        /** Cuts the selected clip at the playhead, or every clip on the selected track there. */
        bool splitAtPlayhead();
        void zoomBy (double factor, double anchorBeat);
        void addTrack();
        /** Moves a track to another row as one undo step. */
        void moveTrack (model::Id trackId, int newIndex);
        /** Adds (or reveals) the automation lane for a control. Lanes sit below the tracks. */
        void addAutomationLane (model::AutomationTarget, int channel, model::Id effectId, std::string param);
        void showAutomationMenu();

        /** Double-clicking a pattern clip asks to show that pattern. */
        std::function<void (model::Id)> onOpenPattern;
        /** Double-clicking a comp piece (a clip built from takes) asks to show the take editor. */
        std::function<void()> onOpenTakes;
        /** Opens the audio editor on the selected audio clip. */
        std::function<void()> onOpenAudio;

    private:
        class Ruler;
        class Lanes;
        class Headers;
        class TrackHeader;
        class LaneHeader;

        void projectChanged() override;
        void selectionChanged() override;
        void transportChanged() override;
        void scrollBarMoved (juce::ScrollBar*, double) override;
        void timerCallback() override;
        void updateScrollBars();
        void dropAt (const juce::String& kind, const juce::String& payload, juce::Point<int> posInThis);

        [[nodiscard]] double beatToX (double beat) const noexcept { return (beat - viewStart) * pxPerBeat; }
        [[nodiscard]] double xToBeat (double x) const noexcept { return viewStart + x / pxPerBeat; }
        [[nodiscard]] int trackAtY (int yInLanes) const noexcept;
        /** Index into project().automation for an automation row, or -1. */
        [[nodiscard]] int laneAtY (int yInLanes) const noexcept;
        [[nodiscard]] int rowCount() const noexcept;
        [[nodiscard]] int laneRowY (int laneIndex) const noexcept;
        [[nodiscard]] double visibleBeats() const noexcept;
        [[nodiscard]] double songLengthForScrolling() const noexcept;

        Studio& studio;
        Snap snap = Snap::bar;
        bool splitTool = false;
        double pxPerBeat = 22.0;
        double viewStart = 0.0;
        int scrollY = 0;
        int dropHighlightTrack = -1;
        double dropHighlightBeat = -1.0;

        ui::IconButton addTrackButton { "Add track", ui::icons::plus() };
        ui::IconButton splitButton { "Split tool: click a clip to cut it (S cuts the selected clip at the playhead)", ui::icons::split() };
        ui::IconButton automationButton { "Automate a mixer control: volume, pan or an effect parameter", ui::icons::plus() };
        ui::IconButton zoomInButton { "Zoom in (Ctrl + wheel)", ui::icons::plus() };
        ui::IconButton zoomOutButton { "Zoom out (Ctrl + wheel)", ui::icons::minus() };
        ui::IconButton followButton { "Follow playhead", ui::icons::follow() };
        juce::ComboBox snapBox;

        std::unique_ptr<Ruler> ruler;
        std::unique_ptr<Headers> headers;
        std::unique_ptr<Lanes> lanes;
        juce::ScrollBar hScroll { false }, vScroll { true };

        double lastPlayheadX = -1.0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangementView)
    };
}
