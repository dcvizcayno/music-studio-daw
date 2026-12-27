// Automation curves, range writes and Read/Touch/Latch/Write passes (ADR-0040).
#include <ms/model/AutomationWriter.h>
#include <ms/model/AutomationClips.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <catch2/catch_approx.hpp>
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
    fx.param = "mix";   // a built-in parameter: no trim without its range (ADR-0099)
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

TEST_CASE ("Trim works on built-in effect settings as a share of their range", "[automation][trim]")
{
    AutomationLane mix;
    mix.target = AutomationTarget::effectParam;
    mix.param = "mix";
    const ParamRange percent { 0.0f, 1.0f, false };
    CHECK (canTrim (mix, &percent));
    mix.trim = trimFor (mix, 0.4f, 0.6f, &percent);
    CHECK_THAT (mix.trim, WithinAbs (0.2, 1.0e-5));
    CHECK_THAT (trimmed (mix, 0.4f, &percent), WithinAbs (0.6, 1.0e-5));
    CHECK_THAT (trimmed (mix, 0.95f, &percent), WithinAbs (1.0, 1.0e-6));   // clamped to the range

    // A frequency moves by octaves: one octave up is one octave up wherever the curve is.
    AutomationLane cutoff = mix;
    cutoff.param = "lowCut";
    cutoff.trim = 0.0f;
    const ParamRange hz { 20.0f, 20480.0f, true };   // ten octaves
    cutoff.trim = trimFor (cutoff, 200.0f, 400.0f, &hz);
    CHECK_THAT (cutoff.trim, WithinAbs (0.1, 1.0e-4));
    CHECK_THAT (trimmed (cutoff, 1000.0f, &hz), WithinAbs (2000.0, 0.5));
    CHECK_THAT (trimmed (cutoff, 15000.0f, &hz), WithinAbs (20480.0, 0.5));

    // A broken range is no range.
    const ParamRange bad { 0.0f, 1.0f, true };
    CHECK_FALSE (canTrim (cutoff, &bad));

    // The engine's lanes take the trim when it is given the range.
    Project p;
    p.mixer.resize (2);
    AutomationLane lane = mix;
    lane.id = p.newId();
    lane.channel = 1;
    lane.mode = AutomationMode::trim;
    lane.trim = 0.1f;
    lane.points = { { 0.0, 0.5f }, { 4.0, 0.7f } };
    p.automation.push_back (lane);
    const auto plain = autoclips::effectiveLanes (p);
    REQUIRE (plain.size() == 1);
    CHECK_THAT (plain[0].points[0].value, WithinAbs (0.5, 1.0e-6));
    const auto withRange = autoclips::effectiveLanes (p, [] (const AutomationLane&) { return std::optional<ParamRange> (ParamRange { 0.0f, 1.0f, false }); });
    REQUIRE (withRange.size() == 1);
    CHECK_THAT (withRange[0].points[0].value, WithinAbs (0.6, 1.0e-6));
    CHECK_THAT (withRange[0].points[1].value, WithinAbs (0.8, 1.0e-6));
}

