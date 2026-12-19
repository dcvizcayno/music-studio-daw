#pragma once

#include "ViewUtils.h"

#include <ms/model/RhythmEngine.h>
#include <ms/model/SongStarter.h>

#include <memory>

namespace ms::app
{
    /** Interactive Starter & Rhythm Engine dock view (Milestone 5C, ADR-0133).
        Drives ms::model::rhythm (ADR-0131) and ms::model::starter (ADR-0132) with:
          - Style, key/mode, BPM, bar length (1/2/4/8), comp instrument (Keys/Guitar/Pad),
            turnaround fill and melody toggles
          - 6 rotary feel controls (Energy, Density, Syncopation, Complexity, Swing, Humanize)
          - 5 per-part lock toggles (Chords, Drums, Bass, Comp, Melody)
          - Live visual multi-lane preview (chord cards, drum step grid, bass/comp/melody lanes)
          - Isolated non-destructive Listen/Stop audition and single-undo-step Apply to song. */
    class RhythmStarterView final : public juce::Component,
                                    private Studio::Listener,
                                    private juce::Timer
    {
    public:
        explicit RhythmStarterView (Studio&);
        ~RhythmStarterView() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Configures parameters deterministically for headless screenshots and tests. */
        void configureForPreview (model::rhythm::Style style, model::scale::SongKey key,
                                  int bars, model::starter::CompInstrument comp,
                                  std::uint32_t seed, bool includeMelody = true);

    private:
        class PreviewCanvas;
        friend class PreviewCanvas;

        void visibilityChanged() override;
        void projectChanged() override;
        void timerCallback() override;

        void syncFromSongKey();
        void rebuildPack();
        void toggleAudition();
        void stopAudition();
        void applyPackToSong();
        void buildArrangementInSong();
        [[nodiscard]] model::starter::Spec buildSpec() const;
        [[nodiscard]] model::starter::PartLocks currentLocks() const noexcept;
        [[nodiscard]] model::starter::ApplyOptions buildApplyOptions() const;
        [[nodiscard]] juce::AudioBuffer<float> renderAudition (double sampleRate);
        [[nodiscard]] juce::String summaryLine() const;

        Studio& studio;
        int lastSongGeneration = -1;
        std::optional<model::scale::SongKey> lastSongKey;
        model::starter::StarterPack pack;
        std::uint32_t seed = 1;
        bool bpmOverridden = false;
        bool auditioning = false;
        bool updatingControls = false;
        juce::String feedbackText;

        // Top header actions (to the right of dockTabs)
        juce::TextButton listenButton { "Listen" };
        juce::TextButton regenerateButton { "Regenerate" };
        juce::TextButton applyButton { "Apply to song" };
        juce::TextButton buildArrButton { "Build arrangement" };
        ui::DragNumber seedNumber { 1.0, 9999.0, 1.0, 0 };

        // Left control panel — Musical selectors
        juce::ComboBox styleBox;
        juce::ComboBox tonicBox;
        juce::ComboBox modeBox;
        juce::ComboBox barsBox;
        juce::ComboBox compBox;
        juce::ComboBox formBox;
        ui::DragNumber bpmNumber { 40.0, 240.0, 1.0, 0 };
        ui::PillToggle fillToggle { "Turnaround fill", ui::colour::accent };
        ui::PillToggle melodyToggle { "Melody", ui::colour::accent };

        // Left control panel — 6 groove & feel rotary knobs
        ui::Knob energyKnob { 0.0, 1.0, 0.60, ui::colour::accent };
        ui::Knob densityKnob { 0.0, 1.0, 0.55, ui::colour::accent };
        ui::Knob syncopationKnob { 0.0, 1.0, 0.35, ui::colour::accent };
        ui::Knob complexityKnob { 0.0, 1.0, 0.45, ui::colour::accent };
        ui::Knob swingKnob { 0.0, 1.0, 0.0, ui::colour::accent };
        ui::Knob humanizeKnob { 0.0, 1.0, 0.25, ui::colour::accent };

        // Left control panel — Per-part lock toggles
        ui::PillToggle lockChords { "Chords", ui::colour::warning };
        ui::PillToggle lockDrums { "Drums", ui::colour::warning };
        ui::PillToggle lockBass { "Bass", ui::colour::warning };
        ui::PillToggle lockComp { "Comp", ui::colour::warning };
        ui::PillToggle lockMelody { "Melody", ui::colour::warning };

        std::unique_ptr<PreviewCanvas> preview;

        // Cached layout rectangles for paint() labels
        juce::Rectangle<int> controlPanelArea;
        juce::Rectangle<int> selectorLabelArea;
        juce::Rectangle<int> knobArea;
        juce::Rectangle<int> formHeaderArea;
        juce::Rectangle<int> locksHeaderArea;
        juce::Rectangle<int> statusArea;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RhythmStarterView)
    };
}
