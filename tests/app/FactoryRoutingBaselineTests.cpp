// What songs made before the factory routing work resolve to (ADR-0215, step 0). The files in
// tests/fixtures/factory-routing were written by the untouched app and must keep matching. To
// record them again on purpose, set MS_WRITE_ROUTING_BASELINE=1 and review the difference.

#include "SongBaseline.h"

#include "ProjectFile.h"
#include "SignalChainFile.h"

#include <ms/model/Routing.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms;

namespace
{
    juce::File fixture (const juce::String& name)
    {
        return juce::File (juce::String::fromUTF8 (MS_SOURCE_DIR)).getChildFile ("tests/fixtures/factory-routing").getChildFile (name);
    }

    bool recording()
    {
        return juce::SystemStats::getEnvironmentVariable ("MS_WRITE_ROUTING_BASELINE", {}) == "1";
    }

    juce::String unixLines (const juce::String& s) { return s.replace ("\r\n", "\n"); }

    void checkText (const juce::String& name, const std::string& now)
    {
        const auto file = fixture (name);
        const auto text = juce::String::fromUTF8 (now.c_str());
        if (recording())
            REQUIRE (file.replaceWithText (text, false, false, "\n"));
        REQUIRE (file.existsAsFile());
        CHECK (unixLines (file.loadFileAsString()) == text);
    }

    int track (model::Project& p, const std::string& name)
    {
        return model::routing::giveTrackChannel (p, p.addTrack (name));
    }

    model::MixerChannel& at (model::Project& p, int channel) { return p.mixer[static_cast<size_t> (channel)]; }

    int addBus (model::Project& p, const std::string& name)
    {
        p.mixer.push_back ({ name, 1.0f, 0.0f, false, false, {}, {}, 0 });
        return static_cast<int> (p.mixer.size()) - 1;
    }

    /** No saved role anywhere: every role is guessed again each time the song opens. */
    model::Project guessedSong()
    {
        model::Project p;
        for (const auto* name : { "Lead vox", "BGV", "Kick", "Room", "808", "Violin", "Nylon guitar", "Sax", "Something else" })
            (void) track (p, name);
        for (const int program : { 0, 4, 24, 40, 53, 56, 65, 85, 91 })
        {
            const auto id = p.addInstrument (model::gm::soundName (0, program), model::InstrumentKind::soundfont);
            p.findInstrument (id)->program = program;
        }
        return p;
    }

    /** Roles chosen by hand, one of them against its name, and one from a newer version. */
    model::Project chosenSong()
    {
        model::Project p;
        at (p, track (p, "Piano")).role = "pad";
        at (p, track (p, "Audio 2")).role = "leadGuitar";
        at (p, track (p, "Kick")).role = "drumBus";
        at (p, track (p, "Snare")).role = "fromTheFuture";
        return p;
    }

    /** Buses the user made, named like the planned factory groups, plus sends and a sidechain. */
    model::Project customRoutingSong()
    {
        model::Project p;
        const auto kick = track (p, "Kick");
        const auto bassTrack = track (p, "Bass DI");
        const auto violin = track (p, "Violin");
        const auto shaker = track (p, "Shaker");
        const auto bass = addBus (p, "Bass");
        const auto strings = addBus (p, "Strings");
        const auto percussion = addBus (p, "Percussion");
        at (p, bassTrack).output = bass;
        at (p, violin).output = strings;
        at (p, shaker).output = percussion;
        at (p, percussion).output = strings;
        at (p, violin).sends.push_back ({ percussion, 0.25f, true, false, false });
        (void) p.addEffect (bassTrack, "compressor");
        at (p, bassTrack).effects.back().sidechain = kick;
        (void) p.addEffect (violin, "mrAutoPitch");
        at (p, violin).effects.back().bypassed = true;
        return p;
    }

    /** Several instruments on one channel: drum voices, one family, and two families. */
    model::Project sharedChannelSong()
    {
        model::Project p;
        const auto share = [&p] (std::initializer_list<std::pair<int, model::InstrumentKind>> sounds)
        {
            int channel = 0;
            for (const auto& [program, kind] : sounds)
            {
                const auto id = p.addInstrument (kind == model::InstrumentKind::soundfont ? model::gm::soundName (0, program) : "Voice", kind);
                auto* i = p.findInstrument (id);
                i->program = program;
                if (channel == 0)
                    channel = i->mixerChannel;
                i->mixerChannel = channel;
            }
            at (p, channel).name = "Insert " + std::to_string (channel);
        };
        using K = model::InstrumentKind;
        share ({ { 0, K::kick }, { 0, K::snare } });
        share ({ { 40, K::soundfont }, { 41, K::soundfont } });
        share ({ { 73, K::soundfont }, { 40, K::soundfont } });
        return p;
    }

    /** A third-party plug-in that is not installed: its slot and saved state must survive. */
    model::Project missingPluginSong()
    {
        model::Project p;
        const auto channel = track (p, "Lead vocal");
        (void) p.addEffect (channel, "plugin");
        at (p, channel).effects.back().pluginPath = "C:/Not Installed/Example.vst3";
        return p;
    }

    struct Song { const char* name; model::Project (*make)(); };
    constexpr Song songs[] = { { "guessed-roles", guessedSong }, { "chosen-roles", chosenSong },
                               { "custom-routing", customRoutingSong }, { "shared-channels", sharedChannelSong },
                               { "missing-plugin", missingPluginSong } };
}

TEST_CASE ("Factory routing baseline: earlier songs keep their roles and routing", "[factory-routing]")
{
    for (const auto& song : songs)
    {
        INFO (song.name);
        const auto file = fixture (juce::String (song.name) + ".mssong");
        if (recording())
            REQUIRE (app::saveProject (song.make(), file).ok());

        model::Project p;
        REQUIRE (app::loadProject (file, p).ok());
        checkText (juce::String (song.name) + ".txt", testing::describeSong (p));

        // Saving again keeps the picture, and a song with nothing new stays in format 3.
        const auto json = app::projectToJson (p);
        CHECK (static_cast<int> (juce::JSON::parse (json)["version"]) == 3);
        model::Project again;
        REQUIRE (app::projectFromJson (json, again).ok());
        CHECK (testing::describeSong (again) == testing::describeSong (p));
    }
}

TEST_CASE ("Factory routing baseline: the role of all 258 catalog entries", "[factory-routing]")
{
    const auto table = testing::describeCatalogRoles();
    CHECK (juce::StringArray::fromLines (juce::String::fromUTF8 (table.c_str()).trimEnd()).size() == 258);
    checkText ("catalog-roles.tsv", table);
}

TEST_CASE ("Factory routing baseline: a personal chain file replaces the factory set", "[factory-routing]")
{
    // Today's behaviour, recorded because chain file version 2 changes it: one personal chain
    // hides every factory chain.
    juce::TemporaryFile temp;
    const auto folder = temp.getFile().getSiblingFile (temp.getFile().getFileNameWithoutExtension() + " chains");
    REQUIRE (folder.createDirectory());
    REQUIRE (app::signalChains::userFile (folder).replaceWithText (
        R"({ "version": 1, "chains": [ { "role": "kick", "inserts": [ { "effect": "studioEq" } ] } ] })"));
    juce::StringArray problems;
    const auto set = app::signalChains::load (folder, problems);
    CHECK (problems.isEmpty());
    CHECK (set.chains.size() == 1);
    CHECK (set.chainFor ("kick") != nullptr);
    CHECK (set.chainFor ("snare") == nullptr);
    CHECK (app::signalChains::builtIn().chainFor ("snare") != nullptr);
    (void) folder.deleteRecursively();
}
