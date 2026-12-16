#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrToneShaper.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for D1 Mr Tone Shaper (ADR-0145).
        Matches the approved 500x214 logical front-panel design across all docs/DESIGN.md looks:
          - Minimalist 4-control passive linear faceplate: TONE, BODY, OUTPUT, and I/O toggle
            synchronized with the single host bypass (no conflicting second bypass)
          - Presets button, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrToneShaperView final : public juce::Component,
                                   private Studio::Listener
    {
    public:
        MrToneShaperView (Studio&, model::Id effectId);
        ~MrToneShaperView() override;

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
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;

        bool bypassed = false;

        ui::PillSwitch ioSwitch { "In", "Out", ui::colour::accent };

        ui::Knob toneKnob   { -10.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob bodyKnob   { -10.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob outputKnob { -18.0, 18.0, 0.0, ui::colour::accent };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrToneShaperView)
    };
}
