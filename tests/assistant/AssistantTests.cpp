#include <ms/model/Harmony.h>
#include <ms/assistant/AnthropicClient.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <deque>

using namespace ms;
using namespace ms::assistant;

namespace
{
    juce::var json (const char* text) { return juce::JSON::parse (juce::String (text)); }

    juce::var jsonWithIds (juce::String text, std::initializer_list<std::pair<const char*, model::Id>> ids)
    {
        for (const auto& [token, id] : ids)
            text = text.replace (token, juce::String (static_cast<juce::int64> (id)));
        return juce::JSON::parse (text);
    }

    /** Plays back scripted responses and records every request it received. */
    struct ScriptedModel : ModelClient
    {
        std::deque<ModelResponse> script;
        std::vector<ModelRequest> requests;

        juce::String displayName() const override { return "scripted"; }

        ModelResponse complete (const ModelRequest& r, const std::atomic<bool>&) override
        {
            requests.push_back (r);
            if (script.empty())
                return { { Block::makeText ("done") }, false, false, {} };
            auto next = script.front();
            script.pop_front();
            return next;
        }

        void toolCall (const char* id, const char* name, juce::var input)
        {
            Block b;
            b.type = Block::Type::toolUse;
            b.toolId = id;
            b.toolName = name;
            b.input = std::move (input);
            script.push_back ({ { Block::makeText ("Working on it."), b }, true, false, {} });
        }
    };
}

TEST_CASE ("Note names parse and print", "[assistant]")
{
    CHECK (parseKey ("C4") == 60);
    CHECK (parseKey ("A4") == 69);
    CHECK (parseKey ("F#2") == 42);
    CHECK (parseKey ("Bb3") == 58);
    CHECK (parseKey ("C-1") == 0);
    CHECK (parseKey (juce::var (64)) == 64);
    CHECK (parseKey ("H2") == -1);
    CHECK (parseKey ("C") == -1);
    CHECK (parseKey (juce::var (200)) == -1);
    CHECK (keyName (60) == "C4");
    CHECK (keyName (61) == "C#4");
}

TEST_CASE ("Every tool has a valid object schema", "[assistant]")
{
    REQUIRE (SongTools::specs().size() >= 15);
    for (const auto& s : SongTools::specs())
    {
        INFO (s.name.toStdString());
        CHECK (s.name.containsOnly ("abcdefghijklmnopqrstuvwxyz_"));
        CHECK (s.description.isNotEmpty());
        CHECK (s.inputSchema["type"] == juce::var ("object"));
        for (const auto& req : *s.inputSchema["required"].getArray())
            CHECK (s.inputSchema["properties"].hasProperty (req.toString()));
    }
}