TEST_CASE ("BL-1 sendLevel automation lanes validate, trim, prune, and remap across channel edits", "[bl-1][automation]")
{
    Project p;
    p.tracks.clear();
    p.mixer.resize (5); // 0=Master, 1=Src, 2=Unused, 3=VerbBus, 4=DelayBus
    p.mixer[1].name = "Vocal";
    p.mixer[3].name = "Verb";
    p.mixer[4].name = "Delay";
    REQUIRE (routing::addSend (p, 1, 3, 0.0f, false));
    REQUIRE (routing::addSend (p, 1, 4, 0.5f, true));

    // Master has no sends; non-existent send fails.
    CHECK (p.addAutomationLane (AutomationTarget::sendLevel, 0, invalidId, {}, 3) == invalidId);
    CHECK (p.addAutomationLane (AutomationTarget::sendLevel, 1, invalidId, {}, 2) == invalidId);
    CHECK (p.addAutomationLane (AutomationTarget::sendLevel, 1, invalidId, {}, 1) == invalidId);

    // Distinct sends on the same channel get distinct lanes; duplicate returns existing id.
    const auto verbLane = p.addAutomationLane (AutomationTarget::sendLevel, 1, invalidId, {}, 3);
    const auto delayLane = p.addAutomationLane (AutomationTarget::sendLevel, 1, invalidId, {}, 4);
    REQUIRE (verbLane != invalidId);
    REQUIRE (delayLane != invalidId);
    CHECK (verbLane != delayLane);
    CHECK (p.addAutomationLane (AutomationTarget::sendLevel, 1, invalidId, {}, 3) == verbLane);
    CHECK (p.findLaneFor (AutomationTarget::sendLevel, 1, invalidId, {}, 3)->id == verbLane);
    CHECK (p.findLaneFor (AutomationTarget::sendLevel, 1, invalidId, {}, 4)->id == delayLane);

    // Trim works in dB up to Send::maxLevel (+6 dB = 2.0 linear).
    auto* vl = p.findLane (verbLane);
    REQUIRE (vl != nullptr);
    CHECK (canTrim (*vl));
    vl->trim = 6.0206f;
    CHECK_THAT (trimmed (*vl, 1.0f), WithinAbs (2.0, 1.0e-3));
    vl->trim = 24.0f;
    CHECK (trimmed (*vl, 1.0f) == Send::maxLevel);
    CHECK_THAT (trimFor (*vl, 0.5f, 1.0f), WithinAbs (6.0206, 1.0e-3));
    vl->trim = 0.0f;

    // Removing an earlier unrelated channel (2) shifts sendTarget indices cleanly (3->2, 4->3).
    REQUIRE (routing::removeChannel (p, 2));
    REQUIRE (p.findLane (verbLane) != nullptr);
    REQUIRE (p.findLane (delayLane) != nullptr);
    CHECK (p.findLane (verbLane)->sendTarget == 2);
    CHECK (p.findLane (delayLane)->sendTarget == 3);

    // Moving a bus channel remaps sendTarget cleanly.
    REQUIRE (routing::moveChannel (p, 2, 3)); // Verb moves 2->3, Delay shifts 3->2
    CHECK (p.findLane (verbLane)->sendTarget == 3);
    CHECK (p.findLane (delayLane)->sendTarget == 2);

    // Retargeting a send updates its sendLevel lane target.
    const auto extraBus = routing::addBus (p, "Plate");
    REQUIRE (extraBus == 4);
    REQUIRE (routing::retargetSend (p, 1, 0, extraBus)); // Verb send (index 0) -> Plate (4)
    CHECK (p.findLane (verbLane)->sendTarget == 4);

    // Removing a bus channel removes the sendLevel lane targeting it, leaving other sends intact.
    REQUIRE (routing::removeChannel (p, 4));
    CHECK (p.findLane (verbLane) == nullptr);
    REQUIRE (p.findLane (delayLane) != nullptr);
    CHECK (p.findLane (delayLane)->sendTarget == 2);

    // Removing the send itself and pruning removes the orphaned sendLevel lane.
    p.mixer[1].sends.clear();
    p.pruneAutomation();
    CHECK (p.findLane (delayLane) == nullptr);
    CHECK (p.automation.empty());
}

// ---- ADR-0222: lanes with a length, and segment shapes ------------------------------------

namespace
{
    ms::model::Project spanSong()
    {
        using namespace ms::model;
        Project p;
        p.mixer.resize (3);
        const auto t = p.addTrack ("Keys", TrackKind::audio);
        p.addAudioClip (t, "a.wav", 0.0, 30.0);   // seven and a half bars
        const auto id = p.addAutomationLane (AutomationTarget::volume, 1);
        p.findLane (id)->points = { { 0.0, 0.0f }, { 16.0, 1.0f } };
        return p;
    }
}

