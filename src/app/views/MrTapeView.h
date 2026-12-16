#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrTape.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for D4 Mr Tape (ADR-0148, ADR-0195, ADR-0196).
        Full 960x508 All Plugins UI Framework v5 chassis with PluginChrome header & footer,
        animated twin magnetic tape reels (1.6 / 3.2 / 6.4 rad/s, reduced motion supported),
        7.5 / 15 / 30 IPS speed selector, default-OFF tape hiss switch, and 6 v5 rotary controls. */
    class MrTapeView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        MrTapeView (Studio&, model::Id effectId);
        ~MrTapeView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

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
        std::unique_ptr<PluginChrome> chrome;

        bool bypassed = false;
        int speed = 1;
        bool noiseOn = false;
        dsp::mrTape::Telemetry tel {};

        ui::Segmented speedSelector { { { "7.5 IPS", {}, "Warm vintage 55 Hz head bump, thicker saturation" },
                                        { "15 IPS",  {}, "Classic studio 85 Hz head bump, balanced saturation" },
                                        { "30 IPS",  {}, "Mastering-grade 120 Hz head bump, open top end" } } };
        ui::PillSwitch noiseSwitch { "Hiss: On (-68 dB)", "Hiss: Off (Silent)", ui::colour::accent };

        ui::Knob driveKnob  { 0.0, 24.0, 4.0, ui::colour::accent };
        ui::Knob bumpKnob   { 0.0, 6.0, 1.5, ui::colour::accent };
        ui::Knob hfRollKnob { 6000.0, 20000.0, 15000.0, ui::colour::accent };
        ui::Knob wowKnob    { 0.0, 1.0, 0.0, ui::colour::accent };
        ui::Knob mixKnob    { 0.0, 1.0, 1.0, ui::colour::accent };
        ui::Knob outputKnob { -18.0, 12.0, 0.0, ui::colour::accent };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTapeView)
    };
}