TEST_CASE ("Tools build a song from scratch", "[assistant]")
{
    model::Project p;

    auto r = SongTools::run (p, "set_song", json (R"({"bpm": 92, "time_signature": "4/4", "loop_start_bar": 1, "loop_end_bar": 5})"));
    REQUIRE (r.ok);
    CHECK (p.bpm == 92.0);
    CHECK (p.loopEndBeat == 16.0);

    r = SongTools::run (p, "add_instrument", json (R"({"name": "Kick", "type": "kick"})"));
    REQUIRE (r.ok);
    const auto kick = static_cast<model::Id> (static_cast<juce::int64> (r.data["id"]));

    r = SongTools::run (p, "add_instrument", json (R"({"name": "Bass", "type": "synth", "preset": "bass"})"));
    REQUIRE (r.ok);
    const auto bass = static_cast<model::Id> (static_cast<juce::int64> (r.data["id"]));
    CHECK (p.findInstrument (bass)->preset == "bass");

    r = SongTools::run (p, "add_pattern", json (R"({"name": "Groove", "length_bars": 2})"));
    REQUIRE (r.ok);
    const auto pat = static_cast<model::Id> (static_cast<juce::int64> (r.data["id"]));
    CHECK (p.findPattern (pat)->lengthSteps == 32);

    REQUIRE (SongTools::run (p, "set_steps", jsonWithIds (R"({"pattern_id": PAT, "instrument_id": KICK, "steps": [0, 8, 16, 24]})",
                                                          { { "PAT", pat }, { "KICK", kick } })).ok);
    CHECK (p.findPattern (pat)->steps[kick][8] == 100);

    REQUIRE (SongTools::run (p, "add_notes", jsonWithIds (R"({"pattern_id": PAT, "instrument_id": BASS,
        "notes": [{"key": "E2", "start_beat": 0, "length_beats": 1.5, "velocity": 110},
                  {"key": "G2", "start_beat": 2, "length_beats": 1}]})", { { "PAT", pat }, { "BASS", bass } })).ok);
    REQUIRE (p.findPattern (pat)->notes[bass].size() == 2);
    CHECK (p.findPattern (pat)->notes[bass][0].key == 40);

    r = SongTools::run (p, "add_track", json (R"({"name": "Beat"})"));
    REQUIRE (r.ok);
    const auto track = static_cast<model::Id> (static_cast<juce::int64> (r.data["id"]));

    REQUIRE (SongTools::run (p, "place_pattern", jsonWithIds (R"({"track_id": TRK, "pattern_id": PAT, "start_bar": 1, "repeat": 4})",
                                                              { { "TRK", track }, { "PAT", pat } })).ok);
    REQUIRE (p.findTrack (track)->clips.size() == 4);
    CHECK (p.findTrack (track)->clips[3].startBeat == 24.0);

    const auto ch = p.findInstrument (bass)->mixerChannel;
    REQUIRE (SongTools::run (p, "set_mixer_channel", json (("{\"channel\": " + juce::String (ch) + ", \"volume_db\": -6, \"pan\": -0.3}").toRawUTF8())).ok);
    CHECK_THAT (p.mixer[static_cast<size_t> (ch)].volume, Catch::Matchers::WithinAbs (0.501, 0.002));
    REQUIRE (SongTools::run (p, "set_mixer_channel", json (("{\"channel\": " + juce::String (ch) + ", \"mono\": true}").toRawUTF8())).ok);
    CHECK (p.mixer[static_cast<size_t> (ch)].mono);

    // Changing the pattern length updates its clips.
    REQUIRE (SongTools::run (p, "set_pattern", jsonWithIds (R"({"pattern_id": PAT, "length_bars": 1})", { { "PAT", pat } })).ok);
    CHECK (p.findTrack (track)->clips[0].lengthBeats == 4.0);
    CHECK (p.findPattern (pat)->steps[kick].size() == 16);

    REQUIRE (SongTools::run (p, "remove_clips", jsonWithIds (R"({"track_id": TRK, "from_bar": 3})", { { "TRK", track } })).ok);
    CHECK (p.findTrack (track)->clips.size() == 1);

    const auto song = SongTools::describeSong (p);
    CHECK (song["bpm"] == juce::var (92.0));
    CHECK (song["instruments"].size() == 2);
    CHECK (song["tracks"][0]["clips"].size() == 1);
}

TEST_CASE ("Bad tool input is rejected without changing the song", "[assistant]")
{
    auto p = model::Project::createDemo();
    const auto before = p.revision();
    const auto patId = p.patterns.front().id;
    const auto instId = p.instruments.front().id;

    CHECK_FALSE (SongTools::run (p, "set_song", json (R"({"bpm": 9000})")).ok);
    CHECK_FALSE (SongTools::run (p, "set_song", json (R"({"time_signature": "4/5"})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_instrument", json (R"({"name": "X", "type": "theremin"})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_instrument", json (R"({"name": "X", "type": "kick", "preset": "pad"})")).ok);
    CHECK_FALSE (SongTools::run (p, "set_steps", jsonWithIds (R"({"pattern_id": P, "instrument_id": I, "steps": [99]})",
                                                              { { "P", patId }, { "I", instId } })).ok);
    CHECK_FALSE (SongTools::run (p, "add_notes", jsonWithIds (R"({"pattern_id": P, "instrument_id": I, "notes": [{"key": "Z9", "start_beat": 0, "length_beats": 1}]})",
                                                              { { "P", patId }, { "I", instId } })).ok);
    CHECK_FALSE (SongTools::run (p, "set_instrument", json (R"({"instrument_id": 999999, "muted": true})")).ok);
    CHECK_FALSE (SongTools::run (p, "set_mixer_channel", json (R"({"channel": 0, "solo": true})")).ok);
    CHECK_FALSE (SongTools::run (p, "nope", {}).ok);
    CHECK_FALSE (SongTools::run (p, "get_pattern", juce::var ("not an object")).ok);

    CHECK (p.revision() == before);
}

TEST_CASE ("Conversation runs the tool loop and keeps a valid transcript", "[assistant]")
{
    model::Project p;
    ScriptedModel model;
    model.toolCall ("t1", "set_song", json (R"({"bpm": 140})"));
    model.toolCall ("t2", "add_instrument", json (R"({"name": "Lead", "type": "theremin"})"));  // fails, model sees the error
    model.toolCall ("t3", "add_instrument", json (R"({"name": "Lead", "type": "synth", "preset": "lead"})"));
    model.script.push_back ({ { Block::makeText ("Set the tempo to 140 and added a lead synth.") }, false, false, {} });

    Conversation convo (Conversation::defaultSystemPrompt());
    std::vector<Activity> log;
    std::atomic<bool> cancel { false };

    const auto edits = convo.send (model, "make it faster and add a lead",
                                   [&p] (const juce::String& n, const juce::var& in) { return SongTools::run (p, n, in); },
                                   [&log] (const Activity& a) { log.push_back (a); }, cancel);

    CHECK (edits == 2);
    CHECK (p.bpm == 140.0);
    REQUIRE (p.instruments.size() == 1);
    CHECK (p.instruments[0].preset == "lead");
    REQUIRE (model.requests.size() == 4);

    // The failed call's result went back to the model as an error.
    const auto& third = model.requests[2].messages;
    const auto& lastResult = third.back().content.front();
    CHECK (lastResult.type == Block::Type::toolResult);
    CHECK (lastResult.isError);
    CHECK (lastResult.toolId == "t2");

    // Transcript alternates roles and ends with the assistant.
    const auto& t = convo.transcript();
    for (size_t i = 1; i < t.size(); ++i)
        CHECK (t[i].role != t[i - 1].role);
    CHECK (t.back().role == Message::Role::assistant);
    CHECK (log.back().kind == Activity::Kind::finished);
}

TEST_CASE ("A model error leaves the transcript as it was", "[assistant]")
{
    model::Project p;
    ScriptedModel model;
    model.toolCall ("t1", "set_song", json (R"({"bpm": 100})"));
    model.script.push_back ({ {}, false, false, "Network unreachable" });

    Conversation convo ("test");
    std::vector<Activity> log;
    std::atomic<bool> cancel { false };
    convo.send (model, "slow down", [&p] (const juce::String& n, const juce::var& in) { return SongTools::run (p, n, in); },
                [&log] (const Activity& a) { log.push_back (a); }, cancel);

    CHECK (convo.transcript().empty());
    CHECK (log.back().kind == Activity::Kind::error);
    CHECK (log.back().text == "Network unreachable");
}

TEST_CASE ("The step budget stops a runaway loop", "[assistant]")
{
    model::Project p;
    ScriptedModel model;
    for (int i = 0; i < 10; ++i)
        model.toolCall ("t", "get_song", {});

    Conversation convo ("test");
    std::atomic<bool> cancel { false };
    convo.send (model, "loop", [&p] (const juce::String& n, const juce::var& in) { return SongTools::run (p, n, in); },
                [] (const Activity&) {}, cancel, 3);

    CHECK (model.requests.size() == 3);
    CHECK (convo.transcript().back().role == Message::Role::assistant);
}

TEST_CASE ("Claude request and response mapping", "[assistant][anthropic]")
{
    AnthropicSettings s;
    s.apiKey = "test";
    ModelRequest req;
    req.system = "sys";
    req.tools = &SongTools::specs();

    Block use;
    use.type = Block::Type::toolUse;
    use.toolId = "toolu_1";
    use.toolName = "set_song";
    use.input = json (R"({"bpm": 99})");
    Block thinking;
    thinking.type = Block::Type::opaque;
    thinking.raw = json (R"({"type": "thinking", "thinking": "", "signature": "abc"})");

    req.messages.push_back ({ Message::Role::user, { Block::makeText ("hi") } });
    req.messages.push_back ({ Message::Role::assistant, { thinking, use } });
    req.messages.push_back ({ Message::Role::user, { Block::makeToolResult ("toolu_1", "Error: nope", true) } });

    const auto body = juce::JSON::parse (AnthropicClient::buildRequestBody (req, s));
    CHECK (body["model"] == juce::var ("claude-opus-5-5"));
    CHECK (body["output_config"]["effort"] == juce::var ("medium"));
    CHECK (body["fallbacks"] == juce::var ("default"));
    CHECK (body["tools"].size() == static_cast<int> (SongTools::specs().size()));
    CHECK (body["tools"][0]["input_schema"]["type"] == juce::var ("object"));
    CHECK (! body.hasProperty ("thinking"));
    CHECK (body["messages"][1]["content"][0]["signature"] == juce::var ("abc"));   // echoed unchanged
    CHECK (body["messages"][1]["content"][1]["type"] == juce::var ("tool_use"));
    CHECK (body["messages"][2]["content"][0]["is_error"] == juce::var (true));

    s.model = "claude-haiku-5-5";
    CHECK (! juce::JSON::parse (AnthropicClient::buildRequestBody (req, s)).hasProperty ("fallbacks"));

    const auto ok = AnthropicClient::parseResponse (200, R"({"content": [
        {"type": "thinking", "thinking": "", "signature": "s1"},
        {"type": "text", "text": "On it."},
        {"type": "tool_use", "id": "toolu_9", "name": "get_song", "input": {}}],
        "stop_reason": "tool_use"})");
    CHECK (ok.error.isEmpty());
    CHECK (ok.wantsTools);
    REQUIRE (ok.content.size() == 3);
    CHECK (ok.content[0].type == Block::Type::opaque);
    CHECK (ok.content[2].toolName == "get_song");

    CHECK (AnthropicClient::parseResponse (200, R"({"content": [], "stop_reason": "refusal"})").error.isNotEmpty());
    CHECK (AnthropicClient::parseResponse (200, R"({"content": [], "stop_reason": "max_tokens"})").truncated);
    const auto bad = AnthropicClient::parseResponse (401, R"({"type": "error", "error": {"type": "authentication_error", "message": "invalid x-api-key"}})");
    CHECK (bad.error.contains ("API key"));
    CHECK (bad.error.contains ("invalid x-api-key"));
}

TEST_CASE ("Streamed replies arrive piece by piece and rebuild every block", "[assistant][anthropic]")
{
    AnthropicSettings s;
    ModelRequest req;
    req.tools = &SongTools::specs();
    req.messages.push_back ({ Message::Role::user, { Block::makeText ("hi") } });
    const auto body = juce::JSON::parse (AnthropicClient::buildRequestBody (req, s));
    CHECK (body["stream"] == juce::var (true));
    CHECK (body["tools"][0]["eager_input_streaming"] == juce::var (true));

    const auto sse = juce::String::fromUTF8 (
        "event: message_start\r\ndata: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\",\"content\":[]}}\r\n\r\n"
        "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"Plan\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"signature_delta\",\"signature\":\"sig\"}}\n\n"
        "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
        "event: ping\ndata: {\"type\": \"ping\"}\n\n"
        "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"Setting the \"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"tempo \xc3\xa9.\"}}\n\n"
        "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
        "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":2,\"content_block\":{\"type\":\"tool_use\",\"id\":\"toolu_1\",\"name\":\"set_song\",\"input\":{}}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"bpm\\\": \"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"90}\"}}\n\n"
        "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":2}\n\n"
        "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"},\"usage\":{\"output_tokens\":12}}\n\n"
        "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n");

    juce::String shown;
    AnthropicClient::StreamParser parser ([&shown] (int block, const juce::String& t) { CHECK (block == 1); shown << t; });
    // Fed in awkward slices, as a network would.
    for (int i = 0; i < sse.length(); i += 7)
        parser.feed (sse.substring (i, i + 7));
    const auto r = parser.finish();
    CHECK (r.error.isEmpty());
    CHECK (r.wantsTools);
    CHECK (shown == juce::String::fromUTF8 ("Setting the tempo \xc3\xa9."));
    REQUIRE (r.content.size() == 3);
    CHECK (r.content[0].raw["thinking"] == juce::var ("Plan"));
    CHECK (r.content[0].raw["signature"] == juce::var ("sig"));
    CHECK (r.content[1].text == shown);
    CHECK (r.content[2].toolName == "set_song");
    CHECK (static_cast<int> (r.content[2].input["bpm"]) == 90);
    CHECK (r.content[2].raw["input"]["bpm"] == juce::var (90));   // echoed back with its input

    // A stream that ends early, or carries an error event, is an error, not a reply.
    AnthropicClient::StreamParser cut;
    cut.feed (sse.substring (0, 400));
    CHECK (cut.finish().error.isNotEmpty());
    AnthropicClient::StreamParser overloaded;
    overloaded.feed ("event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n");
    CHECK (overloaded.finish().error.contains ("overloaded"));
}

