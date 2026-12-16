#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrGlue.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for A2 Mr Glue (ADR-0137, v5 PluginChrome). */
    class MrGlueView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        MrGlueView (Studio&, model::Id effectId);
        ~MrGlueView() override;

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
        float reductionDb = 0.0f;

        std::unique_ptr<PluginChrome> chrome;

        ui::Knob threshKnob  { -40.0, 0.0, -12.0, ui::colour::accent };
        ui::Knob ratioKnob   { 0.0, 2.0, 1.0, ui::colour::accent };
        ui::Knob attackKnob  { 0.0, 5.0, 4.0, ui::colour::accent };
        ui::Knob releaseKnob { 0.0, 4.0, 4.0, ui::colour::accent };
        ui::Knob scHpfKnob   { 20.0, 250.0, 60.0, ui::colour::accent };
        ui::Knob makeupKnob  { 0.0, 20.0, 0.0, ui::colour::accent };
        ui::Knob mixKnob     { 0.0, 1.0, 1.0, ui::colour::accent };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrGlueView)
    };
}
