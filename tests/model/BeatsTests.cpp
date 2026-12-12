#include <ms/model/Beats.h>
#include <ms/model/Guides.h>

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace ms::model;

namespace
{
    int stepsOn (const Pattern& p, Id instrument)
    {
        const auto it = p.steps.find (instrument);
        if (it == p.steps.end())
            return 0;
        int n = 0;
        for (const auto v : it->second)
            n += v > 0 ? 1 : 0;
        return n;
    }
}

TEST_CASE ("Beat helpers: starter kit, backbeat, hats and the guide checks", "[beats][guides]")
{
    Project song;
    song.instruments.clear();
    song.patterns.clear();
    song.tracks.clear();
    const auto pattern = song.addPattern ("Beat");

    CHECK (guides::evaluate (song, "beatKickSnare") == false);
    CHECK (beats::addStarterKit (song) == 6);
    CHECK (beats::addStarterKit (song) == 0);   // nothing missing the second time
    const auto kick = beats::find (song, beats::Part::kick), snare = beats::find (song, beats::Part::snare);
    const auto hat = beats::find (song, beats::Part::hat), bass = beats::find (song, beats::Part::bass);
    REQUIRE (kick != invalidId);
    REQUIRE (snare != invalidId);
    REQUIRE (hat != invalidId);
    REQUIRE (bass != invalidId);
    CHECK (song.findInstrument (bass)->kind == InstrumentKind::synth);

    CHECK (beats::placeBackbeat (song, pattern) == 2);
    const auto* p = song.findPattern (pattern);
    CHECK (stepsOn (*p, kick) == 3);
    CHECK (stepsOn (*p, snare) == 2);
    CHECK (beats::placeBackbeat (song, pattern) == 0);   // rows with steps are left alone
    CHECK (guides::evaluate (song, "beatKickSnare") == true);

    CHECK (guides::evaluate (song, "beatHats") == false);
    CHECK (beats::fillEighths (song, pattern) == 8);
    CHECK (beats::fillEighths (song, pattern) == 0);
    p = song.findPattern (pattern);
    CHECK (p->steps.at (hat)[0] > p->steps.at (hat)[2]);   // the beat louder than the offbeat
    CHECK (guides::evaluate (song, "beatHats") == true);

    for (const auto* check : { "beatKickSnare", "beatHats", "beatFeel", "beatBass", "beatMelody", "beatSong" })
        CHECK (guides::isKnownCheck (check));
}

TEST_CASE ("Beat feel sets swing and repeatable velocities", "[beats]")
{
    Project song;
    song.instruments.clear();
    song.patterns.clear();
    const auto pattern = song.addPattern ("Beat");
    (void) beats::addStarterKit (song);
    (void) beats::fillEighths (song, pattern);
    const auto hat = beats::find (song, beats::Part::hat);
    song.swing = 0.0;
    // Fill eighths alone gives two velocities: not yet a feel.
    CHECK (guides::evaluate (song, "beatFeel") == false);

    const auto* laidBack = beats::findFeel ("laidBack");
    REQUIRE (laidBack != nullptr);
    CHECK (beats::applyFeel (song, pattern, *laidBack, true) > 0);
    CHECK (song.swing == laidBack->swing);
    const auto once = song.findPattern (pattern)->steps.at (hat);
    CHECK (beats::applyFeel (song, pattern, *laidBack, true) == 0);   // the same press twice does not drift
    CHECK (song.findPattern (pattern)->steps.at (hat) == once);

    std::set<int> values (once.begin(), once.end());
    values.erase (0);
    CHECK (values.size() >= 3);

    const auto* straight = beats::findFeel ("straight");
    REQUIRE (straight != nullptr);
    (void) beats::applyFeel (song, pattern, *straight, false);
    CHECK (song.swing == 0.0);
    for (const auto v : song.findPattern (pattern)->steps.at (hat))
        CHECK ((v == 0 || v == 104));
    CHECK (guides::evaluate (song, "beatFeel") == false);
    CHECK (beats::findFeel ("nope") == nullptr);
}

