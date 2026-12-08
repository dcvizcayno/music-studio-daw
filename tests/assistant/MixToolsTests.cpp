#include <ms/assistant/SongTools.h>
#include <ms/model/Routing.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <map>

using namespace ms;
using namespace ms::assistant;

namespace
{
    juce::var json (const juce::String& text) { return juce::JSON::parse (text); }
    juce::String id (model::Id i) { return juce::String (static_cast<juce::int64> (i)); }

    /** An audio track with a mixer channel of its own. */
    model::Id audioTrack (model::Project& p, const std::string& name)
    {
        const auto t = p.addTrack (name, model::TrackKind::audio);
        p.mixer.push_back ({ name, 0.8f, 0.0f, false, false, {}, {}, 0 });
        p.findTrack (t)->mixerChannel = static_cast<int> (p.mixer.size()) - 1;
        return t;
    }

    int channelOf (const model::Project& p, model::Id t) { return p.findTrack (t)->mixerChannel; }

    const model::Effect* effect (const model::Project& p, int ch, const char* type)
    {
        for (const auto& e : p.mixer[static_cast<size_t> (ch)].effects)
            if (e.type == type) return &e;
        return nullptr;
    }

    struct StageHost : StudioHost
    {
        std::vector<MixStage> stages;
        juce::var transportState() override { return {}; }
        juce::String play() override { return {}; }
        juce::String stop() override { return {}; }
        juce::String record() override { return {}; }
        juce::String goToBeat (double) override { return {}; }
        juce::String save() override { return {}; }
        juce::String undo() override { return {}; }
        juce::String redo() override { return {}; }
        std::vector<std::string> inputs() override { return {}; }
        juce::var liveLevels() override { return {}; }
        ToolResult analyse (const juce::String& tool, const juce::var&) override { return ToolResult::success (tool, {}); }
        std::vector<MixStage>& mixStages() override { return stages; }
        std::vector<PluginChoice> plugins() override { return {}; }
    };
}

TEST_CASE ("Mix presets shape a track's EQ and compressor", "[assistant][mixgoals]")
{
    model::Project p;
    const auto vox = audioTrack (p, "Lead Vocal");
    const auto ch = channelOf (p, vox);

    auto r = SongTools::run (p, "apply_mix_preset", json ("{\"track_id\": " + id (vox) + ", \"preset\": \"vocal_clarity\"}"));
    REQUIRE (r.ok);
    const auto* eq = effect (p, ch, "eq");
    const auto* comp = effect (p, ch, "compressor");
    REQUIRE (eq != nullptr);
    REQUIRE (comp != nullptr);
    CHECK (eq->params.at ("lowCut") == 100.0f);
    CHECK (eq->params.at ("highGain") > 0.0f);
    CHECK (comp->params.at ("ratio") == 3.0f);

    // A second preset adjusts the same inserts instead of stacking more.
    REQUIRE (SongTools::run (p, "apply_mix_preset", json ("{\"track_id\": " + id (vox) + ", \"preset\": \"warm_vocal\"}")).ok);
    CHECK (p.mixer[static_cast<size_t> (ch)].effects.size() == 2);
    CHECK (effect (p, ch, "eq")->params.at ("lowCut") == 80.0f);

    CHECK_FALSE (SongTools::run (p, "apply_mix_preset", json ("{\"track_id\": " + id (vox) + ", \"preset\": \"shiny\"}")).ok);
    CHECK_FALSE (SongTools::run (p, "apply_mix_preset", json ("{\"preset\": \"warm_vocal\"}")).ok);
    const auto toMaster = p.addTrack ("Loose", model::TrackKind::audio);
    CHECK_FALSE (SongTools::run (p, "apply_mix_preset", json ("{\"track_id\": " + id (toMaster) + ", \"preset\": \"warm_vocal\"}")).ok);
}

TEST_CASE ("Dynamics goals move compression the right way", "[assistant][mixgoals]")
{
    model::Project p;
    const auto drums = audioTrack (p, "Drums");
    const auto ch = channelOf (p, drums);

    REQUIRE (SongTools::run (p, "set_dynamics", json ("{\"track_id\": " + id (drums) + ", \"goal\": \"gentler\", \"amount\": 0.5}")).ok);
    const auto gentleRatio = effect (p, ch, "compressor")->params.at ("ratio");
    REQUIRE (SongTools::run (p, "set_dynamics", json ("{\"track_id\": " + id (drums) + ", \"goal\": \"tighter\", \"amount\": 0.8}")).ok);
    const auto* comp = effect (p, ch, "compressor");
    CHECK (comp->params.at ("ratio") > gentleRatio);
    CHECK (comp->params.at ("threshold") < -20.0f);
    CHECK_FALSE (comp->bypassed);

    REQUIRE (SongTools::run (p, "set_dynamics", json ("{\"track_id\": " + id (drums) + ", \"goal\": \"natural\"}")).ok);
    CHECK (effect (p, ch, "compressor")->bypassed);
    CHECK_FALSE (SongTools::run (p, "set_dynamics", json ("{\"track_id\": " + id (drums) + ", \"goal\": \"tighter\", \"amount\": 2}")).ok);
}

