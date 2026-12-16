#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrFlanger.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for C1 Mr Flanger (ADR-0142, v5 PluginChrome). */
    class MrFlangerView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrFlangerView (Studio&, model::Id effectId);
        ~MrFlangerView() override;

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

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;

    private:
        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool syncOn = false;
        dsp::mrFlanger::Telemetry tel {};

        std::unique_ptr<PluginChrome> chrome;
        ui::PillToggle syncButton { "SYNC: OFF", ui::colour::accent };

        ui::Knob rateKnob     { 0.02, 8.0, 0.35, ui::colour::accent };
        ui::Knob syncRateKnob { 0.0, 9.0, 6.0, ui::colour::accent };
        ui::Knob depthKnob    { 0.0, 1.0, 0.65, ui::colour::accent };
        ui::Knob delayKnob    { 0.3, 12.0, 2.4, ui::colour::accent };
        ui::Knob feedbackKnob { -0.95, 0.95, 0.45, ui::colour::accent };
        ui::Knob phaseKnob    { 0.0, 180.0, 90.0, ui::colour::accent };
        ui::Knob mixKnob      { 0.0, 1.0, 0.50, ui::colour::accent };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrFlangerView)
    };
}
