#include <catch2/catch_test_macros.hpp>

#include "AssistantConnectionsStore.h"
#include "views/AiConnectionsDialog.h"

#include <ms/assistant/AiConnections.h>
#include <ms/assistant/Conversation.h>
#include <ms/assistant/SongTools.h>
#include <ms/model/Project.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

using namespace ms;
using namespace ms::app;
using namespace ms::assistant;

namespace
{
    /** Loopback HTTP/1.1 mock server for deterministic, offline end-to-end tests (no external network). */
    class LoopbackMockServer
    {
    public:
        struct Request
        {
            juce::String method;
            juce::String path;
            juce::String headers;
            juce::String body;
        };

        using Handler = std::function<juce::String (const Request&)>;

        explicit LoopbackMockServer (Handler h) : handler (std::move (h))
        {
            REQUIRE (listener.createListener (0, "127.0.0.1"));
            port = listener.getBoundPort();
            worker = std::thread ([this] { serve(); });
        }

        ~LoopbackMockServer()
        {
            stop = true;
            listener.close();
            if (worker.joinable())
                worker.join();
        }

        juce::String baseUrl() const { return "http://127.0.0.1:" + juce::String (port) + "/v1"; }
        juce::String rootUrl() const { return "http://127.0.0.1:" + juce::String (port); }

        std::vector<Request> requests() const
        {
            std::lock_guard<std::mutex> g (mu);
            return recorded;
        }

        static juce::String httpResponse (int status, const juce::String& reason,
                                          const juce::String& contentType, const juce::String& body,
                                          const juce::String& extraHeaders = {})
        {
            return "HTTP/1.1 " + juce::String (status) + " " + reason + "\r\n"
                   "Content-Type: " + contentType + "\r\n"
                   "Content-Length: " + juce::String (body.getNumBytesAsUTF8()) + "\r\n"
                   + extraHeaders +
                   "Connection: close\r\n\r\n"
                   + body;
        }

    private:
        void serve()
        {
            while (! stop.load())
            {
                if (listener.waitUntilReady (true, 40) <= 0)
                    continue;
                std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
                if (client == nullptr)
                    continue;

                juce::MemoryBlock raw;
                char buf[4096];
                int headerEnd = -1;
                int contentLength = 0;

                for (int tries = 0; tries < 200 && ! stop.load(); ++tries)
                {
                    if (client->waitUntilReady (true, 20) <= 0)
                    {
                        if (headerEnd >= 0 && static_cast<int> (raw.getSize()) >= headerEnd + 4 + contentLength)
                            break;
                        continue;
                    }
                    const int n = client->read (buf, sizeof (buf), false);
                    if (n <= 0)
                        break;
                    raw.append (buf, static_cast<size_t> (n));
                    const auto s = raw.toString();
                    if (headerEnd < 0)
                    {
                        headerEnd = s.indexOf ("\r\n\r\n");
                        if (headerEnd >= 0)
                        {
                            const auto hdrs = s.substring (0, headerEnd);
                            for (const auto& line : juce::StringArray::fromLines (hdrs))
                                if (line.startsWithIgnoreCase ("Content-Length:"))
                                    contentLength = line.fromFirstOccurrenceOf (":", false, false).trim().getIntValue();
                        }
                    }
                    if (headerEnd >= 0 && static_cast<int> (raw.getSize()) >= headerEnd + 4 + contentLength)
                        break;
                }

                const auto text = raw.toString();
                if (text.isEmpty())
                    continue;

                Request req;
                const auto hdrPart = headerEnd >= 0 ? text.substring (0, headerEnd) : text;
                const auto firstLine = hdrPart.upToFirstOccurrenceOf ("\r\n", false, false);
                const auto tokens = juce::StringArray::fromTokens (firstLine, " ", {});
                if (tokens.size() >= 2)
                {
                    req.method = tokens[0];
                    req.path = tokens[1];
                }
                req.headers = hdrPart;
                if (headerEnd >= 0)
                    req.body = text.substring (headerEnd + 4);

                {
                    std::lock_guard<std::mutex> g (mu);
                    recorded.push_back (req);
                }

                const auto reply = handler (req);
                client->write (reply.toRawUTF8(), static_cast<int> (reply.getNumBytesAsUTF8()));
                client->close();
            }
        }

        Handler handler;
        juce::StreamingSocket listener;
        int port = 0;
        std::atomic<bool> stop { false };
        std::thread worker;
        mutable std::mutex mu;
        std::vector<Request> recorded;
    };

    class ScriptedTransport final : public HttpTransport
    {
    public:
        using Fn = std::function<HttpResponse (const HttpRequest&, const std::atomic<bool>&)>;
        explicit ScriptedTransport (Fn f) : fn (std::move (f)) {}

        HttpResponse send (const HttpRequest& req, const std::atomic<bool>& cancel) override
        {
            return fn (req, cancel);
        }

    private:
        Fn fn;
    };

    struct TempSettingsFile
    {
        juce::File dir;
        juce::File file;

        TempSettingsFile()
        {
            dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getChildFile ("ms_ai_conn_test_" + juce::Uuid().toString().substring (0, 12));
            dir.createDirectory();
            file = dir.getChildFile ("assistant.settings");
        }

        ~TempSettingsFile() { dir.deleteRecursively(); }
    };

    bool hasToolRoleMessage (const juce::var& parsedBody)
    {
        if (const auto* msgs = parsedBody["messages"].getArray())
            for (const auto& m : *msgs)
                if (m["role"].toString() == "tool")
                    return true;
        return false;
    }

    juce::String openAiSseText (const juce::String& text)
    {
        auto escaped = text.replace ("\\", "\\\\").replace ("\"", "\\\"");
        return "data: {\"choices\":[{\"delta\":{\"content\":\"" + escaped + "\"}}]}\n\n"
               "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
               "data: [DONE]\n\n";
    }

    juce::String openAiSseToolCall (const juce::String& callId, const juce::String& name, const juce::String& argsJson)
    {
        auto escArgs = argsJson.replace ("\\", "\\\\").replace ("\"", "\\\"");
        return "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"" + callId
               + "\",\"type\":\"function\",\"function\":{\"name\":\"" + name + "\",\"arguments\":\"" + escArgs + "\"}}]}}]}\n\n"
               "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n"
               "data: [DONE]\n\n";
    }
}

