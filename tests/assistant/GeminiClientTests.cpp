#include <catch2/catch_test_macros.hpp>

#include <ms/assistant/AnthropicClient.h>
#include <ms/assistant/Conversation.h>
#include <ms/assistant/GeminiClient.h>

using namespace ms::assistant;

TEST_CASE ("GeminiSettings builds streaming SSE URL and display names", "[assistant][gemini]")
{
    GeminiSettings s;
    REQUIRE (s.model == "gemini-4-neon");
    REQUIRE (s.thinkingLevel == "medium");
    REQUIRE (s.streamUrl() == "https://generativelanguage.googleapis.com/v1beta/models/gemini-4-neon:streamGenerateContent?alt=sse");
    REQUIRE (GeminiClient (s).displayName() == "Gemini 4 Neon");

    s.model = "gemini-4-carbon";
    REQUIRE (GeminiClient (s).displayName() == "Gemini 4 Carbon");

    s.model = "gemini-4-hydrogen";
    REQUIRE (GeminiClient (s).displayName() == "Gemini 4 Hydrogen");

    s.baseUrl = "https://generativelanguage.googleapis.com/v1beta/models/";
    s.model = "gemini-4-neon";
    REQUIRE (s.streamUrl() == "https://generativelanguage.googleapis.com/v1beta/models/gemini-4-neon:streamGenerateContent?alt=sse");
}

TEST_CASE ("GeminiClient buildRequestBody uses parametersJsonSchema, thinkingLevel and preserves thoughtSignature", "[assistant][gemini]")
{
    GeminiSettings s;
    s.model = "gemini-4-neon";
    s.thinkingLevel = "xhigh";

    ToolSpec tool;
    tool.name = "set_song";
    tool.description = "Set song tempo";
    tool.inputSchema = juce::JSON::parse (R"({"type":"object","properties":{"bpm":{"type":"number"}},"required":["bpm"]})");
    std::vector<ToolSpec> tools { tool };

    // Simulate a previous model turn that returned a thoughtSignature alongside functionCall.
    Block modelCall;
    modelCall.type = Block::Type::toolUse;
    modelCall.toolId = "call_1";
    modelCall.toolName = "set_song";
    modelCall.input = juce::JSON::parse (R"({"bpm":106})");
    modelCall.raw = juce::JSON::parse (R"({"thoughtSignature":"sig_abc123","functionCall":{"id":"call_1","name":"set_song","args":{"bpm":106}}})");

    // Simulate a tool result (one with explicit toolName, one relying on toolId lookup).
    Block toolRes = Block::makeToolResult ("call_1", R"({"ok":true,"bpm":106})", false);

    ModelRequest req;
    req.system = "You are a co-producer.";
    req.tools = &tools;
    req.messages = {
        { Message::Role::user, { Block::makeText ("Set tempo to 106 BPM") } },
        { Message::Role::assistant, { modelCall } },
        { Message::Role::user, { toolRes } }
    };

    const auto bodyText = GeminiClient::buildRequestBody (req, s);
    const auto json = juce::JSON::parse (bodyText);
    REQUIRE (json.getDynamicObject() != nullptr);

    // System instruction
    REQUIRE (json["systemInstruction"]["parts"][0]["text"].toString() == "You are a co-producer.");

    // Tool schema via parametersJsonSchema
    const auto decl = json["tools"][0]["functionDeclarations"][0];
    REQUIRE (decl["name"].toString() == "set_song");
    REQUIRE (decl["parametersJsonSchema"]["type"].toString() == "object");
    REQUIRE (decl["parametersJsonSchema"]["properties"]["bpm"]["type"].toString() == "number");

    // Thinking level
    REQUIRE (json["generationConfig"]["thinkingConfig"]["thinkingLevel"].toString() == "XHIGH");

    // Multi-turn contents: thoughtSignature preserved verbatim on model part
    const auto contents = json["contents"];
    REQUIRE (contents.isArray());
    REQUIRE (contents.getArray()->size() == 3);
    REQUIRE (contents[1]["role"].toString() == "model");
    REQUIRE (contents[1]["parts"][0]["thoughtSignature"].toString() == "sig_abc123");
    REQUIRE (contents[1]["parts"][0]["functionCall"]["name"].toString() == "set_song");

    // Function response: name resolved from toolId, JSON object preserved
    REQUIRE (contents[2]["role"].toString() == "user");
    const auto fr = contents[2]["parts"][0]["functionResponse"];
    REQUIRE (fr["name"].toString() == "set_song");
    REQUIRE (fr["id"].toString() == "call_1");
    REQUIRE (static_cast<int> (fr["response"]["bpm"]) == 106);
}