TEST_CASE ("Blocks before a mid-reply fallback that cannot be echoed are dropped", "[assistant][anthropic]")
{
    const auto r = AnthropicClient::parseResponse (200, R"({"content": [
        {"type": "thinking", "thinking": "a", "signature": "s"},
        {"type": "text", "text": "Partial"},
        {"type": "tool_use", "id": "toolu_x", "name": "get_song", "input": {}},
        {"type": "fallback", "from": {"model": "m1"}, "to": {"model": "m2"}},
        {"type": "thinking", "thinking": "b", "signature": "t"},
        {"type": "text", "text": "Done."}], "stop_reason": "end_turn"})");
    REQUIRE (r.content.size() == 4);
    CHECK (r.content[0].text == "Partial");
    CHECK (r.content[1].raw["type"] == juce::var ("fallback"));
    CHECK (r.content[2].raw["thinking"] == juce::var ("b"));
    CHECK (r.content[3].text == "Done.");
    CHECK_FALSE (r.wantsTools);
}

TEST_CASE ("A restored chat keeps turns alternating and ends with the assistant", "[assistant]")
{
    Conversation c ("sys");
    c.restore ({ { false, "orphan reply" }, { true, "make a beat" }, { false, "Done." }, { false, "Also set 90 BPM." },
                 { true, "louder" }, { false, "Raised it." }, { true, "unanswered" } });
    const auto& t = c.transcript();
    REQUIRE (t.size() == 4);
    CHECK (t[0].role == Message::Role::user);
    CHECK (t[1].content.size() == 2);
    CHECK (t[3].role == Message::Role::assistant);
}

TEST_CASE ("Claude client refuses to run without a key", "[assistant][anthropic]")
{
    AnthropicClient client ({});
    ModelRequest req;
    std::atomic<bool> cancel { false };
    CHECK (client.complete (req, cancel).error.contains ("API key"));
}

// Hidden: reaches api.anthropic.com with a deliberately invalid key to check the HTTPS path
// end to end (expects HTTP 401). Run with: ms_assistant_tests "[.network]"
TEST_CASE ("Claude client reaches the API", "[.network]")
{
    AnthropicSettings s;
    s.apiKey = "invalid-key-for-transport-test";
    AnthropicClient client (s);
    ModelRequest req;
    req.messages.push_back ({ Message::Role::user, { Block::makeText ("hi") } });
    std::atomic<bool> cancel { false };
    const auto r = client.complete (req, cancel);
    INFO (r.error.toStdString());
    CHECK (r.error.contains ("HTTP 401"));
}

