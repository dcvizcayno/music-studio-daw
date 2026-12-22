#pragma once

#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrGlue.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr Glue VCA bus compressor (ADR-0137, UI Framework v5.1).
        Four-column layout at 960x508 derived from PluginChrome::contentArea:
          - Sidechain: interactive detector HPF response curve (10 Hz..1 kHz log) + SC HPF knob (band4)
          - Compression: 2x2 grid - Threshold & Ratio above Attack & Release (accent)
          - Gain Reduction: expanded 0..-4 dB vertical signed meter + numeric readout (band3->band4, warning >20 dB)
          - Output: Makeup above Mix (band5)
        Preserves all 7 parameter IDs, stepped choice indices, Mix 0..1 storage, undo/automation gestures,
        sidechain Key selector, A/B compare, presets, Controls drawer, Look tokens, and 50%-200% zoom. */
    class MrGlueView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        MrGlueView (Studio&, model::Id effectId);
        ~MrGlueView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Pure meter scale mapping (distance in logical px below y=140 at 100%, capped at 260 px). */
        [[nodiscard]] static float meterDistancePx (float magnitudeDb) noexcept;
        /** Pure signed gain-reduction formatter ("BYPASS", "0.0 dB" avoiding -0.0, or "-X.X dB"). */
        [[nodiscard]] static juce::String formatGainReduction (float grDb, bool isBypassed) noexcept;
        /** Sample-rate-aware 2nd-order Butterworth HPF magnitude in dB (0.0 dB when cutoffHz <= 20.5). */
        [[nodiscard]] static double detectorResponseDb (double freqHz, double cutoffHz, double sampleRate = 48000.0) noexcept;
        /** Maps normalized horizontal graph coordinate [0..1] across 10..1000 Hz to clamped scHpf [20..250] Hz. */
        [[nodiscard]] static float graphNormXToScHpfHz (float normX) noexcept;

        /** Deterministic meter pose fixture for headless screenshot/UI tests; production never calls this. */
        void setPreviewMeterDb (float simulatedGrDb);
        void clearPreviewMeterDb();

        // Chrome & state inspection helpers for automated UI/regression tests
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] float displayedReductionDb() const noexcept;
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }
        [[nodiscard]] bool isGraphDragging() const noexcept { return graphDragging; }
        /** Programmatic value-editor commit helper (reuses exact unit-aware parse/undo/automation path). */
        bool commitValueText (int paramIndex, const juce::String& text);
        /** Programmatic detector-graph drag helpers for automated gesture/undo/cancel tests. */
        void beginGraphDrag();
        void updateGraphDrag (float normX);
        void endGraphDrag (bool cancel);

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        void paint (juce::Graphics&) override;
        [[nodiscard]] const ui::LiveSpectrum& liveDetectorSpectrum() const noexcept { return detectorSpectrum; }
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct KnobLookAndFeel;
        struct DetectorGraph;
        struct ValueReadout;

        struct BodyGeom
        {
            float ox = 16.0f;
            float oy = 79.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s = 1.0f;
            juce::Rectangle<int> content;

            [[nodiscard]] float px (float logicalX) const noexcept { return ox + (logicalX - 16.0f) * sx; }
            [[nodiscard]] float py (float logicalY) const noexcept { return oy + (logicalY - 79.0f) * sy; }
            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { px (x), py (y), w * sx, h * sy };
            }
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                const int rx = juce::roundToInt (px (x));
                const int ry = juce::roundToInt (py (y));
                const int rw = std::max (1, juce::roundToInt (w * sx));
                const int rh = std::max (1, juce::roundToInt (h * sy));
                return { rx, ry, rw, rh };
            }
        };

        [[nodiscard]] BodyGeom computeBodyGeom() const noexcept;
        void projectChanged() override;
        void timerCallback() override;
        [[nodiscard]] bool detectorHearsItself() const;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId, int paramIndex);
        void commitDiscreteParam (int paramIndex, int choiceIndex);
        void commitContinuousParam (int paramIndex, float value, bool withCheckpoint);
        void stepParamByKey (int paramIndex, int dir, bool fine);
        [[nodiscard]] juce::String formatParamReadout (int paramIndex) const;
        [[nodiscard]] ui::Knob& knobForParam (int paramIndex) noexcept;
        [[nodiscard]] const ui::Knob& knobForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour detectorColour() const noexcept;
        [[nodiscard]] juce::Colour compressionColour() const noexcept;
        [[nodiscard]] juce::Colour outputColour() const noexcept;
        [[nodiscard]] juce::Colour meterTopColour() const noexcept;
        void syncKnobLookColours();
        void openReadoutEditor (int paramIndex);
        void refreshReadouts();

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        float reductionDb = 0.0f;
        std::optional<float> previewMeterDb;

        bool graphDragging = false;
        float graphDragStartHz = 60.0f;

        std::unique_ptr<KnobLookAndFeel> knobLnf;
        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<DetectorGraph> detectorGraph;
        ui::LiveSpectrum detectorSpectrum { ui::LiveSpectrum::Side::input };

        // Seven preserved ui::Knob instances mapped 1:1 to dsp::mrGlue parameter indices 0..6
        ui::Knob threshKnob  { -40.0,   0.0, -12.0, ui::colour::accent };
        ui::Knob ratioKnob   {   0.0,   2.0,   1.0, ui::colour::accent };
        ui::Knob attackKnob  {   0.0,   5.0,   4.0, ui::colour::accent };
        ui::Knob releaseKnob {   0.0,   4.0,   4.0, ui::colour::accent };
        ui::Knob scHpfKnob   {  20.0, 250.0,  60.0, ui::colour::band4  };
        ui::Knob makeupKnob  {   0.0,  20.0,   0.0, ui::colour::band5  };
        ui::Knob mixKnob     {   0.0,   1.0,   1.0, ui::colour::band5  };

        std::array<std::unique_ptr<ValueReadout>, 7> readouts;
        juce::Rectangle<int> cachedMeterCard;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrGlueView)
    };
}
