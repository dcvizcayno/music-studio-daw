#include "Video.h"
#include "ProjectFile.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    struct Folder
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-video-" + juce::Uuid().toString());
        Folder() { dir.createDirectory(); }
        ~Folder() { dir.deleteRecursively(); }
    };

    /** Three seconds at 25 fps, 160x90: red, then green, then blue, one second each. */
    bool makeVideo (const app::video::Tools& tools, const juce::File& out, const juce::StringArray& codecArgs = {})
    {
        juce::StringArray args { tools.ffmpeg.getFullPathName(), "-v", "error", "-nostdin", "-y" };
        for (const auto* c : { "red", "lime", "blue" })
            args.addArray ({ "-f", "lavfi", "-i", juce::String ("color=c=") + c + ":s=160x90:r=25:d=1" });
        args.addArray ({ "-filter_complex", "[0][1][2]concat=n=3:v=1[v]", "-map", "[v]", "-pix_fmt", "yuv420p" });
        args.addArray (codecArgs);
        args.add (out.getFullPathName());
        juce::ChildProcess child;
        if (! child.start (args, 0)) return false;
        child.waitForProcessToFinish (60000);
        return child.getExitCode() == 0 && out.getSize() > 0;
    }

    /** Which of red, green and blue dominates the image's centre. */
    char dominant (const juce::Image& image)
    {
        const auto c = image.getPixelAt (image.getWidth() / 2, image.getHeight() / 2);
        if (c.getRed() > 150 && c.getGreen() < 100 && c.getBlue() < 100) return 'r';
        if (c.getGreen() > 150 && c.getRed() < 100 && c.getBlue() < 100) return 'g';
        if (c.getBlue() > 150 && c.getRed() < 100 && c.getGreen() < 100) return 'b';
        return '?';
    }

    app::video::Tools toolsOrSkip()
    {
        const auto tools = app::video::findTools ({}, true);
        if (! tools.found())
            SKIP ("FFmpeg is not installed on this machine");
        return tools;
    }
}

TEST_CASE ("Timecode counts hours, minutes, seconds and frames", "[video]")
{
    CHECK (app::video::timecode (0.0, 25.0) == "00:00:00:00");
    CHECK (app::video::timecode (1.0 + 12.0 / 25.0, 25.0) == "00:00:01:12");
    CHECK (app::video::timecode (3723.5, 30.0) == "01:02:03:15");
    CHECK (app::video::timecode (-2.0, 25.0) == "-00:00:02:00");
}

TEST_CASE ("A song keeps its video across save and load", "[video]")
{
    model::Project p;
    model::VideoAttachment v;
    v.file = "/videos/Clip one.mp4";
    v.startSeconds = 2.5;
    v.playerShown = false;
    v.durationSeconds = 12.0;
    v.width = 1920;
    v.height = 1080;
    v.fps = 29.97;
    p.video = v;

    model::Project back;
    REQUIRE (app::projectFromJson (app::projectToJson (p), back).ok());
    REQUIRE (back.video.has_value());
    CHECK (back.video->file == v.file);
    CHECK (back.video->startSeconds == 2.5);
    CHECK (back.video->laneShown);
    CHECK_FALSE (back.video->playerShown);
    CHECK (back.video->width == 1920);
    CHECK_THAT (back.video->fps, WithinAbs (29.97, 1.0e-9));
    CHECK (back.video->covers (2.5));
    CHECK_FALSE (back.video->covers (14.5));

    model::Project none;
    REQUIRE (app::projectFromJson (app::projectToJson (model::Project {}), none).ok());
    CHECK_FALSE (none.video.has_value());
}