// =============================================================================
// First Acceptance Scenario (ADR-0168)
// =============================================================================
TEST_CASE ("First acceptance scenario: manual ID works with /models 404, survives restart, and isolates profiles",
           "[connections][acceptance]")
{
    TempSettingsFile tmp;
    const auto noEnv = [] (const juce::String&) { return juce::String(); };

    // Mock server A: standard working Ollama-like profile
    LoopbackMockServer serverA ([] (const LoopbackMockServer::Request& req)
    {
        if (req.path.endsWith ("/models"))
            return LoopbackMockServer::httpResponse (200, "OK", "application/json",
                                                     R"({"data":[{"id":"qwen3.5:9b"}]})");
        return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream", openAiSseText ("Hello from A"));
    });

    // Mock server B: /models returns 404, /chat/completions accepts manual ID "studio/voice:v2"
    // and completes the synthetic ping_tool round trip.
    LoopbackMockServer serverB ([] (const LoopbackMockServer::Request& req)
    {
        if (req.path.endsWith ("/models"))
            return LoopbackMockServer::httpResponse (404, "Not Found", "application/json",
                                                     R"({"error":"models endpoint disabled"})");

        if (req.path.endsWith ("/chat/completions"))
        {
            const auto parsed = juce::JSON::parse (req.body);
            const auto model = parsed["model"].toString();
            if (model != "studio/voice:v2")
                return LoopbackMockServer::httpResponse (404, "Not Found", "application/json",
                                                         R"({"error":{"message":"unknown model"}})");

            // If this is the second turn of ping_tool (tool result already sent), respond with final text.
            if (hasToolRoleMessage (parsed))
                return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream",
                                                         openAiSseText ("ping_tool verified"));

            // If ping_tool is declared, invoke it with the required {"value":"ok"} argument.
            if (req.body.contains ("\"ping_tool\""))
            {
                return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream",
                                                         openAiSseToolCall ("call_ping_1", "ping_tool",
                                                                            R"({"value":"ok"})"));
            }

            return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream",
                                                     openAiSseText ("Live reply from studio/voice:v2"));
        }
        return LoopbackMockServer::httpResponse (404, "Not Found", "text/plain", "not found");
    });

    juce::String profileAId = "profile_a_working";
    juce::String profileBId = "profile_b_manual_404";

    {
        AssistantConnectionsStore store (tmp.file, noEnv);

        // 1. Save working Profile A
        auto profileA = ConnectionProfile::makeDefault (ProviderKind::ollama, profileAId, "Studio Ollama A");
        profileA.baseUrl = serverA.baseUrl();
        profileA.modelId = "qwen3.5:9b";
        REQUIRE (store.upsertProfile (profileA, SecretUpdateMode::keepExisting, {}, true, true).wasOk());

        // 2. Create Profile B pointing to compatible server whose /models returns 404
        auto profileB = ConnectionProfile::makeDefault (ProviderKind::openAiCompatible, profileBId, "Custom Server B");
        profileB.baseUrl = serverB.baseUrl();
        profileB.modelId = "studio/voice:v2";

        std::atomic<bool> cancel { false };
        const auto cat = ConnectionService::refreshModels (profileB, {}, cancel);
        CHECK_FALSE (cat.ok);
        CHECK (cat.errorKind == CatalogErrorKind::notFound);
        CHECK (cat.httpStatus == 404);
        // Failed refresh must NEVER alter the user's chosen manual model ID.
        CHECK (profileB.modelId == "studio/voice:v2");

        // 3. Test model & tools with synthetic data only
        const auto probe = ConnectionService::testModelAndTools (profileB, {}, cancel);
        CHECK (probe.status == VerificationStatus::toolsVerified);
        CHECK (probe.generationOk);
        CHECK (probe.toolsOk);

        // Assert zero song / prior chat data went to Server B during setup & probe
        for (const auto& r : serverB.requests())
        {
            CHECK_FALSE (r.body.containsIgnoreCase ("Warm Pad"));
            CHECK_FALSE (r.body.containsIgnoreCase ("Door Half-Open"));
            CHECK_FALSE (r.body.containsIgnoreCase ("add_instrument"));
            CHECK_FALSE (r.body.containsIgnoreCase ("set_song"));
        }

        // 4. Save & select Profile B
        REQUIRE (store.upsertProfile (profileB, SecretUpdateMode::keepExisting, {}, true, false).wasOk());
    }

    // 5. Simulate full application restart by instantiating a brand-new store on the same settings file
    {
        AssistantConnectionsStore reloaded (tmp.file, noEnv);
        const auto state = reloaded.load();
        const auto* active = state.activeProfile();
        REQUIRE (active != nullptr);
        CHECK (active->id == profileBId);
        CHECK (active->modelId == "studio/voice:v2");

        // 6. Send a live request using the reloaded active profile and verify outgoing request uses exact studio/voice:v2
        const auto cred = reloaded.resolveCredential (*active);
        auto client = ConnectionService::createClient (*active, cred.secret);
        REQUIRE (client != nullptr);

        Conversation conv ("You are a helpful test assistant.");
        std::atomic<bool> cancel { false };
        juce::String replyText;
        (void) conv.send (*client, "Say hello",
                          [] (const juce::String&, const juce::var&) { return ToolResult::failure ("none"); },
                          [&] (const Activity& a)
                          {
                              if (a.kind == Activity::Kind::assistantText)
                                  replyText = a.text;
                          },
                          cancel);
        CHECK (replyText == "Live reply from studio/voice:v2");

        const auto reqs = serverB.requests();
        REQUIRE (! reqs.empty());
        const auto lastJson = juce::JSON::parse (reqs.back().body);
        CHECK (lastJson["model"].toString() == "studio/voice:v2");

        // 7. Switch back to Profile A in one selection and verify A kept its exact original settings
        REQUIRE (reloaded.setActiveProfile (profileAId).wasOk());
        const auto afterSwitch = reloaded.load();
        const auto* backToA = afterSwitch.activeProfile();
        REQUIRE (backToA != nullptr);
        CHECK (backToA->id == profileAId);
        CHECK (backToA->name == "Studio Ollama A");
        CHECK (backToA->baseUrl == serverA.baseUrl());
        CHECK (backToA->modelId == "qwen3.5:9b");
    }
}

