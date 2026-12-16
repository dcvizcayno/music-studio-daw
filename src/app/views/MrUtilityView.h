#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrUtility.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for R1+R2 Mr Utility (ADR-0136).
        Matches the approved 500x204 logical front-panel design across all docs/DESIGN.md looks:
          - Calibrated Trim (-36..+36 dB), Stereo Width (0..200%), and Balance (L100..C..R100) knobs
          - Phase & Channel switches: Invert L, Invert R, Mono, Swap L/R
          - Live center-zero Stereo Phase Correlation meter (-1 .. 0 .. +1) with numeric readout
          - Single host ACTIVE / BYPASSED pill, Presets button, and 50%-200% aspect-locked resize handle. */
    class MrUtilityView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrUtilityView (Studio&, model::Id effectId);
        ~MrUtilityView() override;

        static constexpr int baseWidth = 500;
        static constexpr int baseHeight = 204;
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
        void wireToggle (ui::PillToggle&, const char* paramId);
        void showScaleMenu (juce::Point<int> screenPoint);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool hasSignal = false;
        float correlation = 0.0f;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };

        ui::Knob trimKnob    { -36.0, 36.0, 0.0, ui::colour::accent };
        ui::Knob widthKnob   { 0.0, 2.0, 1.0, ui::colour::success };
        ui::Knob balanceKnob { -1.0, 1.0, 0.0, ui::colour::accent };

        ui::PillToggle invLButton { "INV L", ui::colour::warning };
        ui::PillToggle invRButton { "INV R", ui::colour::warning };
        ui::PillToggle monoButton { "MONO", ui::colour::accent };
        ui::PillToggle swapButton { "SWAP L/R", ui::colour::accent };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrUtilityView)
    };
}
