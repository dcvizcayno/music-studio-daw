#include <ms/model/Patterns.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <set>
#include <vector>

using namespace ms::model;

TEST_CASE ("A pattern is empty until a step, note or controller is in it", "[patterns]")
{
    Project p;
    const auto inst = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto pat = p.addPattern ("A");
    CHECK (patterns::isEmpty (*p.findPattern (pat)));
    p.findPattern (pat)->steps[inst] = std::vector<std::uint8_t> (16, 0);
    CHECK (patterns::isEmpty (*p.findPattern (pat)));   // a lane of off steps is still empty
    p.toggleStep (pat, inst, 2);
    CHECK_FALSE (patterns::isEmpty (*p.findPattern (pat)));

    const auto b = p.addPattern ("B");
    p.findPattern (b)->controls[inst][1] = { { 0.0, 0.5f } };
    CHECK_FALSE (patterns::isEmpty (*p.findPattern (b)));
}

TEST_CASE ("Numpad + and - step through the pattern list and stop at the ends", "[patterns]")
{
    Project p;
    p.patterns.clear();
    const auto a = p.addPattern ("A");
    const auto b = p.addPattern ("B");
    CHECK (patterns::neighbour (p, a, 1) == b);
    CHECK (patterns::neighbour (p, b, -1) == a);
    CHECK (patterns::neighbour (p, b, 1) == invalidId);
    CHECK (patterns::neighbour (p, a, -1) == invalidId);
}

TEST_CASE ("F4 finds the next empty pattern, or adds one", "[patterns]")
{
    Project p;
    p.patterns.clear();
    const auto inst = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto a = p.addPattern ("Pattern 1");
    p.toggleStep (a, inst, 0);
    const auto b = p.addPattern ("Pattern 2");   // empty

    CHECK (patterns::nextEmpty (p, a) == b);
    // From the last pattern there is none after it: a new one, with a free name.
    const auto c = patterns::nextEmpty (p, b);
    REQUIRE (p.patterns.size() == 3);
    CHECK (c == p.patterns.back().id);
    CHECK (p.patterns.back().name == "Pattern 3");

    p.patterns.back().name = "Pattern 4";
    p.toggleStep (c, inst, 0);
    const auto d = patterns::nextEmpty (p, c);
    CHECK (p.findPattern (d)->name == "Pattern 5");   // "Pattern 4" is taken
}

TEST_CASE ("Pattern mode plays only the selected pattern, looped from the start", "[patterns]")
{
    auto song = Project::createDemo();
    REQUIRE (song.patterns.size() >= 2);
    song.addMarker (4.0, "Verse");
    song.setTempoPoint (8.0, 140.0);
    const auto chosen = song.patterns[1].id;
    const auto length = song.patterns[1].lengthBeats();

    const auto only = patterns::playOnly (song, chosen);
    REQUIRE (only.tracks.size() == 1);
    REQUIRE (only.tracks[0].clips.size() == 1);
    CHECK (only.tracks[0].clips[0].patternId == chosen);
    CHECK (only.tracks[0].clips[0].startBeat == 0.0);
    CHECK (only.tracks[0].clips[0].lengthBeats == length);
    CHECK (only.loopEnabled);
    CHECK (only.loopStartBeat == 0.0);
    CHECK (only.loopEndBeat == length);
    CHECK (only.automation.empty());
    CHECK (only.tempoPoints.empty());
    // Instruments and mixer stay as they are, so the pattern sounds as in the song.
    CHECK (only.instruments.size() == song.instruments.size());
    CHECK (only.mixer.size() == song.mixer.size());
    // The song itself is untouched.
    CHECK (song.tracks.size() > 1);

    CHECK (patterns::playOnly (song, invalidId).tracks.empty());
}

TEST_CASE ("A rack click finds the track that plays the pattern (ADR-0087)", "[patterns]")
{
    Project p;
    p.tracks.clear();
    const auto pat = p.addPattern ("Verse drums");
    const auto other = p.addPattern ("Unused");
    const auto a = p.addTrack ("Keys", TrackKind::midi);
    const auto b = p.addTrack ("Drums", TrackKind::midi);
    const auto c = p.addTrack ("Drums 2", TrackKind::midi);
    p.addPatternClip (b, pat, 0.0);
    p.addPatternClip (c, pat, 16.0);

    CHECK (patterns::trackPlaying (p, pat) == b);             // first in song order
    CHECK (patterns::trackPlaying (p, pat, c) == c);          // the selected track when it plays it
    CHECK (patterns::trackPlaying (p, pat, a) == b);          // a track that doesn't play it is skipped
    CHECK (patterns::trackPlaying (p, other) == invalidId);   // nothing plays it
    CHECK (patterns::trackPlaying (p, invalidId) == invalidId);
}

