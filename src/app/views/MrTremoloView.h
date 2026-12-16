#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrTremolo.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for C2+C3 Mr Tremolo / AutoPan (ADR-0143, ADR-0196).
        Full 960x508 All Plugins UI Framework v5 chassis with PluginChrome header & footer,
        Tremolo / AutoPan mode selector, Tempo Sync switch, live L/R modulation waveform plot,
        and 6 v5 rotary controls with compact accent inset readout pills. */
    class MrTremoloView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrTremoloView (Studio&, model::Id effectId);
        ~MrTremoloView() override;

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
        int mode = 0;
        bool syncOn = true;
        dsp::mrTremolo::Telemetry tel {};

        ui::Segmented modeSelector { { { "Tremolo", {}, "Stereo amplitude modulation" },
                                       { "AutoPan", {}, "Constant-power (-3 dB) stereo panning" } } };
        ui::PillSwitch syncSwitch { "Tempo Sync", "Free Hz", ui::colour::accent };

        ui::Knob rateKnob     { 0.1, 20.0, 2.0, ui::colour::accent };
        ui::Knob syncRateKnob { 0.0, 10.0, 4.0, ui::colour::accent };
        ui::Knob depthKnob    { 0.0, 1.0, 0.70, ui::colour::accent };
        ui::Knob shapeKnob    { 0.0, 3.0, 0.0, ui::colour::accent };
        ui::Knob phaseKnob    { 0.0, 180.0, 0.0, ui::colour::accent };
        ui::Knob smoothKnob   { 0.0, 1.0, 0.20, ui::colour::accent };
        ui::Knob outputKnob   { -12.0, 12.0, 0.0, ui::colour::accent };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTremoloView)
    };
}
