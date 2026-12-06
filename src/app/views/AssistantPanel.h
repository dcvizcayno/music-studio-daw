#pragma once

#include "ViewUtils.h"

#include <ms/assistant/AnthropicClient.h>

namespace ms::app
{
    /** Where the assistant's settings live: a file in the user's app-data folder, readable
        only by the user on macOS and Linux. The ANTHROPIC_API_KEY environment variable is
        used when no key has been saved. */
    class AssistantSettingsStore
    {
    public:
        AssistantSettingsStore();

        [[nodiscard]] assistant::AnthropicSettings load() const;
        void save (const assistant::AnthropicSettings&);
        [[nodiscard]] bool keyFromEnvironment() const;
        [[nodiscard]] juce::File file() const;

    private:
        std::unique_ptr<juce::PropertiesFile> props;
    };

    /** The co-producer: a chat panel that edits the song through the assistant's tools.
        Each request is one undo step. Nothing leaves the computer until the user has added
        their own API key and sends a request; what is sent is the song's structure (names,
        notes, steps, mixer settings), never audio. */
    class AssistantPanel final : public juce::Component,
                                 private juce::Timer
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

        /** Opens the settings dialog (API key, model, effort). */
        void showSettings();

        /** For screenshots and tests: put entries in the log without a model. */
        void addDemoEntry (int kind, const juce::String& text);
        /** For screenshots: show the connected layout even without a saved key. */
        void setDemoReady (bool);

    private:
        class Log;
        class Worker;
        class Composer;

        void timerCallback() override;
        void refreshState();
        [[nodiscard]] bool ready() const;
        void finished (int edits);

        Studio& studio;
        AssistantSettingsStore store;

        ui::IconButton newChatButton { "New chat (forget this conversation)", ui::icons::plus() };
        ui::IconButton settingsButton { "Assistant settings: API key, model, depth", ui::icons::gear() };
        std::unique_ptr<Log> log;
        juce::Viewport viewport;
        std::unique_ptr<Composer> composer;
        juce::TextButton connectButton { "Add API key" };
        juce::OwnedArray<juce::TextButton> suggestions;

        std::unique_ptr<assistant::Conversation> conversation;
        std::unique_ptr<Worker> worker;
        bool checkpointTaken = false;
        bool demoReady = false;
        int spinnerPhase = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantPanel)
    };
}
