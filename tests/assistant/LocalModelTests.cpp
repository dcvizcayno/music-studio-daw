#include <ms/assistant/LocalModelClient.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <csignal>
#include <mutex>
#include <thread>

using namespace ms;
using namespace ms::assistant;

namespace
{
    juce::var json (const juce::String& text) { return juce::JSON::parse (text); }

    juce::String sse (std::initializer_list<const char*> chunks, bool done = true)
    {
        juce::String out;
        for (const auto* c : chunks)
            out << "data: " << c << "\n\n";
        if (done)
            out << "data: [DONE]\n\n";
        return out;
    }

    /** A tiny HTTP server on 127.0.0.1 that answers each request from a handler and records
        what it received. One connection at a time, "Connection: close", which is all the
        client needs. */
    class MockServer
    {
    public:
        struct Reply
        {
            int status = 200;
            juce::String contentType = "text/event-stream";
            juce::String body;
            int delayMs = 0;          ///< wait before answering (a model still thinking)
            int pieceDelayMs = 0;     ///< send the body in pieces (streaming)
        };
        struct Request
        {
            juce::String method, path, headers, body;
        };
        using Handler = std::function<Reply (const Request&)>;

        explicit MockServer (Handler h) : handler (std::move (h))
        {
           #ifdef SIGPIPE
            std::signal (SIGPIPE, SIG_IGN);   // the client may hang up first (the stop test)
           #endif
            REQUIRE (listener.createListener (0, "127.0.0.1"));
            port = listener.getBoundPort();
            thread = std::thread ([this] { serve(); });
        }

        ~MockServer()
        {
            stopping = true;
            listener.close();
            thread.join();
        }

        juce::String baseUrl() const { return "http://127.0.0.1:" + juce::String (port) + "/v1"; }

        std::vector<Request> requests()
        {
            std::lock_guard<std::mutex> lock (mutex);
            return received;
        }

    private:
        void serve()
        {
            while (! stopping)
            {
                std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
                if (client == nullptr)
                    return;
                handle (*client);
            }
        }

        void handle (juce::StreamingSocket& socket)
        {
            juce::MemoryBlock data;
            char buffer[4096];
            int headerEnd = -1;
            int contentLength = 0;
            for (;;)
            {
                if (socket.waitUntilReady (true, 5000) != 1)
                    return;
                const auto n = socket.read (buffer, sizeof (buffer), false);
                if (n <= 0)
                    return;
                data.append (buffer, static_cast<size_t> (n));
                const auto text = data.toString();
                if (headerEnd < 0 && (headerEnd = text.indexOf ("\r\n\r\n")) >= 0)
                {
                    for (const auto& line : juce::StringArray::fromLines (text.substring (0, headerEnd)))
                        if (line.startsWithIgnoreCase ("content-length:"))
                            contentLength = line.fromFirstOccurrenceOf (":", false, false).trim().getIntValue();
                }
                if (headerEnd >= 0 && static_cast<int> (data.getSize()) >= headerEnd + 4 + contentLength)
                    break;
            }

            const auto text = juce::String::fromUTF8 (static_cast<const char*> (data.getData()), static_cast<int> (data.getSize()));
            Request r;
            const auto firstLine = text.upToFirstOccurrenceOf ("\r\n", false, false);
            r.method = firstLine.upToFirstOccurrenceOf (" ", false, false);
            r.path = firstLine.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
            r.headers = text.substring (0, headerEnd);
            r.body = text.substring (headerEnd + 4);
            {
                std::lock_guard<std::mutex> lock (mutex);
                received.push_back (r);
            }

            const auto reply = handler (r);
            for (int waited = 0; waited < reply.delayMs && ! stopping; waited += 10)
                std::this_thread::sleep_for (std::chrono::milliseconds (10));

            const auto bytes = reply.body.toStdString();
            juce::String head;
            head << "HTTP/1.1 " << reply.status << (reply.status == 200 ? " OK" : " Error") << "\r\n"
                 << "Content-Type: " << reply.contentType << "\r\n"
                 << "Content-Length: " << static_cast<int> (bytes.size()) << "\r\n"
                 << "Connection: close\r\n\r\n";
            socket.write (head.toRawUTF8(), static_cast<int> (head.getNumBytesAsUTF8()));
            if (reply.pieceDelayMs <= 0)
            {
                socket.write (bytes.data(), static_cast<int> (bytes.size()));
            }
            else
            {
                for (size_t i = 0; i < bytes.size(); i += 7)
                {
                    socket.write (bytes.data() + i, static_cast<int> (std::min<size_t> (7, bytes.size() - i)));
                    std::this_thread::sleep_for (std::chrono::milliseconds (reply.pieceDelayMs));
                }
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (20));
        }

