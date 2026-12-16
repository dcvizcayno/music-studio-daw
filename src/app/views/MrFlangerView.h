#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrFlanger.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for C1 Mr Flanger (ADR-0142).
        Matches the approved 540x218 logical front-panel design across all docs/DESIGN.md looks:
          - Top animated L/R LFO sweep visualizer + Tempo SYNC pill toggle
          - Bottom 6 rotary controls: RATE (free Hz or musical sync division), DEPTH, DELAY,
            bipolar FEEDBACK, STEREO PHASE, and MIX
          - Presets button, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrFlangerView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrFlangerView (Studio&, model::Id effectId);
        ~MrFlangerView() override;

        static constexpr int baseWidth = 540;
        static constexpr int baseHeight = 218;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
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

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;

    private:
        struct ResizeHandle;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);
        void showScaleMenu (juce::Point<int> screenPoint);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool syncOn = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        dsp::mrFlanger::Telemetry tel {};

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };
        ui::PillToggle syncButton { "SYNC: OFF", ui::colour::accent };

        ui::Knob rateKnob     { 0.02, 8.0, 0.35, ui::colour::accent };
        ui::Knob syncRateKnob { 0.0, 9.0, 6.0, ui::colour::accent };
        ui::Knob depthKnob    { 0.0, 1.0, 0.65, ui::colour::accent };
        ui::Knob delayKnob    { 0.3, 12.0, 2.4, ui::colour::accent };
        ui::Knob feedbackKnob { -0.95, 0.95, 0.45, ui::colour::warning };
        ui::Knob phaseKnob    { 0.0, 180.0, 90.0, ui::colour::success };
        ui::Knob mixKnob      { 0.0, 1.0, 0.50, ui::colour::success };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrFlangerView)
    };
}