TEST_CASE ("A lane is as long as the song until it is resized", "[automation][lanelength]")
{
    using namespace ms::model;
    using Catch::Approx;
    auto p = spanSong();
    auto& l = p.automation.front();
    CHECK (laneSpan (p, l).to == Approx (32.0));   // the bar the song ends on
    p.tracks.front().clips.front().lengthBeats = 48.0;
    CHECK (laneSpan (p, l).to == Approx (48.0));   // it grows with the song
    p.tracks.front().clips.clear();
    CHECK (laneSpan (p, l).to == Approx (16.0));   // an empty song: four bars

    setLaneSpan (l, 4.0, 12.0);
    CHECK (l.valueAt (0.0) == Approx (0.25f));     // the value at the edge holds
    CHECK (l.valueAt (8.0) == Approx (0.5f));
    CHECK (l.valueAt (40.0) == Approx (0.75f));
    CHECK (l.points.size() == 2);                  // nothing is lost
    setLaneSpan (l, 0.0, 16.0);
    CHECK (l.valueAt (40.0) == Approx (1.0f));

    setLaneSpan (l, 4.0, 12.0);
    moveLane (p, l, 0.0);                          // hidden points before the song are cut there
    CHECK (l.startBeat == 0.0);
    CHECK (l.lengthBeats == Approx (8.0));
    CHECK (l.points.front().beat >= 0.0);
    CHECK (l.valueAt (0.0) == Approx (0.25f));
    CHECK (l.valueAt (4.0) == Approx (0.5f));
    moveLane (p, l, 20.0);
    CHECK (l.valueAt (24.0) == Approx (0.5f));
}

TEST_CASE ("Recording automation past a resized lane makes it longer", "[automation][lanelength]")
{
    using namespace ms::model;
    using Catch::Approx;
    auto p = spanSong();
    auto& l = p.automation.front();
    setLaneSpan (l, 0.0, 8.0);
    AutomationWriter w;
    w.tick (AutomationMode::touch, true, 10.0, 0.2f, true);
    w.tick (AutomationMode::touch, true, 14.0, 0.2f, true);
    REQUIRE (w.tick (AutomationMode::touch, true, 14.5, 0.2f, false));
    w.commitTo (l, 0.001f);
    CHECK (l.startBeat + l.lengthBeats >= 14.5);
    CHECK (l.valueAt (12.0) == Approx (0.2f));
}

TEST_CASE ("Every segment shape starts and ends on its points", "[automation][shapes]")
{
    using namespace ms::model;
    using Catch::Approx;
    for (int i = 0; i < numAutomationShapes; ++i)
        for (const auto tension : { -1.0f, -0.4f, 0.0f, 0.5f, 1.0f })
        {
            const auto s = static_cast<AutomationShape> (i);
            CHECK (automationShapeFromName (automationShapeName (s)) == s);
            CHECK (shapeCurve (0.0f, tension, s) == 0.0f);
            CHECK (shapeCurve (1.0f, tension, s) == 1.0f);
            for (float t = 0.0f; t <= 1.0f; t += 0.01f)
            {
                const auto v = shapeCurve (t, tension, s);
                CHECK (v >= -1.0e-5f);
                CHECK (v <= 1.00001f);
            }
        }
    CHECK (shapeCurve (0.99f, 0.0f, AutomationShape::hold) == 0.0f);
    CHECK (shapeCurve (0.3f, 0.0f, AutomationShape::curve) == Approx (0.3f));   // as before
    CHECK (automationRepeats (AutomationShape::wave, 0.0f) == 4);
    CHECK (automationRepeats (AutomationShape::wave, 1.0f) == 32);
    CHECK (automationRepeats (AutomationShape::curve, 1.0f) == 0);
}

TEST_CASE ("A cut-out stretch of a curve plays the same", "[automation][shapes]")
{
    using namespace ms::model;
    using Catch::Approx;
    for (int i = 0; i < numAutomationShapes; ++i)
    {
        const auto s = static_cast<AutomationShape> (i);
        const std::vector<AutomationPoint> pts { { 1.0, 0.1f, 0.3f, s }, { 9.0, 0.9f, -0.5f, s }, { 9.0, 0.4f }, { 12.0, 0.2f } };
        const auto cut = automationSlice (pts, 2.3, 10.5);
        REQUIRE (cut.size() >= 2);
        CHECK (cut.front().beat == Approx (2.3));
        CHECK (cut.back().beat == Approx (10.5));
        int off = 0;
        for (double b = 2.31; b < 10.5; b += 0.0137)
            if (std::abs (automationValueAt (cut, b) - automationValueAt (pts, b)) > 0.02f)
                ++off;
        INFO (automationShapeName (s));
        CHECK (off <= 1);   // at most a sample on a jump
    }
}
