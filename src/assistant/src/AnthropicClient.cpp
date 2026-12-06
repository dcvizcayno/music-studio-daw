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

        var toWire (const Block& b)
        {
            // Blocks that came from the API are echoed byte-for-byte as received.
            if (! b.raw.isVoid())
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
                    break;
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
    }

    AnthropicClient::AnthropicClient (AnthropicSettings s) : settings (std::move (s)) {}

    juce::String AnthropicClient::displayName() const
    {
        if (settings.model == "claude-opus-5-5")   return "Claude Opus 5.5";
        if (settings.model == "claude-sonnet-5-5") return "Claude Sonnet 5.5";
        if (settings.model == "claude-haiku-5-5")  return "Claude Haiku 5.5";
        return settings.model;
    }

    bool AnthropicClient::usesServerFallback (const juce::String& model)
    {
        // Server-side refusal fallbacks exist for Opus 5.5 and Sonnet 5.5; Haiku 5.5 has none.
        return model == "claude-opus-5-5" || model == "claude-sonnet-5-5";
    }

    juce::String AnthropicClient::buildRequestBody (const ModelRequest& request, const AnthropicSettings& s)
    {
        auto body = obj();
        put (body, "model", s.model);
        put (body, "max_tokens", maxOutputTokens);

        // Thinking is adaptive by default on current models, so it is left out; effort sets depth.
        auto outputConfig = obj();
        put (outputConfig, "effort", AnthropicSettings::efforts().contains (s.effort) ? s.effort : juce::String ("medium"));
        put (body, "output_config", outputConfig);

        if (usesServerFallback (s.model))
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
                content.add (toWire (b));
            put (msg, "content", content);
            messages.add (msg);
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
            r.content.push_back (std::move (b));
        }

        const auto stop = json["stop_reason"].toString();
        if (stop == "tool_use")
            r.wantsTools = true;
        else if (stop == "max_tokens")
            r.truncated = true;
        else if (stop == "refusal")
            r.error = "Claude declined this request. Try rewording it.";

        return r;
    }

    ModelResponse AnthropicClient::complete (const ModelRequest& request, const std::atomic<bool>& cancel)
    {
        if (settings.apiKey.trim().isEmpty())
            return { {}, false, false, "Add your Anthropic API key in Assistant settings first." };

        const auto body = buildRequestBody (request, settings);

        juce::String headers;
        headers << "Content-Type: application/json\r\n"
                << "x-api-key: " << settings.apiKey.trim() << "\r\n"
                << "anthropic-version: " << apiVersion;
        if (usesServerFallback (settings.model))
            headers << "\r\nanthropic-beta: " << fallbackBeta;

        constexpr int attempts = 3;
        ModelResponse last;
        for (int attempt = 0; attempt < attempts; ++attempt)
        {
            if (cancel.load())
                return { {}, false, false, "Stopped." };

            int status = 0;
            auto stream = juce::URL (settings.endpoint)
                              .withPOSTData (body)
                              .createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                                                      .withExtraHeaders (headers)
                                                      .withConnectionTimeoutMs (120000)
                                                      .withStatusCode (&status)
                                                      .withProgressCallback ([&cancel] (int, int) { return ! cancel.load(); }));

            if (stream == nullptr)
            {
                last = { {}, false, false, "Could not reach api.anthropic.com. Check your internet connection." };
            }
            else
            {
                juce::MemoryOutputStream received;
                char buffer[8192];
                while (! stream->isExhausted())
                {
                    if (cancel.load())
                        return { {}, false, false, "Stopped." };
                    const auto n = stream->read (buffer, sizeof (buffer));
                    if (n <= 0)
                        break;
                    received.write (buffer, static_cast<size_t> (n));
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
