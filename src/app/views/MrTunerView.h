#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrTuner.h>
#include <ms/dsp/PitchDetector.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Custom scalable native editor for A1 - Mr Tuner (ADR-0135, v5 PluginChrome). */
    class MrTunerView final : public juce::Component,
                              private Studio::Listener,
                              private juce::Timer
    {
    public:
        MrTunerView (Studio&, model::Id effectId);
        ~MrTunerView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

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

        dsp::PitchDetector detector;
        double preparedRate = 0.0;
        std::vector<float> analysisBuffer;
        dsp::PitchReading reading;
        std::uint64_t lastSamplesSeen = 0;
        int idleTicks = 0;

        float refHz = 440.0f;
        bool muted = false;
        bool bypassed = false;

        std::unique_ptr<PluginChrome> chrome;
        ui::DragNumber refNumber { 430.0, 450.0, 0.1, 1 };
        juce::TextButton refDownButton { "-" };
        juce::TextButton refUpButton { "+" };
        ui::PillToggle muteButton { "MUTE", ui::colour::danger };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTunerView)
    };
}