TEST_CASE ("Reverb space shares one bus per character", "[assistant][mixgoals]")
{
    model::Project p;
    const auto vox = audioTrack (p, "Vocal");
    const auto gtr = audioTrack (p, "Guitar");

    auto r = SongTools::run (p, "set_reverb_space", json ("{\"track_id\": " + id (vox) + ", \"character\": \"hall\", \"amount\": 0.3}"));
    REQUIRE (r.ok);
    const int bus = r.data["bus_channel"];
    REQUIRE (bus > 0);
    CHECK (p.mixer[static_cast<size_t> (bus)].name == "Hall reverb bus");
    const auto* rev = effect (p, bus, "reverb");
    REQUIRE (rev != nullptr);
    CHECK (rev->params.at ("size") > 0.8f);
    CHECK (rev->params.at ("mix") == 1.0f);
    const auto& sends = p.mixer[static_cast<size_t> (channelOf (p, vox))].sends;
    REQUIRE (sends.size() == 1);
    CHECK (sends.front().target == bus);
    CHECK_THAT (sends.front().level, Catch::Matchers::WithinAbs (0.3, 1.0e-4));

    // The guitar joins the same hall; asking again changes the level, not the number of sends.
    REQUIRE (SongTools::run (p, "set_reverb_space", json ("{\"track_id\": " + id (gtr) + ", \"character\": \"hall\", \"amount\": 0.2}")).ok);
    REQUIRE (SongTools::run (p, "set_reverb_space", json ("{\"track_id\": " + id (vox) + ", \"character\": \"hall\", \"amount\": 0.5}")).ok);
    const auto mixerSize = p.mixer.size();
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, vox))].sends.size() == 1);
    CHECK_THAT (p.mixer[static_cast<size_t> (channelOf (p, vox))].sends.front().level, Catch::Matchers::WithinAbs (0.5, 1.0e-4));
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, gtr))].sends.front().target == bus);
    CHECK (p.mixer.size() == mixerSize);
}

TEST_CASE ("Bus glue and master profiles set up compression and the limiter", "[assistant][mixgoals]")
{
    model::Project p;
    const auto bus = model::routing::addBus (p, "Drum bus");
    REQUIRE (bus > 0);
    REQUIRE (SongTools::run (p, "set_bus_glue", json ("{\"channel\": " + juce::String (bus) + ", \"amount\": 0.25}")).ok);
    const auto* glue = effect (p, bus, "compressor");
    REQUIRE (glue != nullptr);
    CHECK (glue->params.at ("ratio") < 3.0f);
    CHECK (glue->params.at ("attack") >= 30.0f);

    // An existing limiter at the front moves to the end.
    p.addEffect (0, "limiter");
    auto r = SongTools::run (p, "set_master_profile", json ("{\"profile\": \"streaming_balanced\"}"));
    REQUIRE (r.ok);
    CHECK (static_cast<double> (r.data["target_lufs"]) == -14.0);
    const auto& fx = p.mixer[0].effects;
    REQUIRE (fx.size() == 3);
    CHECK (fx.back().type == "limiter");
    CHECK (fx.back().params.at ("ceiling") == -1.0f);
    CHECK (effect (p, 0, "eq")->params.at ("lowCut") == 25.0f);

    REQUIRE (SongTools::run (p, "set_master_profile", json ("{\"profile\": \"off\"}")).ok);
    CHECK (effect (p, 0, "limiter")->bypassed);
    CHECK (effect (p, 0, "compressor")->bypassed);
    CHECK_FALSE (effect (p, 0, "eq")->bypassed);
}

TEST_CASE ("Track levels move faders for audio and instruments for MIDI", "[assistant][mixgoals]")
{
    model::Project p;
    const auto vox = audioTrack (p, "Vocal");
    const auto ch = channelOf (p, vox);
    REQUIRE (SongTools::run (p, "adjust_track_level", json ("{\"track_id\": " + id (vox) + ", \"change_db\": -6}")).ok);
    CHECK_THAT (p.mixer[static_cast<size_t> (ch)].volume, Catch::Matchers::WithinAbs (0.8 * 0.501187, 1.0e-3));

    auto r = SongTools::run (p, "adjust_track_level", json ("{\"track_id\": " + id (vox) + ", \"change_db\": 24}"));
    REQUIRE (r.ok);
    CHECK (p.mixer[static_cast<size_t> (ch)].volume == 1.25f);
    CHECK (r.data["note"].toString().isNotEmpty());

    const auto piano = p.addInstrument ("Piano", model::InstrumentKind::synth);
    const auto pat = p.addPattern ("Chords");
    model::Note n;
    n.id = p.newId();
    n.lengthBeats = 1.0;
    p.findPattern (pat)->notes[piano].push_back (n);
    const auto midi = p.addTrack ("Piano", model::TrackKind::midi);
    p.addPatternClip (midi, pat, 0.0);
    const auto before = p.findInstrument (piano)->volume;
    REQUIRE (SongTools::run (p, "adjust_track_level", json ("{\"track_id\": " + id (midi) + ", \"change_db\": -3}")).ok);
    CHECK (p.findInstrument (piano)->volume < before);
    CHECK_FALSE (SongTools::run (p, "adjust_track_level", json ("{\"track_id\": " + id (midi) + ", \"change_db\": 99}")).ok);
}

