#pragma once

#include "ViewUtils.h"
#include "../ui/LiveSpectrum.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrMultiComp.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr MultiComp (ADR-0138, UI Framework v5.1).
        960x508 logical client area sharing PluginChrome header (h=78) and footer (h=44):
          - Crossover panel (12, 79, 682x116): 20 Hz..20 kHz log plot over x=34..672, schematic LR4
            regions (Low/Mid/High), two draggable split handles (xoverLow/xoverHigh) with 1.5x
            separation + sample-rate safeguards, exact Hz numeric fields, keyboard & reset support.
          - Global panel (706, 79, 242x116): directly editable Output (-12..+12 dB wet trim) and
            Mix (0..1 stored, 0..100% displayed) rotary knobs with inset readouts.
          - Three Band Cards (x=12, 328, 644; y=205; 304x252 each): Low (band3), Mid (band5),
            High (band6) with Solo & On switches, explicit state labels (Bypass / Dry mix /
            Out of solo / Dry band / Solo), Threshold/Ratio + Attack/Release/Makeup rotary knobs
            with editable readouts, and vertical 0..-18 dB GR meter driven from bandGainReductionDb. */
    class MrMultiCompView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        MrMultiCompView (Studio&, model::Id effectId);
        ~MrMultiCompView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        // Pure static geometry, formatting, and crossover math helpers (tested directly)
        [[nodiscard]] static float freqToLogicalX (float hz) noexcept;
        [[nodiscard]] static float logicalXToFreq (float logicalX) noexcept;
        [[nodiscard]] static std::array<float, 3> schematicBandWeights (float freqHz, float lowHz, float highHz) noexcept;
        [[nodiscard]] static float clampManualLowHz (float candidateHz, float currentHighHz, double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static float clampManualHighHz (float candidateHz, float currentLowHz, double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static juce::String formatHz (float hz);
        [[nodiscard]] static juce::String formatGrReadout (float grDb, bool isBypassed, bool isBandOn);
        [[nodiscard]] static float grFillFraction (float grDb, bool isBypassed, bool isBandOn) noexcept;
        [[nodiscard]] static juce::String formatBandState (bool isBypassed, float mixVal, bool anySolo, bool bandSolo, bool bandOn);

        // Deterministic meter pose fixture for headless screenshot/UI tests; production never calls this.
        void setPreviewBandGr (std::array<float, dsp::mrMultiComp::numBands> grDb);
        void clearPreviewBandGr();

        // Chrome, automation & state inspection helpers for automated UI/regression tests
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] float displayedBandGrDb (int band) const noexcept;
        [[nodiscard]] juce::String bandStateText (int band) const;
        [[nodiscard]] float displayedXoverLowHz() const noexcept { return xoverLowHz; }
        [[nodiscard]] float displayedXoverHighHz() const noexcept { return xoverHighHz; }
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }
        [[nodiscard]] bool isSplitDragging() const noexcept { return dragXover >= 0; }
        [[nodiscard]] juce::Rectangle<int> splitHandleBounds (int splitIdx) const noexcept;
        [[nodiscard]] juce::Rectangle<int> readoutBounds (int paramIdx) const noexcept;

        // Programmatic interaction helpers sharing exact production commit/undo/gesture paths
        bool commitValueText (int paramIndex, const juce::String& text);
        void beginSplitDrag (int splitIdx);
        void updateSplitDragHz (float candidateHz);
        void endSplitDrag (bool cancel);
        void resetSplitToDefault (int splitIdx);
        void toggleBandSwitch (int band, bool isSoloSwitch);
        void triggerTimerTickForTest();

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
        bool keyPressed (const juce::KeyPress&) override;

        /** The live output spectrum behind the crossover bands (ADR-0208). */
        [[nodiscard]] const ui::LiveSpectrum& liveSpectrum() const noexcept { return spectrum; }

    private:
        ui::LiveSpectrum spectrum;

        struct KnobLookAndFeel;
        struct ValueReadout;
        struct BandToggleButton;
        struct SplitHandle;

        struct BodyGeom
        {
            float ox = 12.0f;
            float oy = 79.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s = 1.0f;
            juce::Rectangle<int> content;

            [[nodiscard]] float px (float logicalX) const noexcept { return ox + (logicalX - 12.0f) * sx; }
            [[nodiscard]] float py (float logicalY) const noexcept { return oy + (logicalY - 79.0f) * sy; }
            [[nodiscard]] float lx (float pixelX) const noexcept { return 12.0f + (pixelX - ox) / std::max (0.01f, sx); }
            [[nodiscard]] float ly (float pixelY) const noexcept { return 79.0f + (pixelY - oy) / std::max (0.01f, sy); }
            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { px (x), py (y), w * sx, h * sy };
            }
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (px (x)),
                         juce::roundToInt (py (y)),
                         std::max (1, juce::roundToInt (w * sx)),
                         std::max (1, juce::roundToInt (h * sy)) };
            }
        };

        struct BandWidgets
        {
            std::unique_ptr<ui::Knob> thresh;
            std::unique_ptr<ui::Knob> ratio;
            std::unique_ptr<ui::Knob> attack;
            std::unique_ptr<ui::Knob> release;
            std::unique_ptr<ui::Knob> makeup;
            std::unique_ptr<BandToggleButton> solo;
            std::unique_ptr<BandToggleButton> on;
        };

        [[nodiscard]] BodyGeom computeBodyGeom() const noexcept;
        [[nodiscard]] double activeSampleRate() const noexcept;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId, int paramIndex);
        void commitParam (int paramIndex, float rawValue, bool withCheckpoint);
        void stepParamByKey (int paramIndex, int dir, bool fine);
        [[nodiscard]] float currentParamValue (int paramIndex) const noexcept;
        [[nodiscard]] juce::String formatParamReadout (int paramIndex) const;
        [[nodiscard]] ui::Knob* knobForParam (int paramIndex) noexcept;
        [[nodiscard]] const ui::Knob* knobForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour bandBaseColour (int band) const noexcept;
        [[nodiscard]] juce::Colour bandReadableColour (int band) const noexcept;
        [[nodiscard]] bool isBandSolo (int band) const noexcept;
        [[nodiscard]] bool isBandOn (int band) const noexcept;
        [[nodiscard]] bool anyBandSolo() const noexcept;
        [[nodiscard]] bool isBandEnabled (int band) const noexcept;
        [[nodiscard]] bool isParamVisuallyEnabled (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        void syncKnobLookColours();
        void refreshReadouts();
        void updateSplitHandleBounds();
        void ensureCrossoverCache (const BodyGeom& bg) const;
        void invalidateCrossoverCache() noexcept { xoverCacheDirty = true; }
        void openReadoutEditor (int paramIndex);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        float xoverLowHz = 120.0f;
        float xoverHighHz = 2500.0f;
        float mixCached = 1.0f;
        std::array<bool, dsp::mrMultiComp::numBands> bandSoloState { false, false, false };
        std::array<bool, dsp::mrMultiComp::numBands> bandOnState { true, true, true };

        int dragXover = -1;
        float dragStartHz = 120.0f;

        std::array<float, dsp::mrMultiComp::numBands> bandGr { 0.0f, 0.0f, 0.0f };
        std::optional<std::array<float, dsp::mrMultiComp::numBands>> previewBandGr;
        int reducedMotionTickCount = 0;

        // Cached schematic LR4 curve paths (rebuilt only when split, bounds, scale, or Look changes)
        mutable bool xoverCacheDirty = true;
        mutable float cachedLowHz = -1.0f;
        mutable float cachedHighHz = -1.0f;
        mutable float cachedOx = -1.0f;
        mutable float cachedOy = -1.0f;
        mutable float cachedSx = -1.0f;
        mutable float cachedSy = -1.0f;
        mutable std::array<juce::Path, 3> cachedCurveLine;
        mutable std::array<juce::Path, 3> cachedCurveFill;

        std::unique_ptr<KnobLookAndFeel> knobLnf;
        std::unique_ptr<PluginChrome> chrome;

        ui::Knob outputKnob { -12.0, 12.0, 0.0, ui::colour::accent };
        ui::Knob mixKnob    {   0.0,  1.0, 1.0, ui::colour::accent };

        std::array<BandWidgets, dsp::mrMultiComp::numBands> bands;
        std::array<std::unique_ptr<SplitHandle>, 2> splitHandles;
        // Direct-entry inset readouts indexed by parameter index 0..24 (null for the 6 Solo/On toggles)
        std::array<std::unique_ptr<ValueReadout>, 25> readouts;
        std::array<juce::Rectangle<int>, dsp::mrMultiComp::numBands> cachedGrStripRects;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrMultiCompView)
    };
}