TEST_CASE ("Video files are probed and exact frames come back", "[video]")
{
    const auto tools = toolsOrSkip();
    Folder folder;
    const auto mp4 = folder.dir.getChildFile ("flashes.mp4");
    REQUIRE (makeVideo (tools, mp4));

    const auto info = app::video::probe (tools, mp4);
    INFO (info.error);
    REQUIRE (info.hasVideo);
    CHECK (info.width == 160);
    CHECK (info.height == 90);
    CHECK_THAT (info.fps, WithinAbs (25.0, 0.01));
    CHECK_THAT (info.duration, WithinAbs (3.0, 0.05));

    // The last red frame and the first green one: frame-exact, not the nearest key frame.
    CHECK (dominant (app::video::frameAt (tools, mp4, 0.5, 160)) == 'r');
    CHECK (dominant (app::video::frameAt (tools, mp4, 24.0 / 25.0, 160)) == 'r');
    CHECK (dominant (app::video::frameAt (tools, mp4, 1.0, 160)) == 'g');
    CHECK (dominant (app::video::frameAt (tools, mp4, 2.5, 80)) == 'b');
    CHECK (app::video::frameAt (tools, mp4, 2.5, 80).getWidth() == 80);
}

TEST_CASE ("Container variants open, broken and audio-only files are refused", "[video]")
{
    const auto tools = toolsOrSkip();
    Folder folder;
    struct Variant { const char* name; juce::StringArray codec; };
    const Variant variants[] { { "v.mkv", {} }, { "v.mov", {} }, { "v.avi", { "-c:v", "mpeg4" } },
                               { "v.webm", { "-c:v", "libvpx-vp9", "-b:v", "200k" } }, { "v.wmv", { "-c:v", "wmv2" } } };
    int made = 0;
    for (const auto& variant : variants)
    {
        const auto file = folder.dir.getChildFile (variant.name);
        if (! makeVideo (tools, file, variant.codec))
            continue;   // this FFmpeg build cannot write that format; reading is what matters
        ++made;
        const auto info = app::video::probe (tools, file);
        INFO (variant.name << ": " << info.error);
        CHECK (info.hasVideo);
        CHECK_THAT (info.duration, WithinAbs (3.0, 0.1));
        CHECK (dominant (app::video::frameAt (tools, file, 1.5, 160)) == 'g');
    }
    CHECK (made >= 3);

    const auto broken = folder.dir.getChildFile ("broken.mp4");
    broken.replaceWithText ("this is not a video");
    const auto bad = app::video::probe (tools, broken);
    CHECK_FALSE (bad.hasVideo);
    CHECK (bad.error.isNotEmpty());
    juce::String error;
    CHECK_FALSE (app::video::frameAt (tools, broken, 0.0, 160, &error).isValid());
    CHECK (error.isNotEmpty());

    const auto wav = folder.dir.getChildFile ("tone.wav");
    juce::ChildProcess child;
    REQUIRE (child.start (juce::StringArray { tools.ffmpeg.getFullPathName(), "-v", "error", "-nostdin", "-f", "lavfi", "-i",
                                              "sine=d=1", wav.getFullPathName() }, 0));
    child.waitForProcessToFinish (30000);
    const auto audioOnly = app::video::probe (tools, wav);
    CHECK_FALSE (audioOnly.hasVideo);
    CHECK (audioOnly.error.contains ("no video"));

    CHECK_FALSE (app::video::probe (tools, folder.dir.getChildFile ("missing.mp4")).hasVideo);
}

TEST_CASE ("A frame stream follows playback time", "[video]")
{
    const auto tools = toolsOrSkip();
    Folder folder;
    const auto mp4 = folder.dir.getChildFile ("flashes.mp4");
    REQUIRE (makeVideo (tools, mp4));

    app::video::FrameStream stream (tools, mp4, 0.5, 80, 46, 25.0);
    const auto waitFor = [&stream] (double t)
    {
        for (int i = 0; i < 500; ++i)
        {
            double shown = -1.0;
            if (auto image = stream.frameFor (t, &shown); image.isValid() && shown > t - 1.0 / 25.0 - 1.0e-6)
                return image;
            juce::Thread::sleep (10);
        }
        return juce::Image();
    };
    const auto first = waitFor (0.5);
    REQUIRE (first.isValid());
    CHECK (first.getWidth() == 80);
    CHECK (dominant (first) == 'r');
    CHECK (dominant (waitFor (1.2)) == 'g');
    CHECK (dominant (waitFor (2.2)) == 'b');
}