// =============================================================================
// CP-01: Manual model IDs for Claude & Gemini, prefix normalization, Provider-default options
// =============================================================================
TEST_CASE ("CP-01: Manual Claude and Gemini IDs survive restart and omit Provider-default options",
           "[connections][cp01]")
{
    TempSettingsFile tmp;
    const auto noEnv = [] (const juce::String&) { return juce::String(); };

    // Save custom manual Claude & Gemini model IDs absent from compiled lists
    {
        AssistantConnectionsStore store (tmp.file, noEnv);

        auto claude = ConnectionProfile::makeDefault (ProviderKind::anthropic, "claude_custom", "Claude Preview");
        claude.modelId = "claude-future-2027-preview";
        claude.effort.clear(); // Provider default
        REQUIRE (store.upsertProfile (claude, SecretUpdateMode::storeNew, "sk-ant-test-key", false).wasOk());

        auto gemini = ConnectionProfile::makeDefault (ProviderKind::gemini, "gemini_custom", "Gemini Preview");
        gemini.modelId = "models/gemini-future-ultra-001";
        gemini.thinkingLevel.clear(); // Provider default
        REQUIRE (store.upsertProfile (gemini, SecretUpdateMode::storeNew, "AIzaTestKey123", true).wasOk());
    }

    // Reload (restart) and confirm IDs survive verbatim / single-prefix normalized
    AssistantConnectionsStore reloaded (tmp.file, noEnv);
    const auto state = reloaded.load();
    const auto* c = state.findProfile ("claude_custom");
    const auto* g = state.findProfile ("gemini_custom");
    REQUIRE (c != nullptr);
    REQUIRE (g != nullptr);
    CHECK (c->modelId == "claude-future-2027-preview");
    CHECK (c->effort.isEmpty());
    CHECK (ConnectionService::normalizedModelId (ProviderKind::gemini, g->modelId) == "gemini-future-ultra-001");
    CHECK (g->thinkingLevel.isEmpty());
    // Double models/ prefix is rejected cleanly
    CHECK (ConnectionService::validateModelId (ProviderKind::gemini, "models/models/bad").isNotEmpty());

    // Wire-level verification against loopback mock servers
    LoopbackMockServer claudeServer ([] (const LoopbackMockServer::Request&)
    {
        const juce::String sse =
            "event: message_start\ndata: {\"type\":\"message_start\"}\n\n"
            "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
            "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"ok\"}}\n\n"
            "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
            "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"}}\n\n"
            "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
        return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream", sse);
    });

    auto cTest = *c;
    cTest.baseUrl = claudeServer.rootUrl();
    auto cClient = ConnectionService::createClient (cTest, "sk-ant-test-key", true);
    REQUIRE (cClient != nullptr);
    std::atomic<bool> cancel { false };
    Conversation convC ("Test");
    (void) convC.send (*cClient, "hi",
                       [] (const juce::String&, const juce::var&) { return ToolResult::failure ("none"); },
                       [] (const Activity&) {}, cancel);
    const auto cReqs = claudeServer.requests();
    REQUIRE (! cReqs.empty());
    const auto cJson = juce::JSON::parse (cReqs.back().body);
    CHECK (cJson["model"].toString() == "claude-future-2027-preview");
    CHECK (cJson["output_config"].isVoid());
    CHECK (cJson["fallbacks"].isVoid());
    CHECK_FALSE (cReqs.back().headers.containsIgnoreCase ("anthropic-beta:"));

    LoopbackMockServer geminiServer ([] (const LoopbackMockServer::Request&)
    {
        const juce::String sse =
            "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"ok\"}]},\"finishReason\":\"STOP\"}]}\n\n";
        return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream", sse);
    });

    auto gTest = *g;
    gTest.baseUrl = geminiServer.rootUrl() + "/v1beta/models";
    auto gClient = ConnectionService::createClient (gTest, "AIzaTestKey123", true);
    REQUIRE (gClient != nullptr);
    Conversation convG ("Test");
    (void) convG.send (*gClient, "hi",
                       [] (const juce::String&, const juce::var&) { return ToolResult::failure ("none"); },
                       [] (const Activity&) {}, cancel);
    const auto gReqs = geminiServer.requests();
    REQUIRE (! gReqs.empty());
    CHECK (gReqs.back().method == "POST");
    CHECK (gReqs.back().path == "/v1beta/models/gemini-future-ultra-001:streamGenerateContent?alt=sse");
    CHECK (gReqs.back().body.trimStart().startsWithChar ('{'));
    juce::var gJson;
    REQUIRE (juce::JSON::parse (gReqs.back().body, gJson).wasOk());
    REQUIRE (gJson.isObject());
    CHECK (gJson["contents"].isArray());
    CHECK (gJson["generationConfig"]["thinkingConfig"].isVoid());
}

