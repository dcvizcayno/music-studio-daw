#pragma once

#include "ViewUtils.h"
#include "../AssistantConnectionsStore.h"
#include "AiConnectionsDialog.h"

#include <ms/assistant/AiConnections.h>

#include <map>
#include <vector>

namespace ms::app
{
    /** The co-producer: a chat panel that edits the song through the assistant's tools.
        Each request is one undo step. Nothing leaves the computer until the user has added
        their own API key and sends a request (or, with a local model, nothing leaves it at
        all); what is sent is the song's structure (names, notes, steps, mixer settings), never
        audio. */
    class AssistantPanel final : public juce::Component,
                                 private juce::Timer,
                                 private Studio::Listener,
                                 private AssistantConnectionsStore::Listener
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

        /** Opens the shared AI Connections dialog (Claude, Gemini, Ollama, LM Studio, llama.cpp, OpenAI-compatible). */
        void showSettings();
        /** For screenshots: the shared AI Connections dialog showing Claude or a local model (zero secrets). */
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
        void aiConnectionsChanged() override;
        void refreshState();
        void updateProfileSwitcherButton();
        void showProfileSwitcher();
        [[nodiscard]] bool ready() const;
        [[nodiscard]] juce::String activeCaption() const;
        void finished (int edits);
        void report (const assistant::Activity&);
        void scrollToEnd();
        /** Writes the chat in the panel into the song's chat history. */
        void storeChat();
        /** The song changed under the panel (new, open, recover): show its latest chat. */
        void loadSongChats();

        /** After a model/connection error: offers explicit non-destructive recovery actions
            (Open AI Connections... or copy ollama pull command) without ever silently
            overwriting the chosen model or automatically replaying an edit. */
        void offerModelRecovery();
        void clearModelFixes();

        Studio& studio;
        mutable AssistantConnectionsStore store;

        ui::IconButton historyButton { "Earlier chats for this song", ui::icons::history() };
        ui::IconButton detailsButton { "Tool calls: show the tool calls behind each change", ui::icons::details() };
        ui::IconButton newChatButton { "New chat (the current one stays in this song's history)", ui::icons::plus() };
        ui::IconButton settingsButton { "AI Connections: manage profiles, models and tests", ui::icons::gear() };
        juce::TextButton profileSwitcherButton { "Not connected" };
        std::unique_ptr<Log> log;
        juce::Viewport viewport;
        std::unique_ptr<Composer> composer;
        juce::TextButton connectButton { "Set up AI connections" };
        juce::OwnedArray<juce::TextButton> suggestions;
        juce::OwnedArray<juce::TextButton> modelFixes;

        std::unique_ptr<assistant::Conversation> conversation;
        std::unique_ptr<Worker> worker;
        std::unique_ptr<Host> host;
        std::vector<assistant::MixStage> mixStages;   // co-producer mix stages for the open song
        juce::String lastActiveProfileId;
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
