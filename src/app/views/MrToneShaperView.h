#pragma once

#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrToneShaper.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for D1 Mr Tone Shaper (ADR-0145 / v5.1).
        960x508 unified layout using a single PluginChrome and pure semantic Look tokens:
          - Response panel (12, 79, 819x231): exact settled biquad magnitude response at the live
            host sample rate (20 Hz - 20 kHz log, Nyquist-aware), Shape vs Total view selector,
            hover frequency/gain probe, fixed-probe vertical-drag handles (cyan circle at 185 Hz
            for Body, violet square at 8 kHz for Tone), and dry 0 dB / dashed stored curve in bypass.
          - Body card (12, 320, 327x137): bipolar dial centered at (92, 389), radius 46, value field
            at (170, 385), bound by ID to "body" (storage index 1).
          - I/O card (349, 320, 145x137): synchronized with host Active switch (effect.bypassed).
          - Tone card (504, 320, 327x137): bipolar dial centered at (590, 389), radius 46, value field
            at (668, 385), bound by ID to "tone" (storage index 0).
          - Output card (841, 79, 107x378): vertical linear fader (-18..+18 dB, unity at y=264) and
            value field at (850, 415), bound by ID to "outputDb" (storage index 2). */
    class MrToneShaperView final : public juce::Component,
                                   private Studio::Listener,
                                   private juce::Timer
    {
    public:
        MrToneShaperView (Studio&, model::Id effectId);
        ~MrToneShaperView() override;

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

        // Pure settled DSP response & formatting helpers (callable directly in headless tests)
        struct ToneResponse
        {
            double shapeDb = 0.0;
            double totalDb = 0.0;
        };

        [[nodiscard]] static ToneResponse evaluateResponse (double freqHz,
                                                            double sampleRate,
                                                            float tone,
                                                            float body,
                                                            float outputDb) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);

        // Exposed for tests & host verification
        void setResponseMode (bool includeOutput);
        [[nodiscard]] bool isTotalMode() const noexcept { return showTotal; }
        void toggleSharedBypass();
        [[nodiscard]] bool isBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool isHeaderActiveOn() const noexcept;
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void beginHandleDrag (int paramIndex);
        void updateHandleDrag (float deltaUnits);
        void endHandleDrag (bool cancel);
        [[nodiscard]] bool isHandleDragging() const noexcept { return handleDragParam >= 0; }
        void setPreviewSampleRate (double sr);
        [[nodiscard]] double activeSampleRate() const noexcept;
        void setHoverProbeForTest (std::optional<double> freqHz);
        void syncAutomationNow();

        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;

        void focusBodyKnobForTest();
        void focusOutputFaderForTest();
        void clearFocusOverrideForTest();
        [[nodiscard]] juce::Rectangle<int> bodyKnobBounds() const noexcept { return bodyKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> toneKnobBounds() const noexcept { return toneKnob.getBounds(); }
        [[nodiscard]] juce::Rectangle<int> outputFaderBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> ioSwitchBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> plotBounds() const noexcept;

        /** The live output spectrum behind the curve (ADR-0208). */
        [[nodiscard]] const ui::LiveSpectrum& liveSpectrum() const noexcept { return spectrum; }

    private:
        struct KnobLookAndFeel;
        struct ModeSegmented;
        struct IoSwitchButton;
        struct OutputFader;
        struct ValueReadout;
        struct ResponsePlot;

        struct LayoutTransform
        {
            float ox = 0.0f;
            float oy = 0.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s  = 1.0f;
            float bodyTop = 79.0f;
            float bodyScaleY = 1.0f;

            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { ox + x * sx,
                         oy + bodyTop + (y - 79.0f) * bodyScaleY,
                         w * sx,
                         h * bodyScaleY };
            }

            [[nodiscard]] juce::Rectangle<int> rectI (float x, float y, float w, float h) const noexcept
            {
                const auto r = rectF (x, y, w, h);
                return { juce::roundToInt (r.getX()),
                         juce::roundToInt (r.getY()),
                         std::max (12, juce::roundToInt (r.getWidth())),
                         std::max (12, juce::roundToInt (r.getHeight())) };
            }

            [[nodiscard]] juce::Point<float> pt (float x, float y) const noexcept
            {
                return { ox + x * sx, oy + bodyTop + (y - 79.0f) * bodyScaleY };
            }
        };

        [[nodiscard]] LayoutTransform computeLayout (juce::Rectangle<int> bounds) const noexcept;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, int paramIndex, const char* paramId);
        void setParamWithGesture (int paramIndex, float value);
        void stepParamByKey (int paramIndex, int dir, bool fine);
        [[nodiscard]] float currentParamValue (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour bodyColour() const noexcept;
        [[nodiscard]] juce::Colour toneColour() const noexcept;
        [[nodiscard]] juce::Colour outputColour() const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour readableAccent (juce::Colour base) const noexcept;
        void syncReadoutText (int paramIndex);
        void invalidateGraphCache();

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;

        bool bypassed = false;
        bool showTotal = true; // Frame 01 default: Total selected
        int handleDragParam = -1;
        int focusOverrideForTest = -1;
        float handleDragStartVal = 0.0f;
        float cachedOutputDb = 0.0f;
        double previewSampleRate = 0.0;
        double lastObservedSampleRate = 48000.0;

        ui::Knob toneKnob { -10.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob bodyKnob { -10.0, 10.0, 0.0, ui::colour::accent };

        std::unique_ptr<ModeSegmented> modeSegmented;
        std::unique_ptr<ResponsePlot> responsePlot;
        ui::LiveSpectrum spectrum;
        std::unique_ptr<IoSwitchButton> ioSwitchButton;
        std::unique_ptr<OutputFader> outputFader;
        std::array<std::unique_ptr<ValueReadout>, 3> readouts; // indexed by storage paramIndex: 0=tone, 1=body, 2=outputDb

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrToneShaperView)
    };
}
