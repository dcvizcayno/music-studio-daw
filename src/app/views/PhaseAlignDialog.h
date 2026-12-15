#pragma once

#include "ViewUtils.h"

#include <ms/dsp/PhaseAlign.h>

#include <functional>
#include <vector>

namespace ms::app
{
    /** Two-microphone Phase Align dialog (P3-E03, ADR-0173).
        Analyzes a representative window of Reference mic A (fixed) and Target mic B (adjusted),
        displays signed shift (samples & ms), polarity, confidence and before/after correlation,
        offers matched-level Mono A/B and Stereo A/B audition, independent manual shift and
        polarity controls, reversible Apply (one undo step), and Reset. */
    class PhaseAlignDialog final : public juce::Component
    {
    public:
        explicit PhaseAlignDialog (Studio&, model::Id initialReferenceTrack = model::invalidId,
                                   std::function<void()> onClose = {});
        ~PhaseAlignDialog() override;

        static void open (Studio&, model::Id initialReferenceTrack = model::invalidId);

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        void populateTracks (model::Id preferredRef);
        void captureBaselineForCurrentTarget();
        void autoDetectRepresentativeWindow();
        bool extractWindowSnapshots (std::vector<float>& refMono,
                                     std::vector<float>& tgtMono,
                                     double& sampleRateOut) const;
        void runAnalysis();
        void startAudition (bool aligned);
        void stopAudition();
        void applyNow();
        void resetNow();
        void updateReadouts();

        [[nodiscard]] model::Id selectedRefTrackId() const noexcept;
        [[nodiscard]] model::Id selectedTargetTrackId() const noexcept;

        Studio& studio;
        std::function<void()> closeCallback;

        juce::Label refLabel { {}, "Reference mic A (fixed)" };
        juce::ComboBox refBox;
        juce::Label targetLabel { {}, "Target mic B (adjusted)" };
        juce::ComboBox targetBox;

        juce::Label windowLabel { {}, "Representative window" };
        juce::Slider windowStartSlider;
        juce::Label windowStartReadout;
        juce::Slider windowLengthSlider;
        juce::Label windowLengthReadout;
        juce::TextButton autoWindowButton { "Auto window" };

        juce::Label signLegendLabel;
        juce::TextButton analyzeButton { "Analyze" };

        juce::Label statusLabel;
        juce::Label metricsLabel;
        juce::Rectangle<int> correlationBarArea;

        juce::Label shiftLabel { {}, "Shift B (samples)" };
        juce::Slider shiftSlider;
        juce::Label shiftMsLabel;
        juce::ToggleButton invertToggle { "Invert Target B polarity (180 deg)" };

        juce::ToggleButton monoModeToggle { "Mono A/B sum (recommended for phase check)" };
        juce::TextButton playOriginalButton { "Play Original (A)" };
        juce::TextButton playAlignedButton { "Play Aligned (B)" };
        juce::TextButton stopPreviewButton { "Stop" };

        juce::TextButton applyButton { "Apply" };
        juce::TextButton resetButton { "Reset" };
        juce::TextButton closeButton { "Close" };

        struct TrackChoice
        {
            model::Id id = model::invalidId;
            juce::String label;
        };
        std::vector<TrackChoice> audioTracks;

        Studio::PhaseAlignTargetSnapshot targetBaseline;
        bool hasAppliedInSession = false;

        double activeSampleRate = 48000.0;
        std::vector<float> cachedRefMono;
        std::vector<float> cachedTgtMono;
        bool hasAnalysis = false;
        dsp::PhaseAlignResult lastResult;

        enum class AuditionState { stopped, original, aligned };
        AuditionState auditionState = AuditionState::stopped;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PhaseAlignDialog)
    };
}