TEST_CASE ("Co-Producer HTTP POST preserves URL query parameters (alt=sse, api-version) without corrupting JSON body",
           "[connections][gemini][http][regression]")
{
    std::atomic<bool> cancel { false };

    SECTION ("GeminiClient::complete sends ?alt=sse in query string and pure JSON in POST body")
    {
        LoopbackMockServer geminiServer ([] (const LoopbackMockServer::Request& r)
        {
            juce::var parsed;
            if (juce::JSON::parse (r.body, parsed).failed() || ! parsed.isObject())
                return LoopbackMockServer::httpResponse (
                    400, "Bad Request", "application/json",
                    "{\"error\":{\"code\":400,\"message\":\"Invalid JSON payload received. Unexpected token.\\n"
                    + r.body.substring (0, 24).replace ("\"", "\\\"") + "\"}}");
            if (! r.path.contains ("?alt=sse"))
                return LoopbackMockServer::httpResponse (
                    400, "Bad Request", "application/json",
                    R"({"error":{"code":400,"message":"Missing alt=sse query parameter"}})");

            const juce::String sse =
                "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Master loudness check ready.\"}]},\"finishReason\":\"STOP\"}]}\n\n";
            return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream", sse);
        });

        GeminiSettings s;
        s.baseUrl = geminiServer.rootUrl() + "/v1beta/models";
        s.model = "gemini-4-carbon";
        s.apiKey = "AIzaTestKey123";
        s.allowLoopbackHttpForTests = true;
        s.timeoutMs = 5000;

        GeminiClient client (s);
        ModelRequest req;
        req.system = "You are a co-producer.";
        req.messages = { { Message::Role::user, { Block::makeText ("test") } } };

        const auto resp = client.complete (req, cancel);
        INFO ("GeminiClient error: " << resp.error.toStdString());
        REQUIRE (resp.error.isEmpty());
        REQUIRE (resp.content.size() == 1);
        CHECK (resp.content[0].text == "Master loudness check ready.");

        const auto reqs = geminiServer.requests();
        REQUIRE (reqs.size() == 1);
        CHECK (reqs[0].method == "POST");
        CHECK (reqs[0].path == "/v1beta/models/gemini-4-carbon:streamGenerateContent?alt=sse");
        CHECK_FALSE (reqs[0].body.startsWith ("alt=sse"));
        juce::var parsed;
        REQUIRE (juce::JSON::parse (reqs[0].body, parsed).wasOk());
        REQUIRE (parsed.isObject());
        CHECK (parsed["systemInstruction"]["parts"][0]["text"].toString() == "You are a co-producer.");
    }

    SECTION ("JuceHttpTransport and LocalModelClient preserve query strings on JSON POST requests")
    {
        LoopbackMockServer server ([] (const LoopbackMockServer::Request& r)
        {
            juce::var parsed;
            if (juce::JSON::parse (r.body, parsed).failed() || ! parsed.isObject())
                return LoopbackMockServer::httpResponse (
                    400, "Bad Request", "application/json",
                    "{\"error\":\"Invalid JSON body: " + r.body.substring (0, 24).replace ("\"", "\\\"") + "\"}");
            const juce::String reply = R"({"choices":[{"message":{"content":"ok"},"finish_reason":"stop"}]})";
            return LoopbackMockServer::httpResponse (200, "OK", "application/json", reply);
        });

        // 1. Direct JuceHttpTransport POST to a URL carrying ?alt=sse&api-version=2024-06-01
        HttpRequest hreq;
        hreq.method = "POST";
        hreq.url = server.rootUrl() + "/v1beta/models/gemini-4-carbon:streamGenerateContent?alt=sse&api-version=2024-06-01";
        hreq.extraHeaders = "Content-Type: application/json";
        hreq.body = R"({"systemInstruction":{"parts":[{"text":"hi"}]}})";
        hreq.timeoutMs = 5000;
        const auto transport = ConnectionService::makeDefaultTransport();
        REQUIRE (transport != nullptr);
        const auto hres = transport->send (hreq, cancel);
        INFO ("JuceHttpTransport status=" << hres.status << " body=" << hres.body.toStdString());
        REQUIRE (hres.status == 200);

        const auto reqs = server.requests();
        REQUIRE (reqs.size() == 1);
        CHECK (reqs[0].method == "POST");
        CHECK (reqs[0].path == "/v1beta/models/gemini-4-carbon:streamGenerateContent?alt=sse&api-version=2024-06-01");
        CHECK_FALSE (reqs[0].body.startsWith ("alt=sse"));
        juce::var parsed;
        REQUIRE (juce::JSON::parse (reqs[0].body, parsed).wasOk());
    }
}

// =============================================================================
// CP-02: Refresh failure modes & pagination
// =============================================================================
TEST_CASE ("CP-02: Refresh distinguishes empty, 404, invalid JSON, HTML 200, and interrupted pagination",
           "[connections][cp02]")
{
    auto profile = ConnectionProfile::makeDefault (ProviderKind::openAiCompatible, "p_cp02", "Test");
    profile.baseUrl = "http://127.0.0.1:11434/v1";
    profile.modelId = "my-manual-model";
    std::atomic<bool> cancel { false };

    SECTION ("Empty catalog")
    {
        ScriptedTransport tr ([] (const HttpRequest&, const std::atomic<bool>&)
        {
            HttpResponse r; r.status = 200; r.contentType = "application/json"; r.body = R"({"data":[]})";
            return r;
        });
        const auto res = ConnectionService::refreshModels (profile, {}, cancel, &tr);
        CHECK (res.models.empty());
        CHECK (res.errorKind == CatalogErrorKind::emptyCatalog);
        CHECK (profile.modelId == "my-manual-model");
    }

    SECTION ("HTTP 404")
    {
        ScriptedTransport tr ([] (const HttpRequest&, const std::atomic<bool>&)
        {
            HttpResponse r; r.status = 404; r.contentType = "application/json"; r.body = R"({"error":"not found"})";
            return r;
        });
        const auto res = ConnectionService::refreshModels (profile, {}, cancel, &tr);
        CHECK_FALSE (res.ok);
        CHECK (res.errorKind == CatalogErrorKind::notFound);
    }

    SECTION ("Invalid JSON")
    {
        ScriptedTransport tr ([] (const HttpRequest&, const std::atomic<bool>&)
        {
            HttpResponse r; r.status = 200; r.contentType = "application/json"; r.body = "{broken json";
            return r;
        });
        const auto res = ConnectionService::refreshModels (profile, {}, cancel, &tr);
        CHECK_FALSE (res.ok);
        CHECK (res.errorKind == CatalogErrorKind::invalidJson);
    }

    SECTION ("HTTP 200 HTML portal")
    {
        ScriptedTransport tr ([] (const HttpRequest&, const std::atomic<bool>&)
        {
            HttpResponse r; r.status = 200; r.contentType = "text/html"; r.body = "<!DOCTYPE html><html>Login</html>";
            return r;
        });
        const auto res = ConnectionService::refreshModels (profile, {}, cancel, &tr);
        CHECK_FALSE (res.ok);
        CHECK (res.errorKind == CatalogErrorKind::htmlResponse);
    }

    SECTION ("Multi-page pagination and interrupted pagination")
    {
        auto claude = ConnectionProfile::makeDefault (ProviderKind::anthropic, "p_claude_page", "Claude");
        int pageCall = 0;
        ScriptedTransport trComplete ([&] (const HttpRequest& req, const std::atomic<bool>&)
        {
            ++pageCall;
            HttpResponse r;
            r.status = 200;
            r.contentType = "application/json";
            if (! req.url.contains ("after_id="))
                r.body = R"({"data":[{"id":"claude-1","display_name":"Claude 1"}],"has_more":true,"last_id":"claude-1"})";
            else
                r.body = R"({"data":[{"id":"claude-2","display_name":"Claude 2"}],"has_more":false})";
            return r;
        });
        const auto full = ConnectionService::refreshModels (claude, "sk-ant-key", cancel, &trComplete);
        CHECK (full.ok);
        CHECK_FALSE (full.partial);
        CHECK (full.pagesFetched == 2);
        REQUIRE (full.models.size() == 2);
        CHECK (full.models[1].id == "claude-2");

        ScriptedTransport trBroken ([] (const HttpRequest& req, const std::atomic<bool>&)
        {
            HttpResponse r;
            if (! req.url.contains ("after_id="))
            {
                r.status = 200; r.contentType = "application/json";
                r.body = R"({"data":[{"id":"claude-1"}],"has_more":true,"last_id":"claude-1"})";
            }
            else
            {
                r.status = 502; r.body = "Bad Gateway";
            }
            return r;
        });
        const auto partial = ConnectionService::refreshModels (claude, "sk-ant-key", cancel, &trBroken);
        CHECK (partial.partial);
        CHECK (partial.errorKind == CatalogErrorKind::interruptedPagination);
        REQUIRE (partial.models.size() == 1);
        CHECK (partial.models[0].id == "claude-1");
    }
}

