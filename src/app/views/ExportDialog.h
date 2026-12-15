#pragma once

#include "../Export.h"
#include "ViewUtils.h"

#include <atomic>
#include <memory>
#include <optional>
#include <utility>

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
        /** `selection`: the arrangement's time selection in beats, if there is one. */
        ExportDialog (Studio&, juce::PropertiesFile* settings, std::optional<std::pair<double, double>> selection = {});
        ~ExportDialog() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Opens the dialog as a modal-free window. */
        static void show (Studio&, juce::PropertiesFile* settings, std::optional<std::pair<double, double>> selection = {});

    private:
        struct Job
        {
            std::atomic<float> progress { 0.0f };
            std::atomic<bool> cancel { false }, done { false };
            ExportResult result;
            juce::File target;
            ExportOptions options;
            model::Project song;
            Studio::ScopedRenderJob renderGuard;
        };

        void timerCallback() override;
        void refreshEnabled();
        void chooseFileAndStart();
        void start (const juce::File&, bool allowUnverifiedWrite = false);
        void saveUnverifiedCopy();
        void openSongInfo();
        void updateMetadataDetailsVisibility();
        void saveChoices();
        [[nodiscard]] ExportOptions currentOptions() const;
        [[nodiscard]] ExportFormat format() const;
        [[nodiscard]] const ReleaseTarget& target() const;

        Studio& studio;
        juce::PropertiesFile* settings;
        juce::File lame;

        std::optional<std::pair<double, double>> selection;
        juce::Label formatLabel, depthLabel, rateLabel, rangeLabel, tailLabel, normalizeLabel, targetLabel, stemsLabel, namesLabel;
        juce::ComboBox formatBox, depthBox, rateBox, rangeBox, tailBox, tailLengthBox, normalizeBox, targetBox, stemsBox;
        juce::TextEditor namesEditor;
        juce::ToggleButton ditherToggle { "Dither (recommended for 16 and 24-bit)" };
        juce::ToggleButton masterMixToggle { "Master effects on the mix" };
        juce::ToggleButton masterStemsToggle { "Master effects on the stems" };
        ui::IconButton exportButton { "Export", ui::icons::exportAudio() };
        ui::IconButton cancelButton { "Cancel", ui::icons::stop() };
        ui::IconButton revealButton { "Show file", ui::icons::folder() };
        juce::TextButton editSongInfoButton { "Edit Song Info..." };
        juce::TextButton metadataDetailsButton { "Metadata details" };
        juce::TextButton saveUnverifiedButton { "Save unverified copy..." };
        juce::TextEditor metadataDetailsEditor;
        double progressValue = 0.0;
        juce::ProgressBar progressBar { progressValue };

        std::shared_ptr<Job> job;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::StringArray reportLines, findings;
        bool lastOk = true;
        bool lastMetadataVerificationFailed = false;
        bool showMetadataDetails = false;
        juce::File lastFile;
        juce::File lastFailedTarget;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExportDialog)
    };
}
