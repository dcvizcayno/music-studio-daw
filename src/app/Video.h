#pragma once

#include <juce_graphics/juce_graphics.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>

/** Video with the song (ADR-0051). Frames come from the FFmpeg command-line tools the user
    has installed (ffmpeg and ffprobe), run as separate programs: nothing is linked or shipped,
    and a file FFmpeg cannot read fails on its own without touching the audio. */
namespace ms::app::video
{
    /** File patterns the import dialog offers. */
    [[nodiscard]] juce::String importPatterns();

    struct Tools
    {
        juce::File ffmpeg, ffprobe;
        [[nodiscard]] bool found() const { return ffmpeg.existsAsFile() && ffprobe.existsAsFile(); }
    };

    /** Looks in `preferredFolder` (when given), the PATH and the usual install folders
        (Homebrew, /usr/local, /usr/bin, Program Files). The result is cached; `refresh` looks again. */
    [[nodiscard]] Tools findTools (const juce::String& preferredFolder = {}, bool refresh = false);

    /** How to install FFmpeg on this system, in one sentence. */
    [[nodiscard]] juce::String installHint();

    struct Info
    {
        bool hasVideo = false;
        double duration = 0.0;
        int width = 0, height = 0;
        double fps = 0.0;
        juce::String codec;
        juce::String error;   ///< empty when the file can be shown
    };

    /** Reads a file's video stream: size, frame rate, duration and codec. */
    [[nodiscard]] Info probe (const Tools&, const juce::File&);

    /** The frame showing at `seconds` (exact, not the nearest key frame), scaled to `width`
        (height keeps the aspect ratio). An invalid image on failure, with `error` set. */
    [[nodiscard]] juce::Image frameAt (const Tools&, const juce::File&, double seconds, int width, juce::String* error = nullptr);

    /** "00:01:02:12": hours, minutes, seconds and frames at `fps`. */
    [[nodiscard]] juce::String timecode (double seconds, double fps);

    /** Decodes frames continuously from a start time on its own thread, for playback.
        The newest decoded frames wait in a small queue; frameFor() picks the one that
        belongs to a time and drops older ones. */
    class FrameStream final : private juce::Thread
    {
    public:
        FrameStream (Tools, juce::File, double startSeconds, int width, int height, double fps);
        ~FrameStream() override;

        [[nodiscard]] double startTime() const noexcept { return start; }
        [[nodiscard]] double rate() const noexcept { return fps; }
        /** The newest decoded frame at or before video time `seconds` (it may lag while the
            decoder catches up), or an invalid image. `frameTime` receives the frame's time. */
        [[nodiscard]] juce::Image frameFor (double seconds, double* frameTime = nullptr);
        /** True once the decoder ended (end of the file, or an error). */
        [[nodiscard]] bool finished() const noexcept { return ended.load(); }

    private:
        void run() override;

        Tools tools;
        juce::File file;
        double start, fps;
        int width, height;
        std::mutex lock;
        std::map<long, juce::Image> frames;   // frame index from start -> image
        std::atomic<long> wanted { 0 };       // the consumer's current frame index
        std::atomic<bool> ended { false };
    };

    /** Thumbnails for the video lane, made on a worker thread and cached by time. */
    class Thumbnails final : private juce::Thread
    {
    public:
        Thumbnails();
        ~Thumbnails() override;

        /** Switches to a file (clearing everything for another file). */
        void setFile (const Tools&, const juce::File&, int thumbHeight, double aspect);
        /** The cached thumbnail for `seconds`, or invalid; asks for it when missing. */
        [[nodiscard]] juce::Image get (double seconds);
        void clear();
        /** Called on the message thread when a requested thumbnail arrives. */
        std::function<void()> onReady;

    private:
        void run() override;
        static long keyOf (double seconds) { return static_cast<long> (std::llround (seconds * 1000.0)); }

        std::mutex lock;
        Tools tools;
        juce::File file;
        int height = 48;
        double aspect = 16.0 / 9.0;
        std::map<long, juce::Image> cache;
        std::vector<long> queue;   // newest request last
        juce::WaitableEvent work;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    };
}