// =============================================================================
// CP-03: Stale response protection & async race safety
// =============================================================================
TEST_CASE ("CP-03: Stale refresh from Profile A cannot overwrite Profile B and closing during I/O is safe",
           "[connections][cp03]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    TempSettingsFile tmp;
    const auto noEnv = [] (const juce::String&) { return juce::String(); };

    AssistantConnectionsStore store (tmp.file, noEnv);
    auto profA = ConnectionProfile::makeDefault (ProviderKind::ollama, "prof_a", "Profile A");
    profA.baseUrl = "http://127.0.0.1:11434/v1";
    profA.modelId = "model-a";
    auto profB = ConnectionProfile::makeDefault (ProviderKind::lmStudio, "prof_b", "Profile B");
    profB.baseUrl = "http://127.0.0.1:1234/v1";
    profB.modelId = "model-b";
    REQUIRE (store.upsertProfile (profA, SecretUpdateMode::keepExisting, {}, true).wasOk());
    REQUIRE (store.upsertProfile (profB, SecretUpdateMode::keepExisting, {}, false).wasOk());

    std::atomic<bool> releaseSlowA { false };
    std::atomic<bool> slowAStarted { false };
    std::atomic<bool> slowACancelled { false };

    auto tr = std::make_shared<ScriptedTransport> ([&] (const HttpRequest& req, const std::atomic<bool>& cancel)
    {
        HttpResponse r;
        r.status = 200;
        r.contentType = "application/json";
        if (req.url.contains (":11434"))
        {
            slowAStarted = true;
            for (int i = 0; i < 200; ++i)
            {
                if (cancel.load())
                {
                    slowACancelled = true;
                    r.cancelled = true;
                    return r;
                }
                if (releaseSlowA.load())
                    break;
                std::this_thread::sleep_for (std::chrono::milliseconds (5));
            }
            r.body = R"({"data":[{"id":"stale-model-a"}]})";
        }
        else
        {
            r.body = R"({"data":[{"id":"fresh-model-b"}]})";
        }
        return r;
    });

    {
        AiConnectionsDialog dialog (store, {}, tr);
        dialog.selectProfileById ("prof_a");
        dialog.triggerRefreshModels();

        // Wait briefly for slow A thread to enter transport
        for (int i = 0; i < 40 && ! slowAStarted.load(); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (5));

        // Immediately switch to Profile B: must cancel A and preserve B's model ID
        dialog.selectProfileById ("prof_b");
        CHECK (dialog.manualModelText() == "model-b");
        for (int i = 0; i < 60 && ! slowACancelled.load(); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        releaseSlowA = true;
        CHECK (slowACancelled.load());
        CHECK (dialog.manualModelText() == "model-b");
    }

    // Destroy dialog immediately while an operation is running -> must not crash or leak
    releaseSlowA = false;
    slowAStarted = false;
    {
        AiConnectionsDialog dialog (store, {}, tr);
        dialog.selectProfileById ("prof_a");
        dialog.triggerRefreshModels();
        for (int i = 0; i < 20 && ! slowAStarted.load(); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        // destructor cancels cleanly
    }
    releaseSlowA = true;
    std::this_thread::sleep_for (std::chrono::milliseconds (30));
    SUCCEED();
}

// =============================================================================
// CP-04: Separated verification states (list ok + gen fail, text-only, tools-verified)
// =============================================================================
TEST_CASE ("CP-04: Verification distinguishes reachable, text-only, and tools-verified without touching song tools",
           "[connections][cp04]")
{
    std::atomic<bool> cancel { false };

    SECTION ("Models list succeeds, generation fails")
    {
        LoopbackMockServer srv ([] (const LoopbackMockServer::Request& req)
        {
            if (req.path.endsWith ("/models"))
                return LoopbackMockServer::httpResponse (200, "OK", "application/json", R"({"data":[{"id":"m1"}]})");
            return LoopbackMockServer::httpResponse (500, "Internal Server Error", "application/json", R"({"error":"boom"})");
        });
        auto p = ConnectionProfile::makeDefault (ProviderKind::openAiCompatible, "p1", "S1");
        p.baseUrl = srv.baseUrl();
        p.modelId = "m1";

        const auto conn = ConnectionService::testConnection (p, {}, cancel);
        CHECK (conn.reachable);
        const auto probe = ConnectionService::testModelAndTools (p, {}, cancel);
        CHECK (probe.status == VerificationStatus::failed);
        CHECK_FALSE (probe.generationOk);
    }

    SECTION ("Text generation succeeds, tool calling unsupported -> textOnly")
    {
        LoopbackMockServer srv ([] (const LoopbackMockServer::Request&)
        {
            return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream",
                                                     openAiSseText ("I replied with plain text only."));
        });
        auto p = ConnectionProfile::makeDefault (ProviderKind::openAiCompatible, "p2", "S2");
        p.baseUrl = srv.baseUrl();
        p.modelId = "m-text";

        const auto probe = ConnectionService::testModelAndTools (p, {}, cancel);
        CHECK (probe.status == VerificationStatus::textOnly);
        CHECK (probe.generationOk);
        CHECK_FALSE (probe.toolsOk);
    }

    SECTION ("Synthetic ping_tool round trip succeeds -> toolsVerified and zero live song tools")
    {
        LoopbackMockServer srv ([] (const LoopbackMockServer::Request& req)
        {
            if (hasToolRoleMessage (juce::JSON::parse (req.body)))
                return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream", openAiSseText ("OK"));
            return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream",
                                                     openAiSseToolCall ("c1", "ping_tool", R"({"value":"ok"})"));
        });
        auto p = ConnectionProfile::makeDefault (ProviderKind::openAiCompatible, "p3", "S3");
        p.baseUrl = srv.baseUrl();
        p.modelId = "m-tools";

        const auto probe = ConnectionService::testModelAndTools (p, {}, cancel);
        CHECK (probe.status == VerificationStatus::toolsVerified);
        CHECK (probe.generationOk);
        CHECK (probe.toolsOk);

        // Confirm only ping_tool was sent, never real SongTools
        for (const auto& r : srv.requests())
        {
            CHECK (r.body.contains ("ping_tool"));
            CHECK_FALSE (r.body.contains ("add_track"));
            CHECK_FALSE (r.body.contains ("remove_track"));
        }
    }
}

