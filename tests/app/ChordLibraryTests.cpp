#include "ChordLibrary.h"
#include "ProjectFile.h"

#include <catch2/catch_test_macros.hpp>

using namespace ms;
namespace h = ms::model::harmony;

namespace
{
    juce::File tempFolder()
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-chordlib-" + juce::Uuid().toString());
        REQUIRE (dir.createDirectory().wasOk());
        return dir;
    }

    model::Project songWith (std::initializer_list<int> degrees, const char* key = "C")
    {
        model::Project p;
        p.info[model::SongField::key] = key;
        for (const auto d : degrees)
            h::appendChord (p, h::diatonic (d), 4.0);
        return p;
    }
}

TEST_CASE ("Saved progressions survive a save and load", "[chords][library]")
{
    const auto dir = tempFolder();
    const auto file = dir.getChildFile ("progressions.json");
    CHECK (app::chordlib::loadProgressions (file).empty());

    h::Progression p;
    p.name = "My lift";
    p.feel = "Bridge idea";
    p.tags = h::tagBridge;
    auto bb = h::borrowed (6, h::Borrow::parallel, 4);
    bb.voicing = static_cast<int> (h::Spread::open);
    p.chords = { h::diatonic (0), bb, h::diatonic (3) };
    REQUIRE (app::chordlib::saveProgressions (file, { p }));

    const auto back = app::chordlib::loadProgressions (file);
    REQUIRE (back.size() == 1);
    CHECK (back[0].name == "My lift");
    CHECK (back[0].feel == "Bridge idea");
    CHECK (back[0].tags == h::tagBridge);
    CHECK (back[0].mine);
    REQUIRE (back[0].chords.size() == 3);
    for (size_t i = 0; i < 3; ++i)
        CHECK (back[0].chords[i].sameChord (p.chords[i]));

    // A broken file is an empty list, not a crash.
    REQUIRE (file.replaceWithText ("{ not json"));
    CHECK (app::chordlib::loadProgressions (file).empty());
    dir.deleteRecursively();
}

TEST_CASE ("The index counts chord moves in the user's songs and reuses its cache", "[chords][library]")
{
    const auto dir = tempFolder();
    const auto songs = dir.getChildFile ("Songs");
    REQUIRE (songs.getChildFile ("Sub").createDirectory().wasOk());
    const auto cache = dir.getChildFile ("chord-index.json");

    REQUIRE (app::saveProject (songWith ({ 0, 4, 5, 3 }), songs.getChildFile ("One.mssong")).ok());
    REQUIRE (app::saveProject (songWith ({ 0, 4, 0 }, "G"), songs.getChildFile ("Sub").getChildFile ("Two.mssong")).ok());
    REQUIRE (app::saveProject (model::Project {}, songs.getChildFile ("Empty.mssong")).ok());
    REQUIRE (songs.getChildFile ("Broken.mssong").replaceWithText ("not a song"));

    auto index = app::chordlib::buildIndex (songs, cache);
    CHECK (index.scanned == 4);
    CHECK (index.songs == 2);
    CHECK (index.counts["I>V"] == 2);
    CHECK (index.counts["V>vi"] == 1);
    CHECK (index.counts["V>I"] == 1);
    CHECK (cache.existsAsFile());

    // A changed song is read again; unchanged songs come from the cache.
    const auto one = songs.getChildFile ("One.mssong");
    REQUIRE (app::saveProject (songWith ({ 0, 3 }), one).ok());
    REQUIRE (one.setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::seconds (5)));
    index = app::chordlib::buildIndex (songs, cache);
    CHECK (index.counts["I>V"] == 1);
    CHECK (index.counts["I>IV"] == 1);
    CHECK (index.counts.count ("V>vi") == 0);

    // Stop when asked.
    index = app::chordlib::buildIndex (songs, cache, [] { return true; });
    CHECK (index.scanned == 0);
    CHECK (app::chordlib::buildIndex (dir.getChildFile ("missing"), cache).scanned == 0);
    dir.deleteRecursively();
}
