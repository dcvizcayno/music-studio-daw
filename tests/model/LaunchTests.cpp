#include <ms/model/Launch.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms::model;
using Catch::Approx;

namespace
{
    struct Song
    {
        Project p;
        Id drums = invalidId, bass = invalidId;
        Id beat = invalidId, fill = invalidId, line = invalidId;

        Song()
        {
            beat = p.addPattern ("Beat");
            fill = p.addPattern ("Fill");
            line = p.addPattern ("Line");
            drums = p.addTrack ("Drums", TrackKind::midi);
            bass = p.addTrack ("Bass", TrackKind::midi);
            p.addPatternClip (drums, beat, 0.0);    // 4 beats each
            p.addPatternClip (drums, fill, 4.0);
            p.addPatternClip (drums, beat, 8.0);
            p.addPatternClip (bass, line, 0.0);
            p.findTrack (bass)->clips.back().lengthBeats = 32.0;   // a long bass clip
        }

        [[nodiscard]] std::vector<Clip> clipsOn (Id track) const { return p.findTrack (track)->clips; }
    };

    int countAt (const std::vector<Clip>& clips, Id pattern, double start)
    {
        int n = 0;
        for (const auto& c : clips)
            if (c.patternId == pattern && std::abs (c.startBeat - start) < 1.0e-6)
                ++n;
        return n;
    }
}

TEST_CASE ("Clip launcher: launch points follow the sync setting", "[launch]")
{
    Project p;
    CHECK (launch::nextPoint (p, 0.0, LaunchQuantize::bar, 0.0) == Approx (0.0));
    CHECK (launch::nextPoint (p, 0.1, LaunchQuantize::bar, 0.0) == Approx (4.0));
    CHECK (launch::nextPoint (p, 3.9, LaunchQuantize::bar, 0.2) == Approx (8.0));   // too close: the bar after
    CHECK (launch::nextPoint (p, 5.2, LaunchQuantize::beat, 0.0) == Approx (6.0));
    CHECK (launch::nextPoint (p, 5.2, LaunchQuantize::off, 0.25) == Approx (5.45));
    p.timeSigNumerator = 3;
    CHECK (launch::nextPoint (p, 1.0, LaunchQuantize::bar, 0.0) == Approx (3.0));
    p.timeSigNumerator = 6;
    p.timeSigDenominator = 8;
    CHECK (launch::beatsPerBar (p) == Approx (3.0));
}

TEST_CASE ("Clip launcher: slots fill from the arrangement and refuse what cannot repeat", "[launch]")
{
    Song s;
    CHECK (launch::fillSlots (s.p) == 3);   // Beat and Fill on drums (Beat once), Line on bass
    const auto& drums = s.p.findTrack (s.drums)->launchSlots;
    REQUIRE (drums.size() == 2);
    CHECK (drums.at (0).patternId == s.beat);
    CHECK (drums.at (1).patternId == s.fill);
    CHECK (drums.at (0).startBeat == 0.0);
    CHECK (launch::fillSlots (s.p) == 0);   // nothing new

    Clip automation;
    automation.kind = ClipKind::automation;
    CHECK_FALSE (launch::setSlot (s.p, s.drums, 2, automation));
    CHECK_FALSE (launch::setSlot (s.p, s.drums, launch::slotCount, drums.at (0)));
    const auto first = drums.at (0);
    const auto folder = s.p.addTrack ("Folder", TrackKind::folder);
    CHECK_FALSE (launch::setSlot (s.p, folder, 0, first));
    CHECK (launch::clearSlot (s.p, s.drums, 1));
    CHECK_FALSE (launch::clearSlot (s.p, s.drums, 1));
}

TEST_CASE ("Clip launcher: a launch repeats the slot and a stop gives the track back", "[launch]")
{
    Song s;
    REQUIRE (launch::fillSlots (s.p) == 3);
    const auto original = s.clipsOn (s.bass);
    launch::Session session;

    // Launch the Fill slot on drums at beat 4: copies replace Fill and Beat.
    REQUIRE (launch::start (s.p, session, s.drums, 1, 4.0));
    CHECK (launch::extend (s.p, session, 12.0) == 1);   // first pass written by start, then 8..12
    auto drums = s.clipsOn (s.drums);
    CHECK (countAt (drums, s.beat, 0.0) == 1);   // before the launch: untouched
    CHECK (countAt (drums, s.fill, 4.0) == 1);
    CHECK (countAt (drums, s.fill, 8.0) == 1);
    CHECK (countAt (drums, s.beat, 8.0) == 0);   // set aside
    CHECK (session.on (s.drums) != nullptr);

    // Launch the bass slot at 8: the long clip is cut there and the copy starts.
    REQUIRE (launch::start (s.p, session, s.bass, 0, 8.0));
    auto bass = s.clipsOn (s.bass);
    REQUIRE (bass.size() == 2);
    CHECK (bass[0].lengthBeats == Approx (8.0));
    CHECK (bass[1].startBeat == Approx (8.0));
    CHECK (bass[1].lengthBeats == Approx (32.0));

    // Stop the bass at 12: the copy ends there and the original comes back from 12, its
    // pattern offset following.
    REQUIRE (launch::stop (s.p, session, s.bass, 12.0));
    bass = s.clipsOn (s.bass);
    REQUIRE (bass.size() == 3);
    CHECK (bass[1].endBeat() == Approx (12.0));
    CHECK (bass[2].startBeat == Approx (12.0));
    CHECK (bass[2].endBeat() == Approx (32.0));
    CHECK (bass[2].patternId == s.line);
    CHECK_FALSE (launch::stop (s.p, session, s.bass, 16.0));

    // Discarding puts both tracks back as they were.
    launch::discard (s.p, session);
    CHECK (session.empty());
    drums = s.clipsOn (s.drums);
    CHECK (countAt (drums, s.beat, 8.0) == 1);
    CHECK (countAt (drums, s.fill, 8.0) == 0);
    CHECK (countAt (drums, s.fill, 4.0) == 1);
    double covered = 0.0;
    for (const auto& c : s.clipsOn (s.bass))
        covered += c.lengthBeats;
    CHECK (covered == Approx (32.0));
    CHECK (s.clipsOn (s.bass).front().startBeat == 0.0);
    CHECK (s.clipsOn (s.bass).back().endBeat() == Approx (original.back().endBeat()));
}

TEST_CASE ("Clip launcher: launching another slot switches at the launch point", "[launch]")
{
    Song s;
    REQUIRE (launch::fillSlots (s.p) == 3);
    launch::Session session;
    REQUIRE (launch::start (s.p, session, s.drums, 0, 16.0));
    (void) launch::extend (s.p, session, 30.0);   // 16, 20, 24, 28
    REQUIRE (launch::start (s.p, session, s.drums, 1, 24.0));
    const auto drums = s.clipsOn (s.drums);
    CHECK (countAt (drums, s.beat, 20.0) == 1);
    CHECK (countAt (drums, s.beat, 24.0) == 0);
    CHECK (countAt (drums, s.fill, 24.0) == 1);
    CHECK (countAt (drums, s.beat, 28.0) == 0);
    REQUIRE (session.on (s.drums) != nullptr);
    CHECK (session.on (s.drums)->slot == 1);
    CHECK (session.stopped.size() == 1);

    // Keeping the performance leaves the copies, grouped per launch.
    const auto group = s.p.findTrack (s.drums)->clips.back().group;
    CHECK (group != invalidId);
    launch::finish (session);
    CHECK (session.empty());
    CHECK (countAt (s.clipsOn (s.drums), s.fill, 24.0) == 1);
}
