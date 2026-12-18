#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/model/Routing.h>
#include <ms/model/VocalRiderModel.h>

using Catch::Approx;
using namespace ms::model;
using namespace ms::model::vocalRider;

TEST_CASE ("F01 Vocal Rider model: backing bus discovery strictly excludes lead and downstream buses", "[model][vocalRider]")
{
    Project p;
    while (p.mixer.size() < 6)
    {
        MixerChannel ch;
        ch.name = "Ch " + std::to_string (p.mixer.size());
        p.mixer.push_back (ch);
    }
    // Ch 1 = Lead Vocal -> outputs to Ch 2 (Vocal Bus) -> sends to Ch 3 (Vocal Reverb)
    // Ch 4 = Drums -> outputs to Ch 5 (Instrumental Bus)
    REQUIRE (routing::setOutput (p, 1, 2));
    REQUIRE (routing::addSend (p, 2, 3, 0.5f, false));
    REQUIRE (routing::setOutput (p, 4, 5));

    const auto eligible = eligibleBackingBuses (p, 1);
    REQUIRE (eligible.size() == 2);
    REQUIRE (eligible[0] == 4);
    REQUIRE (eligible[1] == 5);

    REQUIRE_FALSE (isBackingBusLeadFree (p, 1, 1)); // self excluded
    REQUIRE_FALSE (isBackingBusLeadFree (p, 1, 2)); // direct bus fed by lead excluded
    REQUIRE_FALSE (isBackingBusLeadFree (p, 1, 3)); // transitive send fed by lead excluded
    REQUIRE (isBackingBusLeadFree (p, 1, 4));
    REQUIRE (isBackingBusLeadFree (p, 1, 5));
}

TEST_CASE ("F01 Vocal Rider model: phrase commit protects existing manual automation and prevents double application", "[model][vocalRider]")
{
    Project p;
    while (p.mixer.size() < 3)
        p.mixer.push_back (MixerChannel {});
    p.mixer[1].name = "Lead Vocal";
    p.mixer[1].volume = 0.8f;

    const Id riderId = p.addEffect (1, "mrVocalRider");
    REQUIRE (riderId != invalidId);
    // Start in Real-Time mode to prove commit switches automatically to Written Curve (mode = 0)
    p.findEffect (riderId)->params["mode"] = 1.0f;

    // Pre-existing manual automation outside and inside region [4, 12]
    const Id laneId = p.addAutomationLane (AutomationTarget::effectParam, 1, riderId, "rideGain");
    auto* lane = p.findLane (laneId);
    REQUIRE (lane != nullptr);
    lane->points = {
        { 0.0,  1.5f, 0.0f },  // before region (must stay 1.5 dB!)
        { 6.0,  2.0f, 0.0f },  // inside skipped phrase 1 (must stay 2.0 dB under mergeAcceptedPhrases!)
        { 14.0, -1.0f, 0.0f }  // after region (must stay -1.0 dB!)
    };

    REQUIRE (hasExistingAutomationInRange (p, AutomationTarget::effectParam, 1, riderId, "rideGain", 4.0, 12.0));

    const std::vector<std::pair<double, float>> curve {
        { 4.0, 0.0f }, { 6.0, 2.8f }, { 8.0, 0.0f }, { 10.0, -2.5f }, { 12.0, 0.0f }
    };

    // 1. keepExisting aborts cleanly with zero mutation
    CommitOptions keepOpts;
    keepOpts.vocalChannel = 1;
    keepOpts.effectId = riderId;
    keepOpts.target = AutomationTarget::effectParam;
    keepOpts.regionStartBeat = 4.0;
    keepOpts.regionEndBeat = 12.0;
    keepOpts.policy = CommitConflictPolicy::keepExisting;
    const auto keepRes = commitRiderCurve (p, keepOpts, curve);
    REQUIRE (keepRes.hadConflict);
    REQUIRE (keepRes.skipped);
    REQUIRE (p.findEffect (riderId)->params["mode"] == Approx (1.0f));
    REQUIRE (p.findLane (laneId)->points.size() == 3);

    // 2. mergeAcceptedPhrases writes ONLY accepted phrase [9.0, 12.0], preserving manual point at beat 6.0 & outside!
    CommitOptions mergeOpts = keepOpts;
    mergeOpts.policy = CommitConflictPolicy::mergeAcceptedPhrases;
    mergeOpts.acceptedSpans = { { 9.0, 12.0 } };
    const auto mergeRes = commitRiderCurve (p, mergeOpts, curve);
    REQUIRE_FALSE (mergeRes.skipped);
    REQUIRE (mergeRes.switchedToWrittenMode);
    REQUIRE (p.findEffect (riderId)->params["mode"] == Approx (0.0f)); // RT disabled -> no double ride!
    const auto& pts = p.findLane (laneId)->points;
    REQUIRE (automationValueAt (pts, 0.0) == Approx (1.5f));
    REQUIRE (automationValueAt (pts, 6.0) == Approx (2.0f));   // untouched skipped phrase manual edit
    REQUIRE (automationValueAt (pts, 10.0) == Approx (-2.5f)); // accepted phrase written
    REQUIRE (automationValueAt (pts, 14.0) == Approx (-1.0f));

    // 3. Committing to Channel Volume also zeros rideGain and disables any previously active rideGain lane
    //    so a previously active rider lane cannot double-apply gain on top of Channel Volume.
    p.findEffect (riderId)->params["mode"] = 1.0f;
    p.findEffect (riderId)->params["rideGain"] = 3.0f;
    REQUIRE (p.findLane (laneId)->enabled);
    CommitOptions volOpts;
    volOpts.vocalChannel = 1;
    volOpts.effectId = riderId;
    volOpts.target = AutomationTarget::volume;
    volOpts.regionStartBeat = 4.0;
    volOpts.regionEndBeat = 12.0;
    volOpts.policy = CommitConflictPolicy::replaceRange;
    const auto volRes = commitRiderCurve (p, volOpts, curve);
    REQUIRE (volRes.laneId != invalidId);
    REQUIRE (volRes.switchedToWrittenMode);
    REQUIRE (volRes.disabledPreviousRideLane);
    REQUIRE (p.findEffect (riderId)->params["mode"] == Approx (0.0f));
    REQUIRE (p.findEffect (riderId)->params["rideGain"] == Approx (0.0f));
    REQUIRE_FALSE (p.findLane (laneId)->enabled);
}
