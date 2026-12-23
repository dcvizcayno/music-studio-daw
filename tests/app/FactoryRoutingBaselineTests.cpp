// What songs made before the factory routing work resolve to (ADR-0215, step 0). The files in
// tests/fixtures/factory-routing were written by the untouched app and must keep matching. To
// record them again on purpose, set MS_WRITE_ROUTING_BASELINE=1 and review the difference.

#include "SongBaseline.h"

#include "ProjectFile.h"
#include "SignalChainFile.h"

#include <ms/model/Rack.h>
#include <ms/model/Routing.h>

#include <catch2/catch_test_macros.hpp>

#include <map>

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

TEST_CASE ("Song version 4 is written only when a song holds factory data", "[factory-routing]")
{
    const auto version = [] (const model::Project& p) { return static_cast<int> (juce::JSON::parse (app::projectToJson (p))["version"]); };
    auto song = customRoutingSong();
    CHECK (version (song) == 3);
    CHECK_FALSE (app::projectToJson (song).contains ("roleRules"));   // nothing new in an earlier song

    // The rules alone lose nothing in an older build, so the song still opens there.
    song.roleRules = model::RoleRules::catalog;
    CHECK (version (song) == 3);
    model::Project back;
    REQUIRE (app::projectFromJson (app::projectToJson (song), back).ok());
    CHECK (back.roleRules == model::RoleRules::catalog);

    auto grouped = song;
    at (grouped, 5).factoryId = "bus.drums";
    CHECK (version (grouped) == 4);
    REQUIRE (app::projectFromJson (app::projectToJson (grouped), back).ok());
    CHECK (at (back, 5).factoryId == "bus.drums");

    auto chained = song;
    at (chained, 1).factoryChain = { "chain.kick", "tight", 7 };
    CHECK (version (chained) == 4);
    REQUIRE (app::projectFromJson (app::projectToJson (chained), back).ok());
    CHECK (at (back, 1).factoryChain == model::FactoryChainRef { "chain.kick", "tight", 7 });

    // Taking the factory data away makes it an ordinary song again.
    at (chained, 1).factoryChain = {};
    CHECK (version (chained) == 3);
    CHECK (app::projectFromJson (R"({"format":"music-studio-song","version":5})", back).failed());
}

TEST_CASE ("Damaged factory data in a song file is dropped, not trusted", "[factory-routing]")
{
    const auto load = [] (const juce::String& root, const juce::String& channel)
    {
        model::Project p;
        REQUIRE (app::projectFromJson ("{\"format\":\"music-studio-song\",\"version\":4," + root
                                       + "\"mixer\":[{\"name\":\"Master\"},{\"name\":\"Kick\"," + channel + "\"output\":0}]}", p).ok());
        REQUIRE (p.mixer.size() == 2);
        return p;
    };
    CHECK (load ("", "").roleRules == model::RoleRules::original);
    for (const auto* bad : { "\"roleRules\":\"2\",", "\"roleRules\":-1,", "\"roleRules\":null," })
        CHECK (load (bad, "").roleRules == model::RoleRules::original);

    CHECK (load ("", "\"factoryId\":42,").mixer[1].factoryId.empty());
    CHECK (load ("", "\"factoryId\":\"../bus\",").mixer[1].factoryId.empty());
    CHECK (load ("", "\"factoryId\":\"" + juce::String::repeatedString ("a", 65) + "\",").mixer[1].factoryId.empty());
    CHECK (load ("", "\"factoryChain\":{\"variant\":\"x\"},").mixer[1].factoryChain.empty());
    CHECK (load ("", "\"factoryChain\":{\"id\":\"chain.kick\",\"revision\":-9},").mixer[1].factoryChain.revision == 0);
}

TEST_CASE ("A channel state never carries or keeps what the app made a channel from", "[factory-routing]")
{
    auto song = customRoutingSong();
    at (song, 2).factoryId = "bus.bass";
    at (song, 2).factoryChain = { "chain.bass", "", 1 };
    const juce::TemporaryFile temp (app::channelStateExtension);
    REQUIRE (app::saveChannelState (at (song, 2), temp.getFile()).ok());
    CHECK_FALSE (temp.getFile().loadFileAsString().contains ("factory"));

    model::MixerChannel state;
    REQUIRE (app::loadChannelState (temp.getFile(), state).ok());
    REQUIRE (model::routing::applyChannelState (song, 2, state));
    CHECK (at (song, 2).factoryId == "bus.bass");      // still that group
    CHECK (at (song, 2).factoryChain.empty());         // no longer that chain
}

