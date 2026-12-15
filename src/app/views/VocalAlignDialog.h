#pragma once

#include "ViewUtils.h"

#include <ms/dsp/VocalAlign.h>

#include <functional>
#include <vector>

namespace ms::app
{
    /** Monophonic Lead-to-Double Vocal Align dialog (P3-D01, ADR-0174).
        Aligns one or more real mono vocal doubles to a fixed mono Lead over a shared selection
        (reusing the Takes range when launched from Takes), showing timing differences, allowing
        manual anchors, protecting breaths, leaving missing/uncertain words unforced, previewing
        A/B at matched levels, and committing non-destructively in one undo step.
        Kept strictly separate from fixed two-mic Phase Align (P3-E03). */
    class VocalAlignDialog final : public juce::Component
    {
    public:
        VocalAlignDialog (Studio&, model::Id initialLeadTrack = model::invalidId,
                          double initialFromBeat = 0.0, double initialToBeat = 0.0,
                          std::function<void()> onClose = {});
        ~VocalAlignDialog() override;

        static void open (Studio&, model::Id initialLeadTrack = model::invalidId,
                          double initialFromBeat = 0.0, double initialToBeat = 0.0);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        struct TrackItem
        {
            model::Id id = model::invalidId;
            juce::String name;
            bool checkedAsDouble = false;
            dsp::VocalAlignAnalysis analysis;
            std::vector<dsp::VocalAlignAnchor> manualAnchors;
            std::vector<float> snapshotMono;
            bool analyzed = false;
        };

        void populateTracks (model::Id preferredLead);
        void initRange (double fromBeat, double toBeat);
        bool extractTrackAudio (model::Id trackId, double fromBeat, double toBeat,
                                double& sampleRateOut, juce::AudioBuffer<float>& stereoOut,
                                std::vector<float>& monoOut) const;
        void runAnalysis();
        void startPreview (bool aligned);
        void stopPreview();
        void applyNow();
        void clearManualAnchors();
        void updateReadouts();

        [[nodiscard]] model::Id selectedLeadId() const noexcept;
        [[nodiscard]] TrackItem* inspectedDouble() noexcept;
        [[nodiscard]] const TrackItem* inspectedDouble() const noexcept;
        [[nodiscard]] std::vector<dsp::VocalAlignAnchor> combinedAnchors (const TrackItem&) const;
        [[nodiscard]] double xToTimeSec (float x) const noexcept;
        [[nodiscard]] float timeSecToX (double t) const noexcept;

        Studio& studio;
        std::function<void()> closeCallback;

        juce::Label leadLabel { {}, "Lead vocal (fixed)" };
        juce::ComboBox leadBox;
        juce::Label inspectLabel { {}, "Inspect double" };
        juce::ComboBox inspectDoubleBox;
        juce::TextButton selectAllDoublesButton { "All doubles" };

        juce::Label rangeLabel { {}, "Selection (beats)" };
        juce::Slider fromBeatSlider;
        juce::Slider toBeatSlider;
        juce::Label rangeReadout;

        juce::TextButton analyzeButton { "Analyze" };
        juce::ToggleButton protectBreathsToggle { "Protect breaths (natural 1:1 air)" };
        juce::TextButton clearManualButton { "Clear manual anchors" };

        juce::Label statusLabel;
        juce::Rectangle<int> anchorLaneArea;
        juce::Rectangle<int> doublesListArea;

        juce::Label strengthLabel { {}, "Align strength" };
        juce::Slider strengthSlider;
        juce::Label strengthReadout;

        juce::TextButton playOriginalButton { "Preview Original (A)" };
        juce::TextButton playAlignedButton { "Preview Aligned (B)" };
        juce::TextButton stopPreviewButton { "Stop" };

        juce::TextButton applyButton { "Apply to checked" };
        juce::TextButton closeButton { "Close" };

        std::vector<TrackItem> tracks;
        model::Id inspectedDoubleId = model::invalidId;
        double activeSampleRate = 48000.0;
        double activeDurationSec = 0.0;
        std::vector<float> cachedLeadMono;

        // Manual anchor interactive drag state inside anchorLaneArea
        bool draggingManual = false;
        int draggedManualIndex = -1;

        enum class PreviewState { stopped, original, aligned };
        PreviewState previewState = PreviewState::stopped;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalAlignDialog)
    };
}
