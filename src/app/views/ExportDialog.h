#pragma once

#include "../Export.h"
#include "ViewUtils.h"

#include <atomic>
#include <memory>

namespace ms::app
{
    /** Export: format (WAV, FLAC, OGG, MP3 through LAME), bit depth, sample rate, range,
        dither, stems and normalizing, then the Release Check: loudness, true peak and clipping
        against a delivery target, in plain words. The render runs on a background thread
        from a copy of the song, so the app stays usable; closing the dialog cancels it.
        Choices are remembered in the app settings. */
    class ExportDialog final : public juce::Component, private juce::Timer
    {
    public:
        ExportDialog (Studio&, juce::PropertiesFile* settings);
        ~ExportDialog() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Opens the dialog as a modal-free window. */
        static void show (Studio&, juce::PropertiesFile* settings);

    private:
        struct Job
        {
            std::atomic<float> progress { 0.0f };
            std::atomic<bool> cancel { false }, done { false };
            ExportResult result;
            juce::File target;
            ExportOptions options;
            model::Project song;
        };

        void timerCallback() override;
        void refreshEnabled();
        void chooseFileAndStart();
        void start (const juce::File&);
        void saveChoices();
        [[nodiscard]] ExportOptions currentOptions() const;
        [[nodiscard]] ExportFormat format() const;
        [[nodiscard]] const ReleaseTarget& target() const;

        Studio& studio;
        juce::PropertiesFile* settings;
        juce::File lame;

        juce::Label formatLabel, depthLabel, rateLabel, rangeLabel, normalizeLabel, targetLabel;
        juce::ComboBox formatBox, depthBox, rateBox, rangeBox, normalizeBox, targetBox;
        juce::ToggleButton ditherToggle { "Dither (recommended for 16 and 24-bit)" };
        juce::ToggleButton stemsToggle { "Also export each track as a stem" };
        ui::IconButton exportButton { "Export", ui::icons::exportAudio() };
        ui::IconButton cancelButton { "Cancel", ui::icons::stop() };
        ui::IconButton revealButton { "Show file", ui::icons::folder() };
        double progressValue = 0.0;
        juce::ProgressBar progressBar { progressValue };

        std::shared_ptr<Job> job;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::StringArray reportLines, findings;
        bool lastOk = true;
        juce::File lastFile;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExportDialog)
    };
}
