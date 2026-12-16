#include "ms/assistant/LocalModelClient.h"

#include <map>
#include <thread>

namespace ms::assistant
{
    using juce::var;

    namespace
    {
        var obj() { return var (new juce::DynamicObject()); }
        var& put (var& o, const juce::Identifier& key, const var& v)
        {
            o.getDynamicObject()->setProperty (key, v);
            return o;
        }

        /** Some servers send arguments as an object rather than a JSON string. */
        juce::String asArgumentText (const var& v)
        {
            if (v.isVoid() || v.isUndefined())
                return {};
            if (v.isString())
                return v.toString();
            return juce::JSON::toString (v, true);
        }

        juce::String stripFence (juce::String t)
        {
            t = t.trim();
            if (t.startsWith ("```"))
            {
                t = t.fromFirstOccurrenceOf ("\n", false, false);
                if (t.trimEnd().endsWith ("```"))
                    t = t.trimEnd().dropLastCharacters (3);
            }
            return t.trim();
        }

        bool parsesAsObject (const juce::String& text, var& out)
        {
            var v;
            if (text.startsWithChar ('"'))
                v = juce::JSON::fromString (text);
            else if (juce::JSON::parse (text, v).failed())
                return false;
            if (v.isString())   // JSON encoded twice
            {
                var inner;
                if (juce::JSON::parse (v.toString(), inner).failed())
                    return false;
                v = inner;
            }
            if (v.getDynamicObject() == nullptr)
                return false;
            out = v;
            return true;
        }

        /** The authority part of a URL: host and port, without user info. */
        juce::String hostOf (const juce::String& url)
        {
            auto rest = url.fromFirstOccurrenceOf ("://", false, false);
            for (auto stop : { '/', '?', '#' })
                if (rest.containsChar (stop))
                    rest = rest.upToFirstOccurrenceOf (juce::String::charToString (stop), false, false);
            if (rest.containsChar ('@'))
                rest = rest.fromLastOccurrenceOf ("@", false, false);
            if (rest.startsWithChar ('['))
                return rest.substring (1).upToFirstOccurrenceOf ("]", false, false);
            return rest.upToFirstOccurrenceOf (":", false, false);
        }

        juce::String stripKnownEndpointSuffix (juce::String base)
        {
            base = base.trim();
            while (base.endsWithChar ('/'))
                base = base.dropLastCharacters (1);
            if (base.endsWithIgnoreCase ("/chat/completions"))
                base = base.dropLastCharacters (17);
            else if (base.endsWithIgnoreCase ("/models"))
                base = base.dropLastCharacters (7);
            while (base.endsWithChar ('/'))
                base = base.dropLastCharacters (1);
            return base;
        }

        juce::String serverRoot (const LocalModelSettings& s)
        {
            return stripKnownEndpointSuffix (s.baseUrl);
        }

        bool looksLikeOllama (const LocalModelSettings& s) { return s.baseUrl.contains (":11434"); }

        juce::String errorMessageIn (const juce::String& body)
        {
            const auto json = juce::JSON::parse (body);
            if (json["error"].isString())
                return json["error"].toString();
            if (json["error"]["message"].isString())
                return json["error"]["message"].toString();
            if (json["message"].isString())
                return json["message"].toString();
            return body.trim().substring (0, 300);
        }

        /** Runs `body` with a watcher that cancels the stream as soon as `cancel` is set, so a
            request still waiting for its first word stops at once. */
        template <typename Fn>
        void withCancelWatch (juce::WebInputStream& stream, const std::atomic<bool>& cancel, Fn&& body)
        {
            std::atomic<bool> done { false };
            std::thread watcher ([&]
            {
                while (! done.load())
                {
                    if (cancel.load())
                    {
                        stream.cancel();
                        return;
                    }
                    std::this_thread::sleep_for (std::chrono::milliseconds (30));
                }
            });
            body();
            done = true;
            watcher.join();
        }

        constexpr int requestTimeoutMs = 10 * 60 * 1000;   // a large prompt on a CPU can take minutes
    }

