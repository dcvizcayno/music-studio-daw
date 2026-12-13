// Automation curves, range writes and Read/Touch/Latch/Write passes (ADR-0040).
#include <ms/model/AutomationWriter.h>
#include <ms/model/AutomationClips.h>
#include <ms/model/Routing.h>

#include <cmath>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms::model;
using Catch::Matchers::WithinAbs;

namespace
{
    /** A four-bar ramp from 0 to 1 (beats 0 to 16). */
    AutomationLane ramp()
    {
        AutomationLane l;
        l.setPoint ({ 0.0, 0.0f });
        l.setPoint ({ 16.0, 1.0f });
        return l;
    }

    /** Plays beats [from, to) in steps, calling the writer; returns how many passes finished. */
    int play (AutomationWriter& w, AutomationLane& lane, AutomationMode mode, double from, double to,
              float (*value) (double), bool (*touched) (double))
    {
        int passes = 0;
        for (double b = from; b < to; b += 0.125)
            if (w.tick (mode, true, b, value (b), touched (b)))
            {
                w.commitTo (lane, 0.001f);
                ++passes;
            }
        if (w.tick (mode, false, to, value (to), false))
        {
            w.commitTo (lane, 0.001f);
            ++passes;
        }
        return passes;
    }
}

TEST_CASE ("Bent segments keep their ends and bend between them", "[automation]")
{
    auto l = ramp();
    CHECK_THAT (l.valueAt (8.0), WithinAbs (0.5, 1.0e-6));
    l.points.front().curve = 0.5f;
    CHECK_THAT (l.valueAt (0.0), WithinAbs (0.0, 1.0e-6));
    CHECK_THAT (l.valueAt (16.0), WithinAbs (1.0, 1.0e-6));
    CHECK (l.valueAt (8.0) < 0.3f);          // stays low longer
    l.points.front().curve = -0.5f;
    CHECK (l.valueAt (8.0) > 0.7f);          // moves early
    CHECK_THAT (bendCurve (0.25f, 0.0f), WithinAbs (0.25, 1.0e-6));
    CHECK (automationModeFromName (automationModeName (AutomationMode::latch)) == AutomationMode::latch);
    CHECK (automationModeFromName ("nonsense") == AutomationMode::read);
}

TEST_CASE ("Writing a range replaces it and keeps the curve after it", "[automation]")
{
    auto l = ramp();
    l.replaceRange (4.0, 8.0, { { 4.0, 0.9f }, { 8.0, 0.9f } });
    CHECK_THAT (l.valueAt (6.0), WithinAbs (0.9, 1.0e-6));
    CHECK_THAT (l.valueAt (12.0), WithinAbs (0.75, 1.0e-3));    // the old ramp goes on
    CHECK_THAT (l.valueAt (2.0), WithinAbs (0.125, 1.0e-6));    // before: untouched

    // Thinning keeps the shape with fewer points.
    std::vector<AutomationPoint> straight;
    for (int i = 0; i <= 32; ++i)
        straight.push_back ({ i * 0.25, i / 32.0f });
    const auto thin = thinAutomation (straight, 0.001f);
    CHECK (thin.size() == 2);
    straight[16].value = 0.9f;
    CHECK (thinAutomation (straight, 0.001f).size() > 2);
}

TEST_CASE ("Read never writes; Write replaces the whole pass", "[automation]")
{
    auto lane = ramp();
    AutomationWriter w;
    CHECK (play (w, lane, AutomationMode::read, 0.0, 16.0, [] (double) { return 0.3f; }, [] (double) { return true; }) == 0);
    CHECK (lane.points.size() == 2);

    // Write: the fader sits at 0.3, moves to 0.6 in bar 2, back to 0.3 after: bars 1 to 3 written.
    CHECK (play (w, lane, AutomationMode::write, 0.0, 12.0,
                 [] (double b) { return b >= 4.0 && b < 8.0 ? 0.6f : 0.3f; }, [] (double) { return false; }) == 1);
    CHECK_THAT (lane.valueAt (2.0), WithinAbs (0.3, 1.0e-6));
    CHECK_THAT (lane.valueAt (6.0), WithinAbs (0.6, 1.0e-6));
    CHECK_THAT (lane.valueAt (10.0), WithinAbs (0.3, 1.0e-6));
    CHECK_THAT (lane.valueAt (14.0), WithinAbs (0.875, 1.0e-2));   // past the pass: the old ramp
}

TEST_CASE ("Touch writes only while held, then returns to the curve", "[automation]")
{
    auto lane = ramp();
    AutomationWriter w;
    const auto passes = play (w, lane, AutomationMode::touch, 0.0, 16.0,
                              [] (double) { return 0.9f; }, [] (double b) { return b >= 4.0 && b < 8.0; });
    CHECK (passes == 1);
    CHECK_THAT (lane.valueAt (2.0), WithinAbs (0.125, 1.0e-6));   // before the touch: the ramp
    CHECK_THAT (lane.valueAt (6.0), WithinAbs (0.9, 1.0e-6));     // held
    CHECK_THAT (lane.valueAt (10.0), WithinAbs (0.625, 1.0e-2));  // after release: the ramp again
}

