#pragma once

#include "ViewUtils.h"
#include "../ui/LiveLevels.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrTape.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace ms::app
{
    /** Custom scalable native editor for D4 Mr Tape (v5.1 UI Framework, ADR-0148, ADR-0195, ADR-0196).
        960x508 four-section tape strip (01 Input, 02 Tone, 03 Tape, 04 Output) reusing shared
        PluginChrome header & footer, Oxide Red reference finish + Follow Look toggle (High Contrast
        priority), calibrated stereo In/Out VU meters, post-output stereo Peak bars, live Tone filter
        magnitude chart, animated 3-spoke brushed-metal NAB reels driven by dsp::mrTape::readTelemetry,
        mechanical Mix & Output faders, full keyboard/inline numeric editing, and non-modal Help overlay. */
    class MrTapeView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        MrTapeView (Studio&, model::Id effectId);
        ~MrTapeView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Local UI-only faceplate finish preference (true = Oxide Red reference, false = Follow Look).
            Never alters the DAW global Look; High Contrast always takes visual priority. */
        [[nodiscard]] static bool loadOxideRedFinish();
        static void saveOxideRedFinish (bool oxideRed);

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        // Local UI-only finish & VU monitor selection (never mutate audio routing or project state)
        void setOxideRedFinish (bool oxideRed, bool persist = false);
        [[nodiscard]] bool isOxideRedFinish() const noexcept { return oxideRedFinish; }
        [[nodiscard]] bool isEffectiveOxideRed() const noexcept;

        /** 0 = In (pre-insert), 1 = Out (post-output). Switches VUs only; Peak bars always follow Output. */
        void setVuMonitorSource (int source);
        [[nodiscard]] int vuMonitorSource() const noexcept { return vuMonitor; }

        /** Real stereo insert metering telemetry fed from genuine pre/post insert audio samples.
            When `available == false`, needles rest honestly at -53 deg and peaks remain unlit. */
        struct InsertMeterTelemetry
        {
            bool available = false;
            float inVuL = 0.0f;      ///< Rectified & ballistics-smoothed VU linear amplitude (1.0 = 0 VU @ -18 dBFS sine)
            float inVuR = 0.0f;
            float outVuL = 0.0f;
            float outVuR = 0.0f;
            float outPeakL = 0.0f;   ///< Post-output linear stereo peak (1.0 = 0 dBFS)
            float outPeakR = 0.0f;
        };

        /** Processes real pre- and post-insert stereo sample blocks through the calibrated 5 ms
            rectified-average VU detector (0 VU = -18 dBFS peak sine, 0.077 one-pole block smoothing
            ~290 ms to 99%) and post-output stereo peak tracker. Strictly read-only on audio buffers. */
        void pushInsertAudioBlocks (const float* inL,
                                    const float* inR,
                                    const float* outL,
                                    const float* outR,
                                    int numSamples,
                                    double sampleRate) noexcept;
        void setInsertMeterTelemetry (const InsertMeterTelemetry& telemetry);
        void clearInsertMeterTelemetry();
        [[nodiscard]] bool hasInsertMeterTelemetry() const noexcept { return meterTel.available; }
        [[nodiscard]] InsertMeterTelemetry currentInsertMeterTelemetry() const noexcept { return meterTel; }

        /** Optional overrides for deterministic testing / visual verification without mutating DSP. */
        [[nodiscard]] const ui::LiveSpectrum& liveToneSpectrum() const noexcept { return toneSpectrum; }
        void setReelTelemetryOverride (std::optional<dsp::mrTape::Telemetry> overrideTel);
        void setReducedMotionOverride (std::optional<bool> overrideReduced);
        void setPreviewSampleRate (std::optional<double> overrideSampleRate);

        // Pure static DSP/UI calibration & formatting helpers (unit-testable without a window)
        [[nodiscard]] static double speedHeadBumpHz (int speedIdx) noexcept;
        [[nodiscard]] static double speedHpfHz (int speedIdx) noexcept;
        [[nodiscard]] static double speedTrebleCapHz (int speedIdx) noexcept;
        [[nodiscard]] static double speedDriveScale (int speedIdx) noexcept;
        [[nodiscard]] static double speedReelRadPerSec (int speedIdx) noexcept;
        [[nodiscard]] static double effectiveHfRollHz (int speedIdx, double hfRollHz, double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static bool isHfRollStageActive (int speedIdx, double hfRollHz, double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static double computeToneMagnitudeDb (double freqHz,
                                                            int speedIdx,
                                                            float bumpDb,
                                                            float hfRollHz,
                                                            double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static float vuLinearToAngleDeg (float vuLinear) noexcept;
        [[nodiscard]] static float vuDbToAngleDeg (float vuDb) noexcept;
        [[nodiscard]] static float peakLinearToBarNorm (float peakLinear) noexcept;
        [[nodiscard]] static float outputDbToFaderY (float outputDb) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, float value);
        [[nodiscard]] static std::optional<float> parseParamValue (int paramIndex, const juce::String& text);
        [[nodiscard]] static juce::String formatEffectiveCutoff (int speedIdx, float hfRollHz, double sampleRate = 48000.0);

        // Programmatic interaction & inspection helpers for UI/QA tests
        bool commitParamValueText (int paramIndex, const juce::String& text);
        void selectSpeed (int speedIdx);
        void setNoiseOn (bool on);
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] juce::String currentPresetLabel() const;
        void setHelpOverlayOpen (bool open);
        [[nodiscard]] bool isHelpOverlayOpen() const noexcept;
        [[nodiscard]] bool isTimerActive() const noexcept { return isTimerRunning(); }
        [[nodiscard]] bool isReducedMotionActive() const noexcept;
        [[nodiscard]] dsp::mrTape::Telemetry displayedTelemetry() const noexcept { return tel; }
        [[nodiscard]] double effectiveSampleRate() const noexcept;

        [[nodiscard]] juce::Rectangle<int> plateBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> driveKnobBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> bumpKnobBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> hfRollKnobBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> wowKnobBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> mixFaderBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> outputFaderBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> vuBounds (int ch) const noexcept;
        [[nodiscard]] juce::Rectangle<int> transportBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> peakBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> helpButtonBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> finishButtonBounds() const noexcept;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct Layout;
        struct RotaryDial;
        struct ValuePill;
        struct SegmentedControl;
        struct MixSlider;
        struct OutputFader;
        struct FooterPillButton;
        struct HelpOverlay;

        [[nodiscard]] Layout computeLayout (juce::Rectangle<int> bounds) const noexcept;
        void projectChanged() override;
        void timerCallback() override;
        void feedMetersFromEngine();
        void refresh();
        void rebuildStaticPlateCache();
        void rebuildToneCurveCache();
        void invalidateDynamicRegions();
        void syncControlAccessibility();
        void updateTimerState();
        void showContextMenu (juce::Point<int> screenPos);

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void beginParamGesture (int paramIndex);
        void updateParamGesture (int paramIndex, float value);
        void endParamGesture (int paramIndex, bool cancelled, float originalValue);
        void setParamImmediate (int paramIndex, float value, bool checkpoint);
        void openInlineValueEditor (int paramIndex, juce::Rectangle<int> anchorBounds);
        void closeInlineValueEditor (bool commit);

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;

        bool bypassed = false;
        ui::LiveSpectrum toneSpectrum;                   // the tape's output behind the tone curve
        ui::InsertFeed insertFeed;                       // live sound for the VU and peak meters (ADR-0209)
        std::int64_t insertReadFrom = 0;
        double insertLastMs = 0.0;
        std::array<std::vector<float>, 4> insertLanes;   // in L/R, out L/R
        bool oxideRedFinish = true;
        int vuMonitor = 1; // 0 = In, 1 = Out
        std::array<float, 8> cachedParams { 1.0f, 4.0f, 1.5f, 15000.0f, 0.0f, 0.0f, 1.0f, 0.0f };

        dsp::mrTape::Telemetry tel {};
        std::optional<dsp::mrTape::Telemetry> telOverride;
        InsertMeterTelemetry meterTel {};
        std::array<double, 4> vuEnvState { 0.0, 0.0, 0.0, 0.0 }; // inL, inR, outL, outR
        std::array<double, 4> vuBlockAcc { 0.0, 0.0, 0.0, 0.0 };
        int vuBlockSamples = 0;
        std::optional<bool> reducedMotionOverride;
        std::optional<double> previewSampleRate;

        // Cached static faceplate + tone chart curve for low-CPU repainting
        juce::Image cachedPlate;
        int cachedPlateW = 0;
        int cachedPlateH = 0;
        juce::String cachedPlateLookId;
        bool cachedPlateOxide = true;
        bool cachedPlateBypass = false;
        bool plateCacheDirty = true;

        juce::Path cachedToneCurvePath;
        float cachedBumpDotX = 0.0f;
        float cachedBumpDotY = 0.0f;
        bool toneCurveDirty = true;

        // Interactive native child controls
        std::unique_ptr<RotaryDial> driveDial;
        std::unique_ptr<RotaryDial> bumpDial;
        std::unique_ptr<RotaryDial> hfRollDial;
        std::unique_ptr<RotaryDial> wowDial;

        std::unique_ptr<ValuePill> driveReadout;
        std::unique_ptr<ValuePill> bumpReadout;
        std::unique_ptr<ValuePill> hfRollReadout;
        std::unique_ptr<ValuePill> wowReadout;
        std::unique_ptr<ValuePill> mixReadout;
        std::unique_ptr<ValuePill> outputReadout;

        std::unique_ptr<SegmentedControl> hissSwitch;
        std::unique_ptr<SegmentedControl> vuSourceSwitch;
        std::unique_ptr<SegmentedControl> speedSwitch;
        std::unique_ptr<MixSlider> mixSlider;
        std::unique_ptr<OutputFader> outputFader;

        std::unique_ptr<FooterPillButton> finishBtn;
        std::unique_ptr<FooterPillButton> helpBtn;
        std::unique_ptr<HelpOverlay> helpOverlay;

        std::unique_ptr<juce::TextEditor> inlineEditor;
        int inlineEditParamIndex = -1;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTapeView)
    };
}
