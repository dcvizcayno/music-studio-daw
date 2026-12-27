#include <ms/model/Arrangements.h>
#include <ms/model/AutomationClips.h>
#include <ms/model/Editing.h>
#include <ms/model/Routing.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms::model;
using Catch::Approx;

namespace
{
    AutomationLane volumeOf (int channel)
    {
        AutomationLane l;
        l.target = AutomationTarget::volume;
        l.channel = channel;
        return l;
    }

    float played (const Project& p, const AutomationLane& control, double beat)
    {
        const auto* lane = p.findLaneFor (control.target, control.channel, control.effectId, control.param);
        const auto e = autoclips::effectiveLane (p, lane != nullptr ? *lane : control, lane != nullptr);
        REQUIRE (e.has_value());
        return e->valueAt (beat);
    }

    struct Song
    {
        Project p;
        Id track = invalidId;
        Id ramp = invalidId;   // 0 -> 1 over 4 beats

        Song()
        {
            p.mixer.resize (3);
            track = p.addTrack ("Automation", TrackKind::audio);
            ramp = autoclips::create (p, volumeOf (1), "Rise", 4.0, { { 0.0, 0.0f, 0.0f }, { 4.0, 1.0f, 0.0f } });
        }
    };
}

TEST_CASE ("Automation clips: a curve plays where its clip sits and holds between clips", "[autoclips]")
{
    Song s;
    REQUIRE (s.ramp != invalidId);
    CHECK (autoclips::effectiveLanes (s.p).empty());   // no clips yet: nothing plays

    const auto first = autoclips::place (s.p, s.track, s.ramp, 4.0);
    REQUIRE (first != invalidId);
    CHECK (s.p.findClip (first)->lengthBeats == Approx (4.0));
    CHECK (autoclips::uses (s.p, s.ramp) == 1);

    const auto control = volumeOf (1);
    CHECK (played (s.p, control, 0.0) == Approx (0.0f));    // before the first clip: its first value
    CHECK (played (s.p, control, 6.0) == Approx (0.5f));
    CHECK (played (s.p, control, 7.999) == Approx (1.0f).margin (0.01));
    CHECK (played (s.p, control, 12.0) == Approx (1.0f));   // after: the value it ended on

    // A second clip of the same curve, shortened from the left: it starts half way up.
    const auto second = autoclips::place (s.p, s.track, s.ramp, 16.0);
    auto* c = s.p.findClip (second);
    editing::trimTo (s.p, *c, 18.0, 20.0);
    CHECK (c->patternOffsetBeats == Approx (2.0));
    CHECK (played (s.p, control, 17.0) == Approx (1.0f));   // still holding the first clip's end
    CHECK (played (s.p, control, 18.0) == Approx (0.5f));
    CHECK (played (s.p, control, 19.0) == Approx (0.75f));

    const auto lanes = autoclips::effectiveLanes (s.p);
    REQUIRE (lanes.size() == 1);
    CHECK (lanes[0].id == s.ramp);   // a control with clips and no lane borrows the curve's id
    CHECK (lanes[0].channel == 1);

    // Muted clips and clips on muted tracks do not play.
    s.p.findClip (first)->muted = true;
    CHECK (played (s.p, control, 12.0) == Approx (0.5f));   // only the second clip remains: it holds its start before it
    s.p.findTrack (s.track)->muted = true;
    CHECK (autoclips::effectiveLanes (s.p).empty());
}

TEST_CASE ("Automation clips: a lane fills the gaps between clips and a later clip takes over", "[autoclips]")
{
    Song s;
    const auto laneId = s.p.addAutomationLane (AutomationTarget::volume, 1);
    REQUIRE (laneId != invalidId);
    s.p.findLane (laneId)->points = { { 0.0, 0.25f, 0.0f } };
    const auto control = volumeOf (1);

    autoclips::place (s.p, s.track, s.ramp, 4.0);
    CHECK (played (s.p, control, 2.0) == Approx (0.25f));
    CHECK (played (s.p, control, 6.0) == Approx (0.5f));
    CHECK (played (s.p, control, 9.0) == Approx (0.25f));   // back to the lane after the clip

    // A flat curve placed over the ramp's second half takes over from there.
    const auto flat = autoclips::create (s.p, control, "Flat", 4.0, { { 0.0, 0.9f, 0.0f } });
    autoclips::place (s.p, s.track, flat, 6.0);
    CHECK (played (s.p, control, 5.0) == Approx (0.25f));
    CHECK (played (s.p, control, 7.0) == Approx (0.9f));
    CHECK (played (s.p, control, 11.0) == Approx (0.25f));

    const auto lanes = autoclips::effectiveLanes (s.p);
    REQUIRE (lanes.size() == 1);
    CHECK (lanes[0].id == laneId);   // the lane keeps its id, so writing it still works

    // A disabled lane stops its own points but its clips still play (and hold between them).
    s.p.findLane (laneId)->enabled = false;
    CHECK (played (s.p, control, 11.0) == Approx (0.9f));
}

