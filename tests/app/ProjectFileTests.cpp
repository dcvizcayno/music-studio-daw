#include <ProjectFile.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms;

TEST_CASE ("Songs survive a save and load round trip", "[songfile]")
{
    auto original = model::Project::createDemo();
    original.bpm = 101.5;
    original.timeSigNumerator = 6;
    original.timeSigDenominator = 8;
    original.addEffect (1, "plugin", "/plugins/Reverb ÄÖ.vst3");  // non-ASCII path
    const auto comp = original.addEffect (2, "compressor");
    original.findEffect (comp)->params["ratio"] = 6.0f;
    original.findEffect (comp)->sidechain = 1;
    original.findEffect (comp)->bypassed = true;
    original.mixer[3].sends = { { 5, 0.4f, true } };  // replaces the demo's reverb send
    original.mixer[4].output = 5;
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
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    CHECK (loaded.mixer[1].effects.front().isPlugin());
    CHECK (loaded.mixer[1].effects.front().pluginPath == "/plugins/Reverb ÄÖ.vst3");
    REQUIRE (loaded.mixer[2].effects.size() == 1);
    const auto& c = loaded.mixer[2].effects.front();
    CHECK (c.type == "compressor");
    CHECK (c.params.at ("ratio") == 6.0f);
    CHECK (c.sidechain == 1);
    CHECK (c.bypassed);
    REQUIRE (loaded.mixer[3].sends.size() == 1);
    CHECK (loaded.mixer[3].sends[0].target == 5);
    CHECK (loaded.mixer[3].sends[0].level == 0.4f);
    CHECK (loaded.mixer[3].sends[0].preFader);
    CHECK (loaded.mixer[4].output == 5);
    CHECK (loaded.mixer[2].effects.front().id != model::invalidId);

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

TEST_CASE ("Version 1 songs load their plugin inserts as effects", "[songfile]")
{
    const juce::String json = R"({"format":"music-studio-song","version":1,"nextId":"10","bpm":100,
        "mixer":[{"name":"Master","volume":1,"pan":0,"inserts":[]},
                 {"name":"Keys","volume":0.8,"pan":0,"inserts":["/fx/Verb.vst3"]}]})";
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    REQUIRE (loaded.mixer.size() == 2);
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    CHECK (loaded.mixer[1].effects[0].type == "plugin");
    CHECK (loaded.mixer[1].effects[0].pluginPath == "/fx/Verb.vst3");
    CHECK (loaded.mixer[1].output == 0);
}

TEST_CASE ("Routing outside the mixer falls back safely", "[songfile]")
{
    const juce::String json = R"({"format":"music-studio-song","version":2,"nextId":"10","bpm":100,
        "mixer":[{"name":"Master"},
                 {"name":"A","output":9,"sends":[{"target":0,"level":1},{"target":7,"level":1}],
                  "effects":[{"type":"compressor","sidechain":12,"params":{"ratio":"oops"}}]}]})";
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    CHECK (loaded.mixer[1].output == 0);
    CHECK (loaded.mixer[1].sends.empty());
    REQUIRE (loaded.mixer[1].effects.size() == 1);
    CHECK (loaded.mixer[1].effects[0].sidechain == -1);
    CHECK (loaded.mixer[1].effects[0].params.empty());
}

TEST_CASE ("Track solo and order are saved", "[songfile]")
{
    auto original = model::Project::createDemo();
    const auto last = original.tracks.back().id;
    original.moveTrack (last, 0);
    original.tracks[1].solo = true;

    model::Project loaded;
    REQUIRE (app::projectFromJson (app::projectToJson (original), loaded).ok());
    REQUIRE (loaded.tracks.size() == original.tracks.size());
    CHECK (loaded.tracks[0].id == last);
    CHECK (loaded.tracks[1].solo);
    CHECK_FALSE (loaded.tracks[0].solo);
}
