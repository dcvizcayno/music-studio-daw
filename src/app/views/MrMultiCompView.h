#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrMultiComp.h>

#include <array>
#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for A3 Mr MultiComp (ADR-0138).
        Matches the approved 680x312 logical front-panel design across all docs/DESIGN.md looks:
          - Interactive top LR4 crossover bar with draggable Low/Mid and Mid/High frequency dividers
          - Three color-coded band strips (LOW / MID / HIGH) each with Solo (S), On (ON), live
            vertical GR meter + dB readout, and 5 rotary controls (Thresh, Ratio, Atk, Rel, Gain)
          - Header Output/Mix controls, Presets button, single host ACTIVE/BYPASSED pill, and
            50%-200% aspect-locked corner resize handle. */
    class MrMultiCompView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        MrMultiCompView (Studio&, model::Id effectId);
        ~MrMultiCompView() override;

        static constexpr int baseWidth = 680;
        static constexpr int baseHeight = 312;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept { return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale); }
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
        struct ResizeHandle;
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
        void showScaleMenu (juce::Point<int> screenPoint);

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
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };
        ui::DragNumber outNumber { -12.0, 12.0, 0.1, 1 };
        ui::DragNumber mixNumber { 0.0, 100.0, 1.0, 0 };

        std::array<BandWidgets, dsp::mrMultiComp::numBands> bands;
        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrMultiCompView)
    };
}
