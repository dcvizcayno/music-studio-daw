#pragma once

#include "AnthropicClient.h"
#include "GeminiClient.h"
#include "LocalModelClient.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace ms::assistant
{
    /** User-facing provider choice (ADR-0168). Separate from wire protocol so multiple
        OpenAI-compatible local/custom servers keep distinct presets and diagnostics. */
    enum class ProviderKind
    {
        anthropic,
        gemini,
        ollama,
        lmStudio,
        llamaCpp,
        openAiCompatible
    };

    /** Wire protocol spoken on the network. */
    enum class Protocol
    {
        anthropicMessages,
        geminiGenerateContent,
        openAiChatCompletions
    };

    /** Where the active credential for a profile comes from. */
    enum class CredentialSource
    {
        stored,
        environment,
        sessionOnly,
        missing,
        notRequired
    };

    /** Distinct connection lifecycle states (never conflate configured, reachable, and verified). */
    enum class VerificationStatus
    {
        unconfigured,
        configured,
        reachable,
        modelsListed,
        textOnly,
        toolsVerified,
        failed
    };

    enum class ModelCompatibility
    {
        unknown,
        compatible,
        incompatible
    };

    enum class CatalogErrorKind
    {
        none,
        invalidUrl,
        unreachable,
        tlsError,
        authFailed,
        forbidden,
        notFound,
        rateLimited,
        serverError,
        invalidJson,
        htmlResponse,
        emptyCatalog,
        interruptedPagination,
        timeout,
        cancelled,
        redirectBlocked
    };

    [[nodiscard]] juce::String providerKindId (ProviderKind);
    [[nodiscard]] std::optional<ProviderKind> providerKindFromId (const juce::String&);
    [[nodiscard]] juce::String providerDisplayName (ProviderKind);
    [[nodiscard]] Protocol protocolFor (ProviderKind) noexcept;
    [[nodiscard]] juce::String protocolDisplayName (Protocol);
    [[nodiscard]] bool isNativeCloudProvider (ProviderKind) noexcept;
    [[nodiscard]] juce::String defaultBaseUrlFor (ProviderKind);
    [[nodiscard]] juce::String defaultModelSuggestionFor (ProviderKind);
    [[nodiscard]] juce::String envVarNameFor (ProviderKind);
    [[nodiscard]] juce::String credentialSourceLabel (CredentialSource);
    [[nodiscard]] juce::String verificationStatusLabel (VerificationStatus);
    [[nodiscard]] juce::String catalogErrorKindId (CatalogErrorKind);

    /** Metadata for one discovered model (suggestions only — never restricts manual IDs). */
    struct DiscoveredModel
    {
        juce::String id;            ///< exact provider ID (or normalized ID for Gemini)
        juce::String rawId;         ///< verbatim ID returned by the server (e.g. "models/...")
        juce::String displayName;   ///< human-friendly label when provided
        int contextLength = 0;      ///< reported context window in tokens, or 0 if unknown
        ModelCompatibility compatibility = ModelCompatibility::unknown;
        juce::String compatibilityNote;
        std::optional<bool> supportsTools;
    };

    /** Verification record attached to a profile for a specific (modelId, endpoint) pair. */
    struct VerificationState
    {
        VerificationStatus status = VerificationStatus::unconfigured;
        bool reachable = false;
        bool authenticatedVerified = false;
        bool generationOk = false;
        bool streamingOk = false;
        bool toolsOk = false;
        juce::String verifiedModelId;
        juce::String verifiedEndpoint;
        juce::String summary;
        juce::String detail;
        juce::String recoveryHint;
        int httpStatus = 0;
        int elapsedMs = 0;
        int contextCapacityTokens = 0;

        void invalidate (bool isConfigured)
        {
            status = isConfigured ? VerificationStatus::configured : VerificationStatus::unconfigured;
            reachable = false;
            authenticatedVerified = false;
            generationOk = false;
            streamingOk = false;
            toolsOk = false;
            verifiedModelId.clear();
            verifiedEndpoint.clear();
            summary.clear();
            detail.clear();
            recoveryHint.clear();
            httpStatus = 0;
            elapsedMs = 0;
        }
    };

    /** One named Co-Producer connection profile (ADR-0168).
        Secrets are NEVER stored in this struct on disk: `secretKeyRef` points to the encrypted
        entry in `ms::app::secrets`, and `sessionApiKey` lives in memory only for the session. */
    struct ConnectionProfile
    {
        juce::String id;
        juce::String name;
        ProviderKind provider = ProviderKind::anthropic;
        juce::String baseUrl;          ///< fixed native cloud URL or user server base URL
        bool allowRemote = false;      ///< loopback-only by default for local/compatible servers
        juce::String modelId;          ///< exact user-chosen model ID (never whitelisted)
        CredentialSource credentialSource = CredentialSource::missing;
        juce::String secretKeyRef;     ///< property key in ms::app::secrets (never plaintext)
        juce::String credentialOrigin; ///< scheme://host[:port] bound to a custom server credential
        bool sessionOnlyCredential = false;

        // Optional provider-specific parameters: empty / 0 = "Provider default" (omitted from wire).
        juce::String effort;           ///< Claude: "", "low", "medium", "high"
        juce::String thinkingLevel;    ///< Gemini: "", "low", "medium", "high", "xhigh"
        int maxOutputTokens = 0;       ///< 0 = Provider default
        int timeoutSeconds = 0;        ///< 0 = Provider default

        // Runtime-only fields (never persisted to disk).
        juce::String sessionApiKey;
        VerificationState verification;

        [[nodiscard]] static ConnectionProfile makeDefault (ProviderKind, const juce::String& id = {}, const juce::String& name = {});
        [[nodiscard]] juce::var toVar() const;
        [[nodiscard]] static std::optional<ConnectionProfile> fromVar (const juce::var&);
    };

    /** Result of local-only draft validation (zero network I/O). */
    struct ValidationResult
    {
        bool valid = false;
        juce::String error;
        juce::String recoveryHint;
        juce::String suggestedBaseUrl;   ///< set when user pasted a full endpoint URL
        bool originChangedReauthNeeded = false;
        bool isRemoteDestination = false;
        juce::String sanitizedDestination;
    };

    /** Result of Refresh models (paginated metadata discovery). */
    struct ModelCatalogResult
    {
        bool ok = false;
        bool partial = false;
        bool stale = false;
        CatalogErrorKind errorKind = CatalogErrorKind::none;
        int httpStatus = 0;
        int elapsedMs = 0;
        int pagesFetched = 0;
        juce::String summary;
        juce::String detail;
        juce::String recoveryHint;
        juce::String suggestedBaseUrl;
        juce::String retryAfter;
        std::vector<DiscoveredModel> models;

        [[nodiscard]] const DiscoveredModel* findByExactId (const juce::String& id, ProviderKind) const;
    };

    /** Cache of discovered model catalogs, strictly isolated by (provider, endpoint, credentialRevision).
        Never caches credentials. */
    class ModelCatalogCache
    {
    public:
        [[nodiscard]] static juce::String cacheKeyFor (const ConnectionProfile&, int credentialRevision);
        void store (const juce::String& key, ModelCatalogResult);
        [[nodiscard]] std::optional<ModelCatalogResult> get (const juce::String& key) const;
        void markAllStale();
        void clear() { entries.clear(); }

    private:
        std::map<juce::String, ModelCatalogResult> entries;
    };

    /** Result of Test connection (authenticated metadata reachability check). */
    struct ConnectionTestResult
    {
        bool reachable = false;
        bool authenticatedVerified = false;   ///< false when route is unauthenticated / public
        CatalogErrorKind errorKind = CatalogErrorKind::none;
        int httpStatus = 0;
        int elapsedMs = 0;
        juce::String destination;
        juce::String summary;
        juce::String detail;
        juce::String recoveryHint;
    };

    /** Result of Test model & tools (explicit isolated synthetic generation + mock tool round trip). */
    struct ModelToolProbeResult
    {
        VerificationStatus status = VerificationStatus::failed;
        bool generationOk = false;
        bool streamingOk = false;
        bool toolsOk = false;
        int httpStatus = 0;
        int elapsedMs = 0;
        int promptTokens = 0;
        juce::String summary;
        juce::String detail;
        juce::String recoveryHint;
    };

    /** Allowlisted diagnostic record for Copy diagnostics (NEVER includes secrets, hosts, paths or song data). */
    struct DiagnosticsInfo
    {
        juce::String appVersion;
        ProviderKind provider = ProviderKind::anthropic;
        juce::String operation;      ///< "validate", "refresh_models", "test_connection", "test_model_tools"
        int httpStatus = 0;
        CatalogErrorKind errorKind = CatalogErrorKind::none;
        int elapsedMs = 0;
        juce::String modelStatus;    ///< "listed", "manual_not_listed", "empty"
        bool tlsVerified = true;
    };

    [[nodiscard]] juce::String formatSafeDiagnostics (const DiagnosticsInfo&);

    /** Pluggable HTTP transport for metadata discovery and connection tests (mockable in CI). */
    struct HttpRequest
    {
        juce::String method = "GET";
        juce::String url;
        juce::String extraHeaders;
        juce::String body;
        int timeoutMs = 15000;
        int maxBytes = 4 * 1024 * 1024;
        bool hasCredentials = false;
    };

    struct HttpResponse
    {
        int status = 0;
        juce::String contentType;
        juce::String retryAfter;
        juce::String finalUrl;
        juce::String body;
        juce::String transportError;
        bool tlsFailure = false;
        bool timedOut = false;
        bool cancelled = false;
        bool redirectBlocked = false;
        int elapsedMs = 0;
    };

    class HttpTransport
    {
    public:
        virtual ~HttpTransport() = default;
        virtual HttpResponse send (const HttpRequest&, const std::atomic<bool>& cancel) = 0;
    };

    /** Unified provider operations shared by UI, tests and live Co-Producer execution (ADR-0168). */
    class ConnectionService
    {
    public:
        static constexpr int defaultMaxPages = 20;

        /** Extracts `scheme://host[:port]` (lowercased, no userinfo/path/query) for origin binding. */
        [[nodiscard]] static juce::String originOf (const juce::String& url);
        /** Human-safe destination label (scheme + host + path, never credentials or query strings). */
        [[nodiscard]] static juce::String sanitizedDestination (const ConnectionProfile&);
        /** True when the effective destination is not loopback. */
        [[nodiscard]] static bool isRemoteDestination (const ConnectionProfile&);
        /** True when a custom server has a stored credential bound to a different origin. */
        [[nodiscard]] static bool originChangedRequiresReauth (const ConnectionProfile&, const juce::String& resolvedSecret);
        /** Detects pasted full endpoints across Claude, Gemini and OpenAI-compatible URLs. */
        [[nodiscard]] static juce::String detectPastedEndpoint (ProviderKind, const juce::String& rawUrl);
        /** Normalizes a model ID for display/comparison (Gemini strips single leading models/). */
        [[nodiscard]] static juce::String normalizedModelId (ProviderKind, const juce::String& rawModelId);
        /** Validates a model ID for `provider` (no hardcoded catalog membership check!). */
        [[nodiscard]] static juce::String validateModelId (ProviderKind, const juce::String& rawModelId);

        /** Local-only draft validation (no network calls). */
        [[nodiscard]] static ValidationResult validateDraft (const ConnectionProfile&,
                                                             const juce::String& resolvedSecret,
                                                             bool allowLoopbackCloudForTests = false);

        /** Authenticated paginated model listing with strict schema validation. */
        [[nodiscard]] static ModelCatalogResult refreshModels (const ConnectionProfile&,
                                                               const juce::String& resolvedSecret,
                                                               const std::atomic<bool>& cancel,
                                                               HttpTransport* transport = nullptr,
                                                               int maxPages = defaultMaxPages,
                                                               bool allowLoopbackCloudForTests = false);

        /** Least-expensive authenticated metadata check (separates reachability from key proof). */
        [[nodiscard]] static ConnectionTestResult testConnection (const ConnectionProfile&,
                                                                  const juce::String& resolvedSecret,
                                                                  const std::atomic<bool>& cancel,
                                                                  HttpTransport* transport = nullptr,
                                                                  bool allowLoopbackCloudForTests = false);

        /** Explicit synthetic-only generation + mock tool round trip through the real ModelClient.
            NEVER touches song tools, project metadata, audio, or conversation history. */
        [[nodiscard]] static ModelToolProbeResult testModelAndTools (const ConnectionProfile&,
                                                                     const juce::String& resolvedSecret,
                                                                     const std::atomic<bool>& cancel,
                                                                     bool allowLoopbackCloudForTests = false);

        /** Builds the live ModelClient for `profile` using its exact modelId and options. */
        [[nodiscard]] static std::unique_ptr<ModelClient> createClient (const ConnectionProfile&,
                                                                        const juce::String& resolvedSecret,
                                                                        bool allowLoopbackCloudForTests = false);

        /** Default JUCE HTTP transport (enforces bounded timeout, payload cap and same-origin redirects). */
        [[nodiscard]] static std::unique_ptr<HttpTransport> makeDefaultTransport();
    };
}
