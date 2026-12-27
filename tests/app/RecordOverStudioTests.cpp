#include "Studio.h"
#include "ui/LookAndFeel.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <set>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    /** Presses the app's own Record button and feeds the engine a tone as its input, block by
        block, with no audio device (ADR-0218). */
    struct Rig
    {
        static constexpr double rate = 48000.0;
        static constexpr int block = 480;   // 10 ms: 0.02 beats at 120

        juce::ScopedJuceInitialiser_GUI gui;
        ui::StudioLookAndFeel laf;
        juce::File folder { juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-over-" + juce::Uuid().toString()) };
        app::Studio studio;
        model::Id track = 0;
        double phase = 0.0;

        Rig()
        {
            juce::LookAndFeel::setDefaultLookAndFeel (&laf);
            REQUIRE (folder.createDirectory().wasOk());
            auto& song = studio.project();
            song.tracks.clear();
            song.bpm = 120.0;
            track = song.addTrack ("Vocal", model::TrackKind::audio);
            studio.engine().closeDevice();   // this rig is the only one that runs the engine
            studio.engine().engineProcessor().prepare (rate, block, 2, 2);
            studio.changed();
            REQUIRE (studio.saveTo (file()).ok());   // recordings go beside the song, in the temporary folder
            studio.selectTrack (track);
        }
        ~Rig()
        {
            studio.stop();
            studio.engine().engineProcessor().release();
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
            folder.deleteRecursively();
        }

        juce::File file() const { return folder.getChildFile ("Song.mssong"); }

        void run (double beats)
        {
            juce::AudioBuffer<float> in (2, block), out (2, block);
            const auto blocks = static_cast<int> (std::lround (beats * 0.5 * rate / block));
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < block; ++i, phase += 440.0 / rate)
                    for (int c = 0; c < 2; ++c)
                        in.setSample (c, i, 0.25f * static_cast<float> (std::sin (phase * juce::MathConstants<double>::twoPi)));
                studio.engine().engineProcessor().process (in.getArrayOfReadPointers(), 2, out.getArrayOfWritePointers(), 2, block);
                juce::Thread::sleep (2);   // the disk thread keeps up
            }
        }

        void record (model::RecordOver mode, double from, double beats)
        {
            studio.setRecordOver (mode);
            studio.setPlayhead (from);
            studio.toggleRecord();
            REQUIRE (studio.isRecording());
            run (beats);
            studio.stop();
            REQUIRE_FALSE (studio.isRecording());
        }

        void range (double from, double to)
        {
            studio.project().loopStartBeat = from;
            studio.project().loopEndBeat = to;
            studio.changed();
        }

        const model::Track& t() { return *studio.project().findTrack (track); }
        std::vector<std::string> heard (double beat)
        {
            std::vector<std::string> out;
            for (const auto& c : t().clips)
                if (beat >= c.startBeat && beat < c.endBeat())
                    out.push_back (c.audioFile);
            return out;
        }
        /** What one clip plays at a beat, or empty when none or several do. */
        std::string only (double beat) { const auto h = heard (beat); return h.size() == 1 ? h.front() : std::string(); }
        int wavs() const { return folder.findChildFiles (juce::File::findFiles, true, "*.wav").size(); }
    };
    using model::RecordOver;
}

TEST_CASE ("Record in Layer still puts the new clip on top", "[app][recordover]")
{
    Rig r;
    r.record (RecordOver::layer, 0, 8);
    r.record (RecordOver::layer, 2, 4);
    CHECK (r.t().clips.size() == 2);
    CHECK (r.heard (4).size() == 2);
    CHECK (r.t().takeGroups.empty());
}

TEST_CASE ("Record in Tape replaces what it covers, in one undo step", "[app][recordover]")
{
    Rig r;
    r.record (RecordOver::tape, 0, 8);
    REQUIRE (r.t().clips.size() == 1);
    const auto first = r.only (4);
    REQUIRE_FALSE (first.empty());

    r.record (RecordOver::tape, 2, 4);
    CHECK (r.only (1) == first);
    CHECK_FALSE (r.only (4).empty());
    CHECK (r.only (4) != first);
    CHECK (r.only (7) == first);
    CHECK (r.t().takeGroups.empty());
    CHECK (r.wavs() == 2);   // the first file is still there

    REQUIRE (r.studio.saveTo (r.file()).ok());
    REQUIRE (r.studio.openFrom (r.file()).ok());
    CHECK (r.only (1) == r.only (7));
    CHECK_FALSE (r.only (4).empty());
    CHECK (r.only (4) != r.only (1));
}

