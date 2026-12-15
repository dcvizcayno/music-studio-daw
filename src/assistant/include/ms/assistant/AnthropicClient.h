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
        juce::String effort = "medium";   ///< empty = Provider default, or low, medium, high
        juce::String endpoint = "https://api.anthropic.com/v1/messages";
        int maxOutputTokensOverride = 0;  ///< 0 = Provider default (AnthropicClient::maxOutputTokens)
        int timeoutMs = 120000;
        bool allowLoopbackHttpForTests = false;

        [[nodiscard]] static juce::StringArray models() { return { "claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5" }; }
        [[nodiscard]] static juce::StringArray efforts() { return { "low", "medium", "high" }; }
        [[nodiscard]] juce::String modelsUrl() const;
        [[nodiscard]] static juce::String validateModelId (const juce::String& modelId);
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
        [[nodiscard]] static bool supportsEffort (const juce::String& model);
        [[nodiscard]] static juce::String buildRequestBody (const ModelRequest&, const AnthropicSettings&);
        [[nodiscard]] static ModelResponse parseResponse (int httpStatus, const juce::String& body);

        /** Reads a streamed (server-sent events) reply piece by piece: reports text as it
            arrives and rebuilds every content block exactly, so it can be echoed back. */
        class StreamParser
        {
        public:
            explicit StreamParser (std::function<void (int, const juce::String&)> onText = {}) : onTextDelta (std::move (onText)) {}
            /** Any slice of the HTTP body; events may be split anywhere. */
            void feed (const juce::String& bytes);
            /** The reply so far (call after the stream ends). */
            [[nodiscard]] ModelResponse finish();

        private:
            void handleLine (const juce::String& line);
            void handleEvent (const juce::var& event);

            std::function<void (int, const juce::String&)> onTextDelta;
            juce::String pending, data;
            std::vector<juce::var> blocks;          ///< wire blocks being rebuilt, by index
            std::vector<juce::String> partialJson;  ///< tool input fragments, by index
            juce::String stopReason, error;
            bool sawStop = false;
        };

        /** After a mid-reply fallback, blocks before the last fallback marker that the model
            cannot take back (thinking, tool calls, unknown internal blocks) are dropped; text
            and the marker itself stay where they are. */
        static void applyFallbackBoundary (std::vector<Block>&);

    private:
        AnthropicSettings settings;
    };
}
