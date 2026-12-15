#pragma once

#include "SongTools.h"

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace ms::assistant
{
    /** A provider-neutral chat transcript. Providers translate it to their wire format. */
    struct Block
    {
        enum class Type { text, toolUse, toolResult, opaque };

        Type type = Type::text;
        juce::String text;       ///< text, or tool result content
        juce::String toolId;     ///< toolUse id, or the id a toolResult answers
        juce::String toolName;   ///< toolUse, and optionally toolResult (used by Gemini functionResponse)
        juce::var input;         ///< toolUse only
        bool isError = false;    ///< toolResult only
        juce::var raw;           ///< opaque or provider-echoed block (thinking, thoughtSignature, fallback marker...)

        static Block makeText (juce::String t) { Block b; b.text = std::move (t); return b; }
        static Block makeToolResult (juce::String id, juce::String content, bool error, juce::String name = {})
        {
            Block b;
            b.type = Type::toolResult;
            b.toolId = std::move (id);
            b.toolName = std::move (name);
            b.text = std::move (content);
            b.isError = error;
            return b;
        }
    };

    struct Message
    {
        enum class Role { user, assistant };
        Role role = Role::user;
        std::vector<Block> content;
    };

    struct ModelRequest
    {
        juce::String system;
        std::vector<Message> messages;
        const std::vector<ToolSpec>* tools = nullptr;
        /** Optional: called (on the calling thread) with each piece of reply text as it arrives,
            with the index of the content block it belongs to. Providers that cannot stream
            simply never call it. */
        std::function<void (int block, const juce::String& text)> onTextDelta;
    };

    struct ModelResponse
    {
        std::vector<Block> content;
        bool wantsTools = false;   ///< the model stopped to call tools
        bool truncated = false;    ///< the model ran out of output tokens mid-reply
        juce::String error;        ///< transport or API error, shown to the user
    };

    /** A credential or other user text made safe for one HTTP header line: trimmed, with every
        control character (CR and LF included) removed, so it cannot start a header of its own. */
    inline juce::String headerValue (const juce::String& text)
    {
        juce::String out;
        for (const auto c : text.trim())
            if (c >= 0x20 && c != 0x7f)
                out += c;
        return out;
    }

    /** A language model that can call tools. Implementations may block (network);
        AssistantSession calls them off the message thread. */
    class ModelClient
    {
    public:
        virtual ~ModelClient() = default;
        [[nodiscard]] virtual juce::String displayName() const = 0;
        virtual ModelResponse complete (const ModelRequest&, const std::atomic<bool>& cancel) = 0;
        /** Advice about the model's setup from the last complete() that does not stop the
            request (a local model's context is too small), or empty. */
        [[nodiscard]] virtual juce::String notice() const { return {}; }
    };

    /** What the session reports while it works. */
    struct Activity
    {
        /** assistantTextDelta: a piece of a reply still being written (`block` says which).
            assistantText: a finished reply block (replaces what streamed for it).
            toolCall: a tool about to run, as "name {input}" (for the tool details view).
            notice: advice about the model setup that does not stop the request. */
        enum class Kind { assistantText, assistantTextDelta, toolCall, toolDone, toolFailed, error, finished, notice };
        Kind kind = Kind::assistantText;
        juce::String text;
        int block = 0;
    };

    /** Runs the request -> tool calls -> results loop. The song is only touched through
        executeTool, so the caller decides which thread edits the project. */
    class Conversation
    {
    public:
        using ToolExecutor = std::function<ToolResult (const juce::String& name, const juce::var& input)>;
        using ActivityCallback = std::function<void (const Activity&)>;

        static constexpr int defaultMaxModelCalls = 24;

        explicit Conversation (juce::String systemPrompt);

        /** Sends one user request and loops until the model stops calling tools, the step
            budget runs out, the model errors or cancel is set. Returns the number of edits made. */
        int send (ModelClient&, const juce::String& userText, const ToolExecutor&, const ActivityCallback&,
                  const std::atomic<bool>& cancel, int maxModelCalls = defaultMaxModelCalls);

        /** History is append-only (providers may validate replayed reasoning against it), so a
            long chat is never trimmed: once it passes this size the next request starts afresh. */
        static constexpr size_t maxHistoryMessages = 160;

        void clear() { messages.clear(); }

        /** Starts from an earlier chat's plain text (user requests and final replies, in turn
            order). Tool calls are not replayed: the model re-reads the song when it needs to. */
        void restore (const std::vector<std::pair<bool, juce::String>>& userAndReplies);
        [[nodiscard]] const std::vector<Message>& transcript() const noexcept { return messages; }

        /** The default instructions for the song assistant. */
        [[nodiscard]] static juce::String defaultSystemPrompt();

    private:
        juce::String system;
        std::vector<Message> messages;

        void dropTrailingIncompleteTurn();
    };
}