TEST_CASE ("Undo brings back what Tape replaced", "[app][recordover]")
{
    Rig r;
    r.record (RecordOver::tape, 0, 8);
    const auto first = r.only (4);
    r.record (RecordOver::tape, 2, 4);
    r.studio.undo();
    CHECK (r.t().clips.size() == 1);
    CHECK (r.only (4) == first);
}

TEST_CASE ("Record in Lanes keeps every recording", "[app][recordover]")
{
    Rig r;
    r.record (RecordOver::lanes, 0, 8);
    CHECK (r.t().takeGroups.empty());   // nothing was there: an ordinary clip
    const auto first = r.only (4);
    r.record (RecordOver::lanes, 2, 4);
    r.record (RecordOver::lanes, 5, 5);
    REQUIRE (r.t().takeGroups.size() == 1);
    const auto& g = r.t().takeGroups.front();
    REQUIRE (g.takes.size() == 3);
    CHECK (g.takes[0].name == "Original");
    CHECK (g.takes[1].name == "Take 2");
    CHECK (g.takes[2].name == "Take 3");
    CHECK (r.only (1) == first);
    CHECK (std::set<std::string> { r.only (1), r.only (3), r.only (9) }.size() == 3);

    // Saved and opened again it plays the same.
    REQUIRE (r.studio.saveTo (r.file()).ok());
    REQUIRE (r.studio.openFrom (r.file()).ok());
    REQUIRE (r.t().takeGroups.size() == 1);
    CHECK (r.t().takeGroups.front().takes.size() == 3);
    CHECK (std::set<std::string> { r.only (1), r.only (3), r.only (9) }.size() == 3);
    CHECK_FALSE (r.only (9).empty());
}

TEST_CASE ("Punch follows the mode and only covers what was recorded", "[app][recordover]")
{
    for (const auto mode : { RecordOver::tape, RecordOver::lanes })
    {
        Rig r;
        r.record (mode, 0, 8);
        const auto first = r.only (4);
        r.range (2, 6);
        r.studio.setPunchRolls (0, 0);
        r.studio.togglePunch();
        r.record (mode, 2, 2);   // stopped half way through the punch
        CHECK (r.only (1) == first);
        CHECK_FALSE (r.only (3).empty());
        CHECK (r.only (3) != first);
        CHECK (r.only (5) == first);
        CHECK (r.t().takeGroups.size() == (mode == RecordOver::lanes ? 1u : 0u));
    }
}

TEST_CASE ("Loop recording follows the mode", "[app][recordover]")
{
    for (const auto mode : { RecordOver::layer, RecordOver::tape, RecordOver::lanes })
    {
        Rig r;
        r.record (mode, 0, 8);
        const auto first = r.only (4);
        r.range (2, 4);
        if (! r.studio.project().loopEnabled)
            r.studio.toggleLoop();
        r.record (mode, 2, 5);   // two full passes and half of a third
        CHECK_FALSE (r.only (3.5).empty());
        CHECK (r.only (3.5) != first);
        CHECK (r.only (2.5) == r.only (3.5));
        CHECK (r.only (6) == first);
        const auto& groups = r.t().takeGroups;
        if (mode == RecordOver::tape)
            CHECK (groups.empty());
        else
        {
            REQUIRE (groups.size() == 1);
            CHECK (groups.front().takes.size() == (mode == RecordOver::lanes ? 4u : 3u));   // Lanes keeps the original
        }
        // The full second pass plays, not the short third one: its sound starts one pass (1 s) into the file.
        for (const auto& c : r.t().clips)
            if (c.audioFile != first && c.startBeat < 2.1)
                CHECK_THAT (c.audioOffsetSeconds, WithinAbs (1.0, 0.03));
    }
}
