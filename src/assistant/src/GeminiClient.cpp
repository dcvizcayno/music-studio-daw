#include "ms/assistant/GeminiClient.h"

#include <map>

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

        var deepCopy (const var& v)
        {
            return juce::JSON::parse (juce::JSON::toString (v, true));
        }

        juce::String normalizedThinkingLevel (const juce::String& level)
        {
            const auto lower = level.trim().toLowerCase();
            if (lower == "low")    return "LOW";
            if (lower == "medium") return "MEDIUM";
            if (lower == "high")   return "HIGH";
            if (lower == "xhigh" || lower == "extra") return "XHIGH";
            return "MEDIUM";
        }

        juce::String extractErrorMessage (const var& json)
        {
            if (json.isArray() && ! json.getArray()->isEmpty())
                return extractErrorMessage (json.getArray()->getReference (0));
            if (json.getDynamicObject() != nullptr)
                return json["error"]["message"].toString();
            return {};
        }

        juce::String friendlyHttpError (int status, const juce::String& apiMessage)
        {
            juce::String what;
            switch (status)
            {
                case 400: what = "Gemini rejected the request"; break;
                case 401: what = "Your Gemini API key was not accepted. Check it in Assistant settings"; break;
                case 403: what = "This Gemini API key is not allowed to use that model"; break;
                case 404: what = "That Gemini model is not available to this API key"; break;
                case 413: what = "The song is too large to send in one request"; break;
                case 429: what = "Gemini rate limit or quota reached. Wait a moment and try again"; break;
                case 503: what = "Gemini is overloaded right now. Try again shortly"; break;
                default:  what = status >= 500 ? "Google's Gemini service had an error" : "Request failed"; break;
            }
            what << " (HTTP " << status << ")";
            if (apiMessage.isNotEmpty())
                what << ": " << apiMessage;
            return what;
        }

        bool retryable (int status) { return status == 429 || status == 500 || status == 502 || status == 503 || status == 504; }

        void applyFinishReason (ModelResponse& r, const juce::String& reason)
        {
            if (reason == "MAX_TOKENS")
                r.truncated = true;
            else if (reason == "SAFETY" || reason == "RECITATION" || reason == "BLOCKLIST"
                     || reason == "PROHIBITED_CONTENT" || reason == "SPII")
                r.error = "Gemini declined this request (" + reason + "). Try rewording it.";
            else if (reason == "MALFORMED_FUNCTION_CALL")
                r.error = "Gemini produced an invalid tool call. Try rephrasing your request.";
        }

        bool isGeminiWirePart (const var& v)
        {
            const auto* d = v.getDynamicObject();
            if (d == nullptr || d->hasProperty ("type"))
                return false;
            return d->hasProperty ("text") || d->hasProperty ("functionCall")
                || d->hasProperty ("functionResponse") || d->hasProperty ("thought")
                || d->hasProperty ("thoughtSignature");
        }

        juce::String sanitizeModelId (const juce::String& raw)
        {
            const auto norm = GeminiSettings::normalizedModelId (raw);
            return norm.isNotEmpty() ? norm : juce::String ("gemini-4-neon");
        }

        var toolResultResponseObject (const Block& b)
        {
            auto response = obj();
            if (b.isError)
            {
                put (response, "error", b.text);
                return response;
            }
            var parsed;
            if (juce::JSON::parse (b.text, parsed).wasOk() && parsed.getDynamicObject() != nullptr)
                return parsed;
            put (response, "result", b.text);
            return response;
        }
    }

    juce::String GeminiSettings::normalizedModelId (const juce::String& raw)
    {
        auto m = raw.trim();
        if (m.startsWith ("models/"))
            m = m.substring (7);
        if (m.isEmpty() || m.contains (".."))
            return {};
        for (const auto ch : m)
        {
            const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                         || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == ':';
            if (! ok)
                return {};
        }
        return m;
    }

    juce::String GeminiSettings::validateModelId (const juce::String& raw)
    {
        const auto trimmed = raw.trim();
        if (trimmed.isEmpty())
            return "Enter a Gemini model ID (for example gemini-4-neon or models/gemini-2.5-pro).";
        if (normalizedModelId (trimmed).isEmpty())
            return "Gemini model ID contains invalid characters or an extra path segment.";
        return {};
    }

    juce::String GeminiSettings::modelsUrl() const
    {
        auto root = baseUrl.trim().trimCharactersAtEnd ("/");
        if (root.isEmpty())
            root = "https://generativelanguage.googleapis.com/v1beta/models";
        return root;
    }

    juce::String GeminiSettings::streamUrl() const
    {
        return modelsUrl() + "/" + sanitizeModelId (model) + ":streamGenerateContent?alt=sse";
    }

    // ------------------------------------------------------------------------- SSE stream parser
    void GeminiClient::StreamParser::feed (const juce::String& bytes)
    {
        whole << bytes;
        pending << bytes;
        for (;;)
        {
            const auto nl = pending.indexOfChar ('\n');
            if (nl < 0)
                break;
            auto line = pending.substring (0, nl);
            if (line.endsWithChar ('\r'))
                line = line.dropLastCharacters (1);
            pending = pending.substring (nl + 1);
            handleLine (line);
        }
    }

    void GeminiClient::StreamParser::handleLine (const juce::String& line)
    {
        if (line.isEmpty())
        {
            if (data.isNotEmpty())
            {
                if (data.trim() != "[DONE]")
                {
                    const auto parsed = juce::JSON::parse (data);
                    if (parsed.getDynamicObject() != nullptr || parsed.isArray())
                        handleEvent (parsed);
                }
                data.clear();
            }
            return;
        }
        if (line.startsWith ("data:"))
        {
            sawData = true;
            if (data.isNotEmpty())
                data << '\n';
            data << line.substring (5).trimStart();
        }
    }

    void GeminiClient::StreamParser::handleEvent (const juce::var& event)
    {
        if (event.isArray())
        {
            for (const auto& item : *event.getArray())
                handleEvent (item);
            return;
        }
        if (event.getDynamicObject() == nullptr)
            return;

        if (event.hasProperty ("error"))
        {
            const auto msg = extractErrorMessage (event);
            error = "Gemini stopped with an error" + (msg.isNotEmpty() ? ": " + msg : juce::String()) + ".";
            return;
        }

        if (event.hasProperty ("promptFeedback"))
        {
            const auto blockReason = event["promptFeedback"]["blockReason"].toString();
            if (blockReason.isNotEmpty())
            {
                error = "Gemini declined this request (" + blockReason + "). Try rewording it.";
                return;
            }
        }

        const auto candidates = event["candidates"];
        if (! candidates.isArray() || candidates.getArray()->isEmpty())
            return;

        sawCandidate = true;
        const auto& c = candidates.getArray()->getReference (0);
        const auto reason = c["finishReason"].toString();
        if (reason.isNotEmpty())
            finishReason = reason;

        const auto parts = c["content"]["parts"];
        if (parts.isArray())
            for (const auto& part : *parts.getArray())
                handlePart (part);
    }

    void GeminiClient::StreamParser::handlePart (const juce::var& part)
    {
        if (part.getDynamicObject() == nullptr)
            return;

        const bool isThought = part.hasProperty ("thought") && static_cast<bool> (part["thought"]);
        const auto signature = part["thoughtSignature"].toString();

        // Internal reasoning parts are never displayed, but preserved verbatim if they carry a signature.
        if (isThought)
        {
            if (signature.isNotEmpty())
            {
                Block b;
                b.type = Block::Type::opaque;
                b.raw = deepCopy (part);
                blocks.push_back (std::move (b));
            }
            return;
        }

        if (part.hasProperty ("functionCall"))
        {
            const auto fc = part["functionCall"];
            Block b;
            b.type = Block::Type::toolUse;
            b.toolName = fc["name"].toString();
            b.toolId = fc["id"].toString();
            if (b.toolId.isEmpty())
                b.toolId = "call_" + juce::String (++callCounter);
            b.input = fc["args"].isVoid() ? obj() : deepCopy (fc["args"]);
            b.raw = deepCopy (part);   // keeps thoughtSignature and wire shape intact for replay
            blocks.push_back (std::move (b));
            return;
        }

        if (part.hasProperty ("text"))
        {
            const auto piece = part["text"].toString();
            const bool canCoalesce = ! blocks.empty()
                                  && blocks.back().type == Block::Type::text
                                  && ! blocks.back().raw.hasProperty ("thoughtSignature");
            if (canCoalesce)
            {
                auto& b = blocks.back();
                b.text << piece;
                if (signature.isNotEmpty())
                {
                    auto rawObj = obj();
                    put (rawObj, "text", b.text);
                    put (rawObj, "thoughtSignature", signature);
                    b.raw = rawObj;
                }
                if (onTextDelta && piece.isNotEmpty())
                    onTextDelta (static_cast<int> (blocks.size() - 1), piece);
            }
            else if (piece.isNotEmpty() || signature.isNotEmpty())
            {
                Block b;
                if (piece.isNotEmpty())
                {
                    b.type = Block::Type::text;
                    b.text = piece;
                    if (signature.isNotEmpty())
                        b.raw = deepCopy (part);
                    blocks.push_back (std::move (b));
                    if (onTextDelta)
                        onTextDelta (static_cast<int> (blocks.size() - 1), piece);
                }
                else
                {
                    // Signature-only carrier part: keep opaque so it replays untouched.
                    b.type = Block::Type::opaque;
                    b.raw = deepCopy (part);
                    blocks.push_back (std::move (b));
                }
            }
            return;
        }

        if (signature.isNotEmpty())
        {
            Block b;
            b.type = Block::Type::opaque;
            b.raw = deepCopy (part);
            blocks.push_back (std::move (b));
        }
    }

    ModelResponse GeminiClient::StreamParser::finish()
    {
        feed ("\n\n");
        if (! sawData && whole.trim().isNotEmpty())
        {
            const auto parsed = juce::JSON::parse (whole);
            if (parsed.getDynamicObject() != nullptr || parsed.isArray())
                handleEvent (parsed);
        }

        ModelResponse r;
        if (error.isNotEmpty())
        {
            r.error = error;
            return r;
        }
        if (! sawCandidate)
        {
            r.error = "The connection to Gemini closed before the reply finished. Try again.";
            return r;
        }

        r.content = blocks;
        for (const auto& b : r.content)
            if (b.type == Block::Type::toolUse)
                r.wantsTools = true;
        applyFinishReason (r, finishReason);
        return r;
    }

    // ------------------------------------------------------------------------- client
    GeminiClient::GeminiClient (GeminiSettings s) : settings (std::move (s)) {}

    juce::String GeminiClient::displayName() const
    {
        if (settings.model == "gemini-4-neon")     return "Gemini 4 Neon";
        if (settings.model == "gemini-4-carbon")   return "Gemini 4 Carbon";
        if (settings.model == "gemini-4-hydrogen") return "Gemini 4 Hydrogen";
        return settings.model;
    }

    juce::String GeminiClient::buildRequestBody (const ModelRequest& request, const GeminiSettings& s)
    {
        auto body = obj();

        if (request.system.isNotEmpty())
        {
            auto sys = obj();
            juce::Array<var> parts;
            auto textPart = obj();
            put (textPart, "text", request.system);
            parts.add (textPart);
            put (sys, "parts", parts);
            put (body, "systemInstruction", sys);
        }

        if (request.tools != nullptr && ! request.tools->empty())
        {
            juce::Array<var> declarations;
            for (const auto& t : *request.tools)
            {
                auto decl = obj();
                put (decl, "name", t.name);
                put (decl, "description", t.description);
                // JSON Schema Draft 2020-12 direct pass-through (no lossy OpenAPI subset conversion).
                put (decl, "parametersJsonSchema", t.inputSchema);
                declarations.add (decl);
            }
            auto toolContainer = obj();
            put (toolContainer, "functionDeclarations", declarations);
            juce::Array<var> tools;
            tools.add (toolContainer);
            put (body, "tools", tools);
        }

        // Map toolId -> toolName as we walk the transcript, in case a toolResult omitted toolName.
        std::map<juce::String, juce::String> idToName;
        juce::Array<var> contents;
        for (const auto& m : request.messages)
        {
            auto msg = obj();
            put (msg, "role", m.role == Message::Role::user ? "user" : "model");
            juce::Array<var> parts;

            for (const auto& b : m.content)
            {
                if (b.type == Block::Type::toolUse && b.toolId.isNotEmpty() && b.toolName.isNotEmpty())
                    idToName[b.toolId] = b.toolName;

                // Echo Gemini-shaped provider parts (thoughtSignature, functionCall, etc.) byte-for-byte,
                // while ignoring foreign provider wire blocks (e.g. Claude thinking blocks) when switching providers mid-chat.
                if (isGeminiWirePart (b.raw))
                {
                    parts.add (b.raw);
                    continue;
                }

                switch (b.type)
                {
                    case Block::Type::text:
                    {
                        auto p = obj();
                        put (p, "text", b.text);
                        parts.add (p);
                        break;
                    }
                    case Block::Type::toolUse:
                    {
                        auto fc = obj();
                        if (b.toolId.isNotEmpty())
                            put (fc, "id", b.toolId);
                        put (fc, "name", b.toolName);
                        put (fc, "args", b.input.isVoid() ? obj() : b.input);
                        auto p = obj();
                        put (p, "functionCall", fc);
                        parts.add (p);
                        break;
                    }
                    case Block::Type::toolResult:
                    {
                        auto resolvedName = b.toolName;
                        if (resolvedName.isEmpty())
                        {
                            if (const auto it = idToName.find (b.toolId); it != idToName.end())
                                resolvedName = it->second;
                        }
                        auto fr = obj();
                        if (b.toolId.isNotEmpty())
                            put (fr, "id", b.toolId);
                        put (fr, "name", resolvedName);
                        put (fr, "response", toolResultResponseObject (b));
                        auto p = obj();
                        put (p, "functionResponse", fr);
                        parts.add (p);
                        break;
                    }
                    case Block::Type::opaque:
                        break;
                }
            }

            if (! parts.isEmpty())
            {
                put (msg, "parts", parts);
                contents.add (msg);
            }
        }
        put (body, "contents", contents);

        auto genConfig = obj();
        put (genConfig, "maxOutputTokens", s.maxOutputTokensOverride > 0 ? s.maxOutputTokensOverride : maxOutputTokens);
        if (s.thinkingLevel.trim().isNotEmpty())
        {
            auto thinking = obj();
            put (thinking, "thinkingLevel", normalizedThinkingLevel (s.thinkingLevel));
            put (genConfig, "thinkingConfig", thinking);
        }
        put (body, "generationConfig", genConfig);

        return juce::JSON::toString (body, true);
    }

    ModelResponse GeminiClient::parseResponse (int httpStatus, const juce::String& text)
    {
        if (httpStatus != 200)
        {
            const auto json = juce::JSON::parse (text);
            return { {}, false, false, friendlyHttpError (httpStatus, extractErrorMessage (json)) };
        }
        StreamParser parser;
        parser.feed (text);
        return parser.finish();
    }

    ModelResponse GeminiClient::complete (const ModelRequest& request, const std::atomic<bool>& cancel)
    {
        const auto safeKey = headerValue (settings.apiKey);
        if (safeKey.isEmpty())
            return { {}, false, false, "Add your Gemini API key in Assistant settings first." };

        if (const auto modelErr = GeminiSettings::validateModelId (settings.model); modelErr.isNotEmpty())
            return { {}, false, false, modelErr };

        const auto endpoint = settings.streamUrl();
        const bool loopbackTest = settings.allowLoopbackHttpForTests
                               && (endpoint.startsWithIgnoreCase ("http://127.0.0.1") || endpoint.startsWithIgnoreCase ("http://localhost"));
        if (! endpoint.startsWithIgnoreCase ("https://") && ! loopbackTest)
            return { {}, false, false, "Gemini API requests require an https:// address so your API key is encrypted in transit." };

        const auto body = buildRequestBody (request, settings);

        juce::String headers;
        headers << "Content-Type: application/json\r\n"
                << "x-goog-api-key: " << safeKey;

        const int timeout = settings.timeoutMs > 0 ? settings.timeoutMs : 120000;
        constexpr int attempts = 3;
        ModelResponse last;
        for (int attempt = 0; attempt < attempts; ++attempt)
        {
            if (cancel.load())
                return { {}, false, false, "Stopped." };

            int status = 0;
            auto stream = juce::URL (endpoint)
                              .withPOSTData (body)
                              .createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                      .withHttpRequestCmd ("POST")
                                                      .withExtraHeaders (headers)
                                                      .withConnectionTimeoutMs (timeout)
                                                      .withStatusCode (&status)
                                                      .withProgressCallback ([&cancel] (int, int) { return ! cancel.load(); }));

            if (stream == nullptr)
            {
                last = { {}, false, false, "Could not reach generativelanguage.googleapis.com. Check your internet connection." };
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