        Handler handler;
        juce::StreamingSocket listener;
        int port = 0;
        std::atomic<bool> stopping { false };
        std::thread thread;
        std::mutex mutex;
        std::vector<Request> received;
    };

    LocalModelSettings settingsFor (const MockServer& server)
    {
        LocalModelSettings s;
        s.baseUrl = server.baseUrl();
        s.model = "qwen3.5:9b";
        return s;
    }

    ToolResult runOn (model::Project& p, const juce::String& n, const juce::var& in) { return SongTools::run (p, n, in); }
}

TEST_CASE ("Only a server on this computer is allowed unless the user opts in", "[assistant][local]")
{
    const auto ok = [] (const char* url, bool remote = false)
    {
        LocalModelSettings s;
        s.baseUrl = url;
        s.allowRemote = remote;
        return s.checkUrl().isEmpty();
    };
    CHECK (ok ("http://localhost:11434/v1"));
    CHECK (ok ("http://LOCALHOST:1234/v1/"));
    CHECK (ok ("http://127.0.0.1:8080/v1"));
    CHECK (ok ("http://127.1.2.3/v1"));
    CHECK (ok ("http://[::1]:11434/v1"));
    CHECK_FALSE (ok ("http://192.168.1.20:11434/v1"));
    CHECK_FALSE (ok ("http://localhost.example.com/v1"));
    CHECK_FALSE (ok ("http://localhost@example.com/v1"));
    CHECK_FALSE (ok ("http://127.0.0.1.example.com/v1"));
    CHECK_FALSE (ok ("ftp://localhost/v1"));
    CHECK_FALSE (ok ("localhost:11434"));
    CHECK_FALSE (ok (""));
    CHECK (ok ("http://192.168.1.20:11434/v1", true));
    CHECK (ok ("https://models.example.com/v1", true));

    LocalModelSettings s;
    s.baseUrl = "http://localhost:11434/v1/";
    CHECK (s.chatUrl() == "http://localhost:11434/v1/chat/completions");
    CHECK (s.modelsUrl() == "http://localhost:11434/v1/models");
}

TEST_CASE ("Local model requests use the OpenAI-compatible chat format", "[assistant][local]")
{
    Block call;
    call.type = Block::Type::toolUse;
    call.toolId = "call_1";
    call.toolName = "set_song";
    call.input = json (R"({"bpm": 90})");
    Block thinking;
    thinking.type = Block::Type::opaque;
    thinking.raw = json (R"({"type": "thinking", "thinking": "private"})");

    std::vector<ToolSpec> tools { { "set_song", "Sets tempo", json (R"({"type": "object", "properties": {"bpm": {"type": "number"}}})") } };
    ModelRequest request;
    request.system = "You are the co-producer.";
    request.tools = &tools;
    request.messages = {
        { Message::Role::user, { Block::makeText ("slow it down") } },
        { Message::Role::assistant, { thinking, Block::makeText ("Setting the tempo."), call } },
        { Message::Role::user, { Block::makeToolResult ("call_1", "{\"done\": \"Tempo 90\"}", false) } },
        { Message::Role::assistant, { Block::makeText ("Done.") } },
    };

    LocalModelSettings s;
    s.model = "qwen3.5:9b";
    const auto body = json (LocalModelClient::buildRequestBody (request, s));

    CHECK (body["model"].toString() == "qwen3.5:9b");
    CHECK (static_cast<bool> (body["stream"]));
    CHECK (static_cast<bool> (body["stream_options"]["include_usage"]));
    CHECK_FALSE (body.hasProperty ("tool_choice"));   // Ollama does not support it

    const auto* messages = body["messages"].getArray();
    REQUIRE (messages != nullptr);
    REQUIRE (messages->size() == 5);
    CHECK ((*messages)[0]["role"].toString() == "system");
    CHECK ((*messages)[1]["role"].toString() == "user");
    CHECK ((*messages)[1]["content"].toString() == "slow it down");

    const auto assistant = (*messages)[2];
    CHECK (assistant["role"].toString() == "assistant");
    CHECK (assistant["content"].toString() == "Setting the tempo.");   // Claude's thinking stays out
    const auto toolCall = assistant["tool_calls"][0];
    CHECK (toolCall["id"].toString() == "call_1");
    CHECK (toolCall["type"].toString() == "function");
    CHECK (toolCall["function"]["name"].toString() == "set_song");
    REQUIRE (toolCall["function"]["arguments"].isString());   // a JSON string, as the API defines it
    CHECK (static_cast<int> (json (toolCall["function"]["arguments"].toString())["bpm"]) == 90);

    const auto result = (*messages)[3];
    CHECK (result["role"].toString() == "tool");
    CHECK (result["tool_call_id"].toString() == "call_1");
    CHECK (result["name"].toString() == "set_song");
    CHECK (result["content"].toString().contains ("Tempo 90"));

    const auto tool = body["tools"][0];
    CHECK (tool["type"].toString() == "function");
    CHECK (tool["function"]["name"].toString() == "set_song");
    CHECK (tool["function"]["parameters"]["type"].toString() == "object");
}

