#include "ms/assistant/AiConnections.h"

#include <algorithm>
#include <chrono>
#include <set>
#include <thread>

namespace ms::assistant
{
    using juce::var;

    namespace
    {
        var obj() { return var (new juce::DynamicObject()); }
        var& put (var& o, const juce::Identifier& k, const var& v)
        {
            o.getDynamicObject()->setProperty (k, v);
            return o;
        }

        juce::String hostOfUrl (const juce::String& url)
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

        juce::String effectiveBaseUrl (const ConnectionProfile& p, bool allowLoopbackCloudForTests)
        {
            if (isNativeCloudProvider (p.provider))
            {
                const auto trimmed = p.baseUrl.trim();
                if (allowLoopbackCloudForTests && trimmed.isNotEmpty()
                    && LocalModelSettings::isLoopbackHost (hostOfUrl (trimmed)))
                    return trimmed.trimCharactersAtEnd ("/");
                return defaultBaseUrlFor (p.provider);
            }
            auto url = p.baseUrl.trim();
            if (url.isEmpty())
                url = defaultBaseUrlFor (p.provider);
            while (url.endsWithChar ('/'))
                url = url.dropLastCharacters (1);
            return url;
        }

        juce::String stripOpenAiSuffix (juce::String base)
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

        bool looksLikeHtml (const juce::String& contentType, const juce::String& body)
        {
            if (contentType.containsIgnoreCase ("text/html"))
                return true;
            const auto t = body.trimStart();
            return t.startsWithIgnoreCase ("<!doctype") || t.startsWithIgnoreCase ("<html");
        }

        juce::String extractApiError (const juce::String& body)
        {
            var json;
            if (juce::JSON::parse (body, json).wasOk())
            {
                if (json.isArray() && ! json.getArray()->isEmpty())
                    json = json.getArray()->getReference (0);
                if (json["error"].isString())
                    return json["error"].toString();
                if (json["error"]["message"].isString())
                    return json["error"]["message"].toString();
                if (json["message"].isString())
                    return json["message"].toString();
            }
            return body.trim().substring (0, 240);
        }

        juce::String urlEncodeQueryValue (const juce::String& v)
        {
            return juce::URL::addEscapeChars (v, false);
        }

        class JuceHttpTransport final : public HttpTransport
        {
        public:
            HttpResponse send (const HttpRequest& req, const std::atomic<bool>& cancel) override
            {
                HttpResponse res;
                const auto t0 = std::chrono::steady_clock::now();
                if (cancel.load())
                {
                    res.cancelled = true;
                    res.transportError = "Cancelled.";
                    return res;
                }

                const auto origOrigin = ConnectionService::originOf (req.url);
                juce::URL u (req.url);
                if (req.method.equalsIgnoreCase ("POST") && req.body.isNotEmpty())
                    u = u.withPOSTData (req.body);

                // Keep URL query parameters (such as ?alt=sse or ?api-version=...) in the request address
                // rather than letting JUCE prepend them onto the raw JSON POST body.
                juce::WebInputStream stream (u, false);
                if (req.method.isNotEmpty())
                    stream.withCustomRequestCommand (req.method);
                if (req.extraHeaders.isNotEmpty())
                    stream.withExtraHeaders (req.extraHeaders);
                stream.withConnectionTimeout (std::max (1000, req.timeoutMs));
                // Do not auto-follow redirects when credentials are present so we never leak keys to another origin.
                stream.withNumRedirectsToFollow (req.hasCredentials ? 0 : 3);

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
                        std::this_thread::sleep_for (std::chrono::milliseconds (25));
                    }
                });

                const bool ok = stream.connect (nullptr);
                if (cancel.load())
                {
                    done = true;
                    watcher.join();
                    res.cancelled = true;
                    res.transportError = "Cancelled.";
                    res.elapsedMs = static_cast<int> (std::chrono::duration_cast<std::chrono::milliseconds> (
                        std::chrono::steady_clock::now() - t0).count());
                    return res;
                }

                res.status = stream.getStatusCode();
                const auto respHeaders = stream.getResponseHeaders();
                for (const auto& key : respHeaders.getAllKeys())
                {
                    if (key.equalsIgnoreCase ("Content-Type"))
                        res.contentType = respHeaders[key];
                    else if (key.equalsIgnoreCase ("Retry-After"))
                        res.retryAfter = respHeaders[key];
                    else if (key.equalsIgnoreCase ("Location"))
                        res.finalUrl = respHeaders[key];
                }

                // Refuse credential-bearing redirect to another origin.
                if (req.hasCredentials && res.status >= 300 && res.status < 400 && res.finalUrl.isNotEmpty())
                {
                    const auto targetOrigin = ConnectionService::originOf (res.finalUrl);
                    if (targetOrigin.isNotEmpty() && targetOrigin != origOrigin)
                    {
                        done = true;
                        watcher.join();
                        res.redirectBlocked = true;
                        res.transportError = "Blocked redirect to a different origin to protect your credentials.";
                        res.elapsedMs = static_cast<int> (std::chrono::duration_cast<std::chrono::milliseconds> (
                            std::chrono::steady_clock::now() - t0).count());
                        return res;
                    }
                }

                if (! ok && res.status == 0)
                {
                    done = true;
                    watcher.join();
                    const auto elapsed = static_cast<int> (std::chrono::duration_cast<std::chrono::milliseconds> (
                        std::chrono::steady_clock::now() - t0).count());
                    res.elapsedMs = elapsed;
                    res.timedOut = elapsed >= std::max (1000, req.timeoutMs) - 100;
                    res.transportError = res.timedOut ? "Connection timed out." : "Could not reach the server.";
                    return res;
                }

                juce::MemoryOutputStream out;
                char buf[8192];
                int totalRead = 0;
                while (! stream.isExhausted() && ! cancel.load())
                {
                    const auto n = stream.read (buf, sizeof (buf));
                    if (n <= 0)
                        break;
                    const int take = std::min (n, std::max (0, req.maxBytes - totalRead));
                    if (take > 0)
                    {
                        out.write (buf, static_cast<size_t> (take));
                        totalRead += take;
                    }
                    if (totalRead >= req.maxBytes)
                        break;
                }

