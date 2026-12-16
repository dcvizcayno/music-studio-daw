#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrGlue.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for A2 Mr Glue (ADR-0137).
        Matches the approved 580x244 logical front-panel design across all docs/DESIGN.md looks:
          - Prominent 0..-20 dB Gain Reduction meter with calibrated ticks & numeric dB readout
          - 7 bus-compressor controls: Threshold, stepped Ratio (2:1/4:1/10:1), stepped Attack,
            stepped Release + Auto, detector-only SC HPF, Makeup, and aligned parallel Mix
          - External Sidechain key selector, Presets button, single host ACTIVE/BYPASSED pill,
            and 50%-200% aspect-locked corner resize handle. */
    class MrGlueView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        MrGlueView (Studio&, model::Id effectId);
        ~MrGlueView() override;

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
        float reductionDb = 0.0f;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };
        juce::ComboBox keyBox;

        ui::Knob threshKnob  { -40.0, 0.0, -12.0, ui::colour::accent };
        ui::Knob ratioKnob   { 0.0, 2.0, 1.0, ui::colour::warning };
        ui::Knob attackKnob  { 0.0, 5.0, 4.0, ui::colour::accent };
        ui::Knob releaseKnob { 0.0, 4.0, 4.0, ui::colour::success };
        ui::Knob scHpfKnob   { 20.0, 250.0, 60.0, ui::colour::accent };
        ui::Knob makeupKnob  { 0.0, 20.0, 0.0, ui::colour::accent };
        ui::Knob mixKnob     { 0.0, 1.0, 1.0, ui::colour::success };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrGlueView)
    };
}