TEST_CASE ("Streamed text and tool calls are rebuilt, whole or in pieces", "[assistant][local]")
{
    std::vector<ToolSpec> tools { { "set_song", "", json (R"({"type": "object"})") } };

    SECTION ("Ollama: the whole call in one chunk, reasoning kept out of sight")
    {
        juce::String shown;
        LocalModelClient::StreamParser parser (&tools, [&] (int, const juce::String& t) { shown << t; });
        parser.feed (sse ({
            R"({"choices":[{"index":0,"delta":{"role":"assistant","content":"","reasoning":"The user wants it slower."}}]})",
            R"({"choices":[{"index":0,"delta":{"content":"Slowing "}}]})",
            R"({"choices":[{"index":0,"delta":{"content":"down."}}]})",
            R"({"choices":[{"index":0,"delta":{"tool_calls":[{"id":"call_a","index":0,"type":"function","function":{"name":"set_song","arguments":"{\"bpm\":80}"}}]}}]})",
            R"({"choices":[{"index":0,"delta":{},"finish_reason":"tool_calls"}]})",
            R"({"choices":[],"usage":{"prompt_tokens":5120,"completion_tokens":20}})" }));
        const auto r = parser.finish();
        REQUIRE (r.error.isEmpty());
        CHECK (shown == "Slowing down.");
        REQUIRE (r.content.size() == 2);
        CHECK (r.content[0].text == "Slowing down.");
        CHECK (r.content[1].type == Block::Type::toolUse);
        CHECK (r.content[1].toolId == "call_a");
        CHECK (static_cast<int> (r.content[1].input["bpm"]) == 80);
        CHECK (r.wantsTools);
        CHECK (parser.promptTokens() == 5120);
    }

    SECTION ("LM Studio: arguments arrive in pieces split anywhere")
    {
        LocalModelClient::StreamParser parser (&tools);
        const auto stream = sse ({
            R"({"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,"id":"x1","type":"function","function":{"name":"set_song","arguments":""}}]}}]})",
            R"({"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,"function":{"arguments":"{\"bp"}}]}}]})",
            R"({"choices":[{"index":0,"delta":{"tool_calls":[{"index":0,"function":{"arguments":"m\": 72}"}}]}}]})",
            R"({"choices":[{"index":0,"delta":{"tool_calls":[{"index":1,"id":"x2","type":"function","function":{"name":"get_song","arguments":"{}"}}]}}]})",
            R"({"choices":[{"index":0,"delta":{},"finish_reason":"tool_calls"}]})" });
        for (int i = 0; i < stream.length(); i += 5)   // network reads cut lines anywhere
            parser.feed (stream.substring (i, i + 5));
        const auto r = parser.finish();
        REQUIRE (r.error.isEmpty());
        REQUIRE (r.content.size() == 2);
        CHECK (r.content[0].toolName == "set_song");
        CHECK (static_cast<int> (r.content[0].input["bpm"]) == 72);
        CHECK (r.content[1].toolName == "get_song");
        CHECK (r.content[1].toolId == "x2");
    }

    SECTION ("<think> sections are never shown, even split across pieces")
    {
        juce::String shown;
        LocalModelClient::StreamParser parser (&tools, [&] (int, const juce::String& t) { shown << t; });
        parser.feed (sse ({
            R"({"choices":[{"delta":{"content":"<thi"}}]})",
            R"({"choices":[{"delta":{"content":"nk>planning the beat</th"}}]})",
            R"({"choices":[{"delta":{"content":"ink>Here is a beat. 3 < 4"}}]})",
            R"({"choices":[{"delta":{},"finish_reason":"stop"}]})" }));
        const auto r = parser.finish();
        CHECK (shown == "Here is a beat. 3 < 4");
        REQUIRE (r.content.size() == 1);
        CHECK (r.content[0].text == "Here is a beat. 3 < 4");
        CHECK_FALSE (r.wantsTools);
    }

    SECTION ("A server that ignored stream sends one JSON reply")
    {
        LocalModelClient::StreamParser parser (&tools);
        parser.feed (R"({"choices":[{"message":{"role":"assistant","content":"","tool_calls":[{"id":"c9","type":"function","function":{"name":"set_song","arguments":{"bpm":100}}}]},"finish_reason":"tool_calls"}]})");
        const auto r = parser.finish();
        REQUIRE (r.error.isEmpty());
        REQUIRE (r.content.size() == 1);
        CHECK (static_cast<int> (r.content[0].input["bpm"]) == 100);   // arguments sent as an object are read too
    }

    SECTION ("Running out of tokens and cut-off streams are reported")
    {
        LocalModelClient::StreamParser cut (&tools);
        cut.feed (sse ({ R"({"choices":[{"delta":{"content":"Half a"}}]})" }, false));
        CHECK (cut.finish().error.contains ("closed before the reply finished"));

        LocalModelClient::StreamParser longReply (&tools);
        longReply.feed (sse ({ R"({"choices":[{"delta":{"content":"Very long"},"finish_reason":"length"}]})" }));
        CHECK (longReply.finish().truncated);

        LocalModelClient::StreamParser failed (&tools);
        failed.feed (sse ({ R"({"error":{"message":"out of memory"}})" }, false));
        CHECK (failed.finish().error.contains ("out of memory"));

        LocalModelClient::StreamParser empty (&tools);
        empty.feed (sse ({ R"({"choices":[{"delta":{"content":""},"finish_reason":"stop"}]})" }));
        CHECK (empty.finish().error.contains ("context length"));
    }
}

