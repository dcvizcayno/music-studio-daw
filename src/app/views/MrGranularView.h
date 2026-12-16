#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrGranular.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** F13 - Mr Granular editor (ADR-0164, v5 PluginChrome): bounded circular-ring live granular
        texture cloud with Capture Hold toggle, live/frozen waveform + grain scan window display,
        explicit Capture Missing warning when held without audio, deterministic Seed + Roll button,
        and Grain Size, Density, Pitch, Position, Spread, Mix controls. */
    class MrGranularView final : public juce::Component,
                                 private Studio::Listener,
                                 private juce::Timer
    {
    public:
        MrGranularView (Studio&, model::Id effectId);
        ~MrGranularView() override;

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

        /** Deterministic telemetry injection for headless screenshots & tests. */
        void setPreviewTelemetry (const dsp::granular::Telemetry& t) { previewTel = t; usePreviewTel = true; repaint(); }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;

    private:
        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void persistCaptureToModel();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] float paramVal (const char* id) const;
        void setParamVal (const char* id, float value, bool checkpoint);

        Studio& studio;
        model::Id effectId;

        std::unique_ptr<PluginChrome> chrome;
        juce::TextButton holdBtn { "HOLD (Freeze)" };
        juce::TextButton rollSeedBtn { "New Seed" };

        juce::Slider grainSlider, densitySlider, pitchSlider, positionSlider, spreadSlider, mixSlider, seedSlider;

        juce::Rectangle<int> statusRowRect;
        juce::Rectangle<float> waveRect;
        juce::Rectangle<int> leftBoxRect;
        juce::Rectangle<int> rightBoxRect;
        dsp::granular::Telemetry liveTel {};
        dsp::granular::Telemetry previewTel {};
        bool usePreviewTel = false;
        bool refreshing = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrGranularView)
    };
}