TEST_CASE ("Bass from kick writes key roots on the kick steps", "[beats]")
{
    Project song;
    song.instruments.clear();
    song.patterns.clear();
    const auto pattern = song.addPattern ("Beat");
    CHECK (beats::bassFromKick (song, pattern) == 0);   // no kick yet

    const auto kick = song.addInstrument ("Kick", InstrumentKind::kick);
    auto& lane = song.findPattern (pattern)->steps[kick];
    lane.assign (16, 0);
    lane[0] = 100;
    lane[3] = 90;
    lane[10] = 100;
    song.info[SongField::key] = "A minor";

    CHECK (beats::find (song, beats::Part::bass) == invalidId);
    CHECK (beats::bassFromKick (song, pattern) == 3);
    const auto bass = beats::find (song, beats::Part::bass);
    REQUIRE (bass != invalidId);   // added because the song had none
    const auto& notes = song.findPattern (pattern)->notes.at (bass);
    REQUIRE (notes.size() == 3);
    CHECK (notes[0].key == 33);              // A1: A is above E, so an octave down from A2
    CHECK (notes[0].startBeat == 0.0);
    CHECK (notes[0].lengthBeats == 0.75);    // until the next kick
    CHECK (notes[1].lengthBeats == 1.0);     // capped at one beat
    CHECK (notes[2].startBeat == 2.5);
    CHECK (notes[2].lengthBeats == 1.0);
    CHECK (guides::evaluate (song, "beatBass") == true);

    CHECK (beats::bassFromKick (song, pattern) == 3);   // replaces, never doubles
    CHECK (song.findPattern (pattern)->notes.at (bass).size() == 3);
}

TEST_CASE ("Build the song lays a loop out as sections with parts in and out", "[beats]")
{
    Project song;
    song.instruments.clear();
    song.patterns.clear();
    song.tracks.clear();
    song.markers.clear();
    const auto pattern = song.addPattern ("Loop");
    (void) beats::addStarterKit (song);
    (void) beats::placeBackbeat (song, pattern);
    (void) beats::fillEighths (song, pattern);
    (void) beats::bassFromKick (song, pattern);
    const auto keys = song.addInstrument ("Keys", InstrumentKind::synth);
    Note n;
    n.key = 69;
    (void) song.addNote (pattern, keys, n);
    CHECK (guides::evaluate (song, "beatMelody") == true);
    CHECK (guides::evaluate (song, "beatSong") == false);

    const auto result = beats::buildSong (song, pattern);
    CHECK (result.tracks == 4);
    CHECK (result.clips == 3 + 5 + 3 + 5);   // drums, hats, bass, melody: one clip per section each plays in
    CHECK (result.endBeat == 72.0 * song.beatsPerBar());
    CHECK (song.markers.size() == beats::songShape().size());
    CHECK (guides::evaluate (song, "beatSong") == true);

    // Drums are out of the intro and the break; melody is out of the first A.
    const Track* drums = nullptr;
    const Track* melody = nullptr;
    for (const auto& t : song.tracks)
    {
        if (t.name == "Drums") drums = &t;
        if (t.name == "Melody") melody = &t;
    }
    REQUIRE (drums != nullptr);
    REQUIRE (melody != nullptr);
    const auto bar = song.beatsPerBar();
    for (const auto& c : drums->clips)
    {
        CHECK_FALSE (c.startBeat < 8 * bar);
        CHECK_FALSE ((c.startBeat >= 40 * bar && c.startBeat < 48 * bar));
    }
    for (const auto& c : melody->clips)
        CHECK_FALSE ((c.startBeat >= 8 * bar && c.startBeat < 24 * bar));
    // The drum pattern holds only drum rows.
    const auto* drumPattern = song.findPattern (drums->clips.front().patternId);
    REQUIRE (drumPattern != nullptr);
    CHECK (drumPattern->notes.empty());
    CHECK (drumPattern->steps.count (beats::find (song, beats::Part::hat)) == 0);

    Project empty;
    empty.patterns.clear();
    const auto blank = empty.addPattern ("Empty");
    CHECK (beats::buildSong (empty, blank).tracks == 0);
}