    // ------------------------------------------------------------------------- settings
    const std::vector<LocalModelSettings::Preset>& LocalModelSettings::presets()
    {
        static const std::vector<Preset> list {
            { "Ollama", "http://localhost:11434/v1", "qwen3.5:9b" },
            { "LM Studio", "http://localhost:1234/v1", "" },
            { "llama.cpp server", "http://localhost:8080/v1", "" },
        };
        return list;
    }

    juce::String LocalModelSettings::chatUrl() const { return serverRoot (*this) + "/chat/completions"; }
    juce::String LocalModelSettings::modelsUrl() const { return serverRoot (*this) + "/models"; }

    juce::String LocalModelSettings::detectPastedEndpoint (const juce::String& rawBaseUrl)
    {
        auto trimmed = rawBaseUrl.trim();
        while (trimmed.endsWithChar ('/'))
            trimmed = trimmed.dropLastCharacters (1);
        const auto stripped = stripKnownEndpointSuffix (trimmed);
        if (stripped != trimmed && stripped.isNotEmpty())
            return stripped;
        return {};
    }

    juce::String LocalModelSettings::validateModelId (const juce::String& raw)
    {
        const auto m = raw.trim();
        if (m.isEmpty())
            return "Enter a model ID (for example qwen3.5:9b or studio/voice:v2).";
        for (const auto ch : m)
            if (ch < 0x20 || ch == 0x7f)
                return "Model ID cannot contain control characters.";
        return {};
    }

    bool LocalModelSettings::isLoopbackHost (const juce::String& hostIn)
    {
        const auto host = hostIn.trim().toLowerCase();
        if (host == "localhost" || host == "::1" || host == "0:0:0:0:0:0:0:1")
            return true;
        juce::StringArray parts;
        parts.addTokens (host, ".", {});
        if (parts.size() != 4 || parts[0] != "127")
            return false;
        for (const auto& p : parts)
            if (p.isEmpty() || ! p.containsOnly ("0123456789") || p.length() > 3 || p.getIntValue() > 255)
                return false;
        return true;
    }

    juce::String LocalModelSettings::checkUrl() const
    {
        const auto url = baseUrl.trim();
        if (url.isEmpty())
            return "Enter the address of your model server, for example http://localhost:11434/v1 for Ollama.";
        if (! url.startsWithIgnoreCase ("http://") && ! url.startsWithIgnoreCase ("https://"))
            return "The server address must start with http:// or https://.";
        const auto host = hostOf (url);
        if (host.isEmpty())
            return "The server address has no host name.";
        if (! allowRemote && ! isLoopbackHost (host))
            return "The co-producer only talks to a model server on this computer (localhost). To use \"" + host
                 + "\", turn on \"Allow a server on another computer\" in Co-producer settings.";
        // A key sent over plain http to another computer can be read on the way (audit M10).
        if (headerValue (apiKey).isNotEmpty() && url.startsWithIgnoreCase ("http://") && ! isLoopbackHost (host))
            return "Your API key would travel unencrypted to \"" + host
                 + "\". Use an https:// address for this server, or remove the key if it does not need one.";
        return {};
    }

    // ------------------------------------------------------------------------- text repair
    juce::String LocalModelClient::stripReasoning (const juce::String& text)
    {
        auto t = text;
        for (;;)
        {
            const auto open = t.indexOf ("<think>");
            if (open < 0)
                break;
            const auto close = t.indexOfIgnoreCase (open, "</think>");
            t = close < 0 ? t.substring (0, open) : t.substring (0, open) + t.substring (close + 8);
        }
        // A chat template that opens the reasoning itself leaves only the closing tag.
        if (const auto close = t.indexOf ("</think>"); close >= 0)
            t = t.substring (close + 8);
        return t;
    }

    var LocalModelClient::parseArguments (const juce::String& raw)
    {
        const auto text = stripFence (raw);
        if (text.isEmpty())
            return obj();
        var v;
        if (parsesAsObject (text, v))
            return v;
        // Chatter around the object: take the outermost braces.
        const auto first = text.indexOfChar ('{');
        const auto last = text.lastIndexOfChar ('}');
        if (first >= 0 && last > first && parsesAsObject (text.substring (first, last + 1), v))
            return v;
        return {};
    }

