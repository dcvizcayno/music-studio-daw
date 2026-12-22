#pragma once

#include "ViewUtils.h"
#include "../ui/LiveLevels.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrFlanger.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for C1 Mr Flanger (ADR-0142 / v5.1).
        960x508 unified layout using shared PluginChrome and pure semantic Look tokens:
          - Left bank (12, 78, 208x378): Free/Sync selector, main Rate (Hz) or Division (1/16..8 bars)
            rotary dial at (116, 207) r=55, and secondary Depth (68, 366) + Delay (164, 366) r=31 dials
            with editable tabular value fields. Free Rate and Sync Division stay independent.
          - Center Stereo LFO panel (228, 78, 504x378): Sweep (one cycle, L solid accent, R dashed cyan)
            and X/Y modulation geometry views, effective frequency readout, interactive local-only scrub
            inspection, live LEFT / PHASE / RIGHT delay readouts, and conditional stereo IN/OUT peak
            meter wells (omitted with expanded plot when authoritative insert peaks are unavailable).
          - Right bank (740, 78, 208x378): Negative/Positive bipolar sign shortcuts, main bipolar
            Feedback dial at (844, 207) r=55 (clockwise cyan positive, counterclockwise amber negative,
            unselected at zero), and secondary Phase (796, 366) + Mix (892, 366) r=31 dials.
          - Footer extensions: accessible Help button (mr-flanger guide) and cycle/BPM/bypass readout. */
    class MrFlangerView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrFlangerView (Studio&, model::Id effectId);
        ~MrFlangerView() override;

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

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void parentHierarchyChanged() override;
        void mouseDown (const juce::MouseEvent&) override;

        /** Optional authoritative isolated insert peaks (never synthesized in production). */
        struct InsertTelemetry
        {
            bool hasPeaks = false;
            float inPeakL = 0.0f;
            float inPeakR = 0.0f;
            float outPeakL = 0.0f;
            float outPeakR = 0.0f;
        };

        /** Pure math helpers (callable directly in headless tests). */
        [[nodiscard]] static double clampHostBpm (double bpm) noexcept;
        [[nodiscard]] static double computeEffectiveRateHz (bool syncOn, float freeRateHz, int syncChoiceIndex, double hostBpm) noexcept;
        [[nodiscard]] static double computeCycleSeconds (bool syncOn, float freeRateHz, int syncChoiceIndex, double hostBpm) noexcept;
        [[nodiscard]] static double computeMaxSpanMs (double baseDelayMs) noexcept;
        [[nodiscard]] static double computeChannelDelayMs (double baseDelayMs, double depth, double phaseDeg, int channelIndex, double cyclePhase01) noexcept;
        [[nodiscard]] static juce::Point<double> computeXyNormalized (double depth, double phaseDeg, double cyclePhase01) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatCycleDuration (double seconds);
        [[nodiscard]] static juce::String formatRateHzCompact (double hz);

        // Editor state & test/QA inspection hooks
        void setXyMode (bool xy);
        [[nodiscard]] bool isXyMode() const noexcept { return xyMode; }
        void setSyncMode (bool sync);
        [[nodiscard]] bool isSyncMode() const noexcept { return syncOn; }
        void applyFeedbackSign (bool positive);
        [[nodiscard]] bool isBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool isHeaderActiveOn() const noexcept;
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);

        void setInsertTelemetry (const InsertTelemetry& t);
        void clearInsertTelemetry();
        [[nodiscard]] const InsertTelemetry& currentInsertTelemetry() const noexcept { return insertTel; }
        [[nodiscard]] bool hasInsertMetersVisible() const noexcept { return insertTel.hasPeaks; }

        void setTelemetryForTest (const dsp::mrFlanger::Telemetry& t);
        void clearTelemetryForTest();
        void setInspectPhaseForTest (std::optional<float> phase01);
        [[nodiscard]] float displayedPhase01() const noexcept;
        void setReducedMotionForTest (bool stationary);
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }
        void syncAutomationNow();

        // Chrome & Help helpers
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        void showHelp();
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        // Focus & geometry accessors for headless tests
        void focusRateKnobForTest();
        void focusFeedbackKnobForTest();
        void clearFocusOverrideForTest();
        [[nodiscard]] juce::Rectangle<int> rateKnobBounds() const noexcept { return rateKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> syncRateKnobBounds() const noexcept { return syncRateKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> depthKnobBounds() const noexcept { return depthKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> delayKnobBounds() const noexcept { return delayKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> feedbackKnobBounds() const noexcept { return feedbackKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> phaseKnobBounds() const noexcept { return phaseKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> mixKnobBounds() const noexcept { return mixKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> plotBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> helpButtonBounds() const noexcept;

    private:
        struct KnobLookAndFeel;
        struct ModeSegmented;
        struct SignSegmented;
        struct ViewSegmented;
        struct MainLabelButton;
        struct ValueReadout;
        struct LfoDisplay;
        struct HelpButton;

        struct LayoutTransform
        {
            float ox = 0.0f;
            float oy = 0.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s  = 1.0f;
            float bodyTop = 78.0f;
            float bodyScaleY = 1.0f;

            [[nodiscard]] float mapX (float lx) const noexcept { return ox + lx * sx; }
            [[nodiscard]] float mapY (float ly) const noexcept { return oy + bodyTop + (ly - 78.0f) * bodyScaleY; }
            [[nodiscard]] juce::Rectangle<float> bodyRectF (float lx, float ly, float lw, float lh) const noexcept
            {
                return { mapX (lx), mapY (ly), lw * sx, lh * bodyScaleY };
            }
            [[nodiscard]] juce::Rectangle<int> bodyRect (float lx, float ly, float lw, float lh) const noexcept
            {
                const auto r = bodyRectF (lx, ly, lw, lh);
                return { juce::roundToInt (r.getX()), juce::roundToInt (r.getY()),
                         std::max (1, juce::roundToInt (r.getWidth())),
                         std::max (1, juce::roundToInt (r.getHeight())) };
            }
        };

        [[nodiscard]] LayoutTransform computeLayout (juce::Rectangle<int> bounds) const noexcept;

        void projectChanged() override;
        void timerCallback() override;
        void updateTimerState();
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] double hostBpm() const noexcept;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParamWithGesture (const char* paramId, float value);
        void beginGestureFor (const char* paramId);
        void endActiveGesture();
        void wireKnob (ui::Knob&, int paramIndex, const char* paramId);
        void openInlineEditorForParam (int paramIndex, juce::Rectangle<int> anchorBounds);
        void closeInlineEditor (bool commit);

        // Semantic Look colour helpers (zero hardcoded hex)
        [[nodiscard]] juce::Colour accentColour() const noexcept;
        [[nodiscard]] juce::Colour secondaryColour() const noexcept;
        [[nodiscard]] juce::Colour negativeColour() const noexcept;
        [[nodiscard]] juce::Colour feedbackColour() const noexcept;
        [[nodiscard]] juce::Colour mutedColour() const noexcept;
        [[nodiscard]] juce::Colour paramColour (int paramIndex) const noexcept;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool syncOn = false;
        bool xyMode = false;
        bool reducedMotion = false;
        bool hasLiveTelemetry = false;
        bool testTelemetryActive = false;

        float paramRate = 0.35f;
        int paramSyncChoice = 6;
        float paramDepth = 0.65f;
        float paramDelayMs = 2.4f;
        float paramFeedback = 0.45f;
        float paramPhaseDeg = 90.0f;
        float paramMix = 0.50f;
        double lastKnownBpm = 120.0;

        dsp::mrFlanger::Telemetry tel {};
        InsertTelemetry insertTel {};
        ui::LiveLevels levels;
        std::optional<float> inspectPhase;
        const char* activeGestureParamId = nullptr;
        int focusOverrideParam = -1;

        std::unique_ptr<KnobLookAndFeel> knobLnf;
        std::unique_ptr<juce::KeyListener> knobKeyListener;

        // Body controls (added BEFORE PluginChrome so ControlsDrawer stays on top)
        std::unique_ptr<ModeSegmented> modeSegmented;
        std::unique_ptr<SignSegmented> signSegmented;
        std::unique_ptr<ViewSegmented> viewSegmented;
        std::unique_ptr<LfoDisplay> lfoDisplay;

        ui::Knob rateKnob     { 0.02, 8.0, 0.35, ui::colour::accent };
        ui::Knob syncRateKnob { 0.0, 9.0, 6.0, ui::colour::accent };
        ui::Knob depthKnob    { 0.0, 1.0, 0.65, ui::colour::accent };
        ui::Knob delayKnob    { 0.3, 12.0, 2.4, ui::colour::accent };
        ui::Knob feedbackKnob { -0.95, 0.95, 0.45, ui::colour::accent };
        ui::Knob phaseKnob    { 0.0, 180.0, 90.0, ui::colour::accent };
        ui::Knob mixKnob      { 0.0, 1.0, 0.50, ui::colour::accent };

        std::unique_ptr<MainLabelButton> rateLabelBtn;
        std::unique_ptr<MainLabelButton> feedbackLabelBtn;
        std::unique_ptr<ValueReadout> depthReadout;
        std::unique_ptr<ValueReadout> delayReadout;
        std::unique_ptr<ValueReadout> phaseReadout;
        std::unique_ptr<ValueReadout> mixReadout;
        std::unique_ptr<HelpButton> helpBtn;

        std::unique_ptr<juce::TextEditor> inlineEditor;
        int inlineEditParamIndex = -1;
        bool closingInlineEditor = false;

        std::unique_ptr<PluginChrome> chrome;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrFlangerView)
    };
}
