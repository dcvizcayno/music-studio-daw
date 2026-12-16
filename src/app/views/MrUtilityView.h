#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrUtility.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for R1+R2 Mr Utility (ADR-0136, v5 PluginChrome). */
    class MrUtilityView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrUtilityView (Studio&, model::Id effectId);
        ~MrUtilityView() override;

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
        void wireToggle (ui::PillToggle&, const char* paramId);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool hasSignal = false;
        float correlation = 0.0f;

        std::unique_ptr<PluginChrome> chrome;

        ui::Knob trimKnob    { -36.0, 36.0, 0.0, ui::colour::accent };
        ui::Knob widthKnob   { 0.0, 2.0, 1.0, ui::colour::accent };
        ui::Knob balanceKnob { -1.0, 1.0, 0.0, ui::colour::accent };

        ui::PillToggle invLButton { "INV L", ui::colour::warning };
        ui::PillToggle invRButton { "INV R", ui::colour::warning };
        ui::PillToggle monoButton { "MONO", ui::colour::accent };
        ui::PillToggle swapButton { "SWAP L/R", ui::colour::accent };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrUtilityView)
    };
}
