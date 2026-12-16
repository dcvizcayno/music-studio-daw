#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrGranular.h>

namespace ms::app
{
    /** F13 · Mr Granular editor (ADR-0164): bounded circular-ring live granular texture cloud
        with Capture Hold toggle, live/frozen waveform + grain scan window display, explicit
        Capture Missing warning when held without audio, deterministic Seed + Roll button,
        Grain Size, Density, Pitch, Position, Spread, Mix, Presets and Bypass. */
    class MrGranularView final : public juce::Component,
                                 private Studio::Listener,
                                 private juce::Timer
    {
    public:
        MrGranularView (Studio&, model::Id effectId);
        ~MrGranularView() override;

        static constexpr int defaultWidth = 650;
        static constexpr int defaultHeight = 395;
        static constexpr int minWidth = 560;
        static constexpr int minHeight = 350;

        /** Deterministic telemetry injection for headless screenshots & tests. */
        void setPreviewTelemetry (const dsp::granular::Telemetry& t) { previewTel = t; usePreviewTel = true; repaint(); }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }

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

        juce::TextButton holdBtn { "HOLD (Freeze)" };
        juce::TextButton presetsBtn { "Presets" };
        juce::TextButton bypassBtn { "Active" };
        juce::TextButton rollSeedBtn { "New Seed" };

        juce::Slider grainSlider, densitySlider, pitchSlider, positionSlider, spreadSlider, mixSlider, seedSlider;

        juce::Rectangle<float> waveRect;
        dsp::granular::Telemetry liveTel {};
        dsp::granular::Telemetry previewTel {};
        bool usePreviewTel = false;
        bool refreshing = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrGranularView)
    };
}
