#pragma once

#include "../DawProjectExchange.h"
#include "ViewUtils.h"

#include <atomic>
#include <functional>
#include <memory>

namespace ms::app
{
    /** Exports a .dawproject file on a background thread, from a copy of the song, and shows how
        far it is: file name, what it is doing, a bar with the percentage, and Cancel (ADR-0228).
        Closing the window cancels too. The window closes itself when the work ends. */
    class DawProjectExportDialog final : public juce::Component, private juce::Timer
    {
    public:
        struct Outcome
        {
            juce::File file;
            core::Result result = core::Result::success();
            dawproject::CompatibilityReport report;
        };

        DawProjectExportDialog (Studio&, const juce::File& target, std::function<void (const Outcome&)> onFinished);
        ~DawProjectExportDialog() override;

        /** Takes the copy of the song and starts the work. */
        void start (bool renderFallbacks);
        /** What the window shows: 0..1 and the current step. */
        void showProgress (float progress, const juce::String& stage);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;

        /** Opens the window and starts. `onFinished` runs on the message thread when the export
            succeeded, failed or was cancelled with the button, not when the window was closed. */
        static void show (Studio&, const juce::File& target, bool renderFallbacks, std::function<void (const Outcome&)> onFinished);

        static constexpr int width = 480, height = 176;

    private:
        struct Job
        {
            std::atomic<float> progress { 0.0f };
            std::atomic<bool> cancel { false }, done { false };
            juce::CriticalSection stageLock;
            juce::String stage;
            model::Project song;
            dawproject::ExportOptions options;
            Outcome outcome;
            Studio::ScopedRenderJob renderGuard;
        };

        void timerCallback() override;
        void cancel();

        Studio& studio;
        juce::File target;
        std::function<void (const Outcome&)> finished;
        std::shared_ptr<Job> job;
        juce::Label fileLabel, stageLabel, percentLabel, noteLabel;
        double barValue = 0.0;
        juce::ProgressBar bar { barValue };
        juce::TextButton cancelButton { "Cancel" };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DawProjectExportDialog)
    };
}
