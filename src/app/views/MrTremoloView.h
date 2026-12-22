#pragma once

#include "ViewUtils.h"
#include "../ui/LiveLevels.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrTremolo.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for C2+C3 Mr Tremolo / AutoPan (ADR-0143 / v5.1).
        960x508 unified layout using shared PluginChrome and pure semantic Look tokens:
          - Control strip (12, 78, 936x139): Tremolo/AutoPan + Free/Sync selectors and five
            visible dials centered at x=310, 451, 592, 733, 874 (active Rate or Sync Rate,
            Depth, Phase, Smooth, bipolar Output) with clickable value pills / division menu.
          - Shape & Waveform row (y=225, h=96): raw single-cycle bipolar LFO preview (readable
            even at 0% Depth) + four exclusive Waveform buttons (Sine, Triangle, Soft Square,
            Saw). Expands across 936px when post-insert peak telemetry is unavailable, or sits
            at 702px beside the 226px stereo Output Peak dBFS card when authoritative post-insert
            peaks are supplied.
          - Rhythm card (12, 329, 936x127): full-width settled smoothed stereo gain plot
            (pre-Output trim, exact equal-power AutoPan headroom to +3.01 dB, solid L + dashed R
            or merged L + R when identical), local 1/2/4 bar-or-cycle viewing span, real host
            time-signature ruler, inspection scrubbing, and moving playhead following real
            transport beat (Sync) or unwrapped telemetry phase (Free) with partial repaints.
          - Footer Help button opening the non-modal Mr Tremolo guide from ms_guide_data. */
    class MrTremoloView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrTremoloView (Studio&, model::Id effectId);
        ~MrTremoloView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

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

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        // Pure DSP visualization & formatting helpers (callable directly in headless tests)
        struct StereoGain
        {
            double left = 1.0;
            double right = 1.0;
        };

        struct SettledCycle
        {
            static constexpr int resolution = 2048;
            std::array<StereoGain, static_cast<size_t> (resolution + 1)> samples {};

            [[nodiscard]] StereoGain sampleAt (double wrappedPhase) const noexcept;
        };

        [[nodiscard]] static double evalRawWave (int shape, double phase) noexcept;
        [[nodiscard]] static StereoGain evaluateTargetGain (int mode, int shape, double phase,
                                                            float depth, float phaseDeg) noexcept;
        [[nodiscard]] static SettledCycle computeSettledCycle (int mode, int shape, float depth,
                                                               float phaseDeg, float smooth,
                                                               double rateHz) noexcept;
        [[nodiscard]] static double effectiveRateHz (bool syncOn, float freeRateHz,
                                                     int syncChoice, double bpm) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatPeakDb (float peakLinear);

        /** Optional authoritative post-insert telemetry injection for QA/SVG verification or host feeds.
            When `hasPeakLevels` is false (default runtime), the Output peak meter card is omitted
            and the Shape/Waveform card expands cleanly across the full 936 logical px width. */
        struct InsertTelemetry
        {
            bool hasPeakLevels = false;
            float peakL = 0.0f;
            float peakR = 0.0f;
            std::optional<double> playheadNormOverride;
            std::optional<double> bpmOverride;
        };

        void setInsertTelemetry (const InsertTelemetry& telemetry);
        void clearInsertTelemetry();
        [[nodiscard]] bool hasInsertPeakTelemetry() const noexcept { return insertTelemetry.hasPeakLevels; }

        // Local UI controls & state inspection (also exercised by headless tests)
        void setDisplaySpan (int spanBarsOrCycles);
        [[nodiscard]] int displaySpan() const noexcept { return localSpan; }
        void setReducedMotion (bool reduced);
        [[nodiscard]] bool isReducedMotion() const noexcept { return reducedMotion; }
        void setInspectNormForTest (std::optional<double> normPos);
        [[nodiscard]] bool isInspecting() const noexcept { return inspecting; }

        [[nodiscard]] bool isBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool isHeaderActiveOn() const noexcept;
        [[nodiscard]] bool isSyncOn() const noexcept { return syncOn; }
        [[nodiscard]] int currentMode() const noexcept { return mode; }
        [[nodiscard]] int currentShape() const noexcept { return shape; }
        [[nodiscard]] bool channelsMerged() const noexcept;
        [[nodiscard]] double displayedRateHz() const noexcept;
        [[nodiscard]] double activeBpm() const noexcept;
        [[nodiscard]] bool isEditorTimerRunning() const noexcept { return isTimerRunning(); }
        [[nodiscard]] int partialRepaintCountForTest() const noexcept { return partialRepaintCount; }

        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void selectMode (int newMode);
        void selectSync (bool enableSync);
        void selectShape (int newShape);
        void selectSyncRateChoice (int choiceIndex);
        void syncAutomationNow();
        void stepTimerForTest();

        // PluginChrome forwarding for tests
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        // Non-modal Help dialog backed by resources/guides/mr-tremolo.json
        void showHelp();
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width = 660, int height = 560);

        // Focus & geometry inspection for automated visual / accessibility tests
        void focusControlForTest (int paramIndex);
        void clearFocusOverrideForTest();
        [[nodiscard]] juce::Rectangle<int> modeSelectorBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> clockSelectorBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> activeRateKnobBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> depthKnobBounds() const noexcept { return depthKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> phaseKnobBounds() const noexcept { return phaseKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> smoothKnobBounds() const noexcept { return smoothKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> outputKnobBounds() const noexcept { return outputKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> shapeCardBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> outputMeterBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> rhythmPlotBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> helpButtonBounds() const noexcept;

    private:
        struct KnobLookAndFeel;
        struct BinarySegmented;
        struct ValueReadout;
        struct ShapePreview;
        struct WaveformSelector;
        struct OutputMeter;
        struct SpanSegmented;
        struct RhythmPlot;
        struct HelpButton;
        struct HelpContent;

        struct LayoutTransform
        {
            float ox = 0.0f;
            float oy = 0.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s  = 1.0f;
            float bodyTop = 78.0f;
            float bodyScaleY = 1.0f;

            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { ox + x * sx,
                         oy + bodyTop + (y - 78.0f) * bodyScaleY,
                         w * sx,
                         h * bodyScaleY };
            }

            [[nodiscard]] juce::Rectangle<int> rectI (float x, float y, float w, float h) const noexcept
            {
                const auto r = rectF (x, y, w, h);
                return { juce::roundToInt (r.getX()),
                         juce::roundToInt (r.getY()),
                         std::max (12, juce::roundToInt (r.getWidth())),
                         std::max (12, juce::roundToInt (r.getHeight())) };
            }

            [[nodiscard]] juce::Point<float> pt (float x, float y) const noexcept
            {
                return { ox + x * sx, oy + bodyTop + (y - 78.0f) * bodyScaleY };
            }
        };

        [[nodiscard]] LayoutTransform computeLayout (juce::Rectangle<int> bounds) const noexcept;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, int paramIndex, const char* paramId);
        void setParamWithGesture (int paramIndex, float value);
        void stepParamByKey (int paramIndex, int dir, bool fine);
        void showSyncRateMenu (juce::Component& anchor);
        [[nodiscard]] float currentParamValue (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour primaryAccent() const noexcept;
        [[nodiscard]] juce::Colour rightChannelColour() const noexcept;
        [[nodiscard]] juce::Colour warmAccent() const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour readableAccent (juce::Colour base) const noexcept;
        void syncReadoutTexts();
        void invalidateCurveCache();
        void ensureSettledCycle() const;
        [[nodiscard]] double computeMeterBeatsPerBar (int& numOut, int& denOut, bool& hasMeterOut) const noexcept;
        [[nodiscard]] double computeWindowCycles() const noexcept;
        void updatePlayheadFromRuntime();

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;

        bool refreshing = false;
        bool bypassed = false;
        int mode = 0;
        bool syncOn = true;
        int shape = 0;
        float cachedRateHz = 2.0f;
        int cachedSyncRate = 4;
        float cachedDepth = 0.70f;
        float cachedPhaseDeg = 0.0f;
        float cachedSmooth = 0.20f;
        float cachedOutputDb = 0.0f;

        int localSpan = 4;            // strictly local UI state: 1, 2, or 4 (bars in Sync, cycles in Free)
        bool reducedMotion = false;
        bool inspecting = false;
        double inspectNorm = 0.0;
        int focusOverrideForTest = -1;

        dsp::mrTremolo::Telemetry tel {};
        InsertTelemetry insertTelemetry {};
        ui::LiveLevels levels;
        bool hasPlayhead = false;
        double playheadNorm = 0.0;
        double freeUnwrappedPhase = 0.0;
        float lastTelPhase = -1.0f;
        double lastObservedBpm = 120.0;
        int partialRepaintCount = 0;

        mutable bool settledDirty = true;
        mutable SettledCycle settledCache {};
        mutable double settledRateHz = 4.0;

        std::unique_ptr<BinarySegmented> modeSegmented;
        std::unique_ptr<BinarySegmented> clockSegmented;

        ui::Knob rateKnob     { 0.1, 20.0, 2.0, ui::colour::accent };
        ui::Knob syncRateKnob { 0.0, 10.0, 4.0, ui::colour::accent };
        ui::Knob depthKnob    { 0.0, 1.0, 0.70, ui::colour::accent };
        ui::Knob phaseKnob    { 0.0, 180.0, 0.0, ui::colour::accent };
        ui::Knob smoothKnob   { 0.0, 1.0, 0.20, ui::colour::accent };
        ui::Knob outputKnob   { -12.0, 12.0, 0.0, ui::colour::accent };

        // Readout pills for the 6 dial-backed params (rate, syncRate, depth, phaseDeg, smooth, outputDb)
        std::unique_ptr<ValueReadout> rateReadout;
        std::unique_ptr<ValueReadout> syncRateReadout;
        std::unique_ptr<ValueReadout> depthReadout;
        std::unique_ptr<ValueReadout> phaseReadout;
        std::unique_ptr<ValueReadout> smoothReadout;
        std::unique_ptr<ValueReadout> outputReadout;

        std::unique_ptr<ShapePreview> shapePreview;
        std::unique_ptr<WaveformSelector> waveformSelector;
        std::unique_ptr<OutputMeter> outputMeter;
        std::unique_ptr<SpanSegmented> spanSegmented;
        std::unique_ptr<RhythmPlot> rhythmPlot;
        std::unique_ptr<HelpButton> helpButton;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTremoloView)
    };
}
