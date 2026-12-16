#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrTape.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for D4 Mr Tape (ADR-0148).
        Matches the approved 580x244 logical front-panel design across all docs/DESIGN.md looks:
          - Top strip: animated twin magnetic tape reels, 7.5 / 15 / 30 IPS speed pills, and
            NOISE: OFF (SILENT) / ON (-68 dB) tape hiss toggle (default OFF)
          - Bottom 6 rotary controls: DRIVE, HEAD BUMP, HF ROLL, WOW/FLUT, MIX, OUTPUT
          - Presets button, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrTapeView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        MrTapeView (Studio&, model::Id effectId);
        ~MrTapeView() override;

        static constexpr int baseWidth = 580;
        static constexpr int baseHeight = 244;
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
        int speed = 1;
        bool noiseOn = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        dsp::mrTape::Telemetry tel {};

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };

        ui::PillToggle speed75Button { "7.5 IPS", ui::colour::warning };
        ui::PillToggle speed15Button { "15 IPS",  ui::colour::accent };
        ui::PillToggle speed30Button { "30 IPS",  ui::colour::success };
        ui::PillToggle noiseButton   { "NOISE: OFF (SILENT)", ui::colour::warning };

        ui::Knob driveKnob  { 0.0, 24.0, 4.0, ui::colour::warning };
        ui::Knob bumpKnob   { 0.0, 6.0, 1.5, ui::colour::accent };
        ui::Knob hfRollKnob { 6000.0, 20000.0, 15000.0, ui::colour::accent };
        ui::Knob wowKnob    { 0.0, 1.0, 0.0, ui::colour::accent };
        ui::Knob mixKnob    { 0.0, 1.0, 1.0, ui::colour::success };
        ui::Knob outputKnob { -18.0, 12.0, 0.0, ui::colour::success };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTapeView)
    };
}
