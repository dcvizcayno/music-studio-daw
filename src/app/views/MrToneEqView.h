#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrToneEq.h>

#include <array>
#include <functional>

namespace ms::app
{
    /** Custom editor for MrTone EQ (ADR-0123): transformer-balanced active Baxandall EQ.
        Horizontal rack layout with Low/High shelf gain & frequency controls, POWER bypass,
        gain-compensated IN drive, clean OUT trim, Presets, and a 50%–200% aspect-locked
        bottom-right corner resize handle. Follows docs/DESIGN.md tokens across every look. */
    class MrToneEqView final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        MrToneEqView (Studio&, model::Id effectId);
        ~MrToneEqView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Called when the user drags the bottom-right corner handle or picks a zoom level. */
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

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;

        std::array<std::unique_ptr<ui::Knob>, 6> knobs;
        bool bypassed = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrToneEqView)
    };
}
