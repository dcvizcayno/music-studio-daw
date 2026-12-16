#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrTuner.h>
#include <ms/dsp/PitchDetector.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Custom scalable native editor for A1 · Mr Tuner (ADR-0135).
        Matches the approved 480x236 logical front-panel design across all docs/DESIGN.md looks:
          - Prominent center note + octave, live frequency (Hz), signed cents (+/-50 ct)
          - Center-zero cents meter with +/-2 ct in-tune target zone & non-color direction cues
          - Confidence bar and automatic stale-note clearing on silence / stopped audio
          - Local A4 reference pitch (430.0-450.0 Hz, default 440.0 Hz) + click-free Mute toggle
          - Single host bypass pill, Presets button, and 50%-200% aspect-locked corner resize handle. */
    class MrTunerView final : public juce::Component,
                              private Studio::Listener,
                              private juce::Timer
    {
    public:
        MrTunerView (Studio&, model::Id effectId);
        ~MrTunerView() override;

        static constexpr int baseWidth = 480;
        static constexpr int baseHeight = 236;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept { return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale); }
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
        struct ResizeHandle;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void showScaleMenu (juce::Point<int> screenPoint);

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
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };
        ui::DragNumber refNumber { 430.0, 450.0, 0.1, 1 };
        juce::TextButton refDownButton { "-" };
        juce::TextButton refUpButton { "+" };
        ui::PillToggle muteButton { "MUTE", ui::colour::danger };
        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrTunerView)
    };
}
