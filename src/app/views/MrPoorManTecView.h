#pragma once

#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrPoorManTec.h>

#include <array>
#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for D2 Mr PoorMan Tec (ADR-0146 / v5.1).
        960x508 unified layout using PluginChrome and pure semantic Look tokens:
          - Top PASSIVE EQ card (16, 79, 928x177): calculated pre-amp passive EQ curve from the
            5 production filter sections at the host sample rate, Sum vs Boost + Atten view,
            draggable LF/HF frequency markers, and cursor probe, over the live output spectrum (ADR-0208).
          - Bottom three control cards (y=266, h=190): LOW FREQUENCY (LF Boost, LF Freq, LF Atten),
            LINE AMP (TP Drive with CAL at 0, bipolar Output with 0 dB unity marker, shared hardware
            Bypass synced to effect.bypassed), and HIGH FREQUENCY (HF Boost, HF Freq, HF Atten). */
    class MrPoorManTecView final : public juce::Component,
                                   private Studio::Listener,
                                   private juce::Timer
    {
    public:
        MrPoorManTecView (Studio&, model::Id effectId);
        ~MrPoorManTecView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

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
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;

        // Pure display response & formatting helpers (callable directly in headless tests)
        struct PassiveResponse
        {
            double sumDb   = 0.0;
            double boostDb = 0.0;
            double attenDb = 0.0;
        };

        [[nodiscard]] static PassiveResponse evaluatePassiveResponse (double freqHz,
                                                                      double sampleRate,
                                                                      float lfBoost,
                                                                      float lfAtten,
                                                                      int lfIdx,
                                                                      float hfBoost,
                                                                      float hfAtten,
                                                                      int hfIdx) noexcept;
        [[nodiscard]] static int nearestFreqChoiceIndex (int paramIndex, float normX) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);

        // Exposed for tests & host verification
        void setGraphMode (int modeIndex); // 0 = Sum, 1 = Boost + Atten
        [[nodiscard]] int graphMode() const noexcept { return displayMode; }
        void toggleSharedBypass();
        [[nodiscard]] bool isBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void beginMarkerDrag (int markerParamIndex);
        void updateMarkerDrag (float normX);
        void endMarkerDrag (bool cancel);
        [[nodiscard]] bool isMarkerDragging() const noexcept { return markerDragParam >= 0; }
        void setPreviewSampleRate (double sr);
        [[nodiscard]] double activeSampleRate() const noexcept;

        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        /** The live output spectrum behind the curve (ADR-0208). */
        [[nodiscard]] const ui::LiveSpectrum& liveSpectrum() const noexcept { return spectrum; }

    private:
        struct KnobLookAndFeel;
        struct RedBypassButton;
        struct ModeButton;
        struct ValueReadout;
        struct PassiveEqGraph;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, int paramIndex, const char* paramId);
        void commitDiscreteParam (int paramIndex, int choiceIdx);
        void stepParamByKey (int paramIndex, int dir, bool fine);
        [[nodiscard]] ui::Knob& knobForParam (int paramIndex) noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour lowBandColour() const noexcept;
        [[nodiscard]] juce::Colour highBandColour() const noexcept;
        [[nodiscard]] juce::Colour boostTraceColour() const noexcept;
        [[nodiscard]] juce::Colour attenTraceColour() const noexcept;
        void syncReadoutText (int paramIndex);
        void invalidateGraphCache();

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;

        bool bypassed = false;
        int displayMode = 0; // 0 = Sum, 1 = Boost + Atten
        int markerDragParam = -1;
        int markerDragStartIdx = 0;
        double previewSampleRate = 0.0;
        double lastObservedSampleRate = 48000.0;

        ui::Knob lfBoostKnob { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob lfAttenKnob { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob lfFreqKnob  { 0.0, 5.0,  3.0, ui::colour::accent };

        ui::Knob tpDriveKnob { 0.0, 12.0, 0.0, ui::colour::accent };
        ui::Knob outputKnob  { -24.0, 12.0, 0.0, ui::colour::accent };

        ui::Knob hfBoostKnob { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob hfAttenKnob { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob hfFreqKnob  { 0.0, 6.0,  4.0, ui::colour::accent };

        std::array<std::unique_ptr<ValueReadout>, 8> readouts;
        std::array<std::unique_ptr<ModeButton>, 2> modeButtons;
        std::unique_ptr<PassiveEqGraph> eqGraph;
        ui::LiveSpectrum spectrum;
        std::unique_ptr<RedBypassButton> redBypassButton;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrPoorManTecView)
    };
}