TEST_CASE ("GeminiClient StreamParser streams text, hides thoughts, and preserves functionCall thoughtSignature", "[assistant][gemini]")
{
    juce::String streamed;
    GeminiClient::StreamParser parser ([&] (int, const juce::String& delta) { streamed << delta; });

    // Chunk 1: internal thought (hidden) + first text delta
    parser.feed ("data: {\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":["
                 "{\"thought\":true,\"text\":\"planning...\"},"
                 "{\"text\":\"Setting up \"}]}}]}\n\n");

    // Chunk 2: split across feed() calls, second text delta + tool call with thoughtSignature
    parser.feed ("data: {\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":["
                 "{\"text\":\"the groove.\"},"
                 "{\"thoughtSignature\":\"sig_xyz\",\"functionCall\":{\"name\":\"set_song\",\"args\":{\"bpm\":108}}}]},"
                 "\"finishReason\":\"STOP\"}]}\n");
    parser.feed ("\n");

    const auto resp = parser.finish();
    REQUIRE (resp.error.isEmpty());
    REQUIRE (resp.wantsTools);
    REQUIRE_FALSE (resp.truncated);
    REQUIRE (streamed == "Setting up the groove.");

    REQUIRE (resp.content.size() == 2);
    REQUIRE (resp.content[0].type == Block::Type::text);
    REQUIRE (resp.content[0].text == "Setting up the groove.");
    REQUIRE (resp.content[1].type == Block::Type::toolUse);
    REQUIRE (resp.content[1].toolName == "set_song");
    REQUIRE (static_cast<int> (resp.content[1].input["bpm"]) == 108);
    REQUIRE (resp.content[1].raw["thoughtSignature"].toString() == "sig_xyz");
}

TEST_CASE ("GeminiClient handles finish reasons and HTTP errors cleanly", "[assistant][gemini]")
{
    {
        GeminiClient::StreamParser p;
        p.feed ("data: {\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":[{\"text\":\"half\"}]},\"finishReason\":\"MAX_TOKENS\"}]}\n\n");
        const auto r = p.finish();
        REQUIRE (r.truncated);
        REQUIRE (r.error.isEmpty());
    }
    {
        GeminiClient::StreamParser p;
        p.feed ("data: {\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":[]},\"finishReason\":\"SAFETY\"}]}\n\n");
        const auto r = p.finish();
        REQUIRE (r.error.contains ("SAFETY"));
    }
    {
        // Gemini REST sometimes wraps error JSON in an array.
        const auto r = GeminiClient::parseResponse (401, R"([{"error":{"code":401,"message":"API key not valid."}}])");
        REQUIRE (r.error.contains ("HTTP 401"));
        REQUIRE (r.error.contains ("API key not valid."));
    }
    {
        const auto r = GeminiClient::parseResponse (429, R"({"error":{"code":429,"message":"Quota exceeded"}})");
        REQUIRE (r.error.contains ("HTTP 429"));
        REQUIRE (r.error.contains ("Quota exceeded"));
    }
}

TEST_CASE ("GeminiClient refuses missing key or plain http endpoint before network I/O", "[assistant][gemini]")
{
    std::atomic<bool> cancel { false };
    ModelRequest req;
    req.messages = { { Message::Role::user, { Block::makeText ("hi") } } };

    {
        GeminiSettings s;
        s.apiKey = {};
        const auto r = GeminiClient (s).complete (req, cancel);
        REQUIRE (r.error.contains ("Add your Gemini API key"));
    }
    {
        GeminiSettings s;
        s.apiKey = "test-key";
        s.baseUrl = "http://generativelanguage.googleapis.com/v1beta/models";
        const auto r = GeminiClient (s).complete (req, cancel);
        REQUIRE (r.error.contains ("https://"));
    }
}

TEST_CASE ("GeminiSettings sanitizes unsafe model path characters", "[assistant][gemini]")
{
    GeminiSettings s;
    s.model = "../evil?key=leak";
    REQUIRE (s.streamUrl() == "https://generativelanguage.googleapis.com/v1beta/models/gemini-4-neon:streamGenerateContent?alt=sse");

    s.model = "gemini-4-neon#frag";
    REQUIRE (s.streamUrl() == "https://generativelanguage.googleapis.com/v1beta/models/gemini-4-neon:streamGenerateContent?alt=sse");

    s.model = "gemini-4-carbon";
    REQUIRE (s.streamUrl() == "https://generativelanguage.googleapis.com/v1beta/models/gemini-4-carbon:streamGenerateContent?alt=sse");
}

TEST_CASE ("GeminiClient StreamParser reports promptFeedback blockReason without candidates", "[assistant][gemini]")
{
    GeminiClient::StreamParser p;
    p.feed ("data: {\"promptFeedback\":{\"blockReason\":\"SAFETY\"}}\n\n");
    const auto r = p.finish();
    REQUIRE (r.error.contains ("SAFETY"));
    REQUIRE_FALSE (r.error.contains ("closed before the reply finished"));
}

TEST_CASE ("Mid-chat provider switching strips foreign wire blocks safely between Claude and Gemini", "[assistant][gemini]")
{
    // 1. Claude history -> Gemini: Anthropic thinking & tool_use raw blocks must NOT leak "type" into Gemini parts.
    {
        Block claudeThinking;
        claudeThinking.type = Block::Type::opaque;
        claudeThinking.raw = juce::JSON::parse (R"({"type":"thinking","thinking":"hmm","signature":"anthropic_sig"})");

        Block claudeTool;
        claudeTool.type = Block::Type::toolUse;
        claudeTool.toolId = "toolu_1";
        claudeTool.toolName = "set_song";
        claudeTool.input = juce::JSON::parse (R"({"bpm":120})");
        claudeTool.raw = juce::JSON::parse (R"({"type":"tool_use","id":"toolu_1","name":"set_song","input":{"bpm":120}})");

        ModelRequest req;
        req.messages = {
            { Message::Role::user, { Block::makeText ("Make it 120 BPM") } },
            { Message::Role::assistant, { claudeThinking, claudeTool } },
            { Message::Role::user, { Block::makeToolResult ("toolu_1", R"({"ok":true})", false, "set_song") } }
        };

        const auto json = juce::JSON::parse (GeminiClient::buildRequestBody (req, GeminiSettings {}));
        const auto modelParts = json["contents"][1]["parts"];
        REQUIRE (modelParts.isArray());
        REQUIRE (modelParts.getArray()->size() == 1);   // Anthropic thinking omitted cleanly
        REQUIRE_FALSE (modelParts[0].hasProperty ("type"));
        REQUIRE (modelParts[0]["functionCall"]["name"].toString() == "set_song");
        REQUIRE (static_cast<int> (modelParts[0]["functionCall"]["args"]["bpm"]) == 120);
    }

    // 2. Gemini history -> Claude: Gemini thoughtSignature & functionCall raw blocks must NOT leak into Anthropic blocks.
    {
        Block geminiSigCarrier;
        geminiSigCarrier.type = Block::Type::opaque;
        geminiSigCarrier.raw = juce::JSON::parse (R"({"thought":true,"text":"plan","thoughtSignature":"gem_sig"})");

        Block geminiTool;
        geminiTool.type = Block::Type::toolUse;
        geminiTool.toolId = "call_1";
        geminiTool.toolName = "set_song";
        geminiTool.input = juce::JSON::parse (R"({"bpm":106})");
        geminiTool.raw = juce::JSON::parse (R"({"thoughtSignature":"gem_sig2","functionCall":{"id":"call_1","name":"set_song","args":{"bpm":106}}})");

        ModelRequest req;
        req.messages = {
            { Message::Role::user, { Block::makeText ("Set 106 BPM") } },
            { Message::Role::assistant, { geminiSigCarrier, geminiTool } },
            { Message::Role::user, { Block::makeToolResult ("call_1", R"({"ok":true})", false, "set_song") } }
        };

        const auto json = juce::JSON::parse (AnthropicClient::buildRequestBody (req, AnthropicSettings {}));
        const auto assistantContent = json["messages"][1]["content"];
        REQUIRE (assistantContent.isArray());
        REQUIRE (assistantContent.getArray()->size() == 1);   // Gemini opaque carrier omitted cleanly
        REQUIRE (assistantContent[0]["type"].toString() == "tool_use");
        REQUIRE (assistantContent[0]["name"].toString() == "set_song");
        REQUIRE_FALSE (assistantContent[0].hasProperty ("thoughtSignature"));
    }
}

TEST_CASE ("CP-01 baseline: Gemini normalizes single models/ prefix and omits provider-default thinkingConfig", "[assistant][gemini][connections]")
{
    GeminiSettings s;
    s.model = "models/gemini-2.5-pro-preview";
    s.thinkingLevel = {};   // Provider default
    CHECK (s.streamUrl() == "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-pro-preview:streamGenerateContent?alt=sse");

    ModelRequest req;
    req.messages = { { Message::Role::user, { Block::makeText ("hi") } } };
    const auto json = juce::JSON::parse (GeminiClient::buildRequestBody (req, s));
    CHECK_FALSE (json["generationConfig"].hasProperty ("thinkingConfig"));
}
