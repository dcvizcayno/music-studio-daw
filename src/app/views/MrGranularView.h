#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrGranular.h>

#include <array>
#include <functional>
#include <memory>

namespace ms::app
{
    /** F13 - Mr Granular v5.1 native editor (ADR-0164 / v5.1):
        960x508 unified layout using PluginChrome and pure semantic Look tokens:
          - Upper-left Capture card (16, 79, 659x216): status indicator, actual captured duration,
            16-segment active voice meter, Hold / Release toggle with lock icon, and interactive
            mirrored 64-bin capture waveform with Position drag and Shift-drag Spread selection.
          - Upper-right Grain Window card (686, 79, 258x216): Grain Size readout, normalized Hann
            window plot, nominal grain interval (1000 / density), editable Seed readout, and New Seed.
          - Lower three cards (y=305, h=151): GRAINS (Grain Size, Density, bipolar Pitch),
            MOVEMENT (Position, Spread), and OUTPUT (Mix).
        Constructs and attaches PluginChrome and all child controls before final layout so first-open
        renders with zero header/status overlap even when the host preserves the default 960x508 size. */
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
        void setPreviewTelemetry (const dsp::granular::Telemetry& t);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;

        // Pure presentation & geometry helpers (callable directly in tests)
        struct ScanSelection
        {
            float centerNorm = 0.65f;
            float leftNorm   = 0.5375f;
            float rightNorm  = 0.7625f;
        };
        [[nodiscard]] static ScanSelection computeScanSelection (float positionPct, float spreadPct) noexcept;
        [[nodiscard]] static int nextDeterministicSeed (int currentSeed) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);

        // Exposed for tests & host verification
        void toggleHold();
        void rollNewSeed();
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void beginWaveDrag (bool shiftForSpread);
        void updateWaveDrag (float normX);
        void endWaveDrag (bool cancel);
        [[nodiscard]] bool isWaveDragging() const noexcept { return waveDragParam >= 0; }
        [[nodiscard]] juce::Rectangle<int> holdButtonBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> captureCardBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> contentAreaBounds() const noexcept;
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

    private:
        struct KnobLookAndFeel;
        struct HoldButton;
        struct NewSeedButton;
        struct ValueReadout;
        struct CaptureCanvas;
        struct GrainWindowPlot;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void persistCaptureToModel();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] float paramVal (const char* id) const;
        void setParamVal (const char* id, float value, bool checkpoint);
        void wireKnob (ui::Knob& knob, int paramIndex, const char* paramId, double skewMid = 0.0);
        void stepParamByKey (int paramIndex, int dir, bool fine);
        [[nodiscard]] ui::Knob* knobForParam (int paramIndex) noexcept;
        [[nodiscard]] const dsp::granular::Telemetry& activeTelemetry() const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour stateAccentColour() const noexcept;
        [[nodiscard]] juce::Colour movementColour() const noexcept;
        [[nodiscard]] juce::Colour mintColour() const noexcept;
        [[nodiscard]] juce::Colour waveUpperColour() const noexcept;
        [[nodiscard]] juce::Colour waveLowerColour() const noexcept;
        void syncReadoutText (int paramIndex);

        Studio& studio;
        model::Id effectId;

        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;
        std::unique_ptr<HoldButton> holdBtn;
        std::unique_ptr<NewSeedButton> rollSeedBtn;
        std::unique_ptr<CaptureCanvas> captureCanvas;
        std::unique_ptr<GrainWindowPlot> windowPlot;

        ui::Knob grainKnob    { 15.0,  400.0, 90.0, ui::colour::accent };
        ui::Knob densityKnob  {  1.0,   40.0, 12.0, ui::colour::accent };
        ui::Knob pitchKnob    { -24.0,  24.0,  0.0, ui::colour::accent };
        ui::Knob positionKnob {  0.0,  100.0, 35.0, ui::colour::accent };
        ui::Knob spreadKnob   {  0.0,  100.0, 45.0, ui::colour::accent };
        ui::Knob mixKnob      {  0.0,  100.0, 50.0, ui::colour::accent };

        // Readouts indexed by ParamIndex (1..7: grainMs, density, pitch, position, spread, mix, seed)
        std::array<std::unique_ptr<ValueReadout>, 8> readouts;

        dsp::granular::Telemetry liveTel {};
        dsp::granular::Telemetry previewTel {};
        bool usePreviewTel = false;
        bool bypassed = false;
        bool refreshing = false;

        int waveDragParam = -1;
        float waveDragStartVal = 0.0f;
        float waveDragCenterNorm = 0.65f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrGranularView)
    };
}