TEST_CASE ("The piano roll opens on an instrument that has notes in the pattern (ADR-0087)", "[patterns]")
{
    Project p;
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto bass = p.addInstrument ("Bass", InstrumentKind::synth);
    const auto lead = p.addInstrument ("Lead", InstrumentKind::synth);
    const auto pat = p.addPattern ("A");
    p.toggleStep (pat, kick, 0);
    CHECK (patterns::instrumentWithNotes (p, pat) == invalidId);   // steps only
    p.findPattern (pat)->notes[lead].push_back ({});
    p.findPattern (pat)->notes[bass].push_back ({});
    CHECK (patterns::instrumentWithNotes (p, pat) == bass);         // rack order
    CHECK (patterns::instrumentWithNotes (p, pat, lead) == lead);   // the selected one first
    CHECK (patterns::instrumentWithNotes (p, pat, kick) == bass);   // kick has no notes
}

// ---------------------------------------------------------------- Membership (ADR-0204, increment 4a)

TEST_CASE ("R01: legacy patterns show every instrument; explicit ones show members plus data-bearing rows", "[patterns][membership][R01]")
{
    Project p;
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto keys = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto pat = p.addPattern ("Legacy");
    CHECK (patterns::visibleInstruments (p, pat) == std::vector<Id> { kick, keys });

    auto* pattern = p.findPattern (pat);
    pattern->members = std::vector<Id> {};   // intentionally empty
    CHECK (patterns::visibleInstruments (p, pat).empty());
    pattern->notes[keys].push_back ({ p.newId(), 0.0, 1.0, 60 });
    CHECK (patterns::visibleInstruments (p, pat) == std::vector<Id> { keys });   // never hide playable material
    pattern->members = std::vector<Id> { kick, kick, 999999 };                  // duplicate and stale ids
    CHECK (patterns::visibleInstruments (p, pat) == std::vector<Id> { kick, keys });
}

TEST_CASE ("R02: the first scoped addition snapshots legacy patterns; the new sound shows only in the target", "[patterns][membership][R02]")
{
    Project p;
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto a = p.addPattern ("A");
    const auto b = p.addPattern ("B");
    const auto piano = p.addInstrument ("Piano", InstrumentKind::synth);
    REQUIRE (patterns::addMember (p, a, piano));
    CHECK (patterns::visibleInstruments (p, a) == std::vector<Id> { kick, piano });
    CHECK (patterns::visibleInstruments (p, b) == std::vector<Id> { kick });   // B keeps what it showed
    REQUIRE (p.findPattern (b)->members.has_value());
    CHECK_FALSE (patterns::addMember (p, a, piano));   // already there

    // Also show in: membership only.
    REQUIRE (patterns::addMember (p, b, piano));
    CHECK (patterns::visibleInstruments (p, b) == std::vector<Id> { kick, piano });

    // Hiding is refused while the row plays there.
    p.findPattern (b)->steps[kick] = std::vector<std::uint8_t> (16, 0);
    p.findPattern (b)->steps[kick][0] = 100;
    CHECK (patterns::removeMember (p, b, kick) == patterns::RemoveResult::hasData);
    CHECK (patterns::removeMember (p, b, piano) == patterns::RemoveResult::removed);
    CHECK (p.findInstrument (piano) != nullptr);   // hiding never deletes the instrument
}

TEST_CASE ("R03: + makes a truly empty pattern and Clone makes an independent copy sharing the sounds", "[patterns][membership][R03]")
{
    Project p;
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto empty = patterns::addEmptyPattern (p);
    REQUIRE (p.findPattern (empty)->members.has_value());
    CHECK (patterns::visibleInstruments (p, empty).empty());

    const auto src = p.addPattern ("Verse");
    auto* s = p.findPattern (src);
    s->role = "drums";
    s->colour = 0xff112233u;
    s->lengthSteps = 32;
    s->timeSigNumerator = 6; s->timeSigDenominator = 8;
    s->members = std::vector<Id> { kick };
    s->steps[kick] = std::vector<std::uint8_t> (32, 0);
    s->steps[kick][4] = 90;
    s->notes[kick].push_back ({ p.newId(), 0.0, 0.5, 36 });
    s->controls[kick][7].push_back ({ 0.0, 0.5f });
    const auto instrumentsBefore = p.instruments.size();

    const auto clone = patterns::clonePattern (p, src);
    REQUIRE (clone != invalidId);
    const auto* c = p.findPattern (clone);
    const auto* original = p.findPattern (src);
    CHECK (c->name == "Verse #2");
    CHECK (c->role == "drums");
    CHECK (c->colour == 0xff112233u);
    CHECK (c->lengthSteps == 32);
    CHECK (c->timeSigNumerator == 6);
    CHECK (c->members == original->members);
    CHECK (c->steps == original->steps);
    CHECK (c->controls == original->controls);
    REQUIRE (c->notes.at (kick).size() == 1);
    CHECK (c->notes.at (kick)[0].id != original->notes.at (kick)[0].id);   // fresh event ids
    CHECK (p.instruments.size() == instrumentsBefore);                     // sounds shared, not duplicated
    // Independent: editing the clone leaves the source alone.
    p.findPattern (clone)->steps[kick][4] = 0;
    CHECK (p.findPattern (src)->steps[kick][4] == 90);
    // Next number after an existing clone.
    CHECK (p.findPattern (patterns::clonePattern (p, clone))->name == "Verse #3");
}