    std::vector<Block> LocalModelClient::recoverTextToolCalls (juce::String& text, const std::vector<ToolSpec>* tools)
    {
        std::vector<Block> found;
        int next = 0;

        const auto known = [tools] (const juce::String& name)
        {
            if (tools == nullptr)
                return false;
            for (const auto& t : *tools)
                if (t.name == name)
                    return true;
            return false;
        };

        // {"name": ..., "arguments": {...}}, {"name": ..., "parameters": ...} or
        // {"function": {"name": ..., "arguments": ...}}.
        const auto toCall = [&next] (const var& v, Block& out)
        {
            auto fn = v["function"].getDynamicObject() != nullptr ? v["function"] : v;
            const auto name = fn["name"].toString().trim();
            if (name.isEmpty())
                return false;
            auto args = fn.hasProperty ("arguments") ? fn["arguments"] : fn["parameters"];
            out.type = Block::Type::toolUse;
            out.toolName = name;
            out.toolId = "call_text_" + juce::String (next++);
            if (args.isString())
                out.input = parseArguments (args.toString());
            else if (args.getDynamicObject() != nullptr)
                out.input = args;
            else if (args.isVoid())
                out.input = obj();
            else
                out.input = var (juce::JSON::toString (args, true));   // not an object: reported to the model
            return true;
        };

        // Hermes style, as Qwen writes it: <tool_call>{...}</tool_call>, any number of times.
        for (;;)
        {
            const auto open = text.indexOf ("<tool_call>");
            if (open < 0)
                break;
            auto close = text.indexOf (open, "</tool_call>");
            const auto inner = text.substring (open + 11, close < 0 ? text.length() : close);
            text = text.substring (0, open) + (close < 0 ? juce::String() : text.substring (close + 12));
            var v;
            const auto body = stripFence (inner);
            if (parsesAsObject (body, v) || parsesAsObject (body.substring (body.indexOfChar ('{'), body.lastIndexOfChar ('}') + 1), v))
            {
                Block b;
                if (toCall (v, b))
                    found.push_back (std::move (b));
            }
            else if (body.isNotEmpty())
            {
                // Unreadable call: send it back so the model can write it again.
                Block b;
                b.type = Block::Type::toolUse;
                b.toolName = body.fromFirstOccurrenceOf ("\"name\"", false, false).fromFirstOccurrenceOf ("\"", false, false)
                                 .upToFirstOccurrenceOf ("\"", false, false);
                if (b.toolName.isEmpty())
                    b.toolName = "unreadable_tool_call";
                b.toolId = "call_text_" + juce::String (next++);
                b.input = var (body);
                found.push_back (std::move (b));
            }
        }
        if (! found.empty())
        {
            text = text.trim();
            return found;
        }

        // The whole reply is one JSON call (or a list of calls) to known tools.
        const auto body = stripFence (text);
        if (! body.startsWithChar ('{') && ! body.startsWithChar ('['))
            return found;
        var v;
        if (juce::JSON::parse (body, v).failed())
            return found;
        juce::Array<var> items;
        if (auto* arr = v.getArray())
            items = *arr;
        else
            items.add (v);
        std::vector<Block> calls;
        for (const auto& item : items)
        {
            Block b;
            if (item.getDynamicObject() == nullptr || ! toCall (item, b) || ! known (b.toolName))
                return found;   // not a tool call after all: leave the text alone
            calls.push_back (std::move (b));
        }
        if (! calls.empty())
            text.clear();
        return calls;
    }

