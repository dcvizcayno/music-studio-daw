#pragma once

#include "ViewUtils.h"
#include "../ui/LiveLevels.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/Space.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ms::app
{
    /** Mr Echo Delay v5.1 native JUCE editor:
        960x508 unified layout using PluginChrome and pure semantic Look tokens:
          - Upper deck (16, 77, 928x242):
              * Left: Echo Spread polar timing fan (24, 85, 396x226) driven by ms::dsp::echo::times,
                independent of Width, with L/R accessible halves, silent cursor preview toggle, and
                dual-timing editor trigger.
              * Right: Paired L/R Repeat Timeline (428, 85, 508x226) with live host BPM, Sync toggle,
                L/R interactive timing chips (with R offset in Sync mode and Mono indicator),
                nominal feedback stem plot (-60 dB cutoff, 12-return cap, 0% = single tap),
                and direct Width and Duck access (with distinct live ducking reduction readout).
          - Lower deck (16, 329, 928x129): Character, Mode, Time L / Free L, Time R / Free R
            (or R stored in Mono), Feedback (or Detune in Doubler), and Mix.
          - Footer: PluginChrome Controls - 17, real channel, real ducking Key selector, Space, zoom.
        Isolated strictly to EffectType::echoDelay; ordinary Delay and shared editors remain untouched. */
    class MrEchoDelayView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        MrEchoDelayView (Studio&, model::Id effectId);
        ~MrEchoDelayView() override;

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

        // Pure timing & repeat presentation helpers (tested directly against E01-E10)
        struct TimingSnapshot
        {
            double leftMs = 250.0;
            double rightMs = 250.0;
            double scaleMs = 250.0;
            double deltaMs = 0.0;       // exact R - L before rounding
            double leftAngleDeg = -79.07;
            double rightAngleDeg = 79.07;
            double hostBpm = 120.0;
            dsp::echo::Mode mode = dsp::echo::Mode::stereo;
            bool sync = true;
            float feedback = 0.30f;
        };

        struct RepeatEvent
        {
            double timeMs = 0.0;
            int channel = 0;            // 0 = L (upper), 1 = R (lower)
            double gain = 1.0;          // 1.0 for first return, feedback^(n-1) thereafter
        };

        [[nodiscard]] static TimingSnapshot computeTiming (const std::array<float, 17>& values, double hostBpm) noexcept;
        [[nodiscard]] static std::vector<RepeatEvent> computeRepeatPlan (const TimingSnapshot& timing);
        [[nodiscard]] static double computeTimelineSpanMs (double maxEventMs) noexcept;
        /** The ruler's length for these timings. */
        [[nodiscard]] static double timelineSpanFor (const TimingSnapshot& timing);
        /** How loud sound that went in `ageMs` ago is when it next comes back on that side, before Mix:
            each repeat's own gain at that repeat, evenly falling in dB between them (ADR-0209). */
        [[nodiscard]] static double trailGain (const std::vector<RepeatEvent>& events, const TimingSnapshot& timing, double ageMs, int side);
        [[nodiscard]] const ui::LiveLevels& liveLevels() const noexcept { return levels; }
        [[nodiscard]] static juce::String formatSpreadSummary (const TimingSnapshot& timing);
        [[nodiscard]] static juce::String formatAxisTime (double ms);
        [[nodiscard]] static juce::String formatBeatsShortcut (double beats);
        [[nodiscard]] static juce::String formatParamReadout (int paramIndex, double value);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;

        // Exposed for tests & host verification
        [[nodiscard]] TimingSnapshot currentTimingSnapshot() const;
        [[nodiscard]] std::string primarySlotParamId (int slot) const; // slot 0..3 -> TimeL, TimeR, Fb/Detune, Mix
        [[nodiscard]] juce::String primarySlotLabel (int slot) const;
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void toggleSync();
        void setModeChoice (int modeIdx);
        void setCharacterChoice (int charIdx);
        void toggleVisualPreviewPlay();
        [[nodiscard]] bool isVisualPreviewPlaying() const noexcept { return visualPlaying; }
        void setPreviewDuckingReductionDb (float db);
        [[nodiscard]] float currentDuckingReductionDb() const noexcept { return reductionDb; }
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

    private:
        struct KnobLookAndFeel;
        struct SyncToggleButton;
        struct IconSquareButton;
        struct TimeChipButton;
        struct InlineStatButton;
        struct FanHitButton;
        struct ValueReadoutButton;
        struct EchoDeckCanvas;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void rebindDynamicSlots (bool syncOn, dsp::echo::Mode mode);
        void endActiveGesture();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] std::array<float, 17> effectiveParamValues() const;
        [[nodiscard]] float readEffectiveParam (int paramIndex) const;
        void writeParam (int paramIndex, float value, bool checkpoint);
        void wireKnob (ui::Knob& knob, int slotIndex);
        void openParamEditorCallout (const std::vector<int>& paramIndices, const juce::String& title, juce::Component& target);
        void showNoteShortcutMenu (int paramIndex, juce::Component& target);

        [[nodiscard]] juce::Colour leftTraceColour() const noexcept;
        [[nodiscard]] juce::Colour rightTraceColour() const noexcept;

        Studio& studio;
        model::Id effectId;

        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;
        std::unique_ptr<EchoDeckCanvas> deckCanvas;

        // Upper deck interactive children
        std::unique_ptr<IconSquareButton> visualPlayBtn;
        std::unique_ptr<IconSquareButton> timingEditBtn;
        std::unique_ptr<FanHitButton> leftFanHit;
        std::unique_ptr<FanHitButton> rightFanHit;
        std::unique_ptr<SyncToggleButton> syncBtn;
        std::unique_ptr<TimeChipButton> leftChip;
        std::unique_ptr<TimeChipButton> rightChip;
        std::unique_ptr<InlineStatButton> widthBtn;
        std::unique_ptr<InlineStatButton> duckBtn;

        // Lower deck controls (Character, Mode, plus 4 dynamic rotary slots)
        juce::ComboBox characterBox;
        juce::ComboBox modeBox;
        std::array<ui::Knob, 4> slotKnobs {{
            ui::Knob { 0.0625, 2.0,  0.5,  ui::colour::accent },
            ui::Knob { 0.0625, 2.0,  0.5,  ui::colour::accent },
            ui::Knob { 0.0,    0.95, 0.30, ui::colour::accent },
            ui::Knob { 0.0,    1.0,  0.25, ui::colour::accent }
        }};
        std::array<int, 4> slotParamIndices { {
            dsp::echo::beatsLeftIndex,
            dsp::echo::beatsRightIndex,
            dsp::echo::feedbackIndex,
            dsp::echo::mixIndex
        } };
        std::array<std::unique_ptr<ValueReadoutButton>, 4> slotReadouts;

        // Gesture tracking for safe Mode / Sync rebinding
        int activeGestureSlot = -1;
        std::string activeGestureParamId;

        bool bypassed = false;
        bool refreshing = false;
        bool visualPlaying = false;
        double visualPhaseSec = 0.0;
        double lastTimerMs = 0.0;
        float reductionDb = 0.0f;
        bool usePreviewReduction = false;
        TimingSnapshot cachedTiming {};
        ui::LiveLevels levels;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrEchoDelayView)
    };
}