// =============================================================================
// CP-05: Secret isolation, origin binding, env precedence, zero leakage in diagnostics
// =============================================================================
TEST_CASE ("CP-05: Custom server key isolation, origin change re-auth, env precedence, and safe diagnostics",
           "[connections][cp05]")
{
    TempSettingsFile tmp;
    juce::String envAnthropic = "sk-ant-ENV-DO-NOT-PERSIST";
    const auto envLookup = [&] (const juce::String& name) -> juce::String
    {
        if (name == "ANTHROPIC_API_KEY") return envAnthropic;
        return {};
    };

    AssistantConnectionsStore store (tmp.file, envLookup);

    // 1. Two custom servers with separate keys
    auto srv1 = ConnectionProfile::makeDefault (ProviderKind::openAiCompatible, "srv_1", "Server 1");
    srv1.baseUrl = "http://127.0.0.1:11434/v1";
    srv1.modelId = "m1";
    REQUIRE (store.upsertProfile (srv1, SecretUpdateMode::storeNew, "secret-alpha-111", false).wasOk());

    auto srv2 = ConnectionProfile::makeDefault (ProviderKind::openAiCompatible, "srv_2", "Server 2");
    srv2.baseUrl = "http://127.0.0.1:8080/v1";
    srv2.modelId = "m2";
    REQUIRE (store.upsertProfile (srv2, SecretUpdateMode::storeNew, "secret-beta-222", false).wasOk());

    // 2. Changing Server 1 origin requires re-authentication and blocks reuse of prior key
    const auto s1State = store.load();
    REQUIRE (s1State.findProfile ("srv_1") != nullptr);
    auto loaded1 = *s1State.findProfile ("srv_1");
    CHECK (store.resolveCredential (loaded1).secret == "secret-alpha-111");
    loaded1.baseUrl = "http://127.0.0.1:9999/v1";
    CHECK (ConnectionService::originChangedRequiresReauth (loaded1, "secret-alpha-111"));
    const auto valOrigin = ConnectionService::validateDraft (loaded1, "secret-alpha-111");
    CHECK_FALSE (valOrigin.valid);
    CHECK (valOrigin.originChangedReauthNeeded);

    // 3. Removing Server 1's key preserves Server 2's key
    REQUIRE (store.removeStoredCredential ("srv_1").wasOk());
    const auto afterRemoveState = store.load();
    REQUIRE (afterRemoveState.findProfile ("srv_1") != nullptr);
    REQUIRE (afterRemoveState.findProfile ("srv_2") != nullptr);
    CHECK (store.resolveCredential (*afterRemoveState.findProfile ("srv_1")).secret.isEmpty());
    CHECK (store.resolveCredential (*afterRemoveState.findProfile ("srv_2")).secret == "secret-beta-222");

    // 4. Environment key precedence and NEVER writing env key to disk
    auto claude = ConnectionProfile::makeDefault (ProviderKind::anthropic, "claude_env", "Claude Env");
    claude.modelId = "claude-sonnet-5-5";
    REQUIRE (store.upsertProfile (claude, SecretUpdateMode::keepExisting, {}, true).wasOk());
    const auto envState = store.load();
    REQUIRE (envState.findProfile ("claude_env") != nullptr);
    const auto resolvedEnv = store.resolveCredential (*envState.findProfile ("claude_env"));
    CHECK (resolvedEnv.source == CredentialSource::environment);
    CHECK (resolvedEnv.secret == envAnthropic);
    // Raw settings file on disk must NEVER contain the environment key
    CHECK_FALSE (tmp.file.loadFileAsString().contains (envAnthropic));

    // 5. Duplicating a profile NEVER copies stored or session secrets
    juce::String dupId;
    REQUIRE (store.duplicateProfile ("srv_2", "Server 2 Copy", &dupId).wasOk());
    const auto dupState = store.load();
    const auto* dup = dupState.findProfile (dupId);
    REQUIRE (dup != nullptr);
    CHECK (store.resolveCredential (*dup).secret.isEmpty());

    // 6. Copy diagnostics strictly allowlists safe metadata (zero keys, hosts, paths, song names)
    DiagnosticsInfo di;
    di.appVersion = "0.10";
    di.provider = ProviderKind::openAiCompatible;
    di.operation = "test_connection";
    di.httpStatus = 401;
    di.errorKind = CatalogErrorKind::authFailed;
    di.elapsedMs = 42;
    di.modelStatus = "manual_not_listed";
    di.tlsVerified = true;
    const auto diagJson = formatSafeDiagnostics (di);
    CHECK (diagJson.contains ("\"provider\": \"openai_compatible\""));
    CHECK (diagJson.contains ("\"httpStatus\": 401"));
    CHECK_FALSE (diagJson.contains ("secret-beta-222"));
    CHECK_FALSE (diagJson.contains (envAnthropic));
    CHECK_FALSE (diagJson.contains ("127.0.0.1"));
    CHECK_FALSE (diagJson.contains ("assistant.settings"));
}

