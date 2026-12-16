#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrMultiComp.h>

#include <array>
#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for A3 Mr MultiComp (ADR-0138, v5 PluginChrome). */
    class MrMultiCompView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        MrMultiCompView (Studio&, model::Id effectId);
        ~MrMultiCompView() override;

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
        void mouseMove (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;

    private:
        struct BandWidgets
        {
            std::unique_ptr<ui::Knob> thresh;
            std::unique_ptr<ui::Knob> ratio;
            std::unique_ptr<ui::Knob> attack;
            std::unique_ptr<ui::Knob> release;
            std::unique_ptr<ui::Knob> makeup;
            std::unique_ptr<ui::PillToggle> solo;
            std::unique_ptr<ui::PillToggle> on;
        };

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);
        void wireToggle (ui::PillToggle&, const char* paramId);

        [[nodiscard]] float freqToBarX (float hz, float ox, float s) const noexcept;
        [[nodiscard]] float barXToFreq (float px, float ox, float s) const noexcept;
        [[nodiscard]] int hitTestXover (juce::Point<int> p) const noexcept;   // 0 = low, 1 = high, -1 = none

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        float xoverLowHz = 120.0f;
        float xoverHighHz = 2500.0f;
        int dragXover = -1;
        std::array<float, dsp::mrMultiComp::numBands> bandGr { 0.0f, 0.0f, 0.0f };

        std::unique_ptr<PluginChrome> chrome;
        ui::DragNumber outNumber { -12.0, 12.0, 0.1, 1 };
        ui::DragNumber mixNumber { 0.0, 100.0, 1.0, 0 };

        std::array<BandWidgets, dsp::mrMultiComp::numBands> bands;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrMultiCompView)
    };
}