TEST_CASE ("Tool calls a small model writes as text are recovered", "[assistant][local]")
{
    std::vector<ToolSpec> tools { { "set_song", "", json (R"({"type": "object"})") }, { "get_song", "", json (R"({"type": "object"})") } };

    SECTION ("Hermes tags, as Qwen writes them")
    {
        juce::String text = "I'll set the tempo.\n<tool_call>\n{\"name\": \"set_song\", \"arguments\": {\"bpm\": 95}}\n</tool_call>\n"
                            "<tool_call>{\"name\": \"get_song\", \"arguments\": \"{}\"}</tool_call>";
        const auto calls = LocalModelClient::recoverTextToolCalls (text, &tools);
        REQUIRE (calls.size() == 2);
        CHECK (calls[0].toolName == "set_song");
        CHECK (static_cast<int> (calls[0].input["bpm"]) == 95);
        CHECK (calls[1].toolName == "get_song");
        CHECK (calls[1].input.getDynamicObject() != nullptr);
        CHECK (calls[0].toolId != calls[1].toolId);
        CHECK (text == "I'll set the tempo.");
    }

    SECTION ("A whole reply that is one JSON call, in a code fence")
    {
        juce::String text = "```json\n{\"name\": \"set_song\", \"parameters\": {\"bpm\": 70}}\n```";
        const auto calls = LocalModelClient::recoverTextToolCalls (text, &tools);
        REQUIRE (calls.size() == 1);
        CHECK (static_cast<int> (calls[0].input["bpm"]) == 70);
        CHECK (text.isEmpty());
    }

    SECTION ("JSON that is not a call to a known tool stays text")
    {
        juce::String text = "{\"name\": \"Verse\", \"arguments\": {\"bars\": 8}}";
        CHECK (LocalModelClient::recoverTextToolCalls (text, &tools).empty());
        CHECK (text.contains ("Verse"));
    }

    SECTION ("An unreadable call goes back to the model as an error it can correct")
    {
        juce::String text = "<tool_call>{\"name\": \"set_song\", \"arguments\": {bpm: 95</tool_call>";
        const auto calls = LocalModelClient::recoverTextToolCalls (text, &tools);
        REQUIRE (calls.size() == 1);
        CHECK (calls[0].toolName == "set_song");
        CHECK (calls[0].input.isString());
    }

    SECTION ("Arguments in a fence or with chatter around them")
    {
        CHECK (static_cast<int> (LocalModelClient::parseArguments ("```json\n{\"bpm\": 1}\n```")["bpm"]) == 1);
        CHECK (static_cast<int> (LocalModelClient::parseArguments ("Sure: {\"bpm\": 2} done")["bpm"]) == 2);
        CHECK (static_cast<int> (LocalModelClient::parseArguments ("\"{\\\"bpm\\\": 3}\"")["bpm"]) == 3);   // encoded twice
        CHECK (LocalModelClient::parseArguments ("").getDynamicObject() != nullptr);
        CHECK (LocalModelClient::parseArguments ("{bpm: 4").isVoid());
    }

    CHECK (LocalModelClient::stripReasoning ("<think>a</think>Hello") == "Hello");
    CHECK (LocalModelClient::stripReasoning ("only reasoning</think>Hi") == "Hi");
}

