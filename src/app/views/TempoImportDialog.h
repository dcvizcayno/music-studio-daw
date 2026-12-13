#pragma once

#include "ViewUtils.h"

#include <ms/dsp/TempoDetect.h>
#include <ms/model/Groove.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Tempo of an imported audio clip (ADR-0089). After an import the clip's tempo is detected
        on a background thread; when it is off the song tempo the dialog offers to fit the clip
        to the song (tempo match, pitch kept), change the song to the clip's tempo, or leave it.
        The detected value can be halved, doubled or replaced by tapping. An app setting decides
        what every import does: ask (default), fit without asking, or nothing. */
    class TempoImportDialog final : public juce::Component
    {
    public:
        /** What imports do; saved as "importTempo" in the app settings. */
        enum class OnImport { ask, fit, nothing };

        TempoImportDialog (Studio&, model::Id clip, dsp::tempo::Estimate);
        ~TempoImportDialog() override;

        /** The app settings that hold "importTempo" (set once by the main window). */
        static void setSettings (juce::PropertiesFile*);
        [[nodiscard]] static OnImport onImport();

        /** Detects the clip's tempo in the background, then acts on the setting. `force` (the
            clip menu's Detect tempo) always shows the dialog when a tempo is found, and says so
            when none is. A dialog already open queues the next clip. */
        static void detectAndOffer (Studio&, model::Id clip, std::shared_ptr<const engine::AudioAsset>, bool force = false);
        /** Opens the dialog for an estimate already known (screenshots, tests). */
        static void show (Studio&, model::Id clip, dsp::tempo::Estimate);

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

        [[nodiscard]] double clipTempo() const noexcept { return bpm; }
        void setClipTempo (double);
        core::Result choose (Studio::ImportTempo);

    private:
        void tap();
        void refreshLabels();
        void close();

        Studio& studio;
        model::Id clipId;
        dsp::tempo::Estimate estimate;
        double bpm = 0.0;
        bool tapped = false;
        bool shownInWindow = false;
        model::groove::TapTempo tapper;
        double lastTap = 0.0;

        ui::IconButton halfButton { "Half", ui::icons::minus() };
        ui::IconButton doubleButton { "Double", ui::icons::plus() };
        ui::IconButton tapButton { "Tap", ui::icons::metronome() };
        ui::IconButton fitButton { "Fit", ui::icons::wave() };
        ui::IconButton adoptButton { "Adopt", ui::icons::metronome() };
        ui::IconButton leaveButton { "Leave", ui::icons::stop() };
        juce::ComboBox everyImport;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TempoImportDialog)
    };
}