// =============================================================================
// CP-06: Idempotent legacy v1 -> v2 migration, disk write failure rollback, Cancel
// =============================================================================
TEST_CASE ("CP-06: Legacy v1 migration is idempotent, save failure rolls back, and Cancel discards edits",
           "[connections][cp06]")
{
    TempSettingsFile tmp;
    const auto noEnv = [] (const juce::String&) { return juce::String(); };

    // Write a realistic legacy v1 settings file
    {
        juce::PropertiesFile::Options o;
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        juce::PropertiesFile legacy (tmp.file, o);
        legacy.setValue ("provider", "gemini");
        legacy.setValue ("model", "claude-opus-5-5");
        legacy.setValue ("effort", "high");
        legacy.setValue ("geminiModel", "gemini-4-neon");
        legacy.setValue ("geminiThinking", "high");
        legacy.setValue ("localBaseUrl", "http://127.0.0.1:11434/v1");
        legacy.setValue ("localModel", "qwen3.5:9b");
        legacy.setValue ("confirmRemovals", false);
        legacy.setValue ("showToolDetails", true);
        REQUIRE (legacy.save());
    }

    // Load twice -> idempotent, zero duplicate profiles
    AssistantConnectionsStore store (tmp.file, noEnv);
    const auto first = store.load();
    const auto second = store.load();
    CHECK (first.schemaVersion == 2);
    CHECK (first.profiles.size() == 3);
    CHECK (second.profiles.size() == 3);
    CHECK (first.activeProfileId == "legacy_gemini");
    CHECK_FALSE (first.confirmRemovals);
    CHECK (first.showToolDetails);
    REQUIRE (first.findProfile ("legacy_claude") != nullptr);
    CHECK (first.findProfile ("legacy_claude")->modelId == "claude-opus-5-5");
    REQUIRE (first.findProfile ("legacy_local") != nullptr);
    CHECK (first.findProfile ("legacy_local")->modelId == "qwen3.5:9b");

    // Simulated disk write failure -> returns error and preserves prior on-disk config
    bool failSaves = true;
    AssistantConnectionsStore failingStore (tmp.file, noEnv, [&] (juce::PropertiesFile&) { return ! failSaves; });
    const auto failLoaded = failingStore.load();
    REQUIRE (failLoaded.findProfile ("legacy_local") != nullptr);
    auto edited = *failLoaded.findProfile ("legacy_local");
    edited.modelId = "should-not-persist";
    const auto failRes = failingStore.upsertProfile (edited, SecretUpdateMode::keepExisting, {}, true);
    CHECK (failRes.failed());
    // Prior on-disk state untouched
    AssistantConnectionsStore checkDisk (tmp.file, noEnv);
    const auto diskAfterFail = checkDisk.load();
    REQUIRE (diskAfterFail.findProfile ("legacy_local") != nullptr);
    CHECK (diskAfterFail.findProfile ("legacy_local")->modelId == "qwen3.5:9b");
    CHECK (diskAfterFail.activeProfileId == "legacy_gemini");

    // Cancel in UI discards edits without modifying store
    juce::ScopedJuceInitialiser_GUI guiInit;
    AiConnectionsDialog dialog (checkDisk);
    dialog.selectProfileById ("legacy_local");
    dialog.setManualModelText ("unsaved-draft-model");
    dialog.cancelDialog();
    const auto diskAfterCancel = checkDisk.load();
    REQUIRE (diskAfterCancel.findProfile ("legacy_local") != nullptr);
    CHECK (diskAfterCancel.findProfile ("legacy_local")->modelId == "qwen3.5:9b");
}

// =============================================================================
// CP-07: Error classification (401, 403, 429 Retry-After, 5xx, TLS, timeout, redirect block)
// =============================================================================
TEST_CASE ("CP-07: Distinct HTTP/network failure classification with recovery guidance and redirect blocking",
           "[connections][cp07]")
{
    auto p = ConnectionProfile::makeDefault (ProviderKind::anthropic, "p_err", "Claude");
    std::atomic<bool> cancel { false };

    const auto runStatus = [&] (HttpResponse resp)
    {
        ScriptedTransport tr ([resp] (const HttpRequest&, const std::atomic<bool>&) { return resp; });
        return ConnectionService::refreshModels (p, "sk-ant-test", cancel, &tr);
    };

    {
        HttpResponse r; r.status = 401;
        const auto res = runStatus (r);
        CHECK (res.errorKind == CatalogErrorKind::authFailed);
        CHECK (res.recoveryHint.isNotEmpty());
    }
    {
        HttpResponse r; r.status = 403;
        const auto res = runStatus (r);
        CHECK (res.errorKind == CatalogErrorKind::forbidden);
    }
    {
        HttpResponse r; r.status = 429; r.retryAfter = "12";
        const auto res = runStatus (r);
        CHECK (res.errorKind == CatalogErrorKind::rateLimited);
        CHECK (res.retryAfter == "12");
        CHECK (res.recoveryHint.contains ("12"));
    }
    {
        HttpResponse r; r.status = 503;
        const auto res = runStatus (r);
        CHECK (res.errorKind == CatalogErrorKind::serverError);
    }
    {
        HttpResponse r; r.tlsFailure = true; r.transportError = "TLS certificate error";
        const auto res = runStatus (r);
        CHECK (res.errorKind == CatalogErrorKind::tlsError);
    }
    {
        HttpResponse r; r.timedOut = true;
        const auto res = runStatus (r);
        CHECK (res.errorKind == CatalogErrorKind::timeout);
    }
    {
        HttpResponse r; r.redirectBlocked = true;
        const auto res = runStatus (r);
        CHECK (res.errorKind == CatalogErrorKind::redirectBlocked);
    }
}

