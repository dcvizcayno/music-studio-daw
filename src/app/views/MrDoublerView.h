#pragma once

#include "ViewUtils.h"
#include "../ui/LiveLevels.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrDoubler.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr Doubler (EffectType::mrDoubler).
        960x508 logical artboard inside shared PluginChrome header/footer using pure semantic Look tokens:
          - Upper deck: Stereo Field + Mono Check (left), Time x Detune interactive 2D plane with L/R
            selectors (center), Wet HPF 2nd-order Butterworth plot (right, expands cleanly when genuine
            per-insert stereo peak telemetry is unavailable), and optional OUT stereo peak meter.
          - Lower deck: 8 rotary knobs with editable recessed numerical readouts grouped as Left Voice
            (Time L, Detune L), Right Voice (Time R, Detune R), and Doubles (Drift, Wet HPF, Width, Blend).
          - Footer: PluginChrome Controls - 9, accessible Help dialog bound to built-in mr-doubler guide,
            output state readout, Modulation label, zoom menu, and 50%-200% resize grip. */
    class MrDoublerView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        static constexpr int numParams = 9;
        static constexpr int numKnobs = 8;

        MrDoublerView (Studio&, model::Id effectId);
        ~MrDoublerView() override;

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

        // Pure DSP / coordinate / formatting helpers (callable in headless tests)
        [[nodiscard]] static double computeWetHpfMagnitudeDb (double freqHz,
                                                              float cutoffHz,
                                                              double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static juce::Point<float> voiceLogicalPosition (float timeMs, float detuneCents) noexcept;
        [[nodiscard]] static float stereoHalfAngleDeg (float width, bool monoOn) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        // Interactive & verification API
        void setSelectedVoice (int voiceIndex);
        [[nodiscard]] int selectedVoice() const noexcept { return selectedVoiceIndex; }

        /** Injects genuine post-Blend, post-Mono Check stereo insert output peaks (linear amplitude).
            When not set, the OUT meter is omitted and the Wet HPF plot expands cleanly to fill the deck. */
        void setInsertTelemetry (float peakL, float peakR);
        void clearInsertTelemetry();
        [[nodiscard]] bool hasInsertTelemetry() const noexcept { return insertTelemetryAvailable; }
        [[nodiscard]] const ui::LiveSpectrum& liveDoublesSpectrum() const noexcept { return doublesSpectrum; }

        void setReducedMotionOverride (std::optional<bool> state);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;

        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void toggleMonoCheck();
        void showHelp();
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        // PluginChrome forwarding & test helpers
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        // Headless gesture & timer verification helpers
        void beginGraphDrag (int voiceIndex);
        void updateGraphDragDelta (float deltaTimeMs, float deltaDetuneCt);
        void endGraphDrag();
        [[nodiscard]] bool isGraphGestureActive() const noexcept { return graphGestureActive; }
        void triggerTimerTickForTest();
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }
        [[nodiscard]] double hostSampleRate() const noexcept;

    private:
        struct BodyGeometry
        {
            float ox = 0.0f;
            float oy = 79.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s = 1.0f;

            [[nodiscard]] float px (float lx) const noexcept { return ox + lx * sx; }
            [[nodiscard]] float py (float ly) const noexcept { return oy + (ly - 78.0f) * sy; }
            [[nodiscard]] juce::Rectangle<float> rectF (float lx, float ly, float lw, float lh) const noexcept
            {
                return { px (lx), py (ly), lw * sx, lh * sy };
            }
            [[nodiscard]] juce::Rectangle<int> rect (float lx, float ly, float lw, float lh) const noexcept
            {
                return { juce::roundToInt (px (lx)),
                         juce::roundToInt (py (ly)),
                         std::max (1, juce::roundToInt (lw * sx)),
                         std::max (1, juce::roundToInt (lh * sy)) };
            }
        };

        struct KnobLookAndFeel;
        struct MonoCheckButton;
        struct VoiceSelectButton;
        struct ReadoutButton;
        struct HelpPillButton;
        struct StereoFieldPad;
        struct TimeDetunePlane;
        struct WetHpfPlot;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] BodyGeometry computeBodyGeometry() const noexcept;
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] float readParam (int paramIndex) const;
        void writeParam (int paramIndex, float value, bool checkpoint);
        void writeVoicePair (int voiceIndex, float timeMs, float detuneCt, bool checkpoint);
        void nudgeParam (int paramIndex, float delta);
        void wireKnob (ui::Knob& knob, int paramIndex);
        void openDualVoiceEditor (int voiceIndex, juce::Component& target);
        void openSingleParamEditor (int paramIndex, juce::Component& target);
        void dismissInlineEditors();
        void rebuildStaticPathCache (const BodyGeometry& bg);

        // Semantic theme colour helpers (100% Look-token driven, zero hardcoded hex)
        [[nodiscard]] juce::Colour leftVoiceColour() const noexcept;
        [[nodiscard]] juce::Colour rightVoiceColour() const noexcept;
        [[nodiscard]] juce::Colour amberColour() const noexcept;
        [[nodiscard]] juce::Colour driftColour() const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour cardHairlineColour() const noexcept;
        [[nodiscard]] juce::Colour controlStrokeColour() const noexcept;

        Studio& studio;
        model::Id effectId;

        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;

        // Interactive upper-deck & footer child components (added at z-index 0 behind PluginChrome's ControlsDrawer)
        std::unique_ptr<MonoCheckButton> monoCheckBtn;
        std::unique_ptr<VoiceSelectButton> selectLBtn;
        std::unique_ptr<VoiceSelectButton> selectRBtn;
        std::unique_ptr<StereoFieldPad> stereoFieldPad;
        std::unique_ptr<TimeDetunePlane> timeDetunePlane;
        std::unique_ptr<WetHpfPlot> wetHpfPlot;
        std::unique_ptr<HelpPillButton> helpBtn;

        // 8 lower-deck knobs & editable numerical readouts
        std::array<ui::Knob, numKnobs> knobs {{
            ui::Knob {   5.0,  40.0,  14.0, ui::colour::band4 },
            ui::Knob { -35.0,  35.0,  -9.0, ui::colour::band4 },
            ui::Knob {   5.0,  40.0,  22.0, ui::colour::accent },
            ui::Knob { -35.0,  35.0,  11.0, ui::colour::accent },
            ui::Knob {   0.0,   1.0,  0.35, ui::colour::accent },
            ui::Knob {  20.0, 600.0, 180.0, ui::colour::warning },
            ui::Knob {   0.0,   2.0,  1.50, ui::colour::band4 },
            ui::Knob {   0.0,   1.0,  0.35, ui::colour::accent }
        }};
        std::array<std::unique_ptr<ReadoutButton>, numKnobs> readouts;

        // Active inline editor (dismissed on commit, escape, or ControlsDrawer open)
        std::unique_ptr<juce::TextEditor> inlineEditor;
        int inlineEditorParam = -1;

        // Cached parameter state
        std::array<float, numParams> cachedParams {{ 14.0f, -9.0f, 22.0f, 11.0f, 0.35f, 180.0f, 1.50f, 0.35f, 0.0f }};
        bool bypassed = false;
        int selectedVoiceIndex = 0;

        // Graph 2D drag & gesture state
        bool graphGestureActive = false;
        bool graphDragMoved = false;
        int graphDragVoice = 0;
        int graphGestureChannel = -1;
        float graphDragStartTime = 14.0f;
        float graphDragStartDetune = -9.0f;
        std::string graphGestureTimeId;
        std::string graphGestureDetuneId;

        // Single-param pad drag state (Stereo Field Width / Wet HPF)
        bool padGestureActive = false;
        int padGestureParam = -1;
        int padGestureChannel = -1;

        // Optional genuine insert stereo peak telemetry
        bool insertTelemetryAvailable = false;
        ui::LiveLevels levels;
        ui::LiveSpectrum doublesSpectrum { ui::LiveSpectrum::Side::input };   // the sound the doubles are made from
        float insertPeakL = 0.0f;
        float insertPeakR = 0.0f;

        // Drift illustrative animation phase (suppressed when drift == 0, bypassed, hidden, or reduced motion)
        double driftPhaseSec = 0.0;
        double lastTimerMs = 0.0;
        std::optional<bool> reducedMotionOverride;

        // Cached static background paths (rebuilt only on resize or telemetry layout change)
        int cachedBgW = 0;
        int cachedBgH = 0;
        bool cachedBgMeter = false;
        juce::Path cachedStereoInnerArcs;
        juce::Path cachedStereoOuterArc;
        juce::Path cachedStereoInnerSpokes;
        juce::Path cachedStereoCenterSpoke;
        juce::Path cachedStereoMinorTicks;
        juce::Path cachedStereoMajorTicks;
        juce::Path cachedMapGrid;
        juce::Path cachedMapZeroLine;
        juce::Path cachedHpfMinorGrid;
        juce::Path cachedHpfMajorGrid;
        juce::Path cachedHpfZeroLine;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrDoublerView)
    };
}
