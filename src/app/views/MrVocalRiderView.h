#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"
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
    /** Custom scalable native editor for F01 - Mr Vocal Rider (ADR-0152, v5 PluginChrome). */
    class MrVocalRiderView final : public juce::Component,
                                   private Studio::Listener,
                                   private juce::Timer
    {
    public:
        MrVocalRiderView (Studio&, model::Id effectId);
        ~MrVocalRiderView() override;

        static constexpr int baseWidth    = PluginChrome::standardWidth;
        static constexpr int baseHeight   = PluginChrome::standardHeight;
        static constexpr float minScale   = PluginChrome::minScale;
        static constexpr float maxScale   = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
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

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool realTimeMode = false;
        bool previewOn = false;
        bool analyzing = false;
        double regionStartBeat = 0.0;
        double regionEndBeat = 16.0;
        juce::String statusMessage;

        dsp::vocalRider::Telemetry tel;
        dsp::vocalRider::AnalysisResult analysis;
        std::vector<dsp::vocalRider::GainPoint> currentCurve;
        std::vector<PhraseHit> phraseHits;
        juce::Rectangle<float> graphArea;
        juce::Rectangle<float> regionLabelArea;
        juce::Rectangle<float> bottomDeckArea;
        juce::Rectangle<float> rightColArea;

        std::atomic<bool> cancelFlag { false };
        std::atomic<std::uint64_t> analysisRev { 0 };
        std::thread worker;

        std::unique_ptr<PluginChrome> chrome;

        // Mode & offline workflow controls
        ui::PillToggle modeButton    { "WRITTEN CURVE", ui::colour::accent };
        juce::ComboBox backingBox;
        juce::TextButton analyzeButton { "Analyze" };
        ui::PillToggle previewButton { "Preview", ui::colour::warning };
        juce::ComboBox commitTargetBox;
        juce::TextButton applyButton   { "Apply" };
        juce::TextButton discardButton { "Cancel" };

        // Parameter knobs
        ui::Knob targetKnob      { -18.0,  12.0,   0.0, ui::colour::accent };
        ui::Knob maxUpKnob       {   0.0,  12.0,   3.0, ui::colour::accent };
        ui::Knob maxDownKnob     {   0.0,  12.0,   3.0, ui::colour::accent };
        ui::Knob sensitivityKnob {   0.0, 100.0,  65.0, ui::colour::accent };
        ui::Knob smoothingKnob   {  20.0, 500.0, 140.0, ui::colour::accent };
        ui::Knob pauseThreshKnob { -60.0, -24.0, -42.0, ui::colour::accent };
        ui::Knob rideGainKnob    { -12.0,  12.0,   0.0, ui::colour::accent };

        ui::PillToggle breathButton { "BREATH GUARD", ui::colour::accent };
        juce::ComboBox sidechainBox;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrVocalRiderView)
    };
}