                done = true;
                watcher.join();

                res.elapsedMs = static_cast<int> (std::chrono::duration_cast<std::chrono::milliseconds> (
                    std::chrono::steady_clock::now() - t0).count());
                if (cancel.load())
                {
                    res.cancelled = true;
                    res.transportError = "Cancelled.";
                    return res;
                }
                res.body = out.toUTF8();
                return res;
            }
        };

        void classifyHttpError (const HttpResponse& r, ProviderKind provider, const juce::String& dest,
                                CatalogErrorKind& kind, juce::String& summary, juce::String& detail, juce::String& recovery)
        {
            const auto apiMsg = extractApiError (r.body);
            if (r.cancelled)
            {
                kind = CatalogErrorKind::cancelled;
                summary = "Operation cancelled.";
                recovery = "Start again whenever you are ready.";
                return;
            }
            if (r.redirectBlocked)
            {
                kind = CatalogErrorKind::redirectBlocked;
                summary = "Redirect blocked to protect your credentials.";
                detail = r.transportError;
                recovery = "Check the base URL and use the direct destination host.";
                return;
            }
            if (r.tlsFailure)
            {
                kind = CatalogErrorKind::tlsError;
                summary = "TLS certificate verification failed for " + dest + ".";
                detail = r.transportError;
                recovery = "Verify the HTTPS certificate and system clock. Certificate validation is never disabled.";
                return;
            }
            if (r.timedOut)
            {
                kind = CatalogErrorKind::timeout;
                summary = "Timed out waiting for " + dest + ".";
                detail = r.transportError;
                recovery = "Edit address, increase timeout in Advanced, or Retry.";
                return;
            }
            if (r.status == 0)
            {
                kind = CatalogErrorKind::unreachable;
                summary = "Could not reach " + dest + ".";
                detail = r.transportError;
                recovery = isNativeCloudProvider (provider)
                               ? "Check your internet connection, then Retry."
                               : "Start your model server or Edit address, then Retry.";
                return;
            }
            if (r.status == 401)
            {
                kind = CatalogErrorKind::authFailed;
                summary = "Authentication failed (HTTP 401).";
                detail = apiMsg;
                recovery = "Replace key or verify your active credential source.";
                return;
            }
            if (r.status == 403)
            {
                kind = CatalogErrorKind::forbidden;
                summary = "Access denied (HTTP 403).";
                detail = apiMsg;
                recovery = "Check account permissions for this endpoint or Replace key.";
                return;
            }
            if (r.status == 404 || r.status == 405)
            {
                kind = CatalogErrorKind::notFound;
                summary = "Model listing is unavailable at this route (HTTP " + juce::String (r.status) + ").";
                detail = apiMsg;
                recovery = "Check base URL or Enter model ID manually and run Test model & tools.";
                return;
            }
            if (r.status == 429)
            {
                kind = CatalogErrorKind::rateLimited;
                summary = "Rate limit or quota reached (HTTP 429).";
                detail = apiMsg;
                recovery = r.retryAfter.isNotEmpty()
                               ? "Wait " + r.retryAfter + "s before retrying. Your draft has been preserved."
                               : "Wait a moment and Retry. Your draft has been preserved.";
                return;
            }
            if (r.status >= 500)
            {
                kind = CatalogErrorKind::serverError;
                summary = "Provider server error (HTTP " + juce::String (r.status) + ").";
                detail = apiMsg;
                recovery = "Retry shortly. Your draft has been preserved.";
                return;
            }
            kind = CatalogErrorKind::serverError;
            summary = "Unexpected HTTP " + juce::String (r.status) + " from " + dest + ".";
            detail = apiMsg;
            recovery = "Check the base URL, credentials, or Enter model ID manually.";
        }
    }

    // ========================================================================= enum helpers
    juce::String providerKindId (ProviderKind k)
    {
        switch (k)
        {
            case ProviderKind::anthropic:        return "anthropic";
            case ProviderKind::gemini:           return "gemini";
            case ProviderKind::ollama:           return "ollama";
            case ProviderKind::lmStudio:         return "lm_studio";
            case ProviderKind::llamaCpp:         return "llama_cpp";
            case ProviderKind::openAiCompatible: return "openai_compatible";
        }
        return "anthropic";
    }

    std::optional<ProviderKind> providerKindFromId (const juce::String& id)
    {
        const auto s = id.trim().toLowerCase();
        if (s == "anthropic" || s == "claude") return ProviderKind::anthropic;
        if (s == "gemini")                     return ProviderKind::gemini;
        if (s == "ollama")                     return ProviderKind::ollama;
        if (s == "lm_studio" || s == "lmstudio") return ProviderKind::lmStudio;
        if (s == "llama_cpp" || s == "llamacpp") return ProviderKind::llamaCpp;
        if (s == "openai_compatible" || s == "local" || s == "custom") return ProviderKind::openAiCompatible;
        return std::nullopt;
    }

    juce::String providerDisplayName (ProviderKind k)
    {
        switch (k)
        {
            case ProviderKind::anthropic:        return "Anthropic Claude";
            case ProviderKind::gemini:           return "Google Gemini";
            case ProviderKind::ollama:           return "Ollama";
            case ProviderKind::lmStudio:         return "LM Studio";
            case ProviderKind::llamaCpp:         return "llama.cpp";
            case ProviderKind::openAiCompatible: return "Other OpenAI-compatible server";
        }
        return "Anthropic Claude";
    }

    Protocol protocolFor (ProviderKind k) noexcept
    {
        switch (k)
        {
            case ProviderKind::anthropic: return Protocol::anthropicMessages;
            case ProviderKind::gemini:    return Protocol::geminiGenerateContent;
            case ProviderKind::ollama:
            case ProviderKind::lmStudio:
            case ProviderKind::llamaCpp:
            case ProviderKind::openAiCompatible:
                return Protocol::openAiChatCompletions;
        }
        return Protocol::anthropicMessages;
    }

    juce::String protocolDisplayName (Protocol p)
    {
        switch (p)
        {
            case Protocol::anthropicMessages:     return "Anthropic Messages API";
            case Protocol::geminiGenerateContent: return "Google Gemini REST API";
            case Protocol::openAiChatCompletions: return "OpenAI-compatible Chat Completions API";
        }
        return {};
    }

    bool isNativeCloudProvider (ProviderKind k) noexcept
    {
        return k == ProviderKind::anthropic || k == ProviderKind::gemini;
    }

    juce::String defaultBaseUrlFor (ProviderKind k)
    {
        switch (k)
        {
            case ProviderKind::anthropic:        return "https://api.anthropic.com/v1";
            case ProviderKind::gemini:           return "https://generativelanguage.googleapis.com/v1beta/models";
            case ProviderKind::ollama:           return "http://localhost:11434/v1";
            case ProviderKind::lmStudio:         return "http://localhost:1234/v1";
            case ProviderKind::llamaCpp:         return "http://localhost:8080/v1";
            case ProviderKind::openAiCompatible: return "http://localhost:8000/v1";
        }
        return {};
    }

    juce::String defaultModelSuggestionFor (ProviderKind k)
    {
        switch (k)
        {
            case ProviderKind::anthropic:        return "claude-opus-5-5";
            case ProviderKind::gemini:           return "gemini-4-neon";
            case ProviderKind::ollama:           return "qwen3.5:9b";
            case ProviderKind::lmStudio:         return {};
            case ProviderKind::llamaCpp:         return {};
            case ProviderKind::openAiCompatible: return {};
        }
        return {};
    }

    juce::String envVarNameFor (ProviderKind k)
    {
        if (k == ProviderKind::anthropic) return "ANTHROPIC_API_KEY";
        if (k == ProviderKind::gemini)    return "GEMINI_API_KEY";
        return {};
    }

    juce::String credentialSourceLabel (CredentialSource s)
    {
        switch (s)
        {
            case CredentialSource::stored:      return "Stored";
            case CredentialSource::environment: return "Environment";
            case CredentialSource::sessionOnly: return "Session only";
            case CredentialSource::missing:     return "Missing";
            case CredentialSource::notRequired: return "Not required";
        }
        return "Missing";
    }

    juce::String verificationStatusLabel (VerificationStatus s)
    {
        switch (s)
        {
            case VerificationStatus::unconfigured:  return "Not configured";
            case VerificationStatus::configured:    return "Configured (untested)";
            case VerificationStatus::reachable:     return "Reachable (untested model)";
            case VerificationStatus::modelsListed:  return "Models listed (untested model)";
            case VerificationStatus::textOnly:      return "Text only (tools unavailable)";
            case VerificationStatus::toolsVerified: return "Tools verified";
            case VerificationStatus::failed:        return "Failed";
        }
        return "Not configured";
    }

    juce::String catalogErrorKindId (CatalogErrorKind k)
    {
        switch (k)
        {
            case CatalogErrorKind::none:                  return "none";
            case CatalogErrorKind::invalidUrl:            return "invalid_url";
            case CatalogErrorKind::unreachable:           return "unreachable";
            case CatalogErrorKind::tlsError:              return "tls_error";
            case CatalogErrorKind::authFailed:            return "auth_failed";
            case CatalogErrorKind::forbidden:             return "forbidden";
            case CatalogErrorKind::notFound:              return "not_found";
            case CatalogErrorKind::rateLimited:           return "rate_limited";
            case CatalogErrorKind::serverError:           return "server_error";
            case CatalogErrorKind::invalidJson:           return "invalid_json";
            case CatalogErrorKind::htmlResponse:          return "html_response";
            case CatalogErrorKind::emptyCatalog:          return "empty_catalog";
            case CatalogErrorKind::interruptedPagination: return "interrupted_pagination";
            case CatalogErrorKind::timeout:               return "timeout";
            case CatalogErrorKind::cancelled:             return "cancelled";
            case CatalogErrorKind::redirectBlocked:       return "redirect_blocked";
        }
        return "unknown";
    }

    // ========================================================================= ConnectionProfile
    ConnectionProfile ConnectionProfile::makeDefault (ProviderKind kind, const juce::String& idIn, const juce::String& nameIn)
    {
        ConnectionProfile p;
        p.id = idIn.isNotEmpty() ? idIn : ("profile_" + juce::Uuid().toString());
        p.name = nameIn.isNotEmpty() ? nameIn : providerDisplayName (kind);
        p.provider = kind;
        p.baseUrl = defaultBaseUrlFor (kind);
        p.modelId = defaultModelSuggestionFor (kind);
        p.credentialSource = isNativeCloudProvider (kind) ? CredentialSource::missing : CredentialSource::notRequired;
        p.secretKeyRef = "profileSecret_" + p.id;
        return p;
    }

    var ConnectionProfile::toVar() const
    {
        auto o = obj();
        put (o, "id", id);
        put (o, "name", name);
        put (o, "provider", providerKindId (provider));
        put (o, "baseUrl", baseUrl);
        put (o, "allowRemote", allowRemote);
        put (o, "modelId", modelId);
        put (o, "secretKeyRef", secretKeyRef);
        put (o, "credentialOrigin", credentialOrigin);
        put (o, "sessionOnlyCredential", sessionOnlyCredential);
        put (o, "effort", effort);
        put (o, "thinkingLevel", thinkingLevel);
        put (o, "maxOutputTokens", maxOutputTokens);
        put (o, "timeoutSeconds", timeoutSeconds);
        // Never serialize sessionApiKey or any raw secret!
        return o;
    }

    std::optional<ConnectionProfile> ConnectionProfile::fromVar (const var& v)
    {
        if (v.getDynamicObject() == nullptr)
            return std::nullopt;
        const auto id = v["id"].toString().trim();
        if (id.isEmpty())
            return std::nullopt;
        const auto prov = providerKindFromId (v["provider"].toString());
        if (! prov)
            return std::nullopt;

        ConnectionProfile p;
        p.id = id;
        p.name = v["name"].toString().trim();
        if (p.name.isEmpty())
            p.name = providerDisplayName (*prov);
        p.provider = *prov;
        p.baseUrl = v["baseUrl"].toString().trim();
        if (p.baseUrl.isEmpty() || isNativeCloudProvider (p.provider))
            p.baseUrl = defaultBaseUrlFor (p.provider);
        p.allowRemote = static_cast<bool> (v["allowRemote"]);
        // Exact model ID preserved verbatim (trimmed only, zero whitelist filtering!).
        p.modelId = v["modelId"].toString().trim();
        p.secretKeyRef = v["secretKeyRef"].toString().trim();
        if (p.secretKeyRef.isEmpty())
            p.secretKeyRef = "profileSecret_" + p.id;
        p.credentialOrigin = v["credentialOrigin"].toString().trim();
        p.sessionOnlyCredential = static_cast<bool> (v["sessionOnlyCredential"]);
        p.effort = v["effort"].toString().trim().toLowerCase();
        p.thinkingLevel = v["thinkingLevel"].toString().trim().toLowerCase();
        p.maxOutputTokens = std::max (0, static_cast<int> (v["maxOutputTokens"]));
        p.timeoutSeconds = std::max (0, static_cast<int> (v["timeoutSeconds"]));
        return p;
    }

    // ========================================================================= Catalog & Cache
    const DiscoveredModel* ModelCatalogResult::findByExactId (const juce::String& queryId, ProviderKind provider) const
    {
        const auto norm = ConnectionService::normalizedModelId (provider, queryId);
        if (norm.isEmpty())
            return nullptr;
        for (const auto& m : models)
            if (m.id == norm || m.rawId == queryId.trim())
                return &m;
        return nullptr;
    }

    juce::String ModelCatalogCache::cacheKeyFor (const ConnectionProfile& p, int credentialRevision)
    {
        return providerKindId (p.provider) + "|" + ConnectionService::sanitizedDestination (p) + "|" + juce::String (credentialRevision);
    }

    void ModelCatalogCache::store (const juce::String& key, ModelCatalogResult result)
    {
        entries[key] = std::move (result);
    }

    std::optional<ModelCatalogResult> ModelCatalogCache::get (const juce::String& key) const
    {
        if (const auto it = entries.find (key); it != entries.end())
            return it->second;
        return std::nullopt;
    }

    void ModelCatalogCache::markAllStale()
    {
        for (auto& [k, v] : entries)
            v.stale = true;
    }

    // ========================================================================= Safe Diagnostics
    juce::String formatSafeDiagnostics (const DiagnosticsInfo& info)
    {
        auto o = obj();
        put (o, "appVersion", info.appVersion.isNotEmpty() ? info.appVersion : juce::String ("Mr Music Studio"));
        put (o, "provider", providerKindId (info.provider));
        put (o, "protocol", protocolDisplayName (protocolFor (info.provider)));
        put (o, "operation", info.operation);
        put (o, "httpStatus", info.httpStatus);
        put (o, "errorKind", catalogErrorKindId (info.errorKind));
        put (o, "elapsedMs", info.elapsedMs);
        put (o, "modelStatus", info.modelStatus);
        put (o, "tlsVerified", info.tlsVerified);
        return juce::JSON::toString (o, false);
    }

    // ========================================================================= ConnectionService
    juce::String ConnectionService::originOf (const juce::String& url)
    {
        const auto trimmed = url.trim();
        const auto schemeEnd = trimmed.indexOf ("://");
        if (schemeEnd <= 0)
            return {};
        const auto scheme = trimmed.substring (0, schemeEnd).toLowerCase();
        auto rest = trimmed.substring (schemeEnd + 3);
        for (auto stop : { '/', '?', '#' })
            if (rest.containsChar (stop))
                rest = rest.upToFirstOccurrenceOf (juce::String::charToString (stop), false, false);
        if (rest.containsChar ('@'))
            rest = rest.fromLastOccurrenceOf ("@", false, false);
        if (rest.isEmpty())
            return {};
        return scheme + "://" + rest.toLowerCase();
    }

    juce::String ConnectionService::sanitizedDestination (const ConnectionProfile& p)
    {
        auto url = isNativeCloudProvider (p.provider) ? defaultBaseUrlFor (p.provider) : p.baseUrl.trim();
        if (url.isEmpty())
            url = defaultBaseUrlFor (p.provider);
        // Strip query, fragment, and userinfo if ever pasted.
        for (auto stop : { '?', '#' })
            if (url.containsChar (stop))
                url = url.upToFirstOccurrenceOf (juce::String::charToString (stop), false, false);
        const auto schemeEnd = url.indexOf ("://");
        if (schemeEnd > 0)
        {
            const auto scheme = url.substring (0, schemeEnd + 3);
            auto rest = url.substring (schemeEnd + 3);
            const auto slash = rest.indexOfChar ('/');
            auto authority = slash >= 0 ? rest.substring (0, slash) : rest;
            const auto path = slash >= 0 ? rest.substring (slash) : juce::String();
            if (authority.containsChar ('@'))
                authority = authority.fromLastOccurrenceOf ("@", false, false);
            url = scheme + authority + path;
        }
        return url.trimCharactersAtEnd ("/");
    }

    bool ConnectionService::isRemoteDestination (const ConnectionProfile& p)
    {
        if (isNativeCloudProvider (p.provider))
            return true;
        const auto url = p.baseUrl.trim();
        if (url.isEmpty())
            return false;
        return ! LocalModelSettings::isLoopbackHost (hostOfUrl (url));
    }

    bool ConnectionService::originChangedRequiresReauth (const ConnectionProfile& p, const juce::String& resolvedSecret)
    {
        if (isNativeCloudProvider (p.provider))
            return false;
        if (headerValue (resolvedSecret).isEmpty() || p.credentialOrigin.isEmpty())
            return false;
        const auto currentOrigin = originOf (p.baseUrl);
        return currentOrigin.isNotEmpty() && currentOrigin != p.credentialOrigin.toLowerCase();
    }

    juce::String ConnectionService::detectPastedEndpoint (ProviderKind provider, const juce::String& rawUrl)
    {
        auto u = rawUrl.trim();
        if (u.isEmpty())
            return {};
        if (protocolFor (provider) == Protocol::openAiChatCompletions)
            return LocalModelSettings::detectPastedEndpoint (u);
        if (provider == ProviderKind::anthropic && u.endsWithIgnoreCase ("/messages"))
            return u.dropLastCharacters (9);
        if (provider == ProviderKind::gemini && u.contains (":streamGenerateContent"))
            return u.upToFirstOccurrenceOf (":streamGenerateContent", false, false).upToLastOccurrenceOf ("/", false, false);
        return {};
    }

    juce::String ConnectionService::normalizedModelId (ProviderKind provider, const juce::String& rawModelId)
    {
        const auto trimmed = rawModelId.trim();
        if (provider == ProviderKind::gemini)
            return GeminiSettings::normalizedModelId (trimmed);
        return trimmed;
    }

    juce::String ConnectionService::validateModelId (ProviderKind provider, const juce::String& rawModelId)
    {
        switch (provider)
        {
            case ProviderKind::anthropic: return AnthropicSettings::validateModelId (rawModelId);
            case ProviderKind::gemini:    return GeminiSettings::validateModelId (rawModelId);
            case ProviderKind::ollama:
            case ProviderKind::lmStudio:
            case ProviderKind::llamaCpp:
            case ProviderKind::openAiCompatible:
                return LocalModelSettings::validateModelId (rawModelId);
        }
        return {};
    }

    ValidationResult ConnectionService::validateDraft (const ConnectionProfile& p,
                                                       const juce::String& resolvedSecret,
                                                       bool allowLoopbackCloudForTests)
    {
        ValidationResult out;
        out.sanitizedDestination = sanitizedDestination (p);
        out.isRemoteDestination = isRemoteDestination (p);
        out.suggestedBaseUrl = detectPastedEndpoint (p.provider, p.baseUrl);

        if (isNativeCloudProvider (p.provider))
        {
            const auto base = effectiveBaseUrl (p, allowLoopbackCloudForTests);
            const bool okHttps = base.startsWithIgnoreCase ("https://")
                              || (allowLoopbackCloudForTests && LocalModelSettings::isLoopbackHost (hostOfUrl (base)));
            if (! okHttps)
            {
                out.error = "Cloud providers require an https:// destination.";
                out.recoveryHint = "Use the native cloud endpoint.";
                return out;
            }
            if (headerValue (resolvedSecret).isEmpty())
            {
                out.error = "Add your " + providerDisplayName (p.provider) + " API key (or set " + envVarNameFor (p.provider) + ").";
                out.recoveryHint = "Enter an API key or select an environment-backed key.";
                return out;
            }
        }
        else
        {
            if (originChangedRequiresReauth (p, resolvedSecret))
            {
                out.originChangedReauthNeeded = true;
                out.error = "The server origin changed since this API key was saved (" + p.credentialOrigin + " -> " + originOf (p.baseUrl) + ").";
                out.recoveryHint = "Confirm or replace the API key for the new server before sending requests.";
                return out;
            }
            LocalModelSettings ls;
            ls.baseUrl = p.baseUrl.trim();
            ls.model = p.modelId.trim();
            ls.apiKey = resolvedSecret;
            ls.allowRemote = p.allowRemote;
            if (const auto urlErr = ls.checkUrl(); urlErr.isNotEmpty())
            {
                out.error = urlErr;
                out.recoveryHint = "Edit the server address or adjust remote server permission.";
                return out;
            }
        }

        if (const auto modelErr = validateModelId (p.provider, p.modelId); modelErr.isNotEmpty())
        {
            out.error = modelErr;
            out.recoveryHint = "Pick a model from Browse models or enter an exact model ID manually.";
            return out;
        }

        out.valid = true;
        return out;
    }

    std::unique_ptr<HttpTransport> ConnectionService::makeDefaultTransport()
    {
        return std::make_unique<JuceHttpTransport>();
    }

    ModelCatalogResult ConnectionService::refreshModels (const ConnectionProfile& p,
                                                         const juce::String& resolvedSecret,
                                                         const std::atomic<bool>& cancel,
                                                         HttpTransport* transportIn,
                                                         int maxPages,
                                                         bool allowLoopbackCloudForTests)
    {
        ModelCatalogResult out;
        out.suggestedBaseUrl = detectPastedEndpoint (p.provider, p.baseUrl);

        // Validate endpoint & credential policy before sending any metadata request.
        const auto safeKey = headerValue (resolvedSecret);
        if (isNativeCloudProvider (p.provider))
        {
            if (safeKey.isEmpty())
            {
                out.errorKind = CatalogErrorKind::authFailed;
                out.summary = "Add your " + providerDisplayName (p.provider) + " API key before refreshing models.";
                out.recoveryHint = "Enter an API key or enter a model ID manually.";
                return out;
            }
        }
        else
        {
            if (originChangedRequiresReauth (p, resolvedSecret))
            {
                out.errorKind = CatalogErrorKind::authFailed;
                out.summary = "Server origin changed since this API key was saved.";
                out.recoveryHint = "Re-confirm or replace the API key for this server before refreshing.";
                return out;
            }
            LocalModelSettings ls;
            ls.baseUrl = p.baseUrl.trim();
            ls.apiKey = resolvedSecret;
            ls.allowRemote = p.allowRemote;
            if (const auto urlErr = ls.checkUrl(); urlErr.isNotEmpty())
            {
                out.errorKind = CatalogErrorKind::invalidUrl;
                out.summary = urlErr;
                out.recoveryHint = "Edit the server address, then Retry.";
                return out;
            }
        }

        std::unique_ptr<HttpTransport> ownedTransport;
        if (transportIn == nullptr)
        {
            ownedTransport = makeDefaultTransport();
            transportIn = ownedTransport.get();
        }

        const auto base = effectiveBaseUrl (p, allowLoopbackCloudForTests);
        const auto dest = sanitizedDestination (p);
        const int timeoutMs = p.timeoutSeconds > 0 ? p.timeoutSeconds * 1000 : 12000;
        const int pageLimit = std::clamp (maxPages, 1, 50);

        std::set<juce::String> seenIds;
        std::set<juce::String> seenCursors;
        juce::String cursor;

        for (int page = 0; page < pageLimit; ++page)
        {
            if (cancel.load())
            {
                out.errorKind = CatalogErrorKind::cancelled;
                out.summary = "Model refresh cancelled.";
                return out;
            }

            HttpRequest req;
            req.method = "GET";
            req.timeoutMs = timeoutMs;
            req.hasCredentials = safeKey.isNotEmpty();

            if (p.provider == ProviderKind::anthropic)
            {
                auto modelsBase = base;
                if (modelsBase.endsWithIgnoreCase ("/messages"))
                    modelsBase = modelsBase.dropLastCharacters (9);
                if (! modelsBase.endsWithIgnoreCase ("/models"))
                    modelsBase << "/models";
                req.url = modelsBase + "?limit=100";
                if (cursor.isNotEmpty())
                    req.url << "&after_id=" << urlEncodeQueryValue (cursor);
                req.extraHeaders = "x-api-key: " + safeKey + "\r\nanthropic-version: " + juce::String (AnthropicClient::apiVersion);
            }
            else if (p.provider == ProviderKind::gemini)
            {
                req.url = base + "?pageSize=100";
                if (cursor.isNotEmpty())
                    req.url << "&pageToken=" << urlEncodeQueryValue (cursor);
                req.extraHeaders = "x-goog-api-key: " + safeKey;
            }
            else
            {
                req.url = stripOpenAiSuffix (base) + "/models";
                if (safeKey.isNotEmpty())
                    req.extraHeaders = "Authorization: Bearer " + safeKey;
            }

            const auto resp = transportIn->send (req, cancel);
            out.elapsedMs += resp.elapsedMs;
            out.httpStatus = resp.status;
            out.retryAfter = resp.retryAfter;

            if (resp.cancelled || resp.redirectBlocked || resp.tlsFailure || resp.timedOut || resp.status != 200)
            {
                if (page > 0 && ! out.models.empty())
                {
                    out.ok = false;
                    out.partial = true;
                    out.errorKind = CatalogErrorKind::interruptedPagination;
                    out.summary = "Model listing stopped partway through (page " + juce::String (page + 1) + ", HTTP " + juce::String (resp.status) + ").";
                    out.detail = extractApiError (resp.body);
                    out.recoveryHint = "Showing partial list (" + juce::String (static_cast<int> (out.models.size()))
                                     + " models). Retry Refresh models or enter a model ID manually.";
                    return out;
                }
                classifyHttpError (resp, p.provider, dest, out.errorKind, out.summary, out.detail, out.recoveryHint);
                return out;
            }

            if (looksLikeHtml (resp.contentType, resp.body))
            {
                out.errorKind = CatalogErrorKind::htmlResponse;
                out.summary = "The server returned an HTML page instead of a JSON model list.";
                out.detail = "Check that the API base URL points to the API root (for example ending in /v1).";
                out.recoveryHint = "Check base URL or Enter model ID manually.";
                return out;
            }

            var json;
            if (juce::JSON::parse (resp.body, json).failed() || json.getDynamicObject() == nullptr)
            {
                out.errorKind = CatalogErrorKind::invalidJson;
                out.summary = "The server returned invalid JSON for the model list.";
                out.detail = resp.body.trim().substring (0, 200);
                out.recoveryHint = "Check base URL or Enter model ID manually.";
                return out;
            }

            ++out.pagesFetched;

            if (p.provider == ProviderKind::anthropic)
            {
                const auto* data = json["data"].getArray();
                if (data == nullptr)
                {
                    out.errorKind = CatalogErrorKind::invalidJson;
                    out.summary = "Unexpected Anthropic /v1/models response (missing \"data\" array).";
                    out.recoveryHint = "Retry or enter a Claude model ID manually.";
                    return out;
                }
                for (const auto& item : *data)
                {
                    const auto id = item["id"].toString().trim();
                    if (id.isEmpty() || ! seenIds.insert (id).second)
                        continue;
                    DiscoveredModel m;
                    m.id = id;
                    m.rawId = id;
                    m.displayName = item["display_name"].toString().trim();
                    if (m.displayName.isEmpty()) m.displayName = id;
                    m.compatibility = ModelCompatibility::compatible;
                    out.models.push_back (std::move (m));
                }
                const bool hasMore = static_cast<bool> (json["has_more"]);
                const auto nextCursor = json["last_id"].toString().trim();
                if (! hasMore || nextCursor.isEmpty())
                    break;
                if (! seenCursors.insert (nextCursor).second)
                {
                    out.partial = true;
                    out.detail = "Stopped pagination after server repeated cursor.";
                    break;
                }
                cursor = nextCursor;
                if (page + 1 == pageLimit)
                    out.partial = true;
            }
            else if (p.provider == ProviderKind::gemini)
            {
                const auto* list = json["models"].getArray();
                if (list == nullptr)
                {
                    out.errorKind = CatalogErrorKind::invalidJson;
                    out.summary = "Unexpected Gemini /v1beta/models response (missing \"models\" array).";
                    out.recoveryHint = "Retry or enter a Gemini model ID manually.";
                    return out;
                }
                for (const auto& item : *list)
                {
                    const auto rawName = item["name"].toString().trim();
                    const auto norm = GeminiSettings::normalizedModelId (rawName);
                    if (norm.isEmpty() || ! seenIds.insert (norm).second)
                        continue;
                    DiscoveredModel m;
                    m.id = norm;
                    m.rawId = rawName;
                    m.displayName = item["displayName"].toString().trim();
                    if (m.displayName.isEmpty()) m.displayName = norm;
                    m.contextLength = std::max (0, static_cast<int> (item["inputTokenLimit"]));
                    if (const auto* methods = item["supportedGenerationMethods"].getArray())
                    {
                        bool canGenerate = false;
                        for (const auto& meth : *methods)
                        {
                            const auto ms = meth.toString();
                            if (ms == "generateContent" || ms == "streamGenerateContent")
                                canGenerate = true;
                        }
                        if (canGenerate)
                            m.compatibility = ModelCompatibility::compatible;
                        else
                        {
                            m.compatibility = ModelCompatibility::incompatible;
                            m.compatibilityNote = "Does not support generateContent (e.g. embedding-only model).";
                        }
                    }
                    out.models.push_back (std::move (m));
                }
                const auto nextToken = json["nextPageToken"].toString().trim();
                if (nextToken.isEmpty())
                    break;
                if (! seenCursors.insert (nextToken).second)
                {
                    out.partial = true;
                    out.detail = "Stopped pagination after server repeated pageToken.";
                    break;
                }
                cursor = nextToken;
                if (page + 1 == pageLimit)
                    out.partial = true;
            }
            else
            {
                const auto* data = json["data"].getArray();
                if (data == nullptr)
                {
                    out.errorKind = CatalogErrorKind::invalidJson;
                    out.summary = "Unexpected /models response (missing \"data\" array).";
                    out.recoveryHint = "Check base URL or Enter model ID manually.";
                    return out;
                }
                for (const auto& item : *data)
                {
                    const auto id = item["id"].toString().trim();
                    if (id.isEmpty() || ! seenIds.insert (id).second)
                        continue;
                    DiscoveredModel m;
                    m.id = id;
                    m.rawId = id;
                    m.displayName = id;
                    if (item.hasProperty ("context_length"))
                        m.contextLength = std::max (0, static_cast<int> (item["context_length"]));
                    const auto lower = id.toLowerCase();
                    if (lower.contains ("embed") || lower.contains ("whisper") || lower.contains ("tts"))
                    {
                        m.compatibility = ModelCompatibility::incompatible;
                        m.compatibilityNote = "Appears to be an embedding/audio utility model rather than a chat model.";
                    }
                    out.models.push_back (std::move (m));
                }
                break;   // OpenAI-compatible /models is a single page
            }
        }

        std::sort (out.models.begin(), out.models.end(), [] (const DiscoveredModel& a, const DiscoveredModel& b)
        {
            return a.id.compareNatural (b.id) < 0;
        });

        out.ok = true;
        if (out.models.empty())
        {
            out.errorKind = CatalogErrorKind::emptyCatalog;
            out.summary = "No models returned by " + dest + ".";
            out.recoveryHint = p.provider == ProviderKind::ollama
                                   ? "Pull a model in Ollama (for example: ollama pull qwen3.5:9b) or enter a model ID manually."
                                   : "Load a model in your server or enter an exact model ID manually.";
        }
        else
        {
            out.summary = (out.partial ? "Models listed (partial: " : "Models listed (")
                        + juce::String (static_cast<int> (out.models.size()))
                        + (out.models.size() == 1 ? " model)." : " models).");
        }
        return out;
    }

    ConnectionTestResult ConnectionService::testConnection (const ConnectionProfile& p,
                                                            const juce::String& resolvedSecret,
                                                            const std::atomic<bool>& cancel,
                                                            HttpTransport* transportIn,
                                                            bool allowLoopbackCloudForTests)
    {
        ConnectionTestResult out;
        out.destination = sanitizedDestination (p);

        // Reuse the least-expensive metadata route (1 page only).
        const auto cat = refreshModels (p, resolvedSecret, cancel, transportIn, 1, allowLoopbackCloudForTests);
        out.httpStatus = cat.httpStatus;
        out.elapsedMs = cat.elapsedMs;
        out.errorKind = cat.errorKind;

        if (cat.ok)
        {
            out.reachable = true;
            const bool sentKey = headerValue (resolvedSecret).isNotEmpty();
            // Only claim authentication is verified when an authenticated cloud route (or key-bearing route) accepted it.
            out.authenticatedVerified = isNativeCloudProvider (p.provider) && sentKey;
            if (out.authenticatedVerified)
                out.summary = "Connected and authenticated to " + out.destination + " (" + juce::String (out.elapsedMs) + " ms).";
            else
                out.summary = "Server reachable at " + out.destination + " (" + juce::String (out.elapsedMs) + " ms). "
                            + (sentKey ? "Note: this server may ignore API keys on /models." : "No authentication required.");
            out.recoveryHint = "Run Test model & tools to verify your selected model ID and tool calling.";
            return out;
        }

        // A 404/405 on /models proves the host is reachable even though listing is unsupported.
        if (cat.errorKind == CatalogErrorKind::notFound)
        {
            out.reachable = true;
            out.authenticatedVerified = false;
            out.summary = "Server responded at " + out.destination + " (HTTP " + juce::String (cat.httpStatus)
                        + "), but model listing is unavailable at /models.";
            out.detail = cat.detail;
            out.recoveryHint = "Check base URL or enter your exact model ID manually and run Test model & tools.";
            return out;
        }

        out.summary = cat.summary;
        out.detail = cat.detail;
        out.recoveryHint = cat.recoveryHint;
        return out;
    }

    std::unique_ptr<ModelClient> ConnectionService::createClient (const ConnectionProfile& p,
                                                                  const juce::String& resolvedSecret,
                                                                  bool allowLoopbackCloudForTests)
    {
        const auto base = effectiveBaseUrl (p, allowLoopbackCloudForTests);
        if (p.provider == ProviderKind::anthropic)
        {
            AnthropicSettings s;
            s.apiKey = resolvedSecret;
            s.model = p.modelId.trim();
            s.effort = p.effort.trim().toLowerCase();
            s.endpoint = base.endsWithIgnoreCase ("/messages") ? base : (base + "/messages");
            s.maxOutputTokensOverride = p.maxOutputTokens;
            if (p.timeoutSeconds > 0) s.timeoutMs = p.timeoutSeconds * 1000;
            s.allowLoopbackHttpForTests = allowLoopbackCloudForTests;
            return std::make_unique<AnthropicClient> (std::move (s));
        }
        if (p.provider == ProviderKind::gemini)
        {
            GeminiSettings s;
            s.apiKey = resolvedSecret;
            s.model = p.modelId.trim();
            s.thinkingLevel = p.thinkingLevel.trim().toLowerCase();
            s.baseUrl = base;
            s.maxOutputTokensOverride = p.maxOutputTokens;
            if (p.timeoutSeconds > 0) s.timeoutMs = p.timeoutSeconds * 1000;
            s.allowLoopbackHttpForTests = allowLoopbackCloudForTests;
            return std::make_unique<GeminiClient> (std::move (s));
        }

        LocalModelSettings s;
        s.baseUrl = p.baseUrl.trim().isNotEmpty() ? p.baseUrl.trim() : defaultBaseUrlFor (p.provider);
        s.model = p.modelId.trim();
        s.apiKey = resolvedSecret;
        s.allowRemote = p.allowRemote;
        s.maxOutputTokensOverride = p.maxOutputTokens;
        if (p.timeoutSeconds > 0) s.timeoutMs = p.timeoutSeconds * 1000;
        return std::make_unique<LocalModelClient> (std::move (s));
    }

    ModelToolProbeResult ConnectionService::testModelAndTools (const ConnectionProfile& p,
                                                               const juce::String& resolvedSecret,
                                                               const std::atomic<bool>& cancel,
                                                               bool allowLoopbackCloudForTests)
    {
        ModelToolProbeResult out;
        const auto val = validateDraft (p, resolvedSecret, allowLoopbackCloudForTests);
        if (! val.valid)
        {
            out.status = VerificationStatus::failed;
            out.summary = val.error;
            out.recoveryHint = val.recoveryHint;
            return out;
        }

        const auto t0 = std::chrono::steady_clock::now();
        auto client = createClient (p, resolvedSecret, allowLoopbackCloudForTests);

        // Strictly synthetic, isolated probe: ZERO song data, ZERO live song tools, ZERO chat history.
        ToolSpec pingTool;
        pingTool.name = "ping_tool";
        pingTool.description = "Synthetic connection probe tool. Echoes a test token in memory; modifies nothing.";
        pingTool.inputSchema = juce::JSON::parse (
            R"({"type":"object","properties":{"value":{"type":"string"}},"required":["value"]})");
        std::vector<ToolSpec> syntheticTools { pingTool };

        int streamedDeltas = 0;
        ModelRequest turn1;
        turn1.system = "You are running a synthetic connection test. Call ping_tool with {\"value\":\"ok\"}.";
        turn1.tools = &syntheticTools;
        turn1.messages = { { Message::Role::user, { Block::makeText ("Run ping_tool with value \"ok\".") } } };
        turn1.onTextDelta = [&streamedDeltas] (int, const juce::String& delta)
        {
            if (delta.isNotEmpty())
                ++streamedDeltas;
        };

        const auto r1 = client->complete (turn1, cancel);
        out.elapsedMs = static_cast<int> (std::chrono::duration_cast<std::chrono::milliseconds> (
            std::chrono::steady_clock::now() - t0).count());

        if (cancel.load())
        {
            out.status = VerificationStatus::failed;
            out.summary = "Test cancelled.";
            return out;
        }

        if (r1.error.isNotEmpty())
        {
            out.status = VerificationStatus::failed;
            out.summary = r1.error;
            if (r1.error.containsIgnoreCase ("does not support tools") || r1.error.containsIgnoreCase ("tool"))
                out.recoveryHint = "This model does not support tool calling. Choose a tool-capable model, or keep for text-only advice.";
            else if (r1.error.containsIgnoreCase ("404") || r1.error.containsIgnoreCase ("not found"))
                out.recoveryHint = "The model ID was not found on this server. Refresh models, edit the model ID, and Retest.";
            else if (r1.error.containsIgnoreCase ("401") || r1.error.containsIgnoreCase ("403"))
                out.recoveryHint = "Replace key or verify permissions for this model.";
            else
                out.recoveryHint = "Check the error details, adjust settings or model ID, and Retest.";
            return out;
        }

        // Inspect Turn 1 blocks for a valid ping_tool call vs text-only reply.
        const Block* validCall = nullptr;
        bool hasAnyText = false;
        for (const auto& b : r1.content)
        {
            if (b.type == Block::Type::text && b.text.trim().isNotEmpty())
                hasAnyText = true;
            if (b.type == Block::Type::toolUse && b.toolName == "ping_tool"
                && b.input.getDynamicObject() != nullptr && b.input["value"].toString() == "ok")
                validCall = &b;
        }

        out.generationOk = hasAnyText || validCall != nullptr;
        out.streamingOk = streamedDeltas > 0 || validCall != nullptr;

        if (validCall == nullptr)
        {
            out.status = out.generationOk ? VerificationStatus::textOnly : VerificationStatus::failed;
            out.summary = out.generationOk
                              ? "Model generated text, but did not return a valid synthetic tool call. Song editing is unavailable until tools are verified."
                              : "Model responded without usable text or a tool call.";
            out.recoveryHint = "Choose a tool-capable model or check your server's tool-calling configuration, then Retest.";
            return out;
        }

        // Turn 2: return fixed in-memory result {"pong":"ok"} and verify final completion.
        ModelRequest turn2 = turn1;
        turn2.messages.push_back ({ Message::Role::assistant, r1.content });
        turn2.messages.push_back ({ Message::Role::user,
            { Block::makeToolResult (validCall->toolId, R"({"pong":"ok"})", false, validCall->toolName) } });

        const auto r2 = client->complete (turn2, cancel);
        out.elapsedMs = static_cast<int> (std::chrono::duration_cast<std::chrono::milliseconds> (
            std::chrono::steady_clock::now() - t0).count());

        if (cancel.load())
        {
            out.status = VerificationStatus::failed;
            out.summary = "Test cancelled.";
            return out;
        }

        if (r2.error.isNotEmpty())
        {
            out.status = VerificationStatus::textOnly;
            out.summary = "Tool call parsed, but the follow-up turn failed: " + r2.error;
            out.recoveryHint = "Check multi-turn tool compatibility or try another model.";
            return out;
        }

        bool finalTextOk = false;
        for (const auto& b : r2.content)
            if (b.type == Block::Type::text && b.text.trim().isNotEmpty())
                finalTextOk = true;

        out.generationOk = true;
        out.streamingOk = streamedDeltas > 0 || finalTextOk;
        out.toolsOk = finalTextOk;
        out.status = finalTextOk ? VerificationStatus::toolsVerified : VerificationStatus::textOnly;
        out.summary = finalTextOk
                          ? "Tools verified: generation, streaming, and synthetic tool round trip succeeded (" + juce::String (out.elapsedMs) + " ms)."
                          : "Tool call received, but the model did not complete the final reply.";
        out.recoveryHint = finalTextOk
                               ? "A tiny probe does not guarantee a full song fits; watch context capacity on large songs."
                               : "Try a tool-capable model or increase context length.";
        return out;
    }
}
