#include "VideoViews.h"

#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        /** A thumbnail spacing in video seconds that keeps tiles about `minSeconds` apart and
            stays fixed while scrolling (so the cache keeps working). */
        double tileStep (double minSeconds, double fps)
        {
            const auto frame = 1.0 / (fps > 0.0 ? fps : 25.0);
            for (const auto frames : { 1.0, 2.0, 3.0, 5.0, 10.0 })
                if (frames * frame >= minSeconds) return frames * frame;
            for (const auto s : { 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0 })
                if (s >= minSeconds) return s;
            return 3600.0;
        }

        juce::String lengthText (double seconds)
        {
            const auto s = static_cast<int> (std::round (seconds));
            return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
        }
    }

    // ------------------------------------------------------------------------- lane
    VideoLane::VideoLane (Studio& s, std::function<double (double)> b2x, std::function<double (double)> x2b)
        : studio (s), beatToX (std::move (b2x)), xToBeat (std::move (x2b))
    {
        thumbnails.onReady = [this] { repaint(); };
        studio.addListener (this);
        syncThumbnails();
    }

    VideoLane::~VideoLane()
    {
        studio.removeListener (this);
    }

    void VideoLane::projectChanged()
    {
        syncThumbnails();
        repaint();
    }

    void VideoLane::resized()
    {
        syncThumbnails();
    }

    void VideoLane::syncThumbnails()
    {
        const auto& v = studio.project().video;
        if (! v)
        {
            thumbnails.clear();
            return;
        }
        const auto aspect = v->height > 0 ? static_cast<double> (v->width) / v->height : 16.0 / 9.0;
        thumbnails.setFile (video::findTools(), juce::File (juce::String::fromUTF8 (v->file.c_str())), laneHeight - 10, aspect);
    }

    void VideoLane::paint (juce::Graphics& g)
    {
        const auto& song = studio.project();
        g.fillAll (colour::panel);
        g.setColour (colour::hairline);
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
        g.fillRect (size::trackHeaderWidth - 1, 0, 1, getHeight());
        if (! song.video)
            return;
        const auto& v = *song.video;
        const juce::File file (juce::String::fromUTF8 (v.file.c_str()));

        // Header
        auto header = juce::Rectangle<int> (0, 0, size::trackHeaderWidth - 1, getHeight()).reduced (space::md, space::sm);
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption, Weight::medium));
        g.drawText ("VIDEO", header.removeFromTop (14), juce::Justification::centredLeft);
        g.setColour (file.existsAsFile() ? colour::text : colour::warning);
        g.setFont (font (type::label, Weight::medium));
        g.drawText (file.getFileName(), header.removeFromTop (16), juce::Justification::centredLeft, true);
        g.setColour (colour::textDim);
        g.setFont (monoFont (type::caption));
        g.drawText (file.existsAsFile() ? juce::String (v.width) + "x" + juce::String (v.height) + "  " + juce::String (v.fps, 2) + " fps  "
                                              + lengthText (v.durationSeconds)
                                        : juce::String ("File missing"),
                    header, juce::Justification::centredLeft, true);

        // Timeline part
        const auto left = size::trackHeaderWidth;
        const auto width = getWidth() - left;
        g.reduceClipRegion (left, 0, width, getHeight());
        const auto xOf = [&] (double songSeconds) { return left + beatToX (song.beatAt (songSeconds)); };
        const auto x0 = xOf (v.startSeconds);
        const auto x1 = xOf (v.startSeconds + v.durationSeconds);
        const auto top = 5.0f, h = static_cast<float> (getHeight() - 10);
        if (x1 < left || x0 > getWidth())
            return;
        g.setColour (colour::raised);
        g.fillRoundedRectangle (static_cast<float> (x0), top, static_cast<float> (x1 - x0), h, size::radiusSmall);
        if (! file.existsAsFile() || ! video::findTools().found())
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText (file.existsAsFile() ? "Thumbnails need FFmpeg. " + video::installHint() : "The video file is missing. Right-click to replace it.",
                        juce::Rectangle<double> (std::max (x0, static_cast<double> (left)) + 8.0, top, 900.0, h).toNearestInt(),
                        juce::Justification::centredLeft, true);
            return;
        }

        // Tiles on a fixed video-time grid: each shows the frame at its left edge.
        const auto aspect = v.height > 0 ? static_cast<double> (v.width) / v.height : 16.0 / 9.0;
        const auto thumbWidth = h * aspect;
        const auto secondsAtX = [&] (double x) { return song.secondsAt (xToBeat (x - left)); };
        const auto perPixel = std::max (1.0e-6, (secondsAtX (left + 200.0) - secondsAtX (left)) / 200.0);
        const auto step = tileStep (thumbWidth * perPixel, v.fps);
        const auto from = std::max (0.0, secondsAtX (left) - v.startSeconds);
        const auto to = std::min (v.durationSeconds, secondsAtX (getWidth()) - v.startSeconds);
        int drawn = 0;
        for (auto k = static_cast<long> (std::floor (from / step)); k * step < to && drawn < 400; ++k, ++drawn)
        {
            const auto t = static_cast<double> (k) * step;
            const auto tx0 = xOf (v.startSeconds + t);
            const auto tx1 = std::min (xOf (v.startSeconds + t + step), x1);
            const auto tile = juce::Rectangle<double> (tx0, top, std::max (1.0, tx1 - tx0), h).toFloat();
            if (const auto image = thumbnails.get (t); image.isValid() && image.getWidth() > 2)
            {
                juce::Graphics::ScopedSaveState state (g);
                g.reduceClipRegion (tile.toNearestInt());
                g.drawImage (image, juce::Rectangle<float> (tile.getX(), top, static_cast<float> (thumbWidth), h),
                             juce::RectanglePlacement::xLeft | juce::RectanglePlacement::yMid | juce::RectanglePlacement::onlyReduceInSize);
            }
            else
            {
                g.setColour (colour::control);
                g.fillRect (tile.reduced (0.5f, 0.0f));
            }
            g.setColour (colour::hairline);
            g.fillRect (tile.getX(), top, 1.0f, h);
        }
        g.setColour (colour::line);
        g.drawRoundedRectangle (static_cast<float> (x0) + 0.5f, top + 0.5f, static_cast<float> (x1 - x0) - 1.0f, h - 1.0f, size::radiusSmall, 1.0f);
    }

    void VideoLane::mouseDown (const juce::MouseEvent& e)
    {
        const auto& v = studio.project().video;
        if (! v)
            return;
        if (! e.mods.isPopupMenu() && e.getNumberOfClicks() < 2)
            return;
        if (e.getNumberOfClicks() >= 2 && ! e.mods.isPopupMenu())
        {
            if (onTogglePlayer && ! v->playerShown) onTogglePlayer();
            return;
        }
        juce::PopupMenu menu;
        menu.addItem ("Replace video...", [this] { if (onReplace) onReplace(); });
        menu.addItem ("Remove video", [this] { studio.removeVideo(); });
        menu.addSeparator();
        menu.addItem ("Start the video at the playhead", [this] { studio.setVideoStart (studio.project().secondsAt (studio.playhead())); });
        menu.addItem ("Start the video at the song start", v->startSeconds != 0.0, false, [this] { studio.setVideoStart (0.0); });
        menu.addSeparator();
        menu.addItem (v->playerShown ? "Hide video player" : "Show video player", [this] { if (onTogglePlayer) onTogglePlayer(); });
        menu.addItem ("Hide video lane", [this]
        {
            if (const auto& now = studio.project().video)
                studio.setVideoShown (false, now->playerShown);
        });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
    }

    // ------------------------------------------------------------------------- player
    VideoPlayerView::VideoPlayerView (Studio& s) : studio (s)
    {
        setOpaque (true);
        startTimerHz (30);
    }

    VideoPlayerView::~VideoPlayerView()
    {
        alive->store (false);
        stopTimer();
        stream.reset();
        stills.removeAllJobs (true, 20000);
    }

    void VideoPlayerView::requestStill (double t)
    {
        const auto& v = studio.project().video;
        if (! v)
            return;
        latestStill->store (t);
        const auto tools = video::findTools();
        const juce::File file (juce::String::fromUTF8 (v->file.c_str()));
        const auto width = juce::jlimit (160, 1920, getWidth() * 2);
        stills.addJob ([tools, file, t, width, latest = latestStill, flag = alive, safe = juce::Component::SafePointer<VideoPlayerView> (this)]
        {
            if (latest->load() != t)
                return;   // the playhead moved on
            juce::String error;
            auto image = video::frameAt (tools, file, t, width, &error);
            juce::MessageManager::callAsync ([image, t, error, latest, flag, safe]
            {
                if (! flag->load() || safe == nullptr || latest->load() != t)
                    return;
                if (image.isValid())
                {
                    safe->current = image;
                    safe->shownTime = t;
                    safe->status.clear();
                }
                else
                {
                    safe->current = {};
                    safe->status = error;
                }
                safe->repaint();
            });
        });
    }

    void VideoPlayerView::timerCallback()
    {
        const auto& song = studio.project();
        const auto setStatus = [this] (const juce::String& text)
        {
            stream.reset();
            if (status != text || current.isValid())
            {
                status = text;
                current = {};
                shownTime = -1.0e9;
                latestStill->store (-1.0e9);
                repaint();
            }
        };
        if (! song.video)
            return setStatus ("No video. Use File > Import video...");
        const auto& v = *song.video;
        const juce::File file (juce::String::fromUTF8 (v.file.c_str()));
        if (! video::findTools().found())
            return setStatus ("Video needs FFmpeg. " + video::installHint());
        if (! file.existsAsFile())
            return setStatus ("The video file is missing: " + file.getFullPathName());

        const auto t = v.videoTimeAt (song.secondsAt (studio.playhead()));
        if (t < 0.0)
            return setStatus ("The video starts in " + juce::String (-t, 1) + " s");
        if (t >= v.durationSeconds)
            return setStatus ("The video has ended");

        const auto frame = 1.0 / std::max (1.0, v.fps);
        if (studio.isPlaying())
        {
            // A new stream after a seek, a loop jump or another file; otherwise keep reading.
            const auto expected = stream != nullptr ? stream->startTime() : 0.0;
            const bool jumped = stream == nullptr || streamFile != file.getFullPathName() || t < expected - frame
                                || std::abs (t - shownTime) > 1.0;
            if (jumped)
            {
                const auto w = juce::jlimit (160, 960, getWidth());
                const auto h = v.width > 0 ? static_cast<int> (std::round (w * static_cast<double> (v.height) / v.width)) : w * 9 / 16;
                stream = std::make_unique<video::FrameStream> (video::findTools(), file, t, w, h, std::min (v.fps, 30.0));
                streamFile = file.getFullPathName();
                shownTime = t;   // keep showing the last picture until the stream catches up
            }
            if (auto image = stream->frameFor (t); image.isValid())
            {
                current = image;
                shownTime = t;
                status.clear();
                repaint();
            }
            return;
        }

        stream.reset();
        if (std::abs (t - latestStill->load()) >= frame * 0.5 || stillFile != file.getFullPathName())
        {
            stillFile = file.getFullPathName();
            requestStill (std::floor (t / frame + 1.0e-6) * frame);   // the frame showing at t
        }
    }

    void VideoPlayerView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
        const auto& v = studio.project().video;
        if (current.isValid())
            g.drawImage (current, getLocalBounds().toFloat(), juce::RectanglePlacement::centred);
        else
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::body));
            g.drawFittedText (status, getLocalBounds().reduced (space::lg), juce::Justification::centred, 3);
        }
        if (v && current.isValid())
        {
            const auto t = v->videoTimeAt (studio.project().secondsAt (studio.playhead()));
            const auto frameNumber = static_cast<int> (std::floor (std::max (0.0, t) * std::max (1.0, v->fps) + 1.0e-6));
            const auto text = video::timecode (t, v->fps) + "   frame " + juce::String (frameNumber);
            auto bar = getLocalBounds().removeFromBottom (24);
            g.setColour (colour::panel.withAlpha (0.8f));
            g.fillRect (bar);
            g.setColour (colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (text, bar.reduced (space::sm, 0), juce::Justification::centredLeft);
        }
    }

    // ------------------------------------------------------------------------- window
    VideoPlayerWindow::VideoPlayerWindow (Studio& s, std::function<void()> onClose)
        : juce::DocumentWindow ("Video", colour::panel, juce::DocumentWindow::closeButton), studio (s), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new VideoPlayerView (studio), false);
        setResizable (true, false);
        fitToVideo();
        setVisible (true);
    }

    void VideoPlayerWindow::fitToVideo()
    {
        const auto& v = studio.project().video;
        const auto aspect = v && v->height > 0 ? static_cast<double> (v->width) / v->height : 16.0 / 9.0;
        shape.setFixedAspectRatio (aspect);
        shape.setSizeLimits (200, static_cast<int> (200 / aspect), 3840, 2160);
        setConstrainer (&shape);
        const auto width = isOnDesktop() && getWidth() >= 200 ? getWidth() : 480;
        if (! isOnDesktop())
            centreWithSize (width, static_cast<int> (std::round (width / aspect)));
        else
            setSize (width, static_cast<int> (std::round (width / aspect)));
    }

    void VideoPlayerWindow::closeButtonPressed()
    {
        if (closed) closed();
    }
}