TEST_CASE ("Role buses group tracks by what they play", "[assistant][mixgoals]")
{
    model::Project p;
    const auto kick = audioTrack (p, "Kick");
    const auto snare = audioTrack (p, "Snare");
    const auto vox = audioTrack (p, "Lead Vocal");
    const auto gtr = audioTrack (p, "Guitar");
    const auto odd = audioTrack (p, "Take 7");

    // suggest_roles changes nothing.
    const auto mixerBefore = p.mixer.size();
    auto s = SongTools::run (p, "suggest_roles", {});
    REQUIRE (s.ok);
    CHECK (p.mixer.size() == mixerBefore);
    std::map<juce::String, juce::String> roles;
    for (const auto& t : *s.data["tracks"].getArray())
        roles[t["track"].toString()] = t["role"].toString();
    CHECK (roles["Kick"] == "Drums");
    CHECK (roles["Snare"] == "Drums");
    CHECK (roles["Lead Vocal"] == "Vocals");
    CHECK (roles["Guitar"] == "Guitars");
    CHECK (roles["Take 7"] == "unclear");

    REQUIRE (SongTools::run (p, "create_role_buses", {}).ok);
    const auto busNamed = [&p] (const char* name)
    {
        for (size_t c = 1; c < p.mixer.size(); ++c)
            if (p.mixer[c].name == name) return static_cast<int> (c);
        return -1;
    };
    const auto drums = busNamed ("Drums bus");
    REQUIRE (drums > 0);
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, kick))].output == drums);
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, snare))].output == drums);
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, vox))].output == busNamed ("Vocals bus"));
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, gtr))].output == busNamed ("Guitars bus"));
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, odd))].output == 0);

    // Running it again reuses the buses.
    const auto size = p.mixer.size();
    REQUIRE (SongTools::run (p, "create_role_buses", {}).ok);
    CHECK (p.mixer.size() == size);
}

TEST_CASE ("Mix stages commit and revert a set of mix changes", "[assistant][mixgoals]")
{
    model::Project p;
    const auto vox = audioTrack (p, "Lead Vocal");
    const auto drums = audioTrack (p, "Drums");
    const auto pattern = p.addPattern ("Idea");
    StageHost host;

    CHECK_FALSE (SongTools::run (p, "mix_stage", json ("{\"action\": \"start\"}")).ok);   // needs the app
    CHECK_FALSE (SongTools::run (p, "mix_stage", json ("{\"action\": \"commit\"}"), &host).ok);   // nothing started

    REQUIRE (SongTools::run (p, "mix_stage", json ("{\"action\": \"start\", \"label\": \"Vocal\"}"), &host).ok);
    REQUIRE (SongTools::run (p, "apply_mix_preset", json ("{\"track_id\": " + id (vox) + ", \"preset\": \"vocal_clarity\"}")).ok);
    auto c = SongTools::run (p, "mix_stage", json ("{\"action\": \"commit\"}"), &host);
    REQUIRE (c.ok);
    REQUIRE (host.stages.size() == 1);
    CHECK (host.stages[0].committed);
    CHECK (host.stages[0].summary == "1 mix change");

    REQUIRE (SongTools::run (p, "mix_stage", json ("{\"action\": \"start\", \"label\": \"Buses\"}"), &host).ok);
    REQUIRE (SongTools::run (p, "create_role_buses", {}).ok);
    REQUIRE (SongTools::run (p, "set_reverb_space", json ("{\"track_id\": " + id (drums) + ", \"character\": \"room\", \"amount\": 0.2}")).ok);
    p.findPattern (pattern)->name = "Idea 2";   // not part of the mix: stays after a revert

    CHECK (SongTools::destructiveAction ("mix_stage", json ("{\"action\": \"revert\"}")).isNotEmpty());
    CHECK (SongTools::destructiveAction ("mix_stage", json ("{\"action\": \"start\"}")).isEmpty());
    auto r = SongTools::run (p, "mix_stage", json ("{\"action\": \"revert\"}"), &host);
    REQUIRE (r.ok);
    CHECK (host.stages.size() == 1);
    CHECK (p.mixer.size() == 3);   // master, vocal, drums: the role and reverb buses are gone
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, drums))].sends.empty());
    CHECK (p.mixer[static_cast<size_t> (channelOf (p, drums))].output == 0);
    CHECK (effect (p, channelOf (p, vox), "eq") != nullptr);   // the committed vocal stage stays
    CHECK (p.findPattern (pattern)->name == "Idea 2");
    for (const auto& t : p.tracks)
        CHECK (t.mixerChannel < static_cast<int> (p.mixer.size()));

    auto l = SongTools::run (p, "mix_stage", json ("{\"action\": \"list\"}"), &host);
    REQUIRE (l.ok);
    CHECK (l.data["stages"].size() == 1);
}