TEST_CASE ("Arguments that are not a JSON object come back to the model as an error", "[assistant][local]")
{
    struct OneBadCall : ModelClient
    {
        int calls = 0;
        std::vector<ModelRequest> seen;
        juce::String displayName() const override { return "bad"; }
        ModelResponse complete (const ModelRequest& r, const std::atomic<bool>&) override
        {
            seen.push_back (r);
            if (calls++ > 0)
                return { { Block::makeText ("Fixed.") }, false, false, {} };
            Block b;
            b.type = Block::Type::toolUse;
            b.toolId = "c1";
            b.toolName = "set_song";
            b.input = juce::var ("{bpm: 95");
            return { { b }, true, false, {} };
        }
    };

    model::Project p;
    OneBadCall model;
    Conversation convo ("test");
    std::atomic<bool> cancel { false };
    bool ran = false;
    convo.send (model, "faster", [&] (const juce::String&, const juce::var&) { ran = true; return ToolResult::success ({}, "x"); },
                [] (const Activity&) {}, cancel);
    CHECK_FALSE (ran);
    REQUIRE (model.seen.size() == 2);
    const auto& result = model.seen[1].messages.back().content.front();
    CHECK (result.isError);
    CHECK (result.text.contains ("not one JSON object"));
}

TEST_CASE ("Local server errors are explained in plain words", "[assistant][local]")
{
    LocalModelSettings ollama;
    ollama.model = "qwen9:7b";
    const auto missing = LocalModelClient::friendlyHttpError (404, R"({"error":{"message":"model \"qwen9:7b\" not found, try pulling it first","type":"api_error"}})", ollama);
    CHECK (missing.contains ("ollama pull qwen9:7b"));

    const auto noTools = LocalModelClient::friendlyHttpError (400, R"({"error":{"message":"registry.ollama.ai/library/gemma:2b does not support tools"}})", ollama);
    CHECK (noTools.contains ("cannot call tools"));

    LocalModelSettings lmStudio;
    lmStudio.baseUrl = "http://localhost:1234/v1";
    lmStudio.model = "x";
    CHECK (LocalModelClient::friendlyHttpError (404, R"({"error":"Model not found"})", lmStudio).contains ("Check server"));
    CHECK (LocalModelClient::friendlyHttpError (401, "", lmStudio).contains ("API key"));
    CHECK (LocalModelClient::friendlyHttpError (500, "boom", lmStudio).contains ("HTTP 500"));

    CHECK (LocalModelClient::contextNotice (12000, 4096).contains ("4096"));
    CHECK (LocalModelClient::contextNotice (12000, 32768).isEmpty());
    CHECK (LocalModelClient::contextNotice (12000, 0).isEmpty());
}

TEST_CASE ("The tool prompt fits a 32K context", "[assistant][local]")
{
    // The setup guide tells users to give the model 32768 tokens; keep the fixed part of every
    // request (instructions and tools) well under that so the song and chat fit too.
    ModelRequest request;
    request.system = Conversation::defaultSystemPrompt();
    request.tools = &SongTools::specs();
    request.messages = { { Message::Role::user, { Block::makeText ("hi") } } };
    const auto tokens = LocalModelClient::estimateTokens (LocalModelClient::buildRequestBody (request, {}));
    INFO ("fixed prompt is about " << tokens << " tokens");
    CHECK (tokens < 24000);
}

