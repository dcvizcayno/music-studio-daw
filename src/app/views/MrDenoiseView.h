#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrDenoise.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr Denoise (ADR-0141, UI Framework v5.1).
        960x508 logical canvas inside shared PluginChrome header/footer using pure semantic Look tokens:
          - Upper deck: Profile status & duration, clickable Input/Output(Noise only)/Threshold legend,
            ATTEN average spectral gain readout, Log/Lin frequency axis, Hold toggle, stereo L/R
            IN & OUT peak meters, calibrated 0..-100 dBFS spectrum plot, and (in Detail mode)
            independent log-spaced 9-point Threshold & Reduction bias curve editor.
          - Middle strip: Quick continuous linked Denoising slider (Off/Light/Regular/Strong/Max)
            or Detail Bias curve selector/Reset/Edit + De-hiss toggle + Stereo/Mid/Side route,
            with Quick/Detail mode tabs always pinned at right.
          - Bottom-left Capture card: Manual/Auto/Freeze modes, Learn noise (with Stop + Cancel
            preserving prior profile), profile Reset, and Noise only audition.
          - Bottom-right Control deck: 4 Quick dials (Reduction, Sensitivity, Smoothing, Output)
            or 6 Detail dials (De-hiss, Hiss cutoff, High cut, Warmth, Colour, Air) with direct
            editable numeric readouts, Shift fine adjust, keyboard control, and double-click reset.
          - Footer: PluginChrome Controls (34) drawer, Init/Save/Delete user presets, live insert
            channel location, non-modal in-editor Help overlay (resources/guides/mr-denoise.json),
            spectral Denoiser stage enable, Input trim control, Zoom menu, and 50%-200% resize grip. */
    class MrDenoiseView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        static constexpr int numParams = dsp::mrDenoise::numParams;
        static constexpr int numBiasBands = dsp::mrDenoise::numBiasBands;

        MrDenoiseView (Studio&, model::Id effectId);
        ~MrDenoiseView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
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

        // Pure formatting & coordinate helpers (callable in headless tests)
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatDbReadout (float db, bool signedPlus = false);
        [[nodiscard]] static juce::String formatAnchorLabel (int bandIndex);
        [[nodiscard]] static float freqToPlotX (float freqHz, bool linearAxis, float maxFreqHz, float leftX, float rightX) noexcept;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        // Interactive & verification API
        void setDetailMode (bool detail);
        [[nodiscard]] bool isDetailMode() const noexcept { return detailMode; }

        void setBiasCurveMode (int mode); // 0 = Threshold, 1 = Reduction
        [[nodiscard]] int biasCurveMode() const noexcept { return biasMode; }

        void setLinearAxis (bool linear);
        [[nodiscard]] bool isLinearAxis() const noexcept { return linearAxis; }

        void setHoldActive (bool hold);
        [[nodiscard]] bool isHoldActive() const noexcept { return holdActive; }

        void setTraceVisible (int traceIndex, bool visible); // 0=Input, 1=Output, 2=Threshold
        [[nodiscard]] bool isTraceVisible (int traceIndex) const noexcept;

        void setDetectionModeUi (dsp::mrDenoise::DetectionMode mode);
        [[nodiscard]] dsp::mrDenoise::DetectionMode currentDetectionMode() const noexcept { return uiDetectionMode; }

        void toggleLearnNoise();
        void cancelLearnNoise();
        void resetNoiseProfile();
        void toggleNoiseOnly();
        void resetSelectedBiasCurve();
        void initParameters();
        void cycleRoutingMode();

        void setHelpOpen (bool open);
        [[nodiscard]] bool isHelpOpen() const noexcept;
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        void setCurveEditorOpen (bool open);
        [[nodiscard]] bool isCurveEditorOpen() const noexcept;

        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void setParamSingleCheckpoint (int paramIndex, float value);

        void setReducedMotionOverride (std::optional<bool> state);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;
        void setMonoBusForTest (bool mono);

        /** Injects a measured telemetry snapshot for deterministic headless visual QA captures. */
        void injectTelemetryForTest (const dsp::mrDenoise::Telemetry& snapshot);
        void clearInjectedTelemetryForTest();

        // PluginChrome forwarding & test helpers
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        // Headless gesture & timer helpers
        void beginStrengthDrag();
        void updateStrengthDrag (float reductionDb);
        void endStrengthDrag();
        void beginBiasDrag (int bandIndex);
        void updateBiasDrag (int bandIndex, float dbValue);
        void endBiasDrag();
        void triggerTimerTickForTest();
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }
        [[nodiscard]] double hostSampleRate() const noexcept;

    private:
        struct DialWidget;
        struct PillBtn;
        struct StrengthSlider;
        struct BiasCurveOverlay;
        struct InputTrimPill;
        struct HelpOverlay;
        struct CurveEditOverlay;
        struct SavePresetOverlay;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void updateTimerState();
        void syncControlVisibility();
        void updateUserPresetDeleteState();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] juce::String channelLocationLabel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void beginParamGesture (int paramIndex);
        void updateParamDuringGesture (int paramIndex, float value);
        void endParamGesture (int paramIndex);
        void openInlineEditor (int paramIndex, juce::Rectangle<int> bounds);
        void closeInlineEditor (bool commit);
        void openSavePresetOverlay();
        void deleteCurrentUserPreset();

        void paintSpectrumDeck (juce::Graphics&, float sx, float sy, float s) const;
        void paintStereoMeter (juce::Graphics&, juce::Rectangle<float> bounds, const juce::String& label,
                               float peakDbL, float peakDbR, float s, float dimAlpha) const;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool detailMode = false;
        int biasMode = 0; // 0 = Threshold, 1 = Reduction
        bool linearAxis = false;
        bool holdActive = false;
        std::array<bool, 3> showTrace { true, true, true };
        int draggingBiasBand = -1;
        bool monoBus = false;
        std::optional<bool> reducedMotionOverride;

        dsp::mrDenoise::DetectionMode uiDetectionMode = dsp::mrDenoise::DetectionMode::manual;
        std::array<float, numParams> cachedParams {};

        // Live & visually-smoothed telemetry (never fabricated)
        dsp::mrDenoise::Telemetry liveTel {};
        dsp::mrDenoise::Telemetry heldTel {};
        std::optional<dsp::mrDenoise::Telemetry> injectedTel;
        std::uint64_t lastSeenFrameCounter = 0;
        int idleTicksSinceFrame = 0;
        std::array<float, dsp::mrDenoise::numBins> dispInMag {};
        std::array<float, dsp::mrDenoise::numBins> dispOutMag {};
        float dispInPeakDbL = -120.0f;
        float dispInPeakDbR = -120.0f;
        float dispOutPeakDbL = -120.0f;
        float dispOutPeakDbR = -120.0f;
        float dispAttenDb = 0.0f;

        // Host gesture state
        int activeGestureParam = -1;
        int activeGestureChannel = -1;

        // Shared v5 chrome (header, Controls drawer, Zoom, Resize grip)
        std::unique_ptr<PluginChrome> chrome;

        // Spectrum header controls
        std::unique_ptr<PillBtn> legendInBtn;
        std::unique_ptr<PillBtn> legendOutBtn;
        std::unique_ptr<PillBtn> legendThreshBtn;
        std::unique_ptr<PillBtn> logBtn;
        std::unique_ptr<PillBtn> linBtn;
        std::unique_ptr<PillBtn> holdBtn;
        std::unique_ptr<PillBtn> acceptAutoBtn;
        std::unique_ptr<PillBtn> dismissAutoBtn;

        // Bias curve interactive overlay (Detail mode)
        std::unique_ptr<BiasCurveOverlay> biasOverlay;

        // Middle strip controls
        std::unique_ptr<StrengthSlider> strengthSlider;
        std::array<std::unique_ptr<PillBtn>, 5> strengthStops;
        std::unique_ptr<PillBtn> biasThreshBtn;
        std::unique_ptr<PillBtn> biasRedBtn;
        std::unique_ptr<PillBtn> biasResetBtn;
        std::unique_ptr<PillBtn> biasEditBtn;
        std::unique_ptr<PillBtn> deHissToggleBtn;
        std::unique_ptr<PillBtn> routeBtn;
        std::unique_ptr<PillBtn> quickTabBtn;
        std::unique_ptr<PillBtn> detailTabBtn;

        // Bottom-left Capture controls
        std::unique_ptr<PillBtn> manualModeBtn;
        std::unique_ptr<PillBtn> autoModeBtn;
        std::unique_ptr<PillBtn> freezeModeBtn;
        std::unique_ptr<PillBtn> learnBtn;
        std::unique_ptr<PillBtn> cancelLearnBtn;
        std::unique_ptr<PillBtn> resetProfBtn;
        std::unique_ptr<PillBtn> noiseOnlyBtn;

        // Bottom-right Dials (4 Quick + 6 Detail = 10 dials)
        static constexpr std::array<int, 4> quickDialParams { 0, 1, 2, 3 };
        static constexpr std::array<int, 6> detailDialParams { 7, 8, 9, 10, 11, 12 };
        std::array<std::unique_ptr<DialWidget>, 4> quickDials;
        std::array<std::unique_ptr<DialWidget>, 6> detailDials;

        // Footer custom controls (placed cleanly between PluginChrome Controls and Zoom)
        std::unique_ptr<PillBtn> initBtn;
        std::unique_ptr<PillBtn> savePresetBtn;
        std::unique_ptr<PillBtn> deletePresetBtn;
        std::unique_ptr<PillBtn> helpBtn;
        std::unique_ptr<PillBtn> denoiserStageBtn;
        std::unique_ptr<InputTrimPill> inputTrimPill;
        bool currentPresetIsUser = false;
        juce::File currentUserPresetFile;

        // Inline numeric value editor
        std::unique_ptr<juce::TextEditor> inlineEditor;
        int inlineEditorParam = -1;

        // Non-modal in-editor overlays (zero OS DialogWindow)
        std::unique_ptr<HelpOverlay> helpOverlay;
        std::unique_ptr<CurveEditOverlay> curveEditOverlay;
        std::unique_ptr<SavePresetOverlay> savePresetOverlay;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrDenoiseView)
    };
}
