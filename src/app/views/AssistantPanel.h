#pragma once

#include "ViewUtils.h"

#include <ms/assistant/AnthropicClient.h>
#include <ms/assistant/GeminiClient.h>
#include <ms/assistant/LocalModelClient.h>

#include <map>
#include <vector>

namespace ms::app
{
    /** Which model the co-producer runs on, and the settings for each (ADR-0055, ADR-0166). Claude
        stays the default; Gemini or a local model can be chosen in the settings dialog. */
    struct AssistantSettings
    {
        enum class Provider { claude, gemini, local };

        Provider provider = Provider::claude;
        assistant::AnthropicSettings claude;
        assistant::GeminiSettings gemini;
        assistant::LocalModelSettings local;

        /** Ready to send: Claude/Gemini has a key, or a local model has a server and a model name. */
        [[nodiscard]] bool ready() const;
        [[nodiscard]] std::unique_ptr<assistant::ModelClient> makeClient() const;
        /** The caption under the prompt box: model, and where the song's structure goes. */
        [[nodiscard]] juce::String caption() const;
    };

    /** Where the assistant's settings live: a file in the user's app-data folder, readable
        only by the user on macOS and Linux. The ANTHROPIC_API_KEY environment variable is
        used when no key has been saved. */
    class AssistantSettingsStore
    {
    public:
        AssistantSettingsStore();

        [[nodiscard]] AssistantSettings load() const;
        void save (const AssistantSettings&);
        [[nodiscard]] bool keyFromEnvironment() const;
        [[nodiscard]] bool geminiKeyFromEnvironment() const;
        [[nodiscard]] juce::File file() const;

        /** Panel options: "showToolDetails" (off) and "confirmRemovals" (on). */
        [[nodiscard]] bool option (const juce::String& key, bool fallback) const;
        void setOption (const juce::String& key, bool value);

    private:
        std::unique_ptr<juce::PropertiesFile> props;
    };

    /** The co-producer: a chat panel that edits the song through the assistant's tools.
        Each request is one undo step. Nothing leaves the computer until the user has added
        their own API key and sends a request (or, with a local model, nothing leaves it at
        all); what is sent is the song's structure (names, notes, steps, mixer settings), never
        audio. */
    class AssistantPanel final : public juce::Component,
                                 private juce::Timer,
                                 private Studio::Listener
    {
    public:
        explicit AssistantPanel (Studio&);
        ~AssistantPanel() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;

        /** Ctrl+Shift+Space: put the cursor in the prompt box. */
        void focusPrompt();
        void send (const juce::String& text);
        void stop();
        [[nodiscard]] bool isBusy() const noexcept;

        /** Opens the settings dialog (Claude or a local model, and their options). */
        void showSettings();
        /** For screenshots: the settings dialog showing Claude's or the local model's fields. */
        [[nodiscard]] juce::Image settingsSnapshot (bool local);

        /** For screenshots and tests: put entries in the log without a model. */
        void addDemoEntry (int kind, const juce::String& text);
        /** For screenshots: show the connected layout even without a saved key. */
        void setDemoReady (bool);

        /** Opens the menu of this song's earlier chats. */
        void showHistory();
        /** Starts a new chat; the current one stays in the song's history. */
        void newChat();
        /** Opens chat `index` of the song's history in the panel. */
        void openChat (int index);
        /** The chat in the panel as Markdown (requests, replies, changes; tool calls when shown). */
        [[nodiscard]] juce::String chatAsMarkdown() const;
        /** Shows or hides the tool calls behind each change. */
        void setShowDetails (bool);
        [[nodiscard]] int activeChatIndex() const noexcept { return activeChat; }

    private:
        class Log;
        class Worker;
        class Composer;
        class Host;

        void timerCallback() override;
        void projectChanged() override;
        void refreshState();
        [[nodiscard]] bool ready() const;
        void finished (int edits);
        void report (const assistant::Activity&);
        void scrollToEnd();
        /** Writes the chat in the panel into the song's chat history. */
        void storeChat();
        /** The song changed under the panel (new, open, recover): show its latest chat. */
        void loadSongChats();

        /** After a local-model error: when the chosen model is not on the server, offers the
            models it has ("Use llama3.2", which retries the request) or the download command. */
        void offerInstalledModels();
        void clearModelFixes();

        Studio& studio;
        AssistantSettingsStore store;

        ui::IconButton historyButton { "Earlier chats for this song", ui::icons::history() };
        ui::IconButton detailsButton { "Show the tool calls behind each change", ui::icons::details() };
        ui::IconButton newChatButton { "New chat (the current one stays in this song's history)", ui::icons::plus() };
        ui::IconButton settingsButton { "Co-producer settings: Claude, Gemini or a local model", ui::icons::gear() };
        std::unique_ptr<Log> log;
        juce::Viewport viewport;
        std::unique_ptr<Composer> composer;
        juce::TextButton connectButton { "Set up the co-producer" };
        juce::OwnedArray<juce::TextButton> suggestions;
        juce::OwnedArray<juce::TextButton> modelFixes;   // shown above the prompt after a missing-model error
        juce::String lastRequest;                         // the request a model fix sends again

        std::unique_ptr<assistant::Conversation> conversation;
        std::unique_ptr<Worker> worker;
        std::unique_ptr<Host> host;
        std::vector<assistant::MixStage> mixStages;   // co-producer mix stages for the open song
        bool checkpointTaken = false;
        int activeChat = -1;            // index in the song's chat history, -1 until stored
        int loadedGeneration = -1;      // the song the panel shows chats for
        int requestGeneration = -1;     // the song the running request edits
        std::map<int, size_t> streaming;   // reply block -> log entry still being written
        std::unique_ptr<juce::FileChooser> chooser;
        bool demoReady = false;
        int spinnerPhase = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantPanel)
    };
}