TEST_CASE ("A local model edits the song through a mock server", "[assistant][local][mock]")
{
    std::atomic<int> turn { 0 };
    MockServer server ([&turn] (const MockServer::Request& r) -> MockServer::Reply
    {
        if (r.path != "/v1/chat/completions")
            return { 404, "application/json", R"({"error":"no route"})" };
        if (turn++ == 0)
            return { 200, "text/event-stream",
                     sse ({ R"({"choices":[{"delta":{"content":"Setting the tempo."}}]})",
                            R"({"choices":[{"delta":{"tool_calls":[{"id":"call_7","index":0,"type":"function","function":{"name":"set_song","arguments":"{\"bpm\": 88}"}}]}}]})",
                            R"({"choices":[{"delta":{},"finish_reason":"tool_calls"}]})" }),
                     0, 2 };
        return { 200, "text/event-stream",
                 sse ({ R"({"choices":[{"delta":{"content":"The song is now at 88 BPM."},"finish_reason":"stop"}]})" }) };
    });

    model::Project p;
    LocalModelClient client (settingsFor (server));
    Conversation convo (Conversation::defaultSystemPrompt());
    std::vector<Activity> log;
    std::atomic<bool> cancel { false };
    const auto edits = convo.send (client, "make it 88 bpm", [&p] (const juce::String& n, const juce::var& in) { return runOn (p, n, in); },
                                   [&log] (const Activity& a) { log.push_back (a); }, cancel);

    CHECK (edits == 1);
    CHECK (p.bpm == 88.0);
    CHECK (log.back().kind == Activity::Kind::finished);
    bool streamed = false;
    for (const auto& a : log)
        streamed = streamed || a.kind == Activity::Kind::assistantTextDelta;
    CHECK (streamed);

    const auto requests = server.requests();
    REQUIRE (requests.size() == 2);
    CHECK (requests[0].method == "POST");
    CHECK (requests[0].headers.containsIgnoreCase ("content-type: application/json"));
    CHECK_FALSE (requests[0].headers.containsIgnoreCase ("authorization"));   // no key, no header
    const auto second = json (requests[1].body);
    const auto* messages = second["messages"].getArray();
    REQUIRE (messages != nullptr);
    const auto toolMessage = messages->getLast();
    CHECK (toolMessage["role"].toString() == "tool");
    CHECK (toolMessage["tool_call_id"].toString() == "call_7");
}

TEST_CASE ("A local model reports server problems and can be stopped", "[assistant][local][mock]")
{
    SECTION ("Nothing running")
    {
        juce::StreamingSocket probe;
        REQUIRE (probe.createListener (0, "127.0.0.1"));
        const auto port = probe.getBoundPort();
        probe.close();   // a port nobody listens on

        LocalModelSettings s;
        s.baseUrl = "http://127.0.0.1:" + juce::String (port) + "/v1";
        LocalModelClient client (s);
        std::atomic<bool> cancel { false };
        const auto r = client.complete ({}, cancel);
        INFO (r.error);
        CHECK (r.error.contains ("Could not reach your model server"));

        juce::StringArray models;
        CHECK (LocalModelClient::listModels (s, models, 1000).contains ("Nothing is answering"));
    }

    SECTION ("Model not installed")
    {
        MockServer server ([] (const MockServer::Request&) -> MockServer::Reply
                           { return { 404, "application/json", R"({"error":{"message":"model \"qwen3.5:9b\" not found, try pulling it first"}})" }; });
        LocalModelClient client (settingsFor (server));
        std::atomic<bool> cancel { false };
        const auto r = client.complete ({}, cancel);
        CHECK (r.error.contains ("HTTP 404"));
        CHECK (r.error.contains ("qwen3.5:9b"));
    }

    SECTION ("Stop works while the model is still thinking")
    {
        MockServer server ([] (const MockServer::Request&) -> MockServer::Reply
                           { return { 200, "text/event-stream", sse ({ R"({"choices":[{"delta":{"content":"late"},"finish_reason":"stop"}]})" }), 8000 }; });
        LocalModelClient client (settingsFor (server));
        std::atomic<bool> cancel { false };
        std::thread stopper ([&cancel] { std::this_thread::sleep_for (std::chrono::milliseconds (300)); cancel = true; });
        const auto started = std::chrono::steady_clock::now();
        const auto r = client.complete ({}, cancel);
        const auto took = std::chrono::steady_clock::now() - started;
        stopper.join();
        CHECK (r.error == "Stopped.");
        CHECK (took < std::chrono::seconds (4));
    }

    SECTION ("The model list comes from GET /models, and the key is sent when set")
    {
        MockServer server ([] (const MockServer::Request& r) -> MockServer::Reply
        {
            if (r.method == "GET" && r.path == "/v1/models")
                return { 200, "application/json", R"({"object":"list","data":[{"id":"qwen3.5:9b"},{"id":"llama3.2:3b"}]})" };
            return { 404, "application/json", "{}" };
        });
        auto s = settingsFor (server);
        s.apiKey = "local-secret";
        juce::StringArray models;
        CHECK (LocalModelClient::listModels (s, models).isEmpty());
        CHECK (models == juce::StringArray { "llama3.2:3b", "qwen3.5:9b" });
        CHECK (server.requests().front().headers.contains ("Bearer local-secret"));
    }

    SECTION ("A remote server is refused before anything is sent")
    {
        LocalModelSettings s;
        s.baseUrl = "http://203.0.113.9:11434/v1";
        LocalModelClient client (s);
        std::atomic<bool> cancel { false };
        CHECK (client.complete ({}, cancel).error.contains ("only talks to a model server on this computer"));
    }
}

