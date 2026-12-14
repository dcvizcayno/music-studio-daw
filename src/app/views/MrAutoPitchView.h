#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrAutoPitch.h>

#include <cstdint>
#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for B1 Mr AutoPitch (ADR-0140).
        Matches the approved 640x278 logical front-panel design across all docs/DESIGN.md looks:
          - Key & Scale selectors plus interactive clickable 12-note Allowed-Note Keyboard
          - Live Detected -> Target pitch display, Voiced confidence badge, and center-zero correction bar
          - 6 vocal correction controls: Retune, Strength, Tolerance, Smooth, Voiced Gate, A4 Ref
          - Presets button, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrAutoPitchView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        MrAutoPitchView (Studio&, model::Id effectId);
        ~MrAutoPitchView() override;

        static constexpr int baseWidth = 640;
        static constexpr int baseHeight = 278;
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
        [[nodiscard]] int hitTestKey (juce::Point<int> p) const noexcept;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        int currentKey = 0;
        int currentScaleIdx = 1;
        std::uint16_t activeMask = 0b101010110101u;
        dsp::mrAutoPitch::Telemetry tel;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };
        juce::ComboBox keyBox;
        juce::ComboBox scaleBox;

        ui::Knob retuneKnob   { 0.0, 250.0, 25.0, ui::colour::accent };
        ui::Knob strengthKnob { 0.0, 1.0, 0.85, ui::colour::success };
        ui::Knob tolKnob      { 0.0, 50.0, 8.0, ui::colour::accent };
        ui::Knob smoothKnob   { 0.0, 1.0, 0.35, ui::colour::accent };
        ui::Knob gateKnob     { 0.2, 0.9, 0.55, ui::colour::warning };
        ui::Knob refKnob      { 430.0, 450.0, 440.0, ui::colour::accent };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrAutoPitchView)
    };
}