    // ------------------------------------------------------------------------- request
    juce::String LocalModelClient::buildRequestBody (const ModelRequest& request, const LocalModelSettings& s)
    {
        auto body = obj();
        put (body, "model", s.model.trim());
        put (body, "stream", true);
        auto streamOptions = obj();
        put (streamOptions, "include_usage", true);
        put (body, "stream_options", streamOptions);

        juce::Array<var> messages;
        if (request.system.isNotEmpty())
        {
            auto m = obj();
            put (m, "role", "system");
            put (m, "content", request.system);
            messages.add (m);
        }

        std::map<juce::String, juce::String> toolNames;   // call id -> tool name, for results
        for (const auto& m : request.messages)
        {
            juce::String text;
            juce::Array<var> toolCalls;
            for (const auto& b : m.content)
            {
                switch (b.type)
                {
                    case Block::Type::text:
                        if (b.text.isNotEmpty())
                            text << (text.isEmpty() ? "" : "\n\n") << b.text;
                        break;
                    case Block::Type::toolUse:
                    {
                        toolNames[b.toolId] = b.toolName;
                        auto fn = obj();
                        put (fn, "name", b.toolName);
                        put (fn, "arguments", b.input.getDynamicObject() != nullptr ? juce::JSON::toString (b.input, true)
                                                                                     : juce::String ("{}"));
                        auto call = obj();
                        put (call, "id", b.toolId);
                        put (call, "type", "function");
                        put (call, "function", fn);
                        toolCalls.add (call);
                        break;
                    }
                    case Block::Type::toolResult:
                    {
                        // One "tool" message per result, after the assistant message that asked.
                        auto r = obj();
                        put (r, "role", "tool");
                        put (r, "tool_call_id", b.toolId);
                        if (auto it = toolNames.find (b.toolId); it != toolNames.end())
                            put (r, "name", it->second);   // Ollama matches results to calls by name
                        put (r, "content", b.text);
                        messages.add (r);
                        break;
                    }
                    case Block::Type::opaque:
                        break;   // another provider's private blocks (Claude's thinking) stay out
                }
            }

            if (m.role == Message::Role::assistant)
            {
                auto a = obj();
                put (a, "role", "assistant");
                put (a, "content", text);
                if (! toolCalls.isEmpty())
                    put (a, "tool_calls", toolCalls);
                messages.add (a);
            }
            else if (text.isNotEmpty())
            {
                auto u = obj();
                put (u, "role", "user");
                put (u, "content", text);
                messages.add (u);
            }
        }
        put (body, "messages", messages);

        if (request.tools != nullptr && ! request.tools->empty())
        {
            juce::Array<var> tools;
            for (const auto& t : *request.tools)
            {
                auto fn = obj();
                put (fn, "name", t.name);
                put (fn, "description", t.description);
                put (fn, "parameters", t.inputSchema);
                auto tool = obj();
                put (tool, "type", "function");
                put (tool, "function", fn);
                tools.add (tool);
            }
            put (body, "tools", tools);
        }
        if (s.maxOutputTokensOverride > 0)
            put (body, "max_tokens", s.maxOutputTokensOverride);
        return juce::JSON::toString (body, true);
    }

    juce::String LocalModelClient::friendlyHttpError (int status, const juce::String& body, const LocalModelSettings& s)
    {
        const auto message = errorMessageIn (body);
        const auto lower = message.toLowerCase();
        const auto model = s.model.trim();
        juce::String what;

        if (lower.contains ("does not support tools"))
            what = "\"" + model + "\" cannot call tools, which the co-producer needs. Choose a model with tool support, such as qwen3.5.";
        else if (status == 404 && (lower.contains ("not found") || lower.contains ("model")))
            what = looksLikeOllama (s) ? "Ollama has no model called \"" + model + "\". Pick a model it has (below, or in Co-producer settings), or download this one with: ollama pull " + model
                                       : "The server has no model called \"" + model + "\". Load it in your model server, or pick a model it has (below, or Check server in Co-producer settings).";
        else if (status == 404)
            what = "Nothing answered at " + s.chatUrl() + ". Check the server address (it usually ends in /v1).";
        else if (status == 401 || status == 403)
            what = "The model server refused the request. If it needs an API key, add it in Co-producer settings.";
        else if (lower.contains ("context") && (lower.contains ("length") || lower.contains ("exceed") || lower.contains ("size")))
            what = "The request is larger than the model's context. Raise the context length in your model server to 32768 or more.";
        else if (status >= 500)
            what = "The model server had an error. It may have run out of memory: try a smaller model or a shorter request.";
        else
            what = "The model server could not handle the request.";

        what << " (HTTP " << status << ")";
        if (message.isNotEmpty() && ! what.contains (message))
            what << ": " << message;
        return what;
    }

