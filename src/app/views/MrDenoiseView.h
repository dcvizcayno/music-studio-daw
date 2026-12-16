#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrDenoise.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for B2 Mr Denoise (ADR-0141).
        Matches the approved 580x248 logical front-panel design across all docs/DESIGN.md looks:
          - Top 32-band Spectral Profile & Live Attenuation Visualizer (live input fill + dashed noise floor)
          - Bottom-left Noise Profile Capture card: LEARN NOISE, RESET, and safe LISTEN: NOISE ONLY
          - Bottom-right 4 controls: Reduction Cap (0..24 dB), Sensitivity (-12..+12 dB), Smoothing, Output
          - Presets button, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrDenoiseView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrDenoiseView (Studio&, model::Id effectId);
        ~MrDenoiseView() override;

        static constexpr int baseWidth = 580;
        static constexpr int baseHeight = 248;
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
        dsp::mrDenoise::Telemetry tel;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };

        ui::PillToggle learnButton { "LEARN NOISE", ui::colour::danger };
        juce::TextButton resetButton { "RESET" };
        ui::PillToggle noiseOnlyButton { "LISTEN: NOISE ONLY", ui::colour::warning };

        ui::Knob reductionKnob   { 0.0, 24.0, 12.0, ui::colour::accent };
        ui::Knob sensitivityKnob { -12.0, 12.0, 0.0, ui::colour::warning };
        ui::Knob smoothingKnob   { 0.0, 1.0, 0.45, ui::colour::success };
        ui::Knob outputKnob      { -12.0, 12.0, 0.0, ui::colour::accent };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrDenoiseView)
    };
}