TEST_CASE ("R04: role families and the advisory destination check", "[patterns][roles][R04]")
{
    Project p;
    Instrument ep; ep.kind = InstrumentKind::soundfont; ep.program = 4; ep.name = "Electric Piano 1";
    Instrument kick; kick.kind = InstrumentKind::kick; kick.name = "Kick";
    Instrument hat; hat.kind = InstrumentKind::hat;
    Instrument clap; clap.kind = InstrumentKind::clap;
    Instrument mystery; mystery.kind = InstrumentKind::plugin; mystery.name = "Untitled VST";
    Instrument pad; pad.kind = InstrumentKind::synth; pad.preset = "pad";
    CHECK (patterns::soundFamily (ep) == patterns::RoleFamily::keys);
    CHECK (patterns::soundFamily (kick) == patterns::RoleFamily::drums);
    CHECK (patterns::soundFamily (hat) == patterns::RoleFamily::drums);
    CHECK (patterns::soundFamily (clap) == patterns::RoleFamily::drums);
    CHECK (patterns::soundFamily (mystery) == patterns::RoleFamily::none);
    CHECK (patterns::soundFamily (pad) == patterns::RoleFamily::none);   // ambiguous never redirects

    const auto drums = p.addPattern ("Drums");
    p.findPattern (drums)->role = "drums";
    const auto keysA = p.addPattern ("Keys and Pianos");
    p.findPattern (keysA)->role = "keys";
    const auto open = p.addPattern ("No role");

    const auto mismatch = patterns::checkDestination (p, drums, patterns::RoleFamily::keys);
    CHECK (mismatch.verdict == patterns::DestinationCheck::Verdict::mismatch);
    CHECK (mismatch.suggestions == std::vector<Id> { keysA });
    CHECK (patterns::mismatchText ("Electric Piano 1", mismatch) == "Electric Piano 1 is a keys sound. You selected Drums.");
    CHECK (patterns::checkDestination (p, open, patterns::RoleFamily::keys).verdict == patterns::DestinationCheck::Verdict::ok);
    CHECK (patterns::checkDestination (p, drums, patterns::RoleFamily::none).verdict == patterns::DestinationCheck::Verdict::ok);
    CHECK (patterns::checkDestination (p, drums, patterns::RoleFamily::drums).verdict == patterns::DestinationCheck::Verdict::ok);
    const auto noSuggestion = patterns::checkDestination (p, drums, patterns::RoleFamily::guitar);
    CHECK (noSuggestion.verdict == patterns::DestinationCheck::Verdict::mismatch);
    CHECK (noSuggestion.suggestions.empty());   // only Add here and Cancel are offered
}