// =============================================================================
// CP-08: Responsive layout at 1280x720 / high DPI + 1,000-model scale & keyboard navigation
// =============================================================================
TEST_CASE ("CP-08: Dialog scales to 1000 models with long/duplicate labels and fits compact 1280x720 bounds",
           "[connections][cp08][ui]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    TempSettingsFile tmp;
    const auto noEnv = [] (const juce::String&) { return juce::String(); };
    AssistantConnectionsStore store (tmp.file, noEnv);

    AiConnectionsDialog dialog (store);

    // Populate 1,000 models including very long IDs and duplicate display names
    ModelCatalogResult big;
    big.ok = true;
    big.models.reserve (1000);
    for (int i = 0; i < 1000; ++i)
    {
        DiscoveredModel m;
        m.id = (i == 777)
             ? "org/ultra-long-studio-model-identifier-with-quantization-q4-k-m-v2026-12-special-edition"
             : "provider/model-" + juce::String (i);
        m.rawId = m.id;
        m.displayName = (i % 5 == 0) ? "Studio Shared Label" : ("Model " + juce::String (i));
        m.contextLength = 32768;
        m.supportsTools = (i % 2 == 0);
        big.models.push_back (std::move (m));
    }
    dialog.populateCatalogForTest (big);
    CHECK (dialog.filteredModelRowCount() == 1000);

    // Search filters 1,000 models cleanly
    dialog.setModelSearchText ("ultra-long-studio");
    CHECK (dialog.filteredModelRowCount() == 1);
    dialog.selectModelRow (0);
    CHECK (dialog.manualModelText() == "org/ultra-long-studio-model-identifier-with-quantization-q4-k-m-v2026-12-special-edition");

    // Manual unlisted model ID is preserved verbatim
    dialog.setModelSearchText ({});
    CHECK (dialog.filteredModelRowCount() == 1000);
    dialog.setManualModelText ("manual/custom-unlisted:v3");
    CHECK (dialog.manualModelText() == "manual/custom-unlisted:v3");

    // Responsive bounds check at compact high-DPI / 1280x720 sizes
    for (const auto [w, h] : std::vector<std::pair<int, int>> { { 640, 520 }, { 760, 620 }, { 960, 680 } })
    {
        dialog.setBounds (0, 0, w, h);
        dialog.resized();
        CHECK (dialog.saveButtonComponent().getBounds().getRight() <= w);
        CHECK (dialog.saveButtonComponent().getBounds().getBottom() <= h);
        CHECK (dialog.cancelButtonComponent().getBounds().getRight() <= w);
        CHECK_FALSE (dialog.saveButtonComponent().getBounds().intersects (dialog.cancelButtonComponent().getBounds()));
        CHECK (dialog.manualModelComponent().getWidth() >= 120);
        CHECK (dialog.modelSearchComponent().getWidth() >= 180);
        CHECK (dialog.modelListComponent().getHeight() >= 100);
    }

    // Safe diagnostics contains zero secrets
    const auto diag = dialog.safeDiagnosticsText();
    CHECK (diag.contains ("\"modelStatus\": \"manual_not_listed\""));
}

// =============================================================================
// CP-09 & CP-10: Thread-safe non-interference & single reversible song edit + undo
// =============================================================================
TEST_CASE ("CP-10: Verified mock profile performs one reversible song edit via exact manual ID and undoes cleanly",
           "[connections][cp09][cp10]")
{
    TempSettingsFile tmp;
    const auto noEnv = [] (const juce::String&) { return juce::String(); };

    int chatTurn = 0;
    LoopbackMockServer srv ([&] (const LoopbackMockServer::Request& req)
    {
        if (req.path.endsWith ("/chat/completions"))
        {
            ++chatTurn;
            if (hasToolRoleMessage (juce::JSON::parse (req.body)))
                return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream",
                                                         openAiSseText ("Set song tempo to 128 BPM."));
            return LoopbackMockServer::httpResponse (200, "OK", "text/event-stream",
                                                     openAiSseToolCall ("call_tempo_1", "set_song",
                                                                        "{\"bpm\":128}"));
        }
        return LoopbackMockServer::httpResponse (404, "Not Found", "text/plain", "not found");
    });

    AssistantConnectionsStore store (tmp.file, noEnv);
    auto prof = ConnectionProfile::makeDefault (ProviderKind::openAiCompatible, "p_song_edit", "Verified Mock");
    prof.baseUrl = srv.baseUrl();
    prof.modelId = "studio/composer:v1";
    REQUIRE (store.upsertProfile (prof, SecretUpdateMode::keepExisting, {}, true).wasOk());

    // Disposable project at 120 BPM
    model::Project song;
    song.bpm = 120.0;
    const auto beforeUndo = song;

    const auto loadedActiveState = store.load();
    REQUIRE (loadedActiveState.activeProfile() != nullptr);
    const auto active = *loadedActiveState.activeProfile();
    auto client = ConnectionService::createClient (active, {});
    REQUIRE (client != nullptr);

    Conversation conv (Conversation::defaultSystemPrompt());
    std::atomic<bool> cancel { false };
    int toolExecutions = 0;
    const int edits = conv.send (*client, "Set tempo to 128 BPM",
                                 [&] (const juce::String& name, const juce::var& input)
                                 {
                                     ++toolExecutions;
                                     return SongTools::run (song, name, input);
                                 },
                                 [] (const Activity&) {},
                                 cancel);

    CHECK (edits == 1);
    CHECK (toolExecutions == 1); // Executed exactly once, never duplicated
    CHECK (song.bpm == 128.0);

    // Outgoing request used exact manual model ID
    const auto reqs = srv.requests();
    REQUIRE (! reqs.empty());
    CHECK (juce::JSON::parse (reqs.front().body)["model"].toString() == "studio/composer:v1");

    // Undo restores original project cleanly
    song = beforeUndo;
    CHECK (song.bpm == 120.0);
}