TEST_CASE ("Ollama's loaded models report how much sits in GPU memory", "[assistant][local]")
{
    const auto body = R"({"models":[
        {"name":"qwen3.5:9b","model":"qwen3.5:9b","size":7000000000,"size_vram":7000000000,"context_length":32768},
        {"name":"big:27b","size":20000000000,"size_vram":5000000000,"context_length":4096},
        {"model":"cpu-only","size":1000,"size_vram":0}]})";
    const auto models = ms::assistant::LocalModelClient::parseLoadedModels (body);
    REQUIRE (models.size() == 3);
    CHECK (models[0].gpuPercent() == 100);
    CHECK (models[0].contextLength == 32768);
    CHECK (models[1].gpuPercent() == 25);
    CHECK (models[2].name == "cpu-only");
    CHECK (models[2].gpuPercent() == 0);
    CHECK (ms::assistant::LocalModelClient::parseLoadedModels ("not json").empty());
    CHECK (ms::assistant::LocalModelClient::parseLoadedModels (R"({"models":[]})").empty());
}

TEST_CASE ("Keys sent in HTTP headers cannot add header lines of their own", "[assistant][security]")
{
    // Audit M10: a key pasted with a line break (or a crafted one) could inject a second header.
    CHECK (headerValue ("  sk-abc123  ") == "sk-abc123");
    CHECK (headerValue ("sk-abc\r\nX-Evil: 1") == "sk-abcX-Evil: 1");
    CHECK (headerValue ("a\tb\nc\x7f" "d") == "abcd");
    CHECK (headerValue ("\r\n").isEmpty());
}

TEST_CASE ("A key is never sent over plain http to another computer", "[assistant][local][security]")
{
    LocalModelSettings s;
    s.model = "m";
    s.allowRemote = true;
    s.apiKey = "secret";
    s.baseUrl = "http://192.168.1.20:11434/v1";
    CHECK (s.checkUrl().contains ("unencrypted"));
    s.baseUrl = "https://models.example.com/v1";
    CHECK (s.checkUrl().isEmpty());
    s.baseUrl = "http://localhost:11434/v1";   // stays on this computer
    CHECK (s.checkUrl().isEmpty());
    s.baseUrl = "http://192.168.1.20:11434/v1";
    s.apiKey = {};                              // nothing secret to send
    CHECK (s.checkUrl().isEmpty());
}

TEST_CASE ("CP-02 baseline: listModels rejects HTTP 200 HTML/malformed JSON and chatUrl avoids duplicating endpoint", "[assistant][local][connections]")
{
    MockServer htmlServer ([] (const MockServer::Request&) -> MockServer::Reply
    {
        return { 200, "text/html", "<html><body>Welcome</body></html>" };
    });
    LocalModelSettings s;
    s.baseUrl = htmlServer.baseUrl();
    juce::StringArray models;
    CHECK (LocalModelClient::listModels (s, models).isNotEmpty());

    LocalModelSettings pasted;
    pasted.baseUrl = "http://localhost:11434/v1/chat/completions";
    CHECK (pasted.chatUrl() == "http://localhost:11434/v1/chat/completions");
    CHECK (pasted.modelsUrl() == "http://localhost:11434/v1/models");
}