TEST_CASE ("Automation clips: converting a lane, making a clip unique and cleaning up", "[autoclips]")
{
    Song s;
    const auto laneId = s.p.addAutomationLane (AutomationTarget::pan, 2);
    s.p.findLane (laneId)->points = { { 5.0, -1.0f, 0.0f }, { 7.0, 1.0f, 0.0f } };
    AutomationLane pan;
    pan.target = AutomationTarget::pan;
    pan.channel = 2;
    const auto before = played (s.p, pan, 6.0);

    const auto clip = autoclips::fromLane (s.p, laneId, s.track, "Pan sweep");
    REQUIRE (clip != invalidId);
    CHECK (s.p.findLane (laneId) == nullptr);
    const auto* c = s.p.findClip (clip);
    CHECK (c->startBeat == Approx (4.0));   // the bar of the first point
    CHECK (c->lengthBeats == Approx (4.0)); // to the bar after the last
    CHECK (played (s.p, pan, 6.0) == Approx (before));

    // Two clips share one curve until one is made unique. (Read the curve id first: duplicating
    // can move the track's clips, so `c` must not be used after it.)
    const auto curveId = c->automationId;
    const auto copy = editing::duplicate (s.p, { clip });
    REQUIRE (copy.size() == 1);
    const auto shared = s.p.findClip (copy[0])->automationId;
    CHECK (shared == curveId);
    CHECK (autoclips::uses (s.p, shared) == 2);
    const auto own = autoclips::makeUnique (s.p, copy[0]);
    REQUIRE (own != invalidId);
    CHECK (s.p.findAutomationClip (own)->name == "Pan sweep 2");
    CHECK (autoclips::uses (s.p, shared) == 1);

    s.p.removeClip (copy[0]);
    CHECK (autoclips::removeUnused (s.p) == 2);   // the unique copy, and the unused "Rise"
    CHECK (s.p.automationClips.size() == 1);
}

TEST_CASE ("Automation clips follow mixer channels and live per arrangement", "[autoclips]")
{
    Song s;
    s.p.mixer.resize (4);
    autoclips::place (s.p, s.track, s.ramp, 0.0);
    REQUIRE (routing::moveChannel (s.p, 1, 3));
    CHECK (s.p.findAutomationClip (s.ramp)->channel == 3);

    // Another arrangement without the clip: nothing plays there.
    REQUIRE (arrangements::add (s.p, "Bare", false) == 1);
    CHECK (autoclips::effectiveLanes (s.p).empty());
    CHECK (autoclips::uses (s.p, s.ramp) == 1);   // still placed in the first one
    REQUIRE (arrangements::switchTo (s.p, 0));
    CHECK (autoclips::effectiveLanes (s.p).size() == 1);
}

TEST_CASE ("Automation clips: a clip over a resized lane, and a resized lane moved into a clip", "[autoclips][lanelength]")
{
    Song s;
    const auto laneId = s.p.addAutomationLane (AutomationTarget::volume, 1);
    auto* lane = s.p.findLane (laneId);
    lane->points = { { 0.0, 0.0f }, { 40.0, 1.0f } };
    setLaneSpan (*lane, 0.0, 20.0);
    autoclips::place (s.p, s.track, s.ramp, 4.0);
    const auto control = volumeOf (1);
    CHECK (played (s.p, control, 2.0) == Approx (0.05f));
    CHECK (played (s.p, control, 6.0) == Approx (0.5f));     // the clip
    CHECK (played (s.p, control, 12.0) == Approx (0.3f));    // back to the lane
    CHECK (played (s.p, control, 36.0) == Approx (0.5f));    // held from the lane's end

    s.p.findTrack (s.track)->clips.clear();
    const auto clip = autoclips::fromLane (s.p, laneId, s.track, "Half");
    REQUIRE (clip != invalidId);
    CHECK (s.p.findClip (clip)->lengthBeats == Approx (20.0));
    CHECK (played (s.p, control, 10.0) == Approx (0.25f));
    CHECK (played (s.p, control, 36.0) == Approx (0.5f));
}

TEST_CASE ("Automation clips: a wave cut by the clip's edge keeps its swing", "[autoclips][shapes]")
{
    Song s;
    const auto wave = autoclips::create (s.p, volumeOf (1), "Wave", 8.0, { { 0.0, 0.0f, 0.0f, AutomationShape::wave }, { 8.0, 1.0f } });
    const auto id = autoclips::place (s.p, s.track, wave, 0.0);
    auto* c = s.p.findClip (id);
    editing::trimTo (s.p, *c, 0.0, 5.0);
    for (double b = 0.1; b < 4.9; b += 0.21)
        CHECK (played (s.p, volumeOf (1), b) == Approx (automationValueAt (s.p.findAutomationClip (wave)->points, b)).margin (0.02));
}
