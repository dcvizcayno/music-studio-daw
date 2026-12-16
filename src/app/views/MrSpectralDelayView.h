#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrSpectralDelay.h>

#include <array>
#include <functional>
#include <memory>

namespace ms::app
{
    /** F12 - Mr Spectral Delay editor (ADR-0163, v5 PluginChrome): interactive 3-region multiband
        spectral delay UI with draggable crossover dividers, visual tap-decay canvas, Free (ms) /
        Tempo Sync toggle, per-region Time/Feedback/Gain controls, Glide, Mix, and Tail Policy. */
    class MrSpectralDelayView final : public juce::Component,
                                      private Studio::Listener
    {
    public:
        MrSpectralDelayView (Studio&, model::Id effectId);
        ~MrSpectralDelayView() override;

        static constexpr int defaultWidth = PluginChrome::standardWidth;
        static constexpr int defaultHeight = PluginChrome::standardHeight;
        static constexpr int minWidth = 540;
        static constexpr int minHeight = 320;

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return PluginChrome::clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (defaultWidth),
                                                       static_cast<float> (getHeight()) / static_cast<float> (defaultHeight)));
        }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        void projectChanged() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] float paramVal (const char* id) const;
        void setParamVal (const char* id, float value, bool checkpoint);
        [[nodiscard]] float xForHz (double hz) const noexcept;
        [[nodiscard]] double hzForX (float x) const noexcept;

        Studio& studio;
        model::Id effectId;

        std::unique_ptr<PluginChrome> chrome;
        juce::TextButton syncBtn { "Tempo Sync" };
        juce::ComboBox tailBox;

        juce::Slider lowMidSlider, midHighSlider, glideSlider, mixSlider;

        struct RegionControls
        {
            juce::Slider msSlider;
            juce::ComboBox syncBox;
            juce::Slider fbSlider;
            juce::Slider gainSlider;
        };
        std::array<RegionControls, 3> regionUi;

        juce::Rectangle<float> canvasRect;
        juce::Rectangle<int> globalRowRect;
        std::array<juce::Rectangle<int>, 3> regionCardRects;
        int dragCrossover = 0;   // 0 = none, 1 = low/mid, 2 = mid/high
        bool dragCheckpointed = false;
        bool refreshing = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrSpectralDelayView)
    };
}
