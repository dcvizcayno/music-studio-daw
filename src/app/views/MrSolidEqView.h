#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrSolidEq.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for D3 Mr Solid-EQ (ADR-0147).
        Matches the approved 680x308 logical console EQ design across all docs/DESIGN.md looks:
          - Top strip: BROWN / BLACK curve mode pills, HPF, LPF, compensated DRIVE, OUTPUT, and the
            original Mr logo button toggling 1x (0 smp) / 4x OS (16 smp APDC, red active state + text)
          - Bottom 4 color-coded band columns (LF, LMF, HMF, HF) with +-15 dB Gain, Freq,
            Shelf/Bell pills (LF/HF), and variable Q (LMF/HMF)
          - Presets button, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrSolidEqView final : public juce::Component,
                                private Studio::Listener
    {
    public:
        MrSolidEqView (Studio&, model::Id effectId);
        ~MrSolidEqView() override;

        static constexpr int baseWidth = 680;
        static constexpr int baseHeight = 308;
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
        void mouseDown (const juce::MouseEvent&) override;

    private:
        struct ResizeHandle;
        struct MrOsLogoButton;

        void projectChanged() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);
        void showScaleMenu (juce::Point<int> screenPoint);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool blackMode = false;
        bool lfBellOn = false;
        bool hfBellOn = false;
        bool oversampleOn = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton   { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };

        ui::PillToggle brownButton { "BROWN", ui::colour::warning };
        ui::PillToggle blackButton { "BLACK", ui::colour::accent };

        ui::PillToggle lfBellButton { "BELL", ui::colour::band3 };
        ui::PillToggle hfBellButton { "BELL", ui::colour::band7 };

        ui::Knob hpfKnob    { 20.0, 350.0, 20.0, ui::colour::textDim };
        ui::Knob lpfKnob    { 3000.0, 20000.0, 20000.0, ui::colour::textDim };
        ui::Knob driveKnob  { 0.0, 18.0, 0.0, ui::colour::warning };
        ui::Knob outputKnob { -18.0, 18.0, 0.0, ui::colour::success };

        ui::Knob lfGainKnob  { -15.0, 15.0, 0.0, ui::colour::band3 };
        ui::Knob lfFreqKnob  { 30.0, 450.0, 80.0, ui::colour::band3 };

        ui::Knob lmfGainKnob { -15.0, 15.0, 0.0, ui::colour::band5 };
        ui::Knob lmfFreqKnob { 200.0, 2500.0, 500.0, ui::colour::band5 };
        ui::Knob lmfQKnob    { 0.4, 4.0, 1.2, ui::colour::band5 };

        ui::Knob hmfGainKnob { -15.0, 15.0, 0.0, ui::colour::band6 };
        ui::Knob hmfFreqKnob { 600.0, 7000.0, 2500.0, ui::colour::band6 };
        ui::Knob hmfQKnob    { 0.4, 4.0, 1.2, ui::colour::band6 };

        ui::Knob hfGainKnob  { -15.0, 15.0, 0.0, ui::colour::band7 };
        ui::Knob hfFreqKnob  { 1500.0, 16000.0, 10000.0, ui::colour::band7 };

        std::unique_ptr<MrOsLogoButton> mrLogoOsButton;
        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrSolidEqView)
    };
}
