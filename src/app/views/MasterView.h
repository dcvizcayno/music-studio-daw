#pragma once

#include "LiveLoudnessCard.h"
#include "MrTranslatePanel.h"
#include "ViewUtils.h"

#include <ms/model/Mastering.h>

#include <atomic>
#include <memory>

namespace ms::app
{
    /** The Master tab (ADR-0078): the seven mastering steps as a rail, the song's loudness and
        peaks measured through the master chain, its live loudness while it plays (ADR-0211), its tonal balance beside a reference track
        played back at the same loudness, plain-language checks for each step, and export of
        the master, instrumental, a cappella and a mix for mastering in one go. Measuring and
        exporting render offline in the background; playback is untouched. */
    class MasterView final : public juce::Component,
                             public juce::TooltipClient,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        explicit MasterView (Studio&);
        ~MasterView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        juce::String getTooltip() override;

        /** Opens (or focuses) the in-place monitor-only Mr Translate workspace (ADR-0200). */
        void openMrTranslate();
        /** Closes Mr Translate, disengages monitor audition, restores Verify dashboard and focus. */
        void closeMrTranslate();
        [[nodiscard]] bool isMrTranslateOpen() const noexcept { return translateExpanded; }
        [[nodiscard]] juce::TextButton& openTranslateButtonComponent() noexcept { return openTranslateButton; }
        [[nodiscard]] MrTranslatePanel& translatePanelComponent() noexcept { return translatePanel; }

        /** Starts measuring the song (ignored while a measure runs). */
        void measure();
        /** Loads a reference track and measures it. Returns an error, or an empty string. */
        juce::String setReference (const juce::File&);
        void clearReference();
        /** Screenshots and tests: show these numbers as if measured. */
        void setMeasures (const model::mastering::Measure& master, const model::mastering::Measure& reference,
                          const juce::String& referenceName);
        /** Finds and sets the master gain that reaches the chosen target (ADR-0212), then shows its
            measure. One undo step; ignored while a job runs. */
        void matchTarget();
        /** Turns the master gain by hand. Checkpoint first. */
        void setMasterGain (float db);
        [[nodiscard]] ui::DragNumber& gainControl() noexcept { return gainBox; }
        [[nodiscard]] juce::TextButton& matchButtonComponent() noexcept { return matchButton; }
        [[nodiscard]] const juce::String& statusText() const noexcept { return status; }
        /** Waits for a running measure (screenshots and tests). */
        void waitForMeasure();

        [[nodiscard]] const model::mastering::Measure& masterMeasure() const noexcept { return master; }
        [[nodiscard]] LiveLoudnessCard& liveLoudness() noexcept { return liveCard; }
        [[nodiscard]] int targetIndex() const noexcept { return targetChoice.getSelected(); }

        /** A step on the rail was clicked: open it in the Mastering guide. */
        std::function<void (const std::string& stepId)> onOpenStep;
        /** "Export..." for a single file: the normal export dialog. */
        std::function<void()> onExport;
        /** Notifies MainComponent when Mr Translate expands/collapses so dock height can expand & restore. */
        std::function<void (bool expanded)> onTranslateExpandedChanged;

    private:
        class VersionsPanel;
        struct Job;

        void projectChanged() override;
        void timerCallback() override;
        void chooseReference();
        void playReference (bool on);
        void showVersions();
        void exportVersions (std::vector<model::mastering::Version>, const juce::File& folder);
        void finishMatch (const Job&);
        void syncGain();
        void finishMeasure (model::mastering::Measure, juce::String error, int generation);

        [[nodiscard]] float targetLufs() const;
        [[nodiscard]] float ceilingDbtp() const;
        [[nodiscard]] juce::Rectangle<int> railArea() const;
        /** The right-hand column: live loudness on top, the checks below it. */
        [[nodiscard]] juce::Rectangle<int> rightColumnBounds() const;
        /** Too short for the full live card above every check. */
        [[nodiscard]] bool shortColumn() const;
        [[nodiscard]] juce::Rectangle<int> liveCardBounds() const;
        [[nodiscard]] juce::Rectangle<int> checksCardBounds() const;
        [[nodiscard]] int stepAt (juce::Point<int>) const;
        void syncSharedReferenceToStudio();

        void paintRail (juce::Graphics&, juce::Rectangle<int>);
        void paintLoudness (juce::Graphics&, juce::Rectangle<int>);
        void paintBalance (juce::Graphics&, juce::Rectangle<int>);
        void paintChecks (juce::Graphics&, juce::Rectangle<int>);

        Studio& studio;
        ui::Segmented targetChoice;
        juce::TextButton referenceButton { "Reference..." }, measureButton { "Measure" }, versionsButton { "Versions..." };
        ui::DragNumber gainBox { model::mastering::minMasterGainDb, model::mastering::maxMasterGainDb, 0.1, 1 };
        juce::Label gainLabel;
        juce::TextButton matchButton { "Auto match" };
        ui::IconButton refToggle { "Play the reference", ui::icons::listen() };
        juce::TextButton openTranslateButton { "Open Mr Translate  ->" };
        LiveLoudnessCard liveCard;
        MrTranslatePanel translatePanel;
        bool translateExpanded = false;
        int lastSongGeneration = 0;
        juce::Component::SafePointer<juce::Component> focusBeforeTranslate;

        model::mastering::Measure master, reference;
        juce::String referenceName;
        juce::AudioBuffer<float> referenceAudio;
        double referenceRate = 0.0;
        bool playingReference = false;

        std::shared_ptr<Job> job;          ///< the running measure or export, if any
        juce::String status;               ///< a line under the header: progress, errors, results
        bool stale = false;                ///< the song changed since the last measure
        bool editedDuringJob = false;      ///< the song changed while a job ran on its own copy
        int generation = 0;
        int hoverStep = -1;
        /** Check rows as last painted (for tooltips when the details do not fit). */
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> checkRows;
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterView)
    };
}
