#pragma once

#include "ViewUtils.h"
#include "../VocalRiderOffline.h"

#include <ms/dsp/VocalRider.h>
#include <ms/model/VocalRiderModel.h>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace ms::app
{
    /** Custom scalable native editor for F01 · Mr Vocal Rider (ADR-0152).
        Provides:
          - Offline region & phrase analysis against Auto Instrumental (excl. lead), a lead-free
            backing bus, or Solo Voice (cancellable background worker, stale-revision safe)
          - Interactive curve & phrase-acceptance canvas (click any phrase to Accept/Skip)
          - Reversible transient Preview (exact match to committed rideGain curve, cleared on close/cancel)
          - Non-destructive Apply into Rider Gain or Channel Volume automation lane (prompts on overlap,
            one-step Undo, automatically switches to Written Curve mode to prevent double application)
          - Zero-latency Real-Time sidechain riding mode with bipolar ride meter, pause hold & breath guard
          - Presets browser, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrVocalRiderView final : public juce::Component,
                                   private Studio::Listener,
                                   private juce::Timer
    {
    public:
        MrVocalRiderView (Studio&, model::Id effectId);
        ~MrVocalRiderView() override;

        static constexpr int baseWidth    = 720;
        static constexpr int baseHeight   = 448;
        static constexpr float minScale   = 0.5f;
        static constexpr float maxScale   = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept { return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        /** Runs offline analysis synchronously on the current region (used by headless screenshot QA). */
        void analyzeSynchronouslyForPreview();

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;

    private:
        struct ResizeHandle;
        struct PhraseHit { int index = 0; juce::Rectangle<float> bounds; };

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void refreshBackingChoices();
        void refreshSidechainChoices();
        void startOfflineAnalysis();
        void cancelOfflineAnalysis();
        void rebuildCurveAndSyncPreview();
        void togglePreview (bool on);
        void commitAcceptedPhrases();
        void performCommit (model::vocalRider::CommitConflictPolicy policy);

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        [[nodiscard]] dsp::vocalRider::Settings currentSettings() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);
        void showScaleMenu (juce::Point<int> screenPoint);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool realTimeMode = false;
        bool previewOn = false;
        bool analyzing = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        double regionStartBeat = 0.0;
        double regionEndBeat = 16.0;
        juce::String statusMessage;

        dsp::vocalRider::Telemetry tel;
        dsp::vocalRider::AnalysisResult analysis;
        std::vector<dsp::vocalRider::GainPoint> currentCurve;
        std::vector<PhraseHit> phraseHits;
        juce::Rectangle<float> graphArea;

        std::atomic<bool> cancelFlag { false };
        std::atomic<std::uint64_t> analysisRev { 0 };
        std::thread worker;

        // Header controls
        ui::PillToggle modeButton    { "WRITTEN CURVE", ui::colour::accent };
        juce::TextButton presetsButton { "Presets" };
        ui::PillToggle powerButton   { "ACTIVE", ui::colour::success };

        // Offline workflow controls
        juce::ComboBox backingBox;
        juce::TextButton analyzeButton { "Analyze" };
        ui::PillToggle previewButton { "Preview", ui::colour::warning };
        juce::ComboBox commitTargetBox;
        juce::TextButton applyButton   { "Apply" };
        juce::TextButton discardButton { "Cancel" };

        // Parameter knobs
        ui::Knob targetKnob      { -18.0,  12.0,   0.0, ui::colour::accent };
        ui::Knob maxUpKnob       {   0.0,  12.0,   3.0, ui::colour::success };
        ui::Knob maxDownKnob     {   0.0,  12.0,   3.0, ui::colour::warning };
        ui::Knob sensitivityKnob {   0.0, 100.0,  65.0, ui::colour::accent };
        ui::Knob smoothingKnob   {  20.0, 500.0, 140.0, ui::colour::success };
        ui::Knob pauseThreshKnob { -60.0, -24.0, -42.0, ui::colour::textDim };
        ui::Knob rideGainKnob    { -12.0,  12.0,   0.0, ui::colour::accent };

        ui::PillToggle breathButton { "BREATH GUARD", ui::colour::success };
        juce::ComboBox sidechainBox;

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrVocalRiderView)
    };
}
