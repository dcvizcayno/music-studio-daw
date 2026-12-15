#pragma once

#include "Conversation.h"

#include <cmath>

namespace ms::assistant
{
    /** Settings for a model served on the user's own computer through the OpenAI-compatible
        chat completions API that Ollama, LM Studio and llama.cpp's server all offer (ADR-0055).
        Nothing is sent anywhere but `baseUrl`, and by default only a server on this computer
        (localhost, 127.0.0.1, ::1) is accepted. */
    struct LocalModelSettings
    {
        juce::String baseUrl = "http://localhost:11434/v1";   ///< up to and including /v1
        juce::String model = "qwen3.5:9b";
        juce::String apiKey;          ///< optional: most local servers ignore it
        bool allowRemote = false;     ///< accept a server on another computer (off by default)
        int maxOutputTokensOverride = 0;   ///< 0 = Provider default
        int timeoutMs = 0;                 ///< 0 = default (10 min for CPU inference)

        /** A server the settings dialog can pick with one click. */
        struct Preset
        {
            const char* name;
            const char* baseUrl;
            const char* exampleModel;
        };
        [[nodiscard]] static const std::vector<Preset>& presets();

        /** The URL requests go to: baseUrl + "/chat/completions" (appended exactly once). */
        [[nodiscard]] juce::String chatUrl() const;
        /** The URL the model list comes from: baseUrl + "/models" (appended exactly once). */
        [[nodiscard]] juce::String modelsUrl() const;
        /** If the user pasted a full endpoint (such as .../chat/completions or .../models),
            returns the suggested normalized API base URL for confirmation; empty otherwise. */
        [[nodiscard]] static juce::String detectPastedEndpoint (const juce::String& rawBaseUrl);
        /** Validates a manual model ID (non-empty, no control characters). */
        [[nodiscard]] static juce::String validateModelId (const juce::String& modelId);

        /** Empty when `baseUrl` may be used, otherwise why not (worded for the user). */
        [[nodiscard]] juce::String checkUrl() const;
        /** True for localhost, 127.x.x.x and ::1, the only hosts allowed by default. */
        [[nodiscard]] static bool isLoopbackHost (const juce::String& host);
    };

    /** A local model through `POST {baseUrl}/chat/completions` with tools and streaming.
        Small models do not always follow the tool-calling format, so the reply is read
        forgivingly: tool calls written as text (`<tool_call>{...}</tool_call>`, or a bare JSON
        call to a known tool) are recovered, reasoning is never shown, and arguments that are
        not JSON come back to the model as a tool error it can correct.
        Runs the request synchronously; call it off the message thread. Setting `cancel`
        aborts even a request still waiting for its first word. */
    class LocalModelClient final : public ModelClient
    {
    public:
        explicit LocalModelClient (LocalModelSettings);

        [[nodiscard]] juce::String displayName() const override;
        ModelResponse complete (const ModelRequest&, const std::atomic<bool>& cancel) override;
        [[nodiscard]] juce::String notice() const override { return lastNotice; }

        /** Lists the models the server offers (GET /models). Returns an error message, or
            empty on success. Blocks for at most `timeoutMs`. */
        static juce::String listModels (const LocalModelSettings&, juce::StringArray& models, int timeoutMs = 4000);

        // Exposed for tests: no network involved.
        [[nodiscard]] static juce::String buildRequestBody (const ModelRequest&, const LocalModelSettings&);
        [[nodiscard]] static juce::String friendlyHttpError (int status, const juce::String& body, const LocalModelSettings&);

        /** Pulls tool calls a model wrote as text out of `text` (Hermes-style <tool_call> tags,
            or the whole reply being one JSON call to a tool in `tools`). What is left of the
            text stays in `text`. */
        [[nodiscard]] static std::vector<Block> recoverTextToolCalls (juce::String& text, const std::vector<ToolSpec>* tools);
        /** Removes <think>...</think> sections some servers leave in the reply. */
        [[nodiscard]] static juce::String stripReasoning (const juce::String& text);
        /** Arguments as the model wrote them: JSON, JSON in a code fence, or JSON with trailing
            chatter. Returns a void var when nothing readable is there. */
        [[nodiscard]] static juce::var parseArguments (const juce::String& text);

        /** Reads a streamed chat completion (server-sent events) or, from a server that ignored
            "stream", one whole JSON reply. */
        class StreamParser
        {
        public:
            StreamParser (const std::vector<ToolSpec>* tools, std::function<void (int, const juce::String&)> onText = {});
            void feed (const juce::String& bytes);
            [[nodiscard]] ModelResponse finish();

            /** Prompt tokens the server reported (0 when it did not say). */
            [[nodiscard]] int promptTokens() const noexcept { return promptTokenCount; }

        private:
            struct PendingCall
            {
                juce::String id, name, arguments;
            };

            void handleLine (const juce::String& line);
            void handleChunk (const juce::var& chunk);
            void handleMessage (const juce::var& message);
            void showText (const juce::String& piece);

            const std::vector<ToolSpec>* tools;
            std::function<void (int, const juce::String&)> onTextDelta;
            juce::String pending, whole, content, finishReason, error;
            juce::String visible;   ///< streamed text not yet shown (may hold the start of a tag)
            bool hiding = false;    ///< inside <think> or <tool_call>
            juce::String hideUntil;
            std::vector<PendingCall> calls;
            bool sawData = false, sawDone = false;
            int promptTokenCount = 0;
        };

        /** Approximate prompt size of a request body in tokens (about 4 bytes each). */
        [[nodiscard]] static int estimateTokens (const juce::String& body) { return static_cast<int> (body.getNumBytesAsUTF8() / 4); }

        /** The hint shown when a request is larger than the context the server gave the model
            (Ollama quietly cuts a prompt to its context length, 4096 tokens by default on GPUs
            under 24 GB). Empty when it fits or the context is unknown. */
        [[nodiscard]] static juce::String contextNotice (int sentTokens, int contextLength);

        /** Ollama only: the context length it loaded `model` with (GET /api/ps), or 0. */
        [[nodiscard]] static int ollamaContextLength (const LocalModelSettings&);

        /** A model Ollama holds in memory, from GET /api/ps. */
        struct LoadedModel
        {
            juce::String name;
            juce::int64 bytes = 0;       ///< total memory the model takes
            juce::int64 gpuBytes = 0;    ///< of that, in GPU memory ("size_vram")
            int contextLength = 0;
            /** Share of the model in GPU memory, 0 to 100. */
            [[nodiscard]] int gpuPercent() const noexcept
            {
                return bytes > 0 ? static_cast<int> (std::llround (100.0 * static_cast<double> (gpuBytes) / static_cast<double> (bytes))) : 0;
            }
        };
        /** Reads the body of GET /api/ps. */
        [[nodiscard]] static std::vector<LoadedModel> parseLoadedModels (const juce::String& json);
        /** Ollama only: the models it has loaded now. Returns an error worded for the user, or
            empty on success (the list can still be empty: no model loaded). Blocks for at most
            about `timeoutMs`; call it off the message thread. */
        static juce::String ollamaLoadedModels (const LocalModelSettings&, std::vector<LoadedModel>& out, int timeoutMs = 3000);
        /** True when `baseUrl` points at Ollama's usual port. */
        [[nodiscard]] static bool isOllama (const LocalModelSettings& s) { return s.baseUrl.contains (":11434"); }

    private:
        LocalModelSettings settings;
        juce::String lastNotice;
    };
}
