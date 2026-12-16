#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrAmp.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for C4 Mr Amp (ADR-0144) & F07 User Cabinet IR A/B (ADR-0159).
        Matches the scalable logical front-panel design across all docs/DESIGN.md looks:
          - Top Voicing strip (CLEAN / EDGE / DRIVEN) + Cabinet Mode (BUILT-IN / USER IR A/B),
            built-in Cabinet selector (1x12 Open, 2x12 Tweed, 4x12 Vintage, 4x12 Tight),
            CAB: ON/OFF pill, and 4x OS: ON/1x pill
          - User Cabinet IR A/B strip: Slot A / Slot B WAV loader + relink/missing status + clear,
            A/B Blend slider, Auto Align pill + shift readout, and IR Output Trim
          - Bottom 7 rotary amp controls: INPUT, DRIVE, BASS, MID, TREBLE, PRESENCE, OUTPUT
          - Presets button, single host ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrAmpView final : public juce::Component,
                            private Studio::Listener
    {
    public:
        MrAmpView (Studio&, model::Id effectId);
        ~MrAmpView() override;

        static constexpr int baseWidth = 640;
        static constexpr int baseHeight = 342;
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

        void projectChanged() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);
        void wireSlider (juce::Slider&, const char* paramId);
        void showCabMenu();
        void browseIrSlot (bool slotB);
        void clearIrSlot (bool slotB);
        void showScaleMenu (juce::Point<int> screenPoint);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        int mode = 1;
        int cabModel = 0;
        bool cabOn = true;
        bool userIrMode = false;
        bool irAlignOn = true;
        bool oversampleOn = true;
        bool irMissingA = false;
        bool irMissingB = false;
        int irShiftSamples = 0;
        juce::String irNameA, irNameB;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        ui::PillToggle powerButton   { "ACTIVE", ui::colour::success };
        juce::TextButton presetsButton { "Presets" };

        ui::PillToggle cleanButton  { "CLEAN", ui::colour::success };
        ui::PillToggle edgeButton   { "EDGE", ui::colour::warning };
        ui::PillToggle drivenButton { "DRIVEN", ui::colour::danger };

        ui::PillToggle builtInModeButton { "BUILT-IN", ui::colour::accent };
        ui::PillToggle userIrModeButton  { "USER IR", ui::colour::accent };
        ui::PillToggle cabSelectButton   { "1x12 OPEN", ui::colour::accent };
        ui::PillToggle cabOnButton       { "CAB: ON", ui::colour::success };
        ui::PillToggle osButton          { "4x OS", ui::colour::accent };

        juce::TextButton irSlotAButton  { "A: Load WAV IR..." };
        juce::TextButton irClearAButton { "X" };
        juce::TextButton irSlotBButton  { "B: Load WAV IR..." };
        juce::TextButton irClearBButton { "X" };
        ui::PillToggle irAlignButton    { "ALIGN: ON", ui::colour::success };
        juce::Slider irBlendSlider      { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
        juce::Slider irTrimSlider       { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
        std::unique_ptr<juce::FileChooser> irChooser;

        ui::Knob inputKnob    { -18.0, 18.0, 0.0, ui::colour::accent };
        ui::Knob driveKnob    { 0.0, 1.0, 0.45, ui::colour::warning };
        ui::Knob bassKnob     { 0.0, 10.0, 5.0, ui::colour::accent };
        ui::Knob midKnob      { 0.0, 10.0, 5.0, ui::colour::accent };
        ui::Knob trebleKnob   { 0.0, 10.0, 5.0, ui::colour::accent };
        ui::Knob presenceKnob { 0.0, 10.0, 5.0, ui::colour::accent };
        ui::Knob outputKnob   { -24.0, 12.0, 0.0, ui::colour::success };

        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrAmpView)
    };
}
