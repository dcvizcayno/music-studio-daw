#include <ProjectFile.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms;

TEST_CASE ("Songs survive a save and load round trip", "[songfile]")
{
    auto original = model::Project::createDemo();
    original.bpm = 101.5;
    original.timeSigNumerator = 6;
    original.timeSigDenominator = 8;
    original.mixer[1].inserts.push_back ("/plugins/Reverb ÄÖ.vst3");  // non-ASCII path
    const auto drums = original.tracks.front().id;
    original.addAudioClip (drums, "/audio/take 1.wav", 8.0, 4.0);

    const auto json = app::projectToJson (original);
    model::Project loaded;
    const auto result = app::projectFromJson (json, loaded);
    REQUIRE (result.ok());

    CHECK (loaded.bpm == original.bpm);
    CHECK (loaded.timeSigNumerator == 6);
    CHECK (loaded.timeSigDenominator == 8);
    CHECK (loaded.instruments.size() == original.instruments.size());
    CHECK (loaded.patterns.size() == original.patterns.size());
    CHECK (loaded.tracks.size() == original.tracks.size());
    CHECK (loaded.mixer.size() == original.mixer.size());
    CHECK (loaded.mixer[1].inserts.front() == "/plugins/Reverb ÄÖ.vst3");

    for (size_t i = 0; i < original.instruments.size(); ++i)
    {
        CHECK (loaded.instruments[i].id == original.instruments[i].id);
        CHECK (loaded.instruments[i].kind == original.instruments[i].kind);
        CHECK (loaded.instruments[i].preset == original.instruments[i].preset);
        CHECK (loaded.instruments[i].mixerChannel == original.instruments[i].mixerChannel);
    }

    for (size_t p = 0; p < original.patterns.size(); ++p)
    {
        CHECK (loaded.patterns[p].steps == original.patterns[p].steps);
        CHECK (loaded.patterns[p].notes.size() == original.patterns[p].notes.size());
    }

    const auto& clips = loaded.tracks.front().clips;
    CHECK (clips.size() == original.tracks.front().clips.size());
    CHECK (clips.back().kind == model::ClipKind::audio);
    CHECK (clips.back().audioFile == "/audio/take 1.wav");

    // New ids never collide with loaded ones.
    CHECK (loaded.peekNextId() > original.instruments.back().id);
}

TEST_CASE ("Bad song files are rejected with a reason", "[songfile]")
{
    model::Project p;
    CHECK (app::projectFromJson ("not json {", p).failed());
    CHECK (app::projectFromJson ("{\"format\": \"something-else\"}", p).failed());
    CHECK (app::projectFromJson ("{\"format\": \"music-studio-song\", \"version\": 999}", p).failed());
}
