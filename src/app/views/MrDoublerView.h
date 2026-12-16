#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrDoubler.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for A4 Mr Doubler (ADR-0139).
        Matches the approved 560x240 logical front-panel design across all docs/DESIGN.md looks:
          - Top Stereo Field Visualizer showing stable DRY center and live L/R voice positions
            reflecting Time, Detune, Width, Blend, and Mono Check collapse
          - 8 controls: Time L, Detune L, Time R, Detune R, Drift, Wet HPF, Width, Blend
          - MONO CHECK pill, Presets button, single host ACTIVE/BYPASSED pill, and
            50%-200% aspect-locked corner resize handle. */
    class MrDoublerView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrDoublerView (Studio&, model::Id effectId);
        ~MrDoublerView() override;

        static constexpr int baseWidth = 560;
        static constexpr int baseHeight = 240;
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
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };
        ui::PillToggle monoCheckButton { "MONO CHECK", ui::colour::warning };

        ui::Knob timeLKnob   { 5.0, 40.0, 14.0, ui::colour::accent };
        ui::Knob detLKnob    { -35.0, 35.0, -9.0, ui::colour::accent };
        ui::Knob timeRKnob   { 5.0, 40.0, 22.0, ui::colour::success };
        ui::Knob detRKnob    { -35.0, 35.0, 11.0, ui::colour::success };
        ui::Knob driftKnob   { 0.0, 1.0, 0.35, ui::colour::warning };
        ui::Knob wetHpfKnob  { 20.0, 600.0, 180.0, ui::colour::accent };
        ui::Knob widthKnob   { 0.0, 2.0, 1.5, ui::colour::accent };
        ui::Knob blendKnob   { 0.0, 1.0, 0.35, ui::colour::success };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrDoublerView)
    };
}