TEST_CASE ("Latch holds the released value until the transport stops", "[automation]")
{
    auto lane = ramp();
    AutomationWriter w;
    // The fader is moved to 0.2 during bar 2 and left there.
    const auto passes = play (w, lane, AutomationMode::latch, 0.0, 12.0,
                              [] (double b) { return b >= 4.0 ? 0.2f : 0.0f; }, [] (double b) { return b >= 4.0 && b < 6.0; });
    CHECK (passes == 1);
    CHECK_THAT (lane.valueAt (2.0), WithinAbs (0.125, 1.0e-6));
    CHECK_THAT (lane.valueAt (5.0), WithinAbs (0.2, 1.0e-6));
    CHECK_THAT (lane.valueAt (11.5), WithinAbs (0.2, 1.0e-6));    // still latched near the stop
    CHECK_THAT (lane.valueAt (14.0), WithinAbs (0.875, 1.0e-2));  // after the stop: the old ramp
    CHECK_FALSE (w.isWriting());
}

TEST_CASE ("A loop jump closes the pass, and a new lane gets its first points", "[automation]")
{
    AutomationLane empty;
    AutomationWriter w;
    int passes = 0;
    for (int lap = 0; lap < 2; ++lap)
        for (double b = 0.0; b < 4.0; b += 0.25)
            if (w.tick (AutomationMode::write, true, b, lap == 0 ? 0.4f : 0.7f, false))
            {
                w.commitTo (empty, 0.001f);
                ++passes;
            }
    if (w.tick (AutomationMode::write, false, 4.0, 0.7f, false))
    {
        w.commitTo (empty, 0.001f);
        ++passes;
    }
    CHECK (passes == 2);
    CHECK_THAT (empty.valueAt (2.0), WithinAbs (0.7, 1.0e-6));   // the second lap wrote over the first
}

TEST_CASE ("Off and Trim never write points (ADR-0091)", "[automation][trim]")
{
    for (const auto mode : { AutomationMode::off, AutomationMode::trim })
    {
        auto lane = ramp();
        AutomationWriter w;
        CHECK (play (w, lane, mode, 0.0, 16.0, [] (double) { return 0.3f; }, [] (double) { return true; }) == 0);
        CHECK (lane.points.size() == 2);
    }
    CHECK (automationModeFromName ("off") == AutomationMode::off);
    CHECK (automationModeFromName ("trim") == AutomationMode::trim);
    CHECK (std::string (automationModeName (AutomationMode::trim)) == "trim");
}

TEST_CASE ("Trim offsets the whole curve without touching its points (ADR-0091)", "[automation][trim]")
{
    AutomationLane vol;
    vol.target = AutomationTarget::volume;
    vol.trim = -6.0f;
    CHECK_THAT (trimmed (vol, 1.0f), WithinAbs (0.501187, 1.0e-4));
    CHECK_THAT (trimFor (vol, 0.5f, 1.0f), WithinAbs (6.0206, 1.0e-3));
    vol.trim = 24.0f;
    CHECK (trimmed (vol, 1.0f) == 1.25f);   // clamped to the fader's top

    AutomationLane pan;
    pan.target = AutomationTarget::pan;
    pan.trim = 0.25f;
    CHECK_THAT (trimmed (pan, 0.9f), WithinAbs (1.0, 1.0e-6));
    CHECK_THAT (trimFor (pan, 0.0f, -0.5f), WithinAbs (-0.5, 1.0e-6));

    AutomationLane fx;
    fx.target = AutomationTarget::effectParam;
    fx.param = "mix";   // a built-in parameter: no trim
    fx.trim = 0.5f;
    CHECK_FALSE (canTrim (fx));
    CHECK (trimmed (fx, 0.2f) == 0.2f);

    // The engine's lanes carry the trim; the song's points stay as written. Off drops the lane.
    Project p;
    auto lane = ramp();
    lane.id = p.newId();
    lane.target = AutomationTarget::volume;
    lane.channel = 0;
    lane.trim = -6.0f;
    p.automation.push_back (lane);
    auto played = autoclips::effectiveLanes (p);
    REQUIRE (played.size() == 1);
    CHECK_THAT (played[0].points.back().value, WithinAbs (0.501187, 1.0e-4));
    CHECK (p.automation[0].points.back().value == 1.0f);
    p.automation[0].mode = AutomationMode::off;
    CHECK (autoclips::effectiveLanes (p).empty());
}

TEST_CASE ("Lanes sit under the first track that plays their channel (ADR-0091)", "[automation][lanes]")
{
    Project p;
    p.tracks.clear();
    const auto a = p.addTrack ("Vocal");
    const auto b = p.addTrack ("Guitar");
    const auto chA = routing::giveTrackChannel (p, a);
    const auto bus = routing::addBus (p);
    for (const auto ch : { chA, bus, 0 })
    {
        AutomationLane l;
        l.id = p.newId();
        l.channel = ch;
        l.setPoint ({ 0.0, 0.5f });
        p.automation.push_back (l);
    }
    const auto owners = laneOwners (p);
    REQUIRE (owners.size() == 3);
    CHECK (owners[0] == p.trackIndex (a));
    CHECK (owners[1] == -1);   // a bus no track plays: below the tracks
    CHECK (owners[2] == -1);   // the master
    (void) b;
}
