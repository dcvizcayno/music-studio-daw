#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrTremolo.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for C2+C3 Mr Tremolo / AutoPan (ADR-0143).
        Matches the approved 560x226 logical front-panel design across all docs/DESIGN.md looks:
          - Top strip with TREMOLO / AUTOPAN mode pills, Tempo SYNC toggle, and animated
            L/R modulation envelope display
          - Bottom 6 rotary controls: RATE (free Hz or musical sync division), DEPTH,
            SHAPE (Sine/Triangle/Soft Square/Saw), PHASE, SMOOTH, and OUTPUT trim
          - Presets button, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrTremoloView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrTremoloView (Studio&, model::Id effectId);
        ~MrTremoloView() override;

        static constexpr int baseWidth = 560;
        static constexpr int baseHeight = 226;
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
        int mode = 0;
        bool syncOn = true;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        dsp::mrTremolo::Telemetry tel {};

        ui::PillToggle powerButton   { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };
        ui::PillToggle tremoloButton { "TREMOLO", ui::colour::accent };
        ui::PillToggle autoPanButton { "AUTOPAN", ui::colour::success };
        ui::PillToggle syncButton    { "SYNC", ui::colour::warning };

        ui::Knob rateKnob     { 0.1, 20.0, 2.0, ui::colour::accent };
        ui::Knob syncRateKnob { 0.0, 10.0, 4.0, ui::colour::accent };
        ui::Knob depthKnob    { 0.0, 1.0, 0.70, ui::colour::success };
        ui::Knob shapeKnob    { 0.0, 3.0, 0.0, ui::colour::accent };
        ui::Knob phaseKnob    { 0.0, 180.0, 0.0, ui::colour::warning };
        ui::Knob smoothKnob   { 0.0, 1.0, 0.20, ui::colour::accent };
        ui::Knob outputKnob   { -12.0, 12.0, 0.0, ui::colour::accent };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTremoloView)
    };
}