    juce::String LocalModelClient::contextNotice (int sentTokens, int contextLength)
    {
        if (contextLength <= 0 || sentTokens <= contextLength * 9 / 10)
            return {};
        return "Your model server gives this model a context of " + juce::String (contextLength) + " tokens, but this request is about "
             + juce::String (sentTokens) + ", so the model could not read all of it (the tools and the song). Raise the context length "
               "to 32768 or more (in Ollama: Settings > Context length, or OLLAMA_CONTEXT_LENGTH) and try again.";
    }

    // ------------------------------------------------------------------------- streaming
    LocalModelClient::StreamParser::StreamParser (const std::vector<ToolSpec>* t, std::function<void (int, const juce::String&)> onText)
        : tools (t), onTextDelta (std::move (onText)) {}

    void LocalModelClient::StreamParser::feed (const juce::String& bytes)
    {
        pending << bytes;
        for (;;)
        {
            const auto nl = pending.indexOfChar ('\n');
            if (nl < 0)
                break;
            auto line = pending.substring (0, nl);
            pending = pending.substring (nl + 1);
            if (line.endsWithChar ('\r'))
                line = line.dropLastCharacters (1);
            handleLine (line);
        }
    }

    void LocalModelClient::StreamParser::handleLine (const juce::String& line)
    {
        if (line.startsWith ("data:"))
        {
            sawData = true;
            const auto payload = line.substring (5).trim();
            if (payload == "[DONE]")
                sawDone = true;
            else if (payload.isNotEmpty())
                handleChunk (juce::JSON::parse (payload));
            return;
        }
        if (! sawData && whole.length() < 4 * 1024 * 1024)
            whole << line << "\n";   // a server that ignored "stream" sends one JSON reply
    }

    void LocalModelClient::StreamParser::showText (const juce::String& piece)
    {
        // Reasoning and tool calls written as text are never shown while they stream; the tags
        // may arrive split across pieces, so a possible tag start is held back.
        static const juce::StringArray opens { "<think>", "<tool_call>" };
        static const juce::StringArray closes { "</think>", "</tool_call>" };

        visible << piece;
        juce::String out;
        for (;;)
        {
            if (hiding)
            {
                const auto end = visible.indexOf (hideUntil);
                if (end < 0)
                {
                    visible = visible.getLastCharacters (hideUntil.length() - 1);
                    break;
                }
                visible = visible.substring (end + hideUntil.length());
                hiding = false;
                continue;
            }

            int first = -1, which = -1;
            for (int i = 0; i < opens.size(); ++i)
                if (const auto at = visible.indexOf (opens[i]); at >= 0 && (first < 0 || at < first))
                {
                    first = at;
                    which = i;
                }
            if (first >= 0)
            {
                out << visible.substring (0, first);
                visible = visible.substring (first + opens[which].length());
                hiding = true;
                hideUntil = closes[which];
                continue;
            }

            auto keep = visible.lastIndexOfChar ('<');
            if (keep >= 0)
            {
                const auto tail = visible.substring (keep);
                bool couldBeTag = false;
                for (const auto& o : opens)
                    couldBeTag = couldBeTag || o.startsWith (tail);
                if (! couldBeTag)
                    keep = -1;
            }
            if (keep < 0)
            {
                out << visible;
                visible.clear();
            }
            else
            {
                out << visible.substring (0, keep);
                visible = visible.substring (keep);
            }
            break;
        }
        if (onTextDelta && out.isNotEmpty())
            onTextDelta (0, out);
    }

