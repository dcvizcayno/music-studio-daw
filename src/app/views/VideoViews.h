#pragma once

#include "ViewUtils.h"
#include "../Video.h"

namespace ms::app
{
    /** The video lane above the arrangement's tracks (ADR-0051): the file's name on the
        left and thumbnails that follow the timeline. Right-click for replace, remove,
        start and visibility. */
    class VideoLane final : public juce::Component, private Studio::Listener
    {
    public:
        static constexpr int laneHeight = 56;

        /** `beatToX` maps a beat to x inside the timeline part (right of the header). */
        VideoLane (Studio&, std::function<double (double)> beatToX, std::function<double (double)> xToBeat);
        ~VideoLane() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;

        std::function<void()> onReplace;
        std::function<void()> onTogglePlayer;

    private:
        void projectChanged() override;
        void syncThumbnails();

        Studio& studio;
        std::function<double (double)> beatToX, xToBeat;
        video::Thumbnails thumbnails;
    };

    /** The picture: the frame at the playhead, letterboxed, with timecode. Stopped, it
        shows the exact frame; playing, it streams frames in time with the transport. */
    class VideoPlayerView final : public juce::Component, private juce::Timer
    {
    public:
        explicit VideoPlayerView (Studio&);
        ~VideoPlayerView() override;

        void paint (juce::Graphics&) override;

    private:
        void timerCallback() override;
        void requestStill (double videoSeconds);

        Studio& studio;
        juce::Image current;
        juce::String status;          // shown instead of a picture
        double shownTime = -1.0e9;    // video time of `current`
        std::unique_ptr<video::FrameStream> stream;
        juce::String streamFile;

        // Stills are grabbed on a worker; only the newest request counts.
        juce::ThreadPool stills { 1 };
        std::shared_ptr<std::atomic<double>> latestStill = std::make_shared<std::atomic<double>> (-1.0e9);
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
        juce::String stillFile;
    };

    /** A floating, resizable window holding the player; it keeps the video's aspect ratio. */
    class VideoPlayerWindow final : public juce::DocumentWindow
    {
    public:
        VideoPlayerWindow (Studio&, std::function<void()> onClose);
        void closeButtonPressed() override;
        /** Sets the size limits to the video's shape. */
        void fitToVideo();

    private:
        Studio& studio;
        std::function<void()> closed;
        juce::ComponentBoundsConstrainer shape;
    };
}
