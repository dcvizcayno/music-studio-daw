#pragma once

#include "Conversation.h"

namespace ms::assistant
{
    /** Settings for the Google Gemini provider (ADR-0166). The key belongs to the user and is
        only ever sent to generativelanguage.googleapis.com in the x-goog-api-key header. */
    struct GeminiSettings
    {
        juce::String apiKey;
        juce::String model = "gemini-4-neon";
        juce::String thinkingLevel = "medium";   ///< empty = Provider default, or low, medium, high, xhigh
        juce::String baseUrl = "https://generativelanguage.googleapis.com/v1beta/models";
        int maxOutputTokensOverride = 0;         ///< 0 = Provider default (GeminiClient::maxOutputTokens)
        int timeoutMs = 120000;
        bool allowLoopbackHttpForTests = false;

        [[nodiscard]] static juce::StringArray models() { return { "gemini-4-neon", "gemini-4-carbon", "gemini-4-hydrogen" }; }
        [[nodiscard]] static juce::StringArray thinkingLevels() { return { "low", "medium", "high", "xhigh" }; }

        /** Normalizes a Gemini model ID (strips at most one leading "models/" prefix) or returns
            empty if the ID is invalid. Never alters the destination host or path. */
        [[nodiscard]] static juce::String normalizedModelId (const juce::String& raw);
        [[nodiscard]] static juce::String validateModelId (const juce::String& raw);

        /** The streaming SSE endpoint: `{baseUrl}/{normalizedModel}:streamGenerateContent?alt=sse`. */
        [[nodiscard]] juce::String streamUrl() const;
        /** The Models list endpoint: `{baseUrl}` (e.g. `.../v1beta/models`). */
        [[nodiscard]] juce::String modelsUrl() const;
    };

    /** Google Gemini (Gemini 4 Neon, Carbon, Hydrogen) through the REST API with SSE streaming
        and multi-turn tool calling (ADR-0166). Preserves thoughtSignature tokens on model parts
        verbatim so multi-turn reasoning stays valid. Runs synchronously; call off the UI thread. */
    class GeminiClient final : public ModelClient
    {
    public:
        static constexpr int maxOutputTokens = 16384;

        explicit GeminiClient (GeminiSettings);

        [[nodiscard]] juce::String displayName() const override;
        ModelResponse complete (const ModelRequest&, const std::atomic<bool>& cancel) override;

        // Exposed for tests: no network involved.
        [[nodiscard]] static juce::String buildRequestBody (const ModelRequest&, const GeminiSettings&);
        [[nodiscard]] static ModelResponse parseResponse (int httpStatus, const juce::String& body);

        /** Reads a streamed Gemini SSE reply (or a single JSON reply) piece by piece: reports
            text as it arrives and preserves every part's raw wire object (including
            thoughtSignature) so it can be echoed back unchanged. */
        class StreamParser
        {
        public:
            explicit StreamParser (std::function<void (int, const juce::String&)> onText = {}) : onTextDelta (std::move (onText)) {}

            /** Any slice of the HTTP body; SSE events may be split anywhere. */
            void feed (const juce::String& bytes);
            /** The reply so far (call after the stream ends). */
            [[nodiscard]] ModelResponse finish();

        private:
            void handleLine (const juce::String& line);
            void handleEvent (const juce::var& event);
            void handlePart (const juce::var& part);

            std::function<void (int, const juce::String&)> onTextDelta;
            juce::String pending, data, whole;
            std::vector<Block> blocks;
            juce::String finishReason, error;
            bool sawCandidate = false;
            bool sawData = false;
            int callCounter = 0;
        };

    private:
        GeminiSettings settings;
    };
}
