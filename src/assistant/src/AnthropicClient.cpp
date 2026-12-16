#include "ms/assistant/AnthropicClient.h"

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

        bool isAnthropicWireBlock (const var& v)
        {
            const auto* d = v.getDynamicObject();
            return d != nullptr && d->hasProperty ("type") && d->getProperty ("type").toString().isNotEmpty();
        }

        var toWire (const Block& b)
        {
            // Blocks that came from Anthropic's API are echoed byte-for-byte as received.
            // Ignore foreign provider raw blocks (e.g. Gemini thoughtSignature parts) when switching providers mid-chat.
            if (isAnthropicWireBlock (b.raw))
                return b.raw;

            auto o = obj();
            switch (b.type)
            {
                case Block::Type::text:
                    put (o, "type", "text");
                    put (o, "text", b.text);
                    break;
                case Block::Type::toolUse:
                    put (o, "type", "tool_use");
                    put (o, "id", b.toolId);
                    put (o, "name", b.toolName);
                    put (o, "input", b.input.isVoid() ? obj() : b.input);
                    break;
                case Block::Type::toolResult:
                    put (o, "type", "tool_result");
                    put (o, "tool_use_id", b.toolId);
                    put (o, "content", b.text);
                    if (b.isError) put (o, "is_error", true);
                    break;
                case Block::Type::opaque:
                    return {};
            }
            return o;
        }

        juce::String friendlyHttpError (int status, const juce::String& apiMessage)
        {
            juce::String what;
            switch (status)
            {
                case 400: what = "Claude rejected the request"; break;
                case 401: what = "Your Anthropic API key was not accepted. Check it in Assistant settings"; break;
                case 403: what = "This API key is not allowed to use that model"; break;
                case 404: what = "That model is not available to this API key"; break;
                case 413: what = "The song is too large to send in one request"; break;
                case 429: what = "Rate limit reached. Wait a moment and try again"; break;
                case 529: what = "Claude is overloaded right now. Try again shortly"; break;
                default:  what = status >= 500 ? "Anthropic's service had an error" : "Request failed"; break;
            }
            what << " (HTTP " << status << ")";
            if (apiMessage.isNotEmpty())
                what << ": " << apiMessage;
            return what;
        }

        bool retryable (int status) { return status == 429 || status == 500 || status == 502 || status == 503 || status == 529; }

        Block fromWire (const var& c)
        {
            const auto type = c["type"].toString();
            Block b;
            b.raw = c;
            if (type == "text")
            {
                b.type = Block::Type::text;
                b.text = c["text"].toString();
            }
            else if (type == "tool_use")
            {
                b.type = Block::Type::toolUse;
                b.toolId = c["id"].toString();
                b.toolName = c["name"].toString();
                b.input = c["input"];
            }
            else
            {
                b.type = Block::Type::opaque;   // thinking, fallback markers and anything newer
            }
            return b;
        }

        void applyStop (ModelResponse& r, const juce::String& stop)
        {
            if (stop == "tool_use")
                r.wantsTools = true;
            else if (stop == "max_tokens")
                r.truncated = true;
            else if (stop == "refusal")
                r.error = "Claude declined this request. Try rewording it.";
        }

        var deepCopy (const var& v)
        {
            return juce::JSON::parse (juce::JSON::toString (v, true));
        }
    }

    void AnthropicClient::applyFallbackBoundary (std::vector<Block>& content)
    {
        int boundary = -1;
        for (size_t i = 0; i < content.size(); ++i)
            if (content[i].type == Block::Type::opaque && content[i].raw["type"].toString() == "fallback")
                boundary = static_cast<int> (i);
        if (boundary <= 0)
            return;
        std::vector<Block> kept;
        for (size_t i = 0; i < content.size(); ++i)
        {
            const auto& b = content[i];
            const bool before = static_cast<int> (i) < boundary;
            const auto type = b.raw["type"].toString();
            const bool droppable = b.type == Block::Type::toolUse || (b.type == Block::Type::opaque && type != "fallback");
            if (before && droppable)
                continue;
            kept.push_back (b);
        }
        content = std::move (kept);
    }

    // ------------------------------------------------------------------------- streaming
    void AnthropicClient::StreamParser::feed (const juce::String& bytes)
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

    void AnthropicClient::StreamParser::handleLine (const juce::String& line)
    {
        if (line.isEmpty())
        {
            // A blank line ends an event.
            if (data.isNotEmpty())
                handleEvent (juce::JSON::parse (data));
            data.clear();
            return;
        }
        if (line.startsWith ("data:"))
        {
            if (data.isNotEmpty())
                data << "\n";
            data << line.substring (5).trimStart();
        }
        // "event:", ":" comments and anything else carry nothing the data line does not.
    }

    void AnthropicClient::StreamParser::handleEvent (const var& event)
    {
        const auto type = event["type"].toString();
        const auto index = static_cast<int> (event["index"]);
        auto slot = [this] (int i) -> var&
        {
            if (i >= static_cast<int> (blocks.size()))
            {
                blocks.resize (static_cast<size_t> (i) + 1);
                partialJson.resize (static_cast<size_t> (i) + 1);
            }
            return blocks[static_cast<size_t> (i)];
        };

        if (type == "content_block_start" && index >= 0)
        {
            slot (index) = deepCopy (event["content_block"]);
        }
        else if (type == "content_block_delta" && index >= 0)
        {
            auto& b = slot (index);
            if (b.getDynamicObject() == nullptr)
                b = obj();
            const auto delta = event["delta"];
            const auto kind = delta["type"].toString();
            if (kind == "text_delta")
            {
                const auto t = delta["text"].toString();
                put (b, "text", b["text"].toString() + t);
                if (onTextDelta && t.isNotEmpty())
                    onTextDelta (index, t);
            }
            else if (kind == "input_json_delta")
            {
                partialJson[static_cast<size_t> (index)] << delta["partial_json"].toString();
            }
            else if (auto* d = delta.getDynamicObject())
            {
                // thinking_delta, signature_delta and newer kinds: string fields append to the
                // block's field of the same name ("thinking", "signature"), others replace it.
                for (const auto& p : d->getProperties())
                {
                    if (p.name.toString() == "type")
                        continue;
                    if (p.value.isString() && b[p.name].isString())
                        put (b, p.name, b[p.name].toString() + p.value.toString());
                    else
                        put (b, p.name, p.value);
                }
            }
        }
        else if (type == "content_block_stop" && index >= 0)
        {
            auto& b = slot (index);
            if (b["type"].toString() == "tool_use")
            {
                const auto& text = partialJson[static_cast<size_t> (index)];
                var input;
                if (text.trim().isEmpty())
                    input = obj();
                else if (juce::JSON::parse (text, input).failed())
                    input = var();   // the tool reports it as bad input and the model corrects it
                put (b, "input", input);
            }
        }
        else if (type == "message_delta")
        {
            const auto stop = event["delta"]["stop_reason"];
            if (! stop.isVoid())
                stopReason = stop.toString();
        }
        else if (type == "message_stop")
        {
            sawStop = true;
        }
        else if (type == "error")
        {
            const auto kind = event["error"]["type"].toString();
            const auto message = event["error"]["message"].toString();
            error = kind == "overloaded_error" ? "Claude is overloaded right now. Try again shortly."
                                               : "Claude stopped with an error" + (message.isNotEmpty() ? ": " + message : juce::String()) + ".";
        }
    }

    ModelResponse AnthropicClient::StreamParser::finish()
    {
        feed ("\n\n");   // flush a last event without its blank line
        ModelResponse r;
        if (error.isNotEmpty())
        {
            r.error = error;
            return r;
        }
        if (! sawStop && stopReason.isEmpty())
        {
            r.error = "The connection to Claude closed before the reply finished. Try again.";
            return r;
        }
        for (const auto& b : blocks)
            if (b.getDynamicObject() != nullptr)
                r.content.push_back (fromWire (b));
        applyFallbackBoundary (r.content);
        applyStop (r, stopReason);
        return r;
    }


    AnthropicClient::AnthropicClient (AnthropicSettings s) : settings (std::move (s)) {}

    juce::String AnthropicClient::displayName() const
    {
        if (settings.model == "claude-opus-5-5")   return "Claude Opus 5.5";
        if (settings.model == "claude-sonnet-5-5") return "Claude Sonnet 5.5";
        if (settings.model == "claude-haiku-5-5")  return "Claude Haiku 5.5";
        return settings.model;
    }

    juce::String AnthropicSettings::modelsUrl() const
    {
        auto ep = endpoint.trim().trimCharactersAtEnd ("/");
        if (ep.isEmpty())
            return "https://api.anthropic.com/v1/models";
        if (ep.endsWithIgnoreCase ("/messages"))
            return ep.dropLastCharacters (9) + "/models";
        if (ep.endsWithIgnoreCase ("/models"))
            return ep;
        return ep + "/models";
    }

    juce::String AnthropicSettings::validateModelId (const juce::String& raw)
    {
        const auto m = raw.trim();
        if (m.isEmpty())
            return "Enter a Claude model ID (for example claude-opus-5-5).";
        if (m.contains (".."))
            return "Model ID cannot contain \"..\".";
        for (const auto ch : m)
        {
            if (ch < 0x21 || ch == 0x7f || ch == '/' || ch == '\\' || ch == '?' || ch == '#' || ch == '&')
                return "Model ID contains invalid characters or whitespace.";
        }
        return {};
    }

    bool AnthropicClient::usesServerFallback (const juce::String& model)
    {
        // Server-side refusal fallbacks exist for Opus 5.5 and Sonnet 5.5; Haiku 5.5 and custom IDs get none.
        return model == "claude-opus-5-5" || model == "claude-sonnet-5-5";
    }

    bool AnthropicClient::supportsEffort (const juce::String& model)
    {
        return AnthropicSettings::models().contains (model.trim()) || model.trim().startsWithIgnoreCase ("claude-");
    }

    juce::String AnthropicClient::buildRequestBody (const ModelRequest& request, const AnthropicSettings& s)
    {
        auto body = obj();
        const auto modelId = s.model.trim();
        put (body, "model", modelId);
        put (body, "max_tokens", s.maxOutputTokensOverride > 0 ? s.maxOutputTokensOverride : maxOutputTokens);
        put (body, "stream", true);

        // Omit output_config when effort is Provider default (empty) or unsupported.
        const auto eff = s.effort.trim().toLowerCase();
        if (eff.isNotEmpty() && AnthropicSettings::efforts().contains (eff) && supportsEffort (modelId))
        {
            auto outputConfig = obj();
            put (outputConfig, "effort", eff);
            put (body, "output_config", outputConfig);
        }

        if (usesServerFallback (modelId))
            put (body, "fallbacks", "default");

        // Automatic prompt caching: tools and system are frozen, history only grows.
        auto cache = obj();
        put (cache, "type", "ephemeral");
        put (body, "cache_control", cache);

        if (request.system.isNotEmpty())
            put (body, "system", request.system);

        if (request.tools != nullptr)
        {
            juce::Array<var> tools;
            for (const auto& t : *request.tools)
            {
                auto tool = obj();
                put (tool, "name", t.name);
                put (tool, "description", t.description);
                put (tool, "input_schema", t.inputSchema);
                // Streamed requests: tool input arrives as it is written. Every tool validates
                // its own input, and unreadable JSON comes back as a tool error.
                put (tool, "eager_input_streaming", true);
                tools.add (tool);
            }
            put (body, "tools", tools);
        }

        juce::Array<var> messages;
        for (const auto& m : request.messages)
        {
            auto msg = obj();
            put (msg, "role", m.role == Message::Role::user ? "user" : "assistant");
            juce::Array<var> content;
            for (const auto& b : m.content)
            {
                const auto wired = toWire (b);
                if (! wired.isVoid())
                    content.add (wired);
            }
            if (! content.isEmpty())
            {
                put (msg, "content", content);
                messages.add (msg);
            }
        }
        put (body, "messages", messages);

        return juce::JSON::toString (body, true);
    }

    ModelResponse AnthropicClient::parseResponse (int httpStatus, const juce::String& text)
    {
        ModelResponse r;
        const auto json = juce::JSON::parse (text);

        if (httpStatus != 200)
        {
            r.error = friendlyHttpError (httpStatus, json["error"]["message"].toString());
            return r;
        }
        if (json.getDynamicObject() == nullptr || ! json["content"].isArray())
        {
            r.error = "Claude sent a reply this version of Music Studio could not read.";
            return r;
        }

        for (const auto& c : *json["content"].getArray())
            r.content.push_back (fromWire (c));
        applyFallbackBoundary (r.content);

        applyStop (r, json["stop_reason"].toString());
        return r;
    }

    ModelResponse AnthropicClient::complete (const ModelRequest& request, const std::atomic<bool>& cancel)
    {
        if (headerValue (settings.apiKey).isEmpty())
            return { {}, false, false, "Add your Anthropic API key in Co-Producer AI Connections first." };

        if (const auto modelErr = AnthropicSettings::validateModelId (settings.model); modelErr.isNotEmpty())
            return { {}, false, false, modelErr };

        const auto ep = settings.endpoint.trim();
        const bool loopbackTest = settings.allowLoopbackHttpForTests
                               && (ep.startsWithIgnoreCase ("http://127.0.0.1") || ep.startsWithIgnoreCase ("http://localhost"));
        if (! ep.startsWithIgnoreCase ("https://") && ! loopbackTest)
            return { {}, false, false, "Anthropic API requests require an https:// address so your API key is encrypted in transit." };

        const auto body = buildRequestBody (request, settings);

        juce::String headers;
        headers << "Content-Type: application/json\r\n"
                << "x-api-key: " << headerValue (settings.apiKey) << "\r\n"
                << "anthropic-version: " << apiVersion;
        if (usesServerFallback (settings.model.trim()))
            headers << "\r\nanthropic-beta: " << fallbackBeta;

        const int timeout = settings.timeoutMs > 0 ? settings.timeoutMs : 120000;
        constexpr int attempts = 3;
        ModelResponse last;
        for (int attempt = 0; attempt < attempts; ++attempt)
        {
            if (cancel.load())
                return { {}, false, false, "Stopped." };

            int status = 0;
            auto stream = juce::URL (ep)
                              .withPOSTData (body)
                              .createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                      .withHttpRequestCmd ("POST")
                                                      .withExtraHeaders (headers)
                                                      .withConnectionTimeoutMs (timeout)
                                                      .withStatusCode (&status)
                                                      .withProgressCallback ([&cancel] (int, int) { return ! cancel.load(); }));

            if (stream == nullptr)
            {
                last = { {}, false, false, "Could not reach api.anthropic.com. Check your internet connection." };
            }
            else
            {
                juce::MemoryOutputStream received;
                StreamParser parser (request.onTextDelta);
                char buffer[8192];
                juce::MemoryBlock carry;   // bytes of a UTF-8 character split across reads
                while (! stream->isExhausted())
                {
                    if (cancel.load())
                        return { {}, false, false, "Stopped." };
                    const auto n = stream->read (buffer, sizeof (buffer));
                    if (n <= 0)
                        break;
                    if (status != 200)
                    {
                        received.write (buffer, static_cast<size_t> (n));
                        continue;
                    }
                    carry.append (buffer, static_cast<size_t> (n));
                    // Hand over whole lines only, so no character is cut in half.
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
                if (status == 200)
                {
                    if (carry.getSize() > 0)
                        parser.feed (juce::String::fromUTF8 (static_cast<const char*> (carry.getData()), static_cast<int> (carry.getSize())));
                    // Text may already be on screen, so a streamed reply is never retried.
                    return parser.finish();
                }
                last = parseResponse (status, received.toUTF8());
                if (! retryable (status))
                    return last;
            }

            // Back off before retrying a transient failure: 1 s, then 3 s.
            for (int waited = 0; waited < (attempt == 0 ? 10 : 30) && ! cancel.load(); ++waited)
                juce::Thread::sleep (100);
        }
        return last;
    }
}