TEST_CASE ("A free factory group given to an instrument stops being that group", "[factory-routing]")
{
    model::Project p;
    const auto id = p.addInstrument ("Voice", model::InstrumentKind::synth);
    const auto free = addBus (p, "Drums bus");
    at (p, free).factoryId = "bus.drums";
    p.findInstrument (id)->mixerChannel = 0;
    p.mixer.erase (p.mixer.begin() + 1);   // the group is now the only free channel
    REQUIRE (model::rack::routeToFreeChannels (p, { id }) == 1);
    CHECK (at (p, 1).name == "Voice");
    CHECK (at (p, 1).factoryId.empty());
}

TEST_CASE ("A song on the original rules is never given one of the new roles", "[factory-routing]")
{
    const auto isNew = [] (model::roles::Role r) { return model::roles::info (r).parent != model::roles::Role::none; };
    for (const auto& song : songs)
    {
        const auto p = song.make();
        for (int c = 1; c < static_cast<int> (p.mixer.size()); ++c)
            CHECK_FALSE (isNew (model::roles::channelRole (p, c).role));
    }
    for (const auto& row : model::instruments::inventory())
        CHECK_FALSE (isNew (model::roles::guessFromName (row.displayName)));
}

TEST_CASE ("Every role can be chosen, saved and opened; the new ones need version 4", "[factory-routing]")
{
    for (const auto& r : model::roles::all())
        for (const auto rules : { model::RoleRules::original, model::RoleRules::catalog })
        {
            INFO (r.id);
            auto song = customRoutingSong();
            song.roleRules = rules;
            at (song, 1).role = r.id;
            const auto json = app::projectToJson (song);
            CHECK (static_cast<int> (juce::JSON::parse (json)["version"]) == (r.parent != model::roles::Role::none ? 4 : 3));
            model::Project back;
            REQUIRE (app::projectFromJson (json, back).ok());
            CHECK (model::roles::channelRole (back, 1).role == r.role);   // the choice wins under both rules
            CHECK_FALSE (model::roles::channelRole (back, 1).guessed);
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

TEST_CASE ("All 258 catalog entries get the approved role in a song on the catalog rules", "[factory-routing]")
{
    const auto read = [] (const juce::String& text)
    {
        std::map<std::string, std::string> out;
        for (const auto& line : juce::StringArray::fromLines (text.trimEnd()))
        {
            const auto cells = juce::StringArray::fromTokens (line, "\t", "");
            out[cells[0].toStdString()] = cells[2].toStdString();
        }
        return out;
    };
    const auto approved = read (fixture ("catalog-roles-approved.tsv").loadFileAsString());
    const auto before = read (fixture ("catalog-roles.tsv").loadFileAsString());
    const auto now = read (juce::String::fromUTF8 (testing::describeCatalogRoles (model::RoleRules::catalog).c_str()));
    REQUIRE (approved.size() == 258);
    REQUIRE (now.size() == 258);
    int changed = 0;
    for (const auto& [id, role] : approved)
    {
        INFO (id);
        const auto table = model::roles::catalogRoleFor (id);
        CHECK ((table ? testing::roleId (*table) : "none") == role);
        // A drum key (D35 to D81) plays as part of a kit, and N03 is the whole six-voice kit, so
        // for those the table is the test; the rest go through a real channel.
        if (id[0] == 'D' || id == "N03")
            continue;
        CHECK (now.at (id) == role);
        changed += now.at (id) != before.at (id) ? 1 : 0;
    }
    CHECK (changed == 74);
}

TEST_CASE ("Who named a channel survives saving, and earlier songs do not mention it", "[factory-routing]")
{
    model::Project p;
    p.roleRules = model::RoleRules::catalog;
    const auto id = p.addInstrument ("Voice Oohs", model::InstrumentKind::plugin, "x.vst3");
    const auto channel = p.findInstrument (id)->mixerChannel;
    p.findInstrument (id)->name = "Some plugin";
    CHECK (model::roles::channelRole (p, channel).role == model::roles::Role::none);   // the app's name is no evidence

    model::Project back;
    REQUIRE (app::projectFromJson (app::projectToJson (p), back).ok());
    CHECK (model::roles::channelRole (back, channel).role == model::roles::Role::none);

    at (back, channel).name = "Violin";   // typed by the user
    REQUIRE (app::projectFromJson (app::projectToJson (back), p).ok());
    CHECK (model::roles::channelRole (p, channel).role == model::roles::Role::violins);

    p.roleRules = model::RoleRules::original;
    at (p, channel).name = at (p, channel).autoName = "Voice Oohs";
    CHECK_FALSE (app::projectToJson (p).contains ("autoName"));
}