TEST_CASE ("Effect and send tools edit the mixer and refuse bad input", "[assistant][mixer]")
{
    auto p = model::Project::createDemo();
    for (auto& m : p.mixer)   // start from a plain mixer, without the demo's effects and sends
    {
        m.effects.clear();
        m.sends.clear();
        m.output = 0;
    }
    const auto kick = p.instruments.front().mixerChannel;
    const auto bass = p.instruments[5].mixerChannel;
    REQUIRE (kick != bass);

    // A sidechained compressor on the bass, keyed by the kick.
    auto r = SongTools::run (p, "add_effect", json (("{\"channel\": " + juce::String (bass) + ", \"type\": \"compressor\", "
                                                     "\"params\": {\"ratio\": 8, \"threshold\": -30}, \"sidechain_channel\": "
                                                     + juce::String (kick) + "}").toRawUTF8()));
    REQUIRE (r.ok);
    REQUIRE (p.mixer[static_cast<size_t> (bass)].effects.size() == 1);
    const auto& comp = p.mixer[static_cast<size_t> (bass)].effects.back();
    CHECK (comp.params.at ("ratio") == 8.0f);
    CHECK (comp.sidechain == kick);
    const auto compId = comp.id;

    CHECK_FALSE (SongTools::run (p, "add_effect", json (R"({"channel": 1, "type": "fuzz"})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_effect", json (R"({"channel": 1, "type": "eq", "params": {"midGain": 40}})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_effect", json (R"({"channel": 1, "type": "eq", "params": {"wobble": 1}})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_effect", json (R"({"channel": 1, "type": "reverb", "sidechain_channel": 2})")).ok);
    CHECK (p.mixer[1].effects.empty());   // failed calls change nothing

    r = SongTools::run (p, "set_effect", jsonWithIds (R"({"effect_id": FX, "params": {"attack": 2}, "bypassed": true})", { { "FX", compId } }));
    REQUIRE (r.ok);
    CHECK (p.findEffect (compId)->params.at ("attack") == 2.0f);
    CHECK (p.findEffect (compId)->params.at ("ratio") == 8.0f);
    CHECK (p.findEffect (compId)->bypassed);

    // A reverb bus fed by a send.
    p.mixer.push_back ({ "Reverb bus", 1.0f, 0.0f, false, false, {}, {}, 0 });
    const auto busChannel = static_cast<int> (p.mixer.size()) - 1;
    REQUIRE (SongTools::run (p, "add_effect", json (("{\"channel\": " + juce::String (busChannel) + ", \"type\": \"reverb\", \"params\": {\"mix\": 1}}").toRawUTF8())).ok);
    REQUIRE (SongTools::run (p, "set_send", json (("{\"channel\": 2, \"target\": " + juce::String (busChannel) + ", \"level_db\": -12}").toRawUTF8())).ok);
    REQUIRE (p.mixer[2].sends.size() == 1);
    CHECK_THAT (juce::Decibels::gainToDecibels (p.mixer[2].sends[0].level), Catch::Matchers::WithinAbs (-12.0, 0.01));
    CHECK_FALSE (SongTools::run (p, "set_send", json (("{\"channel\": " + juce::String (busChannel) + ", \"target\": 2}").toRawUTF8())).ok);  // loop
    CHECK_FALSE (SongTools::run (p, "set_send", json (R"({"channel": 2, "target": 0})")).ok);  // master is not a send target

    // Routing a channel into a bus, and the loop guard on outputs.
    REQUIRE (SongTools::run (p, "set_mixer_channel", json (("{\"channel\": 3, \"output\": " + juce::String (busChannel) + "}").toRawUTF8())).ok);
    CHECK (p.mixer[3].output == busChannel);
    CHECK_FALSE (SongTools::run (p, "set_mixer_channel", json (("{\"channel\": " + juce::String (busChannel) + ", \"output\": 3}").toRawUTF8())).ok);

    // get_song shows it all.
    const auto song = SongTools::run (p, "get_song", juce::var()).data;
    const auto& bassChannel = song["mixer"][bass];
    CHECK (bassChannel["effects"][0]["type"].toString() == "compressor");
    CHECK (static_cast<int> (bassChannel["effects"][0]["sidechain_channel"]) == kick);
    CHECK (static_cast<int> (song["mixer"][2]["sends"][0]["target"]) == busChannel);

    REQUIRE (SongTools::run (p, "remove_effect", jsonWithIds (R"({"effect_id": FX})", { { "FX", compId } })).ok);
    CHECK (p.findEffect (compId) == nullptr);
    REQUIRE (SongTools::run (p, "set_send", json (("{\"channel\": 2, \"target\": " + juce::String (busChannel) + ", \"remove\": true}").toRawUTF8())).ok);
    CHECK (p.mixer[2].sends.empty());

    // Effects buses, group routing, batch sends, send polarity, direct outputs, removing a bus.
    const auto added = SongTools::run (p, "add_bus", json (R"({"effect": "delay"})"));
    REQUIRE (added.ok);
    const auto delayBus = static_cast<int> (added.data["channel"]);
    CHECK (p.mixer[static_cast<size_t> (delayBus)].name == "Delay bus");
    REQUIRE (SongTools::run (p, "route_channels", json (("{\"channels\": [1, 2], \"send_to\": " + juce::String (delayBus) + "}").toRawUTF8())).ok);
    CHECK (p.mixer[1].sends.back().target == delayBus);
    REQUIRE (SongTools::run (p, "set_send", json (("{\"channel\": 1, \"target\": " + juce::String (delayBus) + ", \"invert\": true, \"muted\": true}").toRawUTF8())).ok);
    CHECK (p.mixer[1].sends.back().inverted);
    CHECK (p.mixer[1].sends.back().muted);
    const auto grouped = SongTools::run (p, "route_channels", json (R"({"channels": [1, 2], "to_new_group": true})"));
    REQUIRE (grouped.ok);
    CHECK (p.mixer[1].output == static_cast<int> (grouped.data["channel"]));
    CHECK_FALSE (SongTools::run (p, "route_channels", json (R"({"channels": [1]})")).ok);
    REQUIRE (SongTools::run (p, "set_mixer_channel", json (R"({"channel": 2, "direct_out": 2})")).ok);
    CHECK (p.mixer[2].directOut == 2);
    const auto before = p.mixer.size();
    REQUIRE (SongTools::run (p, "remove_bus", json (("{\"channel\": " + juce::String (delayBus) + "}").toRawUTF8())).ok);
    CHECK (p.mixer.size() == before - 1);
    CHECK_FALSE (SongTools::run (p, "remove_bus", json (R"({"channel": 1})")).ok);   // an instrument plays through it
}

TEST_CASE ("set_track solos and reorders tracks", "[assistant][tracks]")
{
    auto p = model::Project::createDemo();
    REQUIRE (p.tracks.size() >= 2);
    const auto first = p.tracks.front().id;
    const auto args = [first] (const char* rest)
    {
        return json (("{\"track_id\": " + juce::String (static_cast<juce::int64> (first)) + ", " + rest + "}").toRawUTF8());
    };

    auto r = SongTools::run (p, "set_track", args ("\"solo\": true, \"position\": 2"));
    REQUIRE (r.ok);
    CHECK (p.tracks[1].id == first);
    CHECK (p.tracks[1].solo);
    CHECK (p.anyTrackSoloed());
    CHECK (r.summary.contains ("soloed"));
    CHECK (r.summary.contains ("position 2"));

    CHECK (SongTools::run (p, "set_track", args ("\"position\": 999")).ok);  // clamped to the last row
    CHECK (p.tracks.back().id == first);
    CHECK_FALSE (SongTools::run (p, "set_track", args ("\"position\": 0")).ok);

    const auto song = SongTools::run (p, "get_song", json ("{}"));
    REQUIRE (song.ok);
    CHECK (juce::JSON::toString (song.data).contains ("\"solo\": true"));
}

TEST_CASE ("Automation tools draw, edit and remove lanes and refuse bad input", "[assistant][automation]")
{
    auto p = model::Project::createDemo();
    p.automation.clear();
    const auto keys = p.instruments[6].mixerChannel;   // "Keys", which has an EQ in the demo

    // A fade-in on the keys, in dB.
    auto r = SongTools::run (p, "add_automation", json (("{\"channel\": " + juce::String (keys) + ", \"target\": \"volume\", "
                                                         "\"points\": [{\"bar\": 3, \"value\": 0}, {\"bar\": 1, \"value\": -60}]}").toRawUTF8()));
    INFO (r.error.toStdString());
    REQUIRE (r.ok);
    REQUIRE (p.automation.size() == 1);
    const auto& lane = p.automation.front();
    REQUIRE (lane.points.size() == 2);
    CHECK (lane.points[0].beat == 0.0);       // bar 1
    CHECK (lane.points[0].value == 0.0f);     // -60 dB = silent
    CHECK (lane.points[1].beat == 2.0 * p.beatsPerBar());
    CHECK_THAT (lane.points[1].value, Catch::Matchers::WithinAbs (1.0, 1.0e-6));   // 0 dB = unity
    const auto laneId = lane.id;

    // An effect sweep: the parameter's own units, checked against its range.
    const auto eq = p.mixer[static_cast<size_t> (keys)].effects.front().id;
    const auto eqArgs = [&] (const char* points)
    {
        return json (("{\"channel\": " + juce::String (keys) + ", \"target\": \"effect\", \"effect_id\": "
                      + juce::String (static_cast<juce::int64> (eq)) + ", \"param\": \"highCut\", \"points\": " + points + "}").toRawUTF8());
    };
    CHECK (SongTools::run (p, "add_automation", eqArgs ("[{\"bar\": 1, \"value\": 1500}, {\"bar\": 5, \"value\": 18000}]")).ok);
    CHECK_FALSE (SongTools::run (p, "add_automation", eqArgs ("[{\"bar\": 1, \"value\": 50}]")).ok);        // below the range
    CHECK_FALSE (SongTools::run (p, "add_automation", eqArgs ("[{\"bar\": 0, \"value\": 1500}]")).ok);      // bar 0
    CHECK_FALSE (SongTools::run (p, "add_automation", json (R"({"channel": 0, "target": "pan", "points": [{"bar": 1, "value": 0}]})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_automation", json (R"({"channel": 1, "target": "volume", "points": [{"bar": 1, "value": 6}]})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_automation", json (R"({"channel": 1, "target": "tempo", "points": [{"bar": 1, "value": 0}]})")).ok);
    CHECK (p.automation.size() == 2);   // failed calls add nothing

    const auto idText = juce::String (static_cast<juce::int64> (laneId));
    CHECK (SongTools::run (p, "set_automation", json (("{\"lane_id\": " + idText + ", \"enabled\": false}").toRawUTF8())).ok);
    CHECK_FALSE (p.findLane (laneId)->enabled);
    CHECK (SongTools::run (p, "set_automation", json (("{\"lane_id\": " + idText + ", \"mode\": \"latch\"}").toRawUTF8())).ok);
    CHECK (p.findLane (laneId)->mode == model::AutomationMode::latch);
    CHECK_FALSE (SongTools::run (p, "set_automation", json (("{\"lane_id\": " + idText + ", \"mode\": \"fast\"}").toRawUTF8())).ok);
    CHECK (SongTools::run (p, "set_automation", json (("{\"lane_id\": " + idText
                                                         + ", \"points\": [{\"bar\": 1, \"value\": -6, \"bend\": 0.5}, {\"bar\": 3, \"value\": 0}]}").toRawUTF8())).ok);
    CHECK_THAT (p.findLane (laneId)->points.front().curve, Catch::Matchers::WithinAbs (0.5, 1.0e-6));
    CHECK_FALSE (SongTools::run (p, "set_automation", json (("{\"lane_id\": " + idText
                                                               + ", \"points\": [{\"bar\": 1, \"value\": -6, \"bend\": 3}]}").toRawUTF8())).ok);

    const auto song = SongTools::run (p, "get_song", json ("{}"));
    REQUIRE (song.ok);
    const auto text = juce::JSON::toString (song.data);
    CHECK (text.contains ("\"automation\""));
    CHECK (text.contains ("highCut"));
    CHECK (text.contains ("\"bend\""));
    CHECK (text.contains ("latch"));

    CHECK (SongTools::run (p, "remove_automation", json (("{\"lane_id\": " + idText + "}").toRawUTF8())).ok);
    CHECK (p.findLane (laneId) == nullptr);

    // Removing the automated effect removes its lane.
    CHECK (SongTools::run (p, "remove_effect", json (("{\"effect_id\": " + juce::String (static_cast<juce::int64> (eq)) + "}").toRawUTF8())).ok);
    CHECK (p.automation.empty());
}

TEST_CASE ("Clip tools split clips and set audio clip gain and fades", "[assistant][clips]")
{
    auto p = model::Project::createDemo();
    const auto drums = p.tracks.front().id;
    const auto audio = p.addAudioClip (drums, "/audio/take.wav", 40.0, 8.0);
    const auto idText = juce::String (static_cast<juce::int64> (drums));
    const auto before = p.tracks.front().clips.size();

    auto r = SongTools::run (p, "split_clips", json (("{\"track_id\": " + idText + ", \"at_bar\": 12}").toRawUTF8()));   // beat 44
    INFO (r.error.toStdString());
    REQUIRE (r.ok);
    CHECK (p.tracks.front().clips.size() == before + 1);
    CHECK_FALSE (SongTools::run (p, "split_clips", json (("{\"track_id\": " + idText + ", \"at_bar\": 200}").toRawUTF8())).ok);

    r = SongTools::run (p, "edit_audio_clips", json (("{\"track_id\": " + idText + ", \"gain_db\": -6, \"fade_in_beats\": 1}").toRawUTF8()));
    INFO (r.error.toStdString());
    REQUIRE (r.ok);
    const auto* clip = p.findClip (audio);
    REQUIRE (clip != nullptr);
    CHECK_THAT (clip->gain, Catch::Matchers::WithinAbs (0.501, 0.001));
    CHECK (clip->fadeInBeats == 1.0);
    CHECK_FALSE (SongTools::run (p, "edit_audio_clips", json (("{\"track_id\": " + idText + "}").toRawUTF8())).ok);
    CHECK_FALSE (SongTools::run (p, "edit_audio_clips", json (("{\"track_id\": " + idText + ", \"gain_db\": 40}").toRawUTF8())).ok);
    CHECK (juce::JSON::toString (SongTools::run (p, "get_song", json ("{}")).data).contains ("fade_in_beats"));

    // Tempo matching: the clip remembers its recording and tempo; the app does the stretching.
    r = SongTools::run (p, "edit_audio_clips", json (("{\"track_id\": " + idText + ", \"source_bpm\": 96}").toRawUTF8()));
    REQUIRE (r.ok);
    clip = p.findClip (audio);
    CHECK (clip->sourceBpm == 96.0);
    CHECK (clip->tempoSourceFile == "/audio/take.wav");
    CHECK (juce::JSON::toString (SongTools::run (p, "get_song", json ("{}")).data).contains ("source_bpm"));
    CHECK_FALSE (SongTools::run (p, "edit_audio_clips", json (("{\"track_id\": " + idText + ", \"source_bpm\": 5}").toRawUTF8())).ok);
    REQUIRE (SongTools::run (p, "edit_audio_clips", json (("{\"track_id\": " + idText + ", \"source_bpm\": 0}").toRawUTF8())).ok);
    clip = p.findClip (audio);
    CHECK (clip->sourceBpm == 0.0);
    CHECK (clip->audioFile == "/audio/take.wav");
}

TEST_CASE ("The co-producer can quantize notes", "[assistant][recording]")
{
    model::Project p;
    const auto inst = p.addInstrument ("Keys", model::InstrumentKind::synth);
    const auto pat = p.addPattern ("A");
    p.addNote (pat, inst, { model::invalidId, 0.1, 0.5, 60, 0.8f });
    const auto args = "{\"pattern_id\": \"" + std::to_string (pat) + "\", \"instrument_id\": \"" + std::to_string (inst) + "\", \"grid\": \"1/16\"}";
    auto r = SongTools::run (p, "quantize_notes", juce::JSON::parse (juce::String (args)));
    REQUIRE (r.ok);
    CHECK (p.findPattern (pat)->notes[inst][0].startBeat == 0.0);

    const auto bad = "{\"pattern_id\": \"" + std::to_string (pat) + "\", \"instrument_id\": \"" + std::to_string (inst) + "\", \"grid\": \"1/5\"}";
    CHECK_FALSE (SongTools::run (p, "quantize_notes", juce::JSON::parse (juce::String (bad))).ok);
}

TEST_CASE ("The co-producer adds and changes General MIDI sounds", "[assistant][gm]")
{
    model::Project p;
    auto r = SongTools::run (p, "add_instrument", json (R"({"name": "Sax", "type": "gm", "sound": "alto sax"})"));
    REQUIRE (r.ok);
    const auto* sax = p.findInstrument (static_cast<model::Id> (static_cast<juce::int64> (r.data["id"])));
    REQUIRE (sax != nullptr);
    CHECK (sax->kind == model::InstrumentKind::soundfont);
    CHECK (sax->program == 65);
    CHECK (r.data["type"].toString() == "gm");
    CHECK (r.data["sound"].toString() == "Alto Sax");

    r = SongTools::run (p, "add_instrument", json (R"({"name": "Pno", "type": "gm", "sound": "1"})"));
    REQUIRE (r.ok);
    CHECK (r.data["sound"].toString() == "Acoustic Grand Piano");

    r = SongTools::run (p, "add_instrument", json (R"({"name": "Beat", "type": "gm_drums", "kit": "TR-808 kit"})"));
    REQUIRE (r.ok);
    const auto kitId = r.data["id"].toString();
    CHECK (r.data["kit"].toString() == "TR-808 kit");

    CHECK_FALSE (SongTools::run (p, "add_instrument", json (R"({"name": "X", "type": "gm", "sound": "theremin"})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_instrument", json (R"({"name": "X", "type": "gm", "sound": "129"})")).ok);
    CHECK_FALSE (SongTools::run (p, "add_instrument", json (R"({"name": "X", "type": "gm_drums", "kit": "Bongo kit"})")).ok);

    r = SongTools::run (p, "set_instrument", juce::JSON::parse ("{\"instrument_id\": " + kitId + ", \"kit\": \"Jazz kit\"}"));
    REQUIRE (r.ok);
    CHECK (r.data["kit"].toString() == "Jazz kit");
    CHECK_FALSE (SongTools::run (p, "set_instrument", juce::JSON::parse ("{\"instrument_id\": " + kitId + ", \"sound\": \"Violin\"}")).ok);

    r = SongTools::run (p, "add_instrument", json (R"({"name": "Keys", "type": "synth"})"));
    REQUIRE (r.ok);
    CHECK_FALSE (SongTools::run (p, "set_instrument", juce::JSON::parse ("{\"instrument_id\": " + r.data["id"].toString() + ", \"sound\": \"Violin\"}")).ok);
}

TEST_CASE ("The co-producer arranges looper pads but cannot record them", "[assistant][looper]")
{
    model::Project p;
    p.mixer.push_back ({ "Loops", 1.0f, 0.0f, false, false, {}, {}, 0 });
    p.looper.pads[2].audioFile = "/loops/keys.wav";
    p.looper.pads[2].lengthBeats = 8.0;

    auto song = SongTools::describeSong (p);
    const auto* pads = song["looper"]["pads"].getArray();
    REQUIRE (pads != nullptr);
    REQUIRE (pads->size() == 1);
    CHECK (static_cast<int> ((*pads)[0]["pad"]) == 3);
    CHECK (static_cast<double> ((*pads)[0]["length_bars"]) == 2.0);

    auto r = SongTools::run (p, "set_looper_pad", json (R"({"pad": 3, "name": "Keys", "level_db": -6, "channel": 1, "length_bars": 4})"));
    REQUIRE (r.ok);
    const auto& slot = p.looper.pads[2];
    CHECK (slot.name == "Keys");
    CHECK (std::abs (slot.gain - juce::Decibels::decibelsToGain (-6.0f)) < 1.0e-4f);
    CHECK (slot.mixerChannel == 1);
    CHECK (slot.lengthBeats == 16.0);

    CHECK_FALSE (SongTools::run (p, "set_looper_pad", json (R"({"pad": 17, "name": "X"})")).ok);
    CHECK_FALSE (SongTools::run (p, "set_looper_pad", json (R"({"pad": 1, "length_bars": 2})")).ok);   // empty pad
    CHECK_FALSE (SongTools::run (p, "set_looper_pad", json (R"({"pad": 3, "channel": 5})")).ok);

    r = SongTools::run (p, "set_looper", json (R"({"record_bars": 4, "launch": "beat"})"));
    REQUIRE (r.ok);
    CHECK (p.looper.recordBars == 4);
    CHECK (p.looper.quantize == model::LaunchQuantize::beat);
    CHECK_FALSE (SongTools::run (p, "set_looper", json (R"({"launch": "whenever"})")).ok);

    r = SongTools::run (p, "set_looper", json (R"({"record_bars": 0, "launch": "loop", "pads_shown": 8, "hear_input": true})"));
    REQUIRE (r.ok);
    CHECK (p.looper.recordBars == 0);
    CHECK (p.looper.quantize == model::LaunchQuantize::loop);
    CHECK (p.looper.bankSize == 8);
    CHECK (p.looper.hearInput);
    CHECK_FALSE (SongTools::run (p, "set_looper", json (R"({"pads_shown": 12})")).ok);
    r = SongTools::run (p, "set_looper_pad", json (R"({"pad": 3, "group": "b", "one_shot": true})"));
    REQUIRE (r.ok);
    CHECK (p.looper.pads[2].group == 2);
    CHECK (p.looper.pads[2].oneShot);
    CHECK_FALSE (SongTools::run (p, "set_looper_pad", json (R"({"pad": 3, "group": "E"})")).ok);

    r = SongTools::run (p, "set_looper_pad", json (R"({"pad": 3, "clear": true})"));
    REQUIRE (r.ok);
    CHECK (p.looper.pads[2].empty());
}

TEST_CASE ("The co-producer analyses a part and splits it into hands", "[assistant][analysis]")
{
    model::Project p;
    const auto piano = p.addInstrument ("Piano", model::InstrumentKind::soundfont);
    const auto pat = p.addPattern ("Song");
    auto* pattern = p.findPattern (pat);
    pattern->lengthSteps = 64;
    const int chords[][3] { { 60, 64, 67 }, { 57, 60, 64 }, { 53, 57, 60 }, { 55, 59, 62 } };   // C Am F G
    for (int b = 0; b < 4; ++b)
    {
        for (const auto k : chords[b])
            pattern->notes[piano].push_back ({ p.newId(), b * 4.0, 4.0, k + 12, 0.8f });
        pattern->notes[piano].push_back ({ p.newId(), b * 4.0, 4.0, chords[b][0] - 12, 0.6f });   // the bass note
    }
    const auto track = p.addTrack ("Keys");
    (void) p.addPatternClip (track, pat, 0.0);

    auto r = SongTools::run (p, "analyze_notes", juce::JSON::parse ("{\"instrument_id\": " + juce::String (static_cast<juce::int64> (piano))
                                                                    + ", \"pattern_id\": " + juce::String (static_cast<juce::int64> (pat)) + "}"));
    REQUIRE (r.ok);
    CHECK (r.data["key"].toString() == "C major");
    CHECK (r.data["lowest"].toString() == "F2");
    CHECK (static_cast<int> (r.data["left_hand_notes"]) == 4);
    const auto* found = r.data["chords"].getArray();
    REQUIRE (found != nullptr);
    REQUIRE (found->size() == 4);
    CHECK ((*found)[0]["chord"].toString() == "C");
    CHECK ((*found)[1]["chord"].toString() == "Am");
    CHECK ((*found)[2]["chord"].toString() == "F");
    CHECK ((*found)[3]["chord"].toString() == "G");

    // Whole song: positions in bars.
    r = SongTools::run (p, "analyze_notes", juce::JSON::parse ("{\"instrument_id\": " + juce::String (static_cast<juce::int64> (piano)) + "}"));
    REQUIRE (r.ok);
    CHECK (static_cast<double> (r.data["chords"][1]["bar"]) == 2.0);
    CHECK (SongTools::describeSong (p)["detected_key"].toString() == "C major");

    r = SongTools::run (p, "split_hands", juce::JSON::parse ("{\"instrument_id\": " + juce::String (static_cast<juce::int64> (piano)) + "}"));
    REQUIRE (r.ok);
    const auto left = static_cast<model::Id> (static_cast<juce::int64> (r.data["left_hand_instrument_id"]));
    REQUIRE (p.findInstrument (left) != nullptr);
    CHECK (pattern->notes[left].size() == 4);
    CHECK (pattern->notes[piano].size() == 12);
    CHECK_FALSE (SongTools::run (p, "analyze_notes", json (R"({"instrument_id": 999999})")).ok);
}

TEST_CASE ("The co-producer adds, moves, renames and removes markers", "[assistant][markers]")
{
    model::Project p;
    auto r = SongTools::run (p, "set_marker", json (R"({"at_bar": 9, "name": "Chorus"})"));
    REQUIRE (r.ok);
    REQUIRE (p.markers.size() == 1);
    CHECK (p.markers[0].beat == 32.0);
    const auto id = static_cast<juce::int64> (r.data["marker_id"]);
    CHECK (id == static_cast<juce::int64> (p.markers[0].id));

    CHECK_FALSE (SongTools::run (p, "set_marker", json (R"({"name": "No place"})")).ok);
    CHECK_FALSE (SongTools::run (p, "set_marker", json (R"({"marker_id": 99999, "name": "Ghost"})")).ok);

    const auto idText = juce::String (id);
    REQUIRE (SongTools::run (p, "set_marker", juce::JSON::parse ("{\"marker_id\": " + idText + ", \"at_bar\": 5, \"name\": \"Hook\"}")).ok);
    CHECK (p.markers[0].beat == 16.0);
    CHECK (p.markers[0].name == "Hook");

    const auto song = SongTools::describeSong (p);
    REQUIRE (song["markers"].getArray() != nullptr);
    CHECK (static_cast<double> (song["markers"][0]["bar"]) == 5.0);

    REQUIRE (SongTools::run (p, "set_marker", juce::JSON::parse ("{\"marker_id\": " + idText + ", \"remove\": true}")).ok);
    CHECK (p.markers.empty());
}

TEST_CASE ("The co-producer sets and reads tempo changes", "[assistant][tempo]")
{
    model::Project p;
    auto r = SongTools::run (p, "set_song", json (R"({"bpm": 100, "tempo_changes": [ {"bar": 9, "bpm": 80}, {"bar": 5, "bpm": 120} ]})"));
    REQUIRE (r.ok);
    REQUIRE (p.tempoPoints.size() == 2);
    CHECK (p.tempoPoints[0].beat == 16.0);
    CHECK (p.tempoPoints[0].bpm == 120.0);
    CHECK (p.tempoPoints[1].beat == 32.0);

    const auto song = SongTools::describeSong (p);
    REQUIRE (song["tempo_changes"].size() == 2);
    CHECK (static_cast<double> (song["tempo_changes"][1]["bar"]) == 9.0);

    CHECK_FALSE (SongTools::run (p, "set_song", json (R"({"tempo_changes": [ {"bar": 1, "bpm": 80} ]})")).ok);
    CHECK_FALSE (SongTools::run (p, "set_song", json (R"({"tempo_changes": [ {"bar": 3, "bpm": 9000} ]})")).ok);
    CHECK (p.tempoPoints.size() == 2);

    REQUIRE (SongTools::run (p, "set_song", json (R"({"tempo_changes": []})")).ok);
    CHECK (p.tempoPoints.empty());
    CHECK_FALSE (SongTools::describeSong (p).hasProperty ("tempo_changes"));
}

TEST_CASE ("Removals are flagged so the user can be asked first", "[assistant][confirm]")
{
    CHECK (SongTools::destructiveAction ("remove_instrument", json (R"({ "instrument_id": "1" })")).isNotEmpty());
    CHECK (SongTools::destructiveAction ("remove_bus", json ("{}")).isNotEmpty());
    CHECK (SongTools::destructiveAction ("clear_pattern", json ("{}")).isNotEmpty());
    CHECK (SongTools::destructiveAction ("set_marker", json (R"({ "remove": true })")) == "remove a marker");
    CHECK (SongTools::destructiveAction ("set_marker", json (R"({ "name": "Verse" })")).isEmpty());
    CHECK (SongTools::destructiveAction ("set_send", json (R"({ "remove": true })")).isNotEmpty());
    CHECK (SongTools::destructiveAction ("set_send", json (R"({ "level_db": -6 })")).isEmpty());
    CHECK (SongTools::destructiveAction ("set_looper_pad", json (R"({ "clear": true })")).isNotEmpty());
    CHECK (SongTools::destructiveAction ("add_notes", json ("{}")).isEmpty());
    CHECK (SongTools::destructiveAction ("get_song", json ("{}")).isEmpty());

    // Every flagged name is a real tool.
    for (const auto* name : { "remove_instrument", "remove_clips", "remove_effect", "remove_bus", "remove_automation",
                              "clear_pattern", "set_marker", "set_send", "set_looper_pad" })
        CHECK (SongTools::find (name) != nullptr);
}

TEST_CASE ("The co-producer arms tracks, picks their input and removes them", "[assistant][tracks][inputs]")
{
    model::Project p;
    const auto lead = p.addTrack ("Lead", model::TrackKind::audio);
    const auto room = p.addTrack ("Room", model::TrackKind::audio);
    const auto leadId = juce::String (static_cast<juce::int64> (lead));

    REQUIRE (SongTools::run (p, "set_track", juce::JSON::parse ("{\"track_id\": " + leadId + ", \"armed\": true, \"input\": \"3\", \"monitor\": \"auto\"}")).ok);
    CHECK (p.findTrack (lead)->armed);
    CHECK (p.findTrack (lead)->input == model::TrackInput { 2, 1 });
    CHECK (p.findTrack (lead)->monitor == model::InputMonitor::armed);

    // Arming another track disarms the first, as in the arrangement.
    REQUIRE (SongTools::run (p, "set_track", juce::JSON::parse ("{\"track_id\": " + juce::String (static_cast<juce::int64> (room)) + ", \"armed\": true}")).ok);
    CHECK_FALSE (p.findTrack (lead)->armed);

    CHECK_FALSE (SongTools::run (p, "set_track", juce::JSON::parse ("{\"track_id\": " + leadId + ", \"input\": \"2+4\"}")).ok);
    REQUIRE (SongTools::run (p, "set_track", juce::JSON::parse ("{\"track_id\": " + leadId + ", \"input\": \"none\"}")).ok);
    CHECK (p.findTrack (lead)->input.none());
    CHECK (SongTools::describeSong (p)["tracks"][0]["input"].toString() == "No input");

    REQUIRE (SongTools::run (p, "remove_track", juce::JSON::parse ("{\"track_id\": " + leadId + "}")).ok);
    CHECK (p.findTrack (lead) == nullptr);
    CHECK (p.findTrack (room) != nullptr);
}

TEST_CASE ("The co-producer filters, removes and moves single notes", "[assistant][notes]")
{
    model::Project p;
    const auto keys = p.addInstrument ("Keys", model::InstrumentKind::synth);
    const auto kit = p.addInstrument ("Kit", model::InstrumentKind::synth);
    const auto pat = p.addPattern ("Riff");
    for (const auto& [beat, key] : std::vector<std::pair<double, int>> { { 0.0, 60 }, { 1.0, 62 }, { 2.0, 64 }, { 3.0, 65 } })
        p.addNote (pat, keys, { model::invalidId, beat, 0.5, key, 0.8f });

    const auto ids = "\"pattern_id\": " + juce::String (static_cast<juce::int64> (pat)) + ", \"instrument_id\": " + juce::String (static_cast<juce::int64> (keys));
    auto r = SongTools::run (p, "get_pattern", juce::JSON::parse ("{" + ids + ", \"index\": 1}"));
    REQUIRE (r.ok);
    const auto lane = r.data["notes_by_instrument"][juce::Identifier (juce::String (static_cast<juce::int64> (keys)))];
    REQUIRE (lane.size() == 1);
    CHECK (lane[0]["key"].toString() == "D4");

    CHECK_FALSE (SongTools::run (p, "remove_notes", juce::JSON::parse ("{" + ids + "}")).ok);   // needs a filter
    r = SongTools::run (p, "remove_notes", juce::JSON::parse ("{" + ids + ", \"index\": 1}"));
    REQUIRE (r.ok);
    CHECK (static_cast<int> (r.data["remaining"]) == 3);

    REQUIRE (SongTools::run (p, "move_notes", juce::JSON::parse ("{" + ids + ", \"to_instrument_id\": "
                                                                 + juce::String (static_cast<juce::int64> (kit)) + ", \"key\": \"F4\"}")).ok);
    CHECK (p.findPattern (pat)->notes.at (keys).size() == 2);
    REQUIRE (p.findPattern (pat)->notes.at (kit).size() == 1);
    CHECK (p.findPattern (pat)->notes.at (kit)[0].startBeat == 3.0);   // timing kept

    REQUIRE (SongTools::run (p, "set_instrument", juce::JSON::parse ("{\"instrument_id\": " + juce::String (static_cast<juce::int64> (kit)) + ", \"midi_channel\": 10}")).ok);
    CHECK (p.findInstrument (kit)->midiChannel == 10);
}

namespace
{
    struct FakeHost : StudioHost
    {
        bool playing = false, recording = false, saved = false;
        double beat = 0.0;
        int undos = 0, redos = 0;

        juce::var transportState() override
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("playing", playing);
            o->setProperty ("recording", recording);
            o->setProperty ("beat", beat);
            return juce::var (o);
        }
        juce::String play() override { playing = true; return {}; }
        juce::String stop() override { playing = recording = false; return {}; }
        juce::String record() override { recording = ! recording; playing = true; return {}; }
        juce::String goToBeat (double b) override { beat = b; return {}; }
        juce::String save() override { saved = true; return {}; }
        juce::String undo() override { ++undos; return {}; }
        juce::String redo() override { return redos++ == 0 ? juce::String() : "there is nothing to redo"; }
        std::vector<std::string> inputs() override { return { "Mic", "Line", "Guitar" }; }
        juce::var liveLevels() override { return juce::var (new juce::DynamicObject()); }
        ToolResult analyse (const juce::String& tool, const juce::var&) override { return ToolResult::success (tool, {}); }
        std::vector<MixStage>& mixStages() override { return stages; }
        std::vector<MixStage> stages;
        std::vector<PluginChoice> plugins() override { return pluginList; }
        std::vector<PluginChoice> pluginList;
    };
}

TEST_CASE ("Transport, save, undo and inputs go through the app", "[assistant][host]")
{
    model::Project p;
    (void) p.addTrack ("Lead", model::TrackKind::audio);
    FakeHost host;

    CHECK_FALSE (SongTools::run (p, "transport", json (R"({"action": "play"})")).ok);   // no app, no transport
    REQUIRE (SongTools::run (p, "transport", json (R"({"action": "play"})"), &host).ok);
    CHECK (host.playing);
    auto r = SongTools::run (p, "transport", json (R"({"action": "go_to", "bar": 2})"), &host);
    REQUIRE (r.ok);
    CHECK (host.beat == 4.0);
    CHECK (static_cast<double> (r.data["beat"]) == 4.0);
    CHECK_FALSE (SongTools::run (p, "transport", json (R"({"action": "go_to"})"), &host).ok);
    CHECK_FALSE (SongTools::run (p, "transport", json (R"({"action": "rewind"})"), &host).ok);

    REQUIRE (SongTools::run (p, "save_song", json ("{}"), &host).ok);
    CHECK (host.saved);
    REQUIRE (SongTools::run (p, "undo", json ("{}"), &host).ok);
    REQUIRE (SongTools::run (p, "redo", json ("{}"), &host).ok);
    CHECK_FALSE (SongTools::run (p, "redo", json ("{}"), &host).ok);

    r = SongTools::run (p, "list_inputs", json ("{}"), &host);
    REQUIRE (r.ok);
    CHECK (r.data["inputs"].size() == 3);
    CHECK (r.data["inputs"][2]["name"].toString() == "Guitar");
    CHECK (r.data["stereo_pairs"].size() == 1);
    CHECK (r.data["stereo_pairs"][0].toString() == "1+2");
    CHECK (r.data["tracks"][0]["input"].toString() == "In 1+2");

    r = SongTools::run (p, "analyze_masking", json (R"({"track_id_a": 1, "track_id_b": 2})"), &host);
    REQUIRE (r.ok);
    CHECK (r.data.toString() == "analyze_masking");   // forwarded to the app by name
    CHECK (SongTools::find ("analyze_masking")->heavy);
    CHECK_FALSE (SongTools::find ("get_live_levels")->heavy);

    for (const auto* name : { "get_transport", "transport", "save_song", "undo", "redo", "list_inputs", "get_live_levels",
                              "analyze_levels", "analyze_frequency", "analyze_stereo", "analyze_transients", "analyze_masking" })
    {
        const auto* spec = SongTools::find (name);
        REQUIRE (spec != nullptr);
        CHECK (spec->needsHost);
        CHECK_FALSE (spec->editsSong);
    }
}

TEST_CASE ("Plugins are listed and added by name through the app", "[assistant][host][plugins]")
{
    model::Project p;
    FakeHost host;
    host.pluginList = { { "Warm Pad", "Acme", "VST3", "/p/Warm Pad.vst3", true },
                        { "Warm Verb", "Acme", "CLAP", "/p/Warm Verb.clap", false },
                        { "Space Echo", "Other", "VST3", "/p/Space Echo.vst3", false } };

    auto r = SongTools::run (p, "list_plugins", json (R"({"kind": "effect"})"), &host);
    REQUIRE (r.ok);
    CHECK (r.data["plugins"].size() == 2);
    r = SongTools::run (p, "list_plugins", json (R"({"search": "acme warm"})"), &host);
    CHECK (r.data["plugins"].size() == 2);
    CHECK_FALSE (SongTools::run (p, "list_plugins", json (R"({"kind": "synth"})"), &host).ok);

    // An instrument by exact name, with its own channel.
    r = SongTools::run (p, "add_plugin", json (R"({"plugin": "warm pad", "name": "Pads"})"), &host);
    INFO (r.error);
    REQUIRE (r.ok);
    REQUIRE (p.instruments.size() == 1);
    CHECK (p.instruments[0].kind == model::InstrumentKind::plugin);
    CHECK (p.instruments[0].pluginPath == "/p/Warm Pad.vst3");
    CHECK (p.instruments[0].name == "Pads");
    const auto ch = p.instruments[0].mixerChannel;
    CHECK (ch > 0);

    // An effect by a unique prefix, on that channel.
    r = SongTools::run (p, "add_plugin", json (("{\"plugin\": \"Space\", \"channel\": " + juce::String (ch) + "}").toRawUTF8()), &host);
    REQUIRE (r.ok);
    REQUIRE (p.mixer[static_cast<size_t> (ch)].effects.size() == 1);
    CHECK (p.mixer[static_cast<size_t> (ch)].effects[0].pluginPath == "/p/Space Echo.vst3");

    CHECK_FALSE (SongTools::run (p, "add_plugin", json (R"({"plugin": "Warm"})"), &host).ok);                       // two fit
    CHECK_FALSE (SongTools::run (p, "add_plugin", json (R"({"plugin": "Space Echo"})"), &host).ok);                 // effect without a channel
    CHECK_FALSE (SongTools::run (p, "add_plugin", json (R"({"plugin": "Space Echo", "as": "instrument"})"), &host).ok);
    // Mixer effect slots take effects only (ADR-0063).
    r = SongTools::run (p, "add_plugin", json (("{\"plugin\": \"Warm Pad\", \"as\": \"effect\", \"channel\": " + juce::String (ch) + "}").toRawUTF8()), &host);
    CHECK_FALSE (r.ok);
    CHECK (r.error.contains ("is an instrument"));
    CHECK (p.mixer[static_cast<size_t> (ch)].effects.size() == 1);
    CHECK_FALSE (SongTools::run (p, "add_plugin", json (R"({"plugin": "/elsewhere/Evil.vst3"})"), &host).ok);       // only scanned plugins
    CHECK_FALSE (SongTools::run (p, "add_plugin", json (R"({"plugin": "Warm Pad"})")).ok);                          // needs the app
    CHECK (SongTools::find ("add_plugin")->editsSong);
}

TEST_CASE ("The co-producer reads and writes chords and the key (ADR-0076)", "[assistant][chords]")
{
    model::Project p;
    p.info[model::SongField::key] = "C";
    REQUIRE (SongTools::run (p, "set_chords", json (R"({"at_bar": 1, "chords": "I V vi IV"})")).ok);
    REQUIRE (p.chords.size() == 4);
    CHECK (p.chords[1].beat == 4.0);
    CHECK (p.chordLaneShown);
    REQUIRE (SongTools::run (p, "set_chords", json (R"({"at_bar": 5, "chords": "Am7 G/B", "beats_each": 2})")).ok);
    REQUIRE (p.chords.size() == 6);
    CHECK (p.chords[5].lengthBeats == 2.0);
    CHECK_FALSE (SongTools::run (p, "set_chords", json (R"({"at_bar": 1, "chords": "C Xyz"})")).ok);
    CHECK (p.chords.size() == 6);   // a bad chord changes nothing

    auto r = SongTools::run (p, "get_chords", json (R"({})"));
    REQUIRE (r.ok);
    REQUIRE (r.data["chords"].size() == 6);
    CHECK (r.data["chords"][2]["name"].toString() == "Am");
    CHECK (r.data["chords"][2]["numeral"].toString() == "vi");
    const auto id = juce::String (static_cast<juce::int64> (r.data["chords"][0]["chord_id"]));
    REQUIRE (SongTools::run (p, "edit_chord", juce::JSON::parse ("{\"chord_id\": " + id + ", \"chord\": \"Fmaj7\"}")).ok);
    CHECK (model::harmony::chordName (p.chords[0], model::harmony::laneKey (p)) == "Fmaj7");
    REQUIRE (SongTools::run (p, "edit_chord", juce::JSON::parse ("{\"chord_id\": " + id + ", \"remove\": true}")).ok);
    CHECK (p.chords.size() == 5);

    REQUIRE (SongTools::run (p, "set_key", json (R"({"key": "D", "from_bar": 5, "keep": "sound"})")).ok);
    REQUIRE (p.keyChanges.size() == 1);
    CHECK (p.keyChanges[0].beat == 16.0);
    CHECK_FALSE (SongTools::run (p, "set_key", json (R"({"key": "H major"})")).ok);
    REQUIRE (SongTools::run (p, "set_key", json (R"({"key": "E Dorian"})")).ok);
    CHECK (p.info[model::SongField::key] == "E Dorian");
}

TEST_CASE ("The co-producer reads and writes lyrics (ADR-0076)", "[assistant][lyrics]")
{
    model::Project p;
    REQUIRE (SongTools::run (p, "set_lyrics", json (R"({"at_bar": 1, "text": "I left the door half open\nso the light could find its way"})")).ok);
    REQUIRE (p.lyrics.size() == 2);
    CHECK (p.lyricsLaneShown);
    auto r = SongTools::run (p, "get_lyrics", json (R"({})"));
    REQUIRE (r.ok);
    REQUIRE (r.data["lines"].size() == 2);
    CHECK (static_cast<int> (r.data["lines"][0]["syllables"]) == 7);
    CHECK (r.data["text"].toString().contains ("half open"));
    const auto id = juce::String (static_cast<juce::int64> (r.data["lines"][1]["line_id"]));
    REQUIRE (SongTools::run (p, "set_lyrics", juce::JSON::parse ("{\"line_id\": " + id + ", \"text\": \"so the morning finds its way\"}")).ok);
    CHECK (p.lyrics[1].text == "so the morning finds its way");
    REQUIRE (SongTools::run (p, "set_lyrics", juce::JSON::parse ("{\"line_id\": " + id + ", \"remove\": true}")).ok);
    CHECK (p.lyrics.size() == 1);
    CHECK_FALSE (SongTools::run (p, "set_lyrics", json (R"({"text": "no place"})")).ok);
}

TEST_CASE ("Assistant retires native Mr. Vocal Studio tools and blocks creation while preserving other vocal effects",
           "[assistant][retired]")
{
    for (const auto& s : SongTools::specs())
    {
        CHECK (s.name != "inspect_vocal_studio");
        CHECK (s.name != "propose_vocal_studio_edit");
        if (s.name == "add_effect")
            CHECK_FALSE (s.description.contains ("mrVocalStudio"));
    }

    model::Project p;
    p.mixer.resize (2);
    p.mixer[1].name = "Lead Vocal";

    for (const char* retired : { "mrVocalStudio", "mr_vocal_studio", "native:mr_vocal_studio" })
    {
        const auto res = SongTools::run (p, "add_effect",
                                         juce::JSON::parse (juce::String ("{\"channel\": 1, \"type\": \"") + retired + "\"}"));
        CHECK_FALSE (res.ok);
    }
    CHECK (p.mixer[1].effects.empty());

    // Calling retired tool names fails cleanly.
    CHECK_FALSE (SongTools::run (p, "inspect_vocal_studio", json (R"({"effect_id": 1})")).ok);
    CHECK_FALSE (SongTools::run (p, "propose_vocal_studio_edit", json (R"({"effect_id": 1})")).ok);

    // Other vocal effects remain creatable via assistant.
    CHECK (SongTools::run (p, "add_effect", json (R"({"channel": 1, "type": "mrAutoPitch"})")).ok);
    CHECK (SongTools::run (p, "add_effect", json (R"({"channel": 1, "type": "mrVocalRider"})")).ok);
    CHECK (SongTools::run (p, "add_effect", json (R"({"channel": 1, "type": "mrSoother"})")).ok);

    // Legacy retired placeholder on a channel is reported honestly by get_song and refuses param edits.
    model::Effect legacy;
    legacy.id = p.newId();
    legacy.type = "mrVocalStudio";
    legacy.pluginState = model::SharedBlob ("OPAQUE_LEGACY_STATE");
    p.mixer[1].effects.push_back (legacy);

    const auto songRes = SongTools::run (p, "get_song", json (R"({})"));
    REQUIRE (songRes.ok);
    const auto editRes = SongTools::run (p, "set_effect",
                                         juce::JSON::parse ("{\"effect_id\": " + juce::String (static_cast<juce::int64> (legacy.id))
                                                            + ", \"params\": {\"macroWarmth\": 50}}"));
    CHECK_FALSE (editRes.ok);
    CHECK (p.findEffect (legacy.id)->pluginState.str() == "OPAQUE_LEGACY_STATE");
}