    void LocalModelClient::StreamParser::handleChunk (const var& chunk)
    {
        if (chunk.getDynamicObject() == nullptr)
            return;
        if (chunk.hasProperty ("error"))
        {
            error = "The model server stopped with an error: " + errorMessageIn (juce::JSON::toString (chunk, true));
            return;
        }
        if (const auto usage = chunk["usage"]; usage.getDynamicObject() != nullptr)
            promptTokenCount = static_cast<int> (usage["prompt_tokens"]);

        const auto* choices = chunk["choices"].getArray();
        if (choices == nullptr || choices->isEmpty())
            return;
        const auto choice = choices->getReference (0);

        if (choice["message"].getDynamicObject() != nullptr)
            handleMessage (choice["message"]);

        const auto delta = choice["delta"];
        if (delta["content"].isString())
        {
            const auto piece = delta["content"].toString();
            content << piece;
            showText (piece);
        }
        // delta.reasoning / delta.reasoning_content: the model thinking aloud; not shown, not kept.

        if (const auto* toolCalls = delta["tool_calls"].getArray())
        {
            for (int i = 0; i < toolCalls->size(); ++i)
            {
                const auto& tc = toolCalls->getReference (i);
                auto index = tc.hasProperty ("index") ? static_cast<int> (tc["index"]) : static_cast<int> (calls.size());
                index = juce::jlimit (0, 63, index);
                if (index >= static_cast<int> (calls.size()))
                    calls.resize (static_cast<size_t> (index) + 1);
                auto& call = calls[static_cast<size_t> (index)];
                if (tc["id"].toString().isNotEmpty())
                    call.id = tc["id"].toString();
                const auto fn = tc["function"];
                if (fn["name"].toString().isNotEmpty())
                    call.name = fn["name"].toString();   // sent once; a server that repeats it is not doubled
                const auto args = fn["arguments"];
                if (args.isString())
                    call.arguments << args.toString();
                else if (! args.isVoid())
                    call.arguments = asArgumentText (args);
            }
        }

        if (! choice["finish_reason"].isVoid() && choice["finish_reason"].toString().isNotEmpty())
            finishReason = choice["finish_reason"].toString();
    }

    void LocalModelClient::StreamParser::handleMessage (const var& message)
    {
        if (message["content"].isString())
            content << message["content"].toString();
        if (const auto* toolCalls = message["tool_calls"].getArray())
            for (const auto& tc : *toolCalls)
                calls.push_back ({ tc["id"].toString(), tc["function"]["name"].toString(), asArgumentText (tc["function"]["arguments"]) });
    }

    ModelResponse LocalModelClient::StreamParser::finish()
    {
        feed ("\n");
        ModelResponse r;

        if (! sawData)
        {
            const auto json = juce::JSON::parse (whole);
            if (json.hasProperty ("error"))
                error = "The model server stopped with an error: " + errorMessageIn (whole);
            else if (json["choices"].isArray())
                handleChunk (json);
            else
                error = whole.trim().isEmpty() ? "The model server closed the connection without a reply. Try again."
                                               : "The model server sent a reply Music Studio could not read. Check the server address (it usually ends in /v1).";
        }
        if (error.isNotEmpty())
        {
            r.error = error;
            return r;
        }
        if (sawData && ! sawDone && finishReason.isEmpty())
        {
            r.error = "The connection to the model server closed before the reply finished. Try again.";
            return r;
        }

        auto text = stripReasoning (content);
        std::vector<Block> toolUses;
        for (size_t i = 0; i < calls.size(); ++i)
        {
            const auto& c = calls[i];
            if (c.name.isEmpty() && c.arguments.isEmpty())
                continue;   // an index the server skipped
            Block b;
            b.type = Block::Type::toolUse;
            b.toolId = c.id.isNotEmpty() ? c.id : "call_" + juce::String (static_cast<int> (i));
            b.toolName = c.name.isNotEmpty() ? c.name : juce::String ("unnamed_tool");
            b.input = parseArguments (c.arguments);
            if (b.input.isVoid())
                b.input = var (c.arguments);   // unreadable: Conversation reports it to the model
            toolUses.push_back (std::move (b));
        }
        if (toolUses.empty())
            toolUses = recoverTextToolCalls (text, tools);
        else
            (void) recoverTextToolCalls (text, nullptr);   // drop stray tags, keep the structured calls

        if (text.trim().isNotEmpty())
            r.content.push_back (Block::makeText (text.trim()));
        for (auto& b : toolUses)
            r.content.push_back (std::move (b));

        r.wantsTools = ! toolUses.empty();
        r.truncated = finishReason == "length";
        if (r.content.empty() && ! r.truncated)
            r.error = "The model sent an empty reply. Small models do this when the request does not fit their context: "
                      "raise the context length to 32768 or more, or try a larger model.";
        return r;
    }

