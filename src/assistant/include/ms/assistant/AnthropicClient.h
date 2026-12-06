#pragma once

#include "Conversation.h"

namespace ms::assistant
{
    /** Settings for the Claude provider. The key belongs to the user and is only ever sent
        to api.anthropic.com in the x-api-key header. */
    struct AnthropicSettings
    {
        juce::String apiKey;
        juce::String model = "claude-opus-5-5";
        juce::String effort = "medium";   ///< low, medium or high
        juce::String endpoint = "https://api.anthropic.com/v1/messages";

        [[nodiscard]] static juce::StringArray models() { return { "claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5" }; }
        [[nodiscard]] static juce::StringArray efforts() { return { "low", "medium", "high" }; }
    };

    /** Claude through the Messages API (raw HTTPS: there is no official C++ SDK).
        Runs the request synchronously; call it off the message thread. */
    class AnthropicClient final : public ModelClient
    {
    public:
        static constexpr const char* apiVersion = "2026-10-21";
        static constexpr const char* fallbackBeta = "server-side-fallback-2026-07-01";
        static constexpr int maxOutputTokens = 16000;

        explicit AnthropicClient (AnthropicSettings);

        [[nodiscard]] juce::String displayName() const override;
        ModelResponse complete (const ModelRequest&, const std::atomic<bool>& cancel) override;

        // Exposed for tests: no network involved.
        [[nodiscard]] static bool usesServerFallback (const juce::String& model);
        [[nodiscard]] static juce::String buildRequestBody (const ModelRequest&, const AnthropicSettings&);
        [[nodiscard]] static ModelResponse parseResponse (int httpStatus, const juce::String& body);

    private:
        AnthropicSettings settings;
    };
}