TEST_CASE ("Rack moves are atomic and preserve musical data", "[patterns][rackfix]")
{
    auto p = Project::createDemo();
    const auto a = patterns::addEmptyPattern (p);
    const auto b = patterns::addEmptyPattern (p);
    const auto x = p.instruments.at (0).id, y = p.instruments.at (1).id;
    auto* src = p.findPattern (a);
    auto* dst = p.findPattern (b);
    src->lengthSteps = 32;
    src->steps[x] = { 90, 0, 60 };
    src->notes[y].push_back (Note {});
    src->controls[y][64].push_back (ControlPoint {});
    dst->steps[y] = { 80 };
    const auto before = *src;
    CHECK_FALSE (patterns::moveRows (p, a, b, { x, y }).empty());
    CHECK (*src == before);
    CHECK (dst->steps.at (y).front() == 80);
    dst->steps.clear();
    REQUIRE (patterns::moveRows (p, a, b, { x, y }).empty());
    CHECK (patterns::visibleInstruments (p, a).empty());
    CHECK (patterns::visibleInstruments (p, b).size() == 2);
    CHECK (dst->steps == before.steps);
    CHECK (dst->notes == before.notes);
    CHECK (dst->controls == before.controls);
    CHECK (dst->lengthSteps == 32);
    const auto track = p.addTrack ("Destination");
    const auto clip = p.addPatternClip (track, b, 0.0);
    REQUIRE (clip != invalidId);
    CHECK_FALSE (patterns::deletePattern (p, b, 0).empty());
    REQUIRE (p.findPattern (b) != nullptr);
    REQUIRE (patterns::deletePattern (p, b, 1).empty());
    CHECK (p.findClip (clip) == nullptr);
    CHECK (p.findPattern (b) == nullptr);
    CHECK (p.findInstrument (x) != nullptr);
    CHECK (p.findInstrument (y) != nullptr);
    p.patterns.resize (1);
    CHECK_FALSE (patterns::deletePattern (p, p.patterns.front().id, 0).empty());
}

TEST_CASE ("A piano roll pattern follows a longer clip without changing what is heard", "[patterns][follow]")
{
    Project p;
    const auto keys = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto pat = p.addPattern ("A");
    auto pattern = [&]() -> Pattern& { return *p.findPattern (pat); };

    CHECK (patterns::followLength (p, pat, 32.0));   // empty: takes the length, longer or shorter
    CHECK (pattern().lengthSteps == 128);
    CHECK (patterns::followLength (p, pat, 4.0));
    CHECK (pattern().lengthSteps == 16);

    Note n;
    n.startBeat = 3.0;
    n.lengthBeats = 2.0;                             // runs past the end: cut there, as when it looped
    p.addNote (pat, keys, n);
    n.startBeat = 5.0;                               // past the end: never heard
    p.addNote (pat, keys, n);
    pattern().controls[keys][64] = { { 0.0, 1.0f }, { 2.0, 0.0f }, { 6.0, 1.0f } };

    CHECK_FALSE (patterns::followLength (p, pat, 4.0));
    CHECK (patterns::followLength (p, pat, 10.0));   // whole repeats: 3 bars, so other clips still loop in step
    CHECK (pattern().lengthSteps == 48);
    std::vector<double> heard;
    std::set<Id> ids;
    for (const auto& x : pattern().notes[keys])
    {
        ids.insert (x.id);
        if (! x.muted)
        {
            heard.push_back (x.startBeat);
            CHECK (x.lengthBeats == 1.0);
        }
    }
    CHECK (heard == std::vector<double> { 3.0, 7.0, 11.0 });
    CHECK (ids.size() == 4);
    CHECK (pattern().controls[keys][64].size() == 6);
    CHECK_FALSE (patterns::followLength (p, pat, 1.0e6));   // too long to write out: it loops
    CHECK (pattern().lengthSteps == 48);

    const auto drums = p.addPattern ("Drums");
    p.toggleStep (drums, keys, 0);
    CHECK_FALSE (patterns::followLength (p, drums, 32.0));   // a rack loop stays a loop
    CHECK (p.findPattern (drums)->lengthSteps == 16);
}

TEST_CASE ("A recording grows the pattern in whole bars, and its only clip up to the next one", "[patterns][follow]")
{
    Project p;
    const auto pat = p.addPattern ("A"), other = p.addPattern ("B");
    const auto track = p.addTrack ("T", TrackKind::midi);
    const auto clip = p.addPatternClip (track, pat, 0.0);
    patterns::growForRecording (p, pat, 7.0, 8.1);   // let go a hair late: still 2 bars
    CHECK (p.findPattern (pat)->lengthSteps == 32);
    CHECK (p.findClip (clip)->lengthBeats == 8.0);
    patterns::growForRecording (p, pat, 1.0, 2.0);   // never shorter
    CHECK (p.findPattern (pat)->lengthSteps == 32);

    p.findClip (p.addPatternClip (track, other, 10.0))->lengthBeats = 4.0;
    patterns::growForRecording (p, pat, 14.0, 15.0);
    CHECK (p.findPattern (pat)->lengthSteps == 64);
    CHECK (p.findClip (clip)->lengthBeats == 10.0);

    p.findClip (p.addPatternClip (track, pat, 20.0))->lengthBeats = 16.0;       // used twice: the clips are left alone
    patterns::growForRecording (p, pat, 18.0, 19.0);
    CHECK (p.findClip (clip)->lengthBeats == 10.0);
}