    // ------------------------------------------------------------------------- client
    LocalModelClient::LocalModelClient (LocalModelSettings s) : settings (std::move (s)) {}

    juce::String LocalModelClient::displayName() const
    {
        return (settings.model.trim().isEmpty() ? juce::String ("Local model") : settings.model.trim()) + " (local)";
    }

    int LocalModelClient::ollamaContextLength (const LocalModelSettings& s)
    {
        auto root = serverRoot (s);
        if (! root.endsWith ("/v1") || ! looksLikeOllama (s) || ! s.checkUrl().isEmpty())
            return 0;
        root = root.dropLastCharacters (3);
        int status = 0;
        auto stream = juce::URL (root + "/api/ps").createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress).withConnectionTimeoutMs (2000).withStatusCode (&status));
        if (stream == nullptr || status != 200)
            return 0;
        const auto json = juce::JSON::parse (stream->readEntireStreamAsString());
        if (const auto* models = json["models"].getArray())
        {
            const auto wanted = s.model.trim();
            for (const auto& m : *models)
            {
                const auto name = m["name"].toString();
                if (name == wanted || m["model"].toString() == wanted || name == wanted + ":latest")
                    return static_cast<int> (m["context_length"]);
            }
        }
        return 0;
    }

    std::vector<LocalModelClient::LoadedModel> LocalModelClient::parseLoadedModels (const juce::String& body)
    {
        std::vector<LoadedModel> out;
        const auto json = juce::JSON::parse (body);
        if (const auto* models = json["models"].getArray())
            for (const auto& m : *models)
            {
                LoadedModel l;
                l.name = m["name"].toString();
                if (l.name.isEmpty())
                    l.name = m["model"].toString();
                l.bytes = static_cast<juce::int64> (m["size"]);
                l.gpuBytes = static_cast<juce::int64> (m["size_vram"]);
                l.contextLength = static_cast<int> (m["context_length"]);
                if (l.name.isNotEmpty())
                    out.push_back (l);
            }
        return out;
    }

    juce::String LocalModelClient::ollamaLoadedModels (const LocalModelSettings& s, std::vector<LoadedModel>& out, int timeoutMs)
    {
        out.clear();
        if (const auto problem = s.checkUrl(); problem.isNotEmpty())
            return problem;
        auto root = serverRoot (s);
        if (! root.endsWith ("/v1"))
            return "The server address should end in /v1 (for Ollama: http://localhost:11434/v1).";
        root = root.dropLastCharacters (3);
        int status = 0;
        auto stream = juce::URL (root + "/api/ps").createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress).withConnectionTimeoutMs (timeoutMs).withStatusCode (&status));
        if (stream == nullptr || status == 0)
            return "Nothing is answering at " + root + ". Start Ollama, then check again.";
        if (status != 200)
            return "This server does not report GPU use (HTTP " + juce::String (status) + "). Ollama does; LM Studio and llama.cpp show it in their own window.";
        out = parseLoadedModels (stream->readEntireStreamAsString());
        return {};
    }

    juce::String LocalModelClient::listModels (const LocalModelSettings& s, juce::StringArray& models, int timeoutMs)
    {
        models.clear();
        if (const auto problem = s.checkUrl(); problem.isNotEmpty())
            return problem;
        juce::String headers;
        if (headerValue (s.apiKey).isNotEmpty())
            headers << "Authorization: Bearer " << headerValue (s.apiKey);
        int status = 0;
        auto stream = juce::URL (s.modelsUrl()).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                        .withExtraHeaders (headers)
                                                                        .withConnectionTimeoutMs (timeoutMs)
                                                                        .withStatusCode (&status));
        if (stream == nullptr || status == 0)
            return "Nothing is answering at " + serverRoot (s) + ". Start Ollama, LM Studio's server or llama-server, then check again.";
        const auto body = stream->readEntireStreamAsString();
        if (status == 401 || status == 403)
            return "Authentication failed while listing models (HTTP " + juce::String (status) + "). Check your API key or permissions.";
        if (status == 404 || status == 405)
            return "Model listing is unavailable at this route (HTTP " + juce::String (status) + "). Check the base URL or enter a model ID manually.";
        if (status != 200)
            return "The server answered with HTTP " + juce::String (status) + ". Check the address (it usually ends in /v1).";
        const auto trimmed = body.trimStart();
        if (trimmed.startsWithIgnoreCase ("<!doctype") || trimmed.startsWithIgnoreCase ("<html"))
            return "The server returned an HTML page instead of a JSON model list. Check the API base URL (it usually ends in /v1).";
        var reply;
        if (juce::JSON::parse (body, reply).failed() || reply.getDynamicObject() == nullptr)
            return "The server returned invalid JSON for /models. Check the API base URL or enter a model ID manually.";
        const auto* data = reply["data"].getArray();
        if (data == nullptr)
            return "The server returned an unexpected /models response (missing \"data\" array). Check the API base URL or enter a model ID manually.";
        for (const auto& m : *data)
            if (m["id"].toString().isNotEmpty())
                models.addIfNotAlreadyThere (m["id"].toString());
        models.sortNatural();
        return {};
    }

    ModelResponse LocalModelClient::complete (const ModelRequest& request, const std::atomic<bool>& cancel)
    {
        lastNotice.clear();
        ModelResponse failed;
        if (const auto problem = settings.checkUrl(); problem.isNotEmpty())
        {
            failed.error = problem;
            return failed;
        }
        if (const auto modelErr = LocalModelSettings::validateModelId (settings.model); modelErr.isNotEmpty())
        {
            failed.error = modelErr;
            return failed;
        }

        const auto body = buildRequestBody (request, settings);
        juce::String headers = "Content-Type: application/json";
        if (headerValue (settings.apiKey).isNotEmpty())
            headers << "\r\nAuthorization: Bearer " << headerValue (settings.apiKey);

        juce::WebInputStream stream (juce::URL (settings.chatUrl()).withPOSTData (body), false);
        stream.withCustomRequestCommand ("POST")
              .withExtraHeaders (headers)
              .withConnectionTimeout (settings.timeoutMs > 0 ? settings.timeoutMs : requestTimeoutMs);

        ModelResponse result;
        bool reached = false;   // the server answered 200
        withCancelWatch (stream, cancel, [&]
        {
            stream.connect (nullptr);   // an HTTP error still has a status and a body to read
            if (cancel.load())
            {
                result.error = "Stopped.";
                return;
            }
            if (stream.getStatusCode() == 0)   // nothing answered (refused, or no such host)
            {
                result.error = "Could not reach your model server at " + serverRoot (settings)
                             + ". Start it (Ollama, LM Studio's server or llama-server) and try again.";
                return;
            }

            const auto status = stream.getStatusCode();
            juce::MemoryOutputStream received;
            StreamParser parser (request.tools, request.onTextDelta);
            juce::MemoryBlock carry;   // bytes of a UTF-8 character split across reads
            char buffer[8192];
            while (! stream.isExhausted())
            {
                if (cancel.load())
                    break;
                const auto n = stream.read (buffer, sizeof (buffer));
                if (n <= 0)
                    break;
                if (status != 200)
                {
                    received.write (buffer, static_cast<size_t> (n));
                    continue;
                }
                carry.append (buffer, static_cast<size_t> (n));
                const auto* bytes = static_cast<const char*> (carry.getData());
                auto end = static_cast<int> (carry.getSize());
                while (end > 0 && bytes[end - 1] != '\n')
                    --end;
                if (end > 0)
                {
                    parser.feed (juce::String::fromUTF8 (bytes, end));
                    carry.removeSection (0, static_cast<size_t> (end));
                }
            }
            if (cancel.load())
            {
                result.error = "Stopped.";
                return;
            }
            if (status != 200)
            {
                result.error = friendlyHttpError (status, received.toUTF8(), settings);
                return;
            }
            if (carry.getSize() > 0)
                parser.feed (juce::String::fromUTF8 (static_cast<const char*> (carry.getData()), static_cast<int> (carry.getSize())));
            result = parser.finish();
            reached = true;
        });

        if (reached && ! cancel.load())
            lastNotice = contextNotice (estimateTokens (body), ollamaContextLength (settings));
        return result;
    }
}
