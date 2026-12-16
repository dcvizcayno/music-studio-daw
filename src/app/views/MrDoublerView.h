#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrDoubler.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for A4 Mr Doubler (ADR-0139, v5 PluginChrome). */
    class MrDoublerView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrDoublerView (Studio&, model::Id effectId);
        ~MrDoublerView() override;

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

        std::unique_ptr<PluginChrome> chrome;
        ui::PillToggle monoCheckButton { "MONO CHECK", ui::colour::warning };

        ui::Knob timeLKnob   { 5.0, 40.0, 14.0, ui::colour::accent };
        ui::Knob detLKnob    { -35.0, 35.0, -9.0, ui::colour::accent };
        ui::Knob timeRKnob   { 5.0, 40.0, 22.0, ui::colour::accent };
        ui::Knob detRKnob    { -35.0, 35.0, 11.0, ui::colour::accent };
        ui::Knob driftKnob   { 0.0, 1.0, 0.35, ui::colour::accent };
        ui::Knob wetHpfKnob  { 20.0, 600.0, 180.0, ui::colour::accent };
        ui::Knob widthKnob   { 0.0, 2.0, 1.5, ui::colour::accent };
        ui::Knob blendKnob   { 0.0, 1.0, 0.35, ui::colour::accent };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrDoublerView)
    };
}
