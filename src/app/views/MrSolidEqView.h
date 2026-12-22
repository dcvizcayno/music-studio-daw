#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrSolidEq.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr Solid-EQ (ADR-0147, ADR-0196).
        960x508 logical client area sharing PluginChrome header (h=78) and footer (h=44):
          - Response panel (12, 79, 718x231): Brown/Black curve selector, active band / hover probe
            readout, Spectrum Off/Pre/Post selector (honest non-stealing channel tap), 20 Hz..20 kHz
            log frequency plot (61, 133, 577x144, +/-18 dB) computed from exact DSP biquad equations,
            HPF/LPF cutoff guides, selected-band trace, and 4 numbered draggable points (1..4).
          - Utility panel (740, 79, 208x231): HPF/LPF above gain-compensated Drive/Output rotary
            knobs with inline numeric readouts, plus Mr 1x/4x oversampling strip (0 / 16 smp APDC).
          - Four Band strips (x=12, 248, 484, 720 at y=319; 228x138 each): numbered selectable
            headers, LF brown/graphite curve-family knob caps, Freq/Gain/Shape (LF/HF) and
            Freq/Gain/Q (LMF/HMF), all synchronized bi-directionally with host and Controls 18. */
    class MrSolidEqView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrSolidEqView (Studio&, model::Id effectId);
        ~MrSolidEqView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        static constexpr int numParams = 18;
        static constexpr int numBands = 4;

        enum class SpectrumMode { off = 0, pre = 1, post = 2 };

        struct NodeLayout
        {
            float trueX = 0.0f;
            float drawX = 0.0f;
            float drawY = 0.0f;
            float curveY = 0.0f;
        };

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        // Pure static geometry, formatting & exact linear DSP filter response math (tested directly)
        [[nodiscard]] static float freqToLogicalX (float hz) noexcept;
        [[nodiscard]] static float logicalXToFreq (float logicalX) noexcept;
        [[nodiscard]] static float gainToLogicalY (float gainDb) noexcept;
        [[nodiscard]] static float logicalYToGain (float logicalY) noexcept;
        [[nodiscard]] static bool isHpfOff (float hpfHz) noexcept;
        [[nodiscard]] static bool isLpfOff (float lpfHz, double effectiveSampleRate) noexcept;
        [[nodiscard]] static double computeEqResponseDb (double freqHz,
                                                         const std::array<float, numParams>& params,
                                                         double hostSampleRate = 48000.0,
                                                         int onlyBand = -1) noexcept;
        [[nodiscard]] static std::array<NodeLayout, numBands> computeNodeLayouts (const std::array<float, numParams>& params,
                                                                                  double hostSampleRate = 48000.0) noexcept;
        [[nodiscard]] static juce::String formatFreq (float hz);
        [[nodiscard]] static juce::String formatDb (float db);
        [[nodiscard]] static juce::String formatQ (float q);
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, float value, double effectiveSampleRate = 48000.0);

        // Chrome, state & interaction helpers for automated UI/regression tests
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();

        void setSelectedBand (int band);
        [[nodiscard]] int selectedBand() const noexcept { return selectedBandIdx; }
        void setSpectrumMode (SpectrumMode mode);
        [[nodiscard]] SpectrumMode spectrumMode() const noexcept { return currentSpectrumMode; }
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }
        [[nodiscard]] bool isBlackMode() const noexcept { return cachedParams[dsp::mrSolidEq::modeIndex] >= 0.5f; }
        [[nodiscard]] bool isOversample4x() const noexcept { return cachedParams[dsp::mrSolidEq::oversampleIndex] >= 0.5f; }
        [[nodiscard]] int reportedLatencySamples() const noexcept { return isOversample4x() ? 16 : 0; }
        [[nodiscard]] bool hasLiveSpectrumData() const noexcept { return spectrumValid && ! spectrumLevelsDb.empty(); }
        [[nodiscard]] bool hasLiveStereoPeaks() const noexcept { return previewStereoPeaks.has_value(); }
        [[nodiscard]] juce::String spectrumStatusText() const;

        // Deterministic spectrum/peak pose fixture for headless visual QA only; production never calls this.
        void setPreviewSpectrumPose (std::vector<float> levelsDb, std::optional<std::array<float, 2>> stereoPeaksDb = std::nullopt);
        void clearPreviewSpectrumPose();

        // Programmatic interaction helpers sharing exact production commit/undo/gesture paths
        bool commitValueText (int paramIndex, const juce::String& text);
        void beginNodeDrag (int band);
        void updateNodeDrag (int band, float freqHz, float gainDb);
        void endNodeDrag (bool cancel);
        void resetNodeGain (int band);
        void toggleOversample();
        void toggleBandShape (int band);
        void setCurveMode (bool black);
        void triggerTimerTickForTest();

        [[nodiscard]] juce::Rectangle<int> plotRectPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> nodeBoundsPixels (int band) const noexcept;
        [[nodiscard]] juce::Rectangle<int> readoutBoundsPixels (int paramIndex) const noexcept;

        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void parentHierarchyChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void mouseCaptureLost();
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct KnobLookAndFeel;
        struct ValueReadout;
        struct ShapeToggleButton;
        struct MrOsStripButton;
        struct NodeHandleButton;
        struct SegmentedStrip;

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

        [[nodiscard]] BodyGeom computeBodyGeom() const noexcept;
        [[nodiscard]] double hostSampleRate() const noexcept;
        [[nodiscard]] double effectiveSampleRate() const noexcept;

        void projectChanged() override;
        void transportChanged() override { updateTimerState(); }   // play starts the display (ADR-0208)
        void timerCallback() override;
        void updateTimerState();
        void releaseOwnedSpectrumChannel();
        void pollChannelSpectrum();
        void refresh();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, int paramIndex);
        void commitParam (int paramIndex, float rawValue, bool withCheckpoint);
        void stepParamByKey (int paramIndex, int dir, bool fine);

        [[nodiscard]] ui::Knob* knobForParam (int paramIndex) noexcept;
        [[nodiscard]] const ui::Knob* knobForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour bandBaseColour (int band) const noexcept;
        [[nodiscard]] juce::Colour bandReadableColour (int band) const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour lfCapColour() const noexcept;
        [[nodiscard]] bool isParamVisuallyEnabled (int paramIndex) const noexcept;

        void invalidateCurveCache() noexcept { curveCacheDirty = true; }
        void ensureCurveCache (const BodyGeom& bg) const;
        void updateNodeHandleBounds();
        void refreshReadouts();
        void syncKnobLookColours();
        void closeActiveDragGesture (bool cancel);

        void paintResponsePanel (juce::Graphics& g, const BodyGeom& bg) const;
        void paintUtilityPanel (juce::Graphics& g, const BodyGeom& bg) const;
        void paintBandStrips (juce::Graphics& g, const BodyGeom& bg) const;

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;

        std::array<float, numParams> cachedParams {};
        bool bypassed = false;
        int selectedBandIdx = 0;
        SpectrumMode currentSpectrumMode = SpectrumMode::off;

        // Interactive graph drag & probe state
        int dragBand = -1;
        bool dragGestureOpen = false;
        float dragStartFreqHz = 80.0f;
        float dragStartGainDb = 0.0f;
        juce::Point<float> dragStartPixel {};
        bool probeVisible = false;
        float probeLogicalX = 0.0f;
        float probeFreqHz = 1000.0f;
        float probeGainDb = 0.0f;

        // Honest non-stealing channel spectrum state
        int ownedSpectrumChannel = -1;
        int lastSpectrumChannel = -1;
        bool spectrumBusyOtherChannel = false;
        bool spectrumValid = false;
        std::vector<float> spectrumLevelsDb;
        std::optional<std::vector<float>> previewSpectrumDb;
        std::optional<std::array<float, 2>> previewStereoPeaks;
        int reducedMotionTickCount = 0;

        // Cached plot paths
        mutable bool curveCacheDirty = true;
        mutable float cachedOx = -1.0f;
        mutable float cachedOy = -1.0f;
        mutable float cachedSx = -1.0f;
        mutable float cachedSy = -1.0f;
        mutable double cachedSr = 48000.0;
        mutable int cachedSelBand = -1;
        mutable std::array<float, numParams> cachedCurveParams {};
        mutable juce::Path cachedCombinedPath;
        mutable juce::Path cachedBandPath;
        mutable juce::Path cachedBandFillPath;
        mutable std::array<NodeLayout, numBands> cachedNodes {};

        // Child widgets
        std::unique_ptr<SegmentedStrip> curveToggle;
        std::unique_ptr<SegmentedStrip> spectrumToggle;
        std::unique_ptr<MrOsStripButton> mrOsButton;
        std::unique_ptr<ShapeToggleButton> lfShapeButton;
        std::unique_ptr<ShapeToggleButton> hfShapeButton;
        std::array<std::unique_ptr<NodeHandleButton>, numBands> nodeHandles;

        ui::Knob hpfKnob    { 20.0, 350.0, 20.0, ui::colour::accent };
        ui::Knob lpfKnob    { 3000.0, 20000.0, 20000.0, ui::colour::accent };
        ui::Knob driveKnob  { 0.0, 18.0, 0.0, ui::colour::accent };
        ui::Knob outputKnob { -18.0, 18.0, 0.0, ui::colour::accent };

        ui::Knob lfGainKnob  { -15.0, 15.0, 0.0, ui::colour::accent };
        ui::Knob lfFreqKnob  { 30.0, 450.0, 80.0, ui::colour::accent };
        ui::Knob lmfGainKnob { -15.0, 15.0, 0.0, ui::colour::accent };
        ui::Knob lmfFreqKnob { 200.0, 2500.0, 500.0, ui::colour::accent };
        ui::Knob lmfQKnob    { 0.4, 4.0, 1.2, ui::colour::accent };
        ui::Knob hmfGainKnob { -15.0, 15.0, 0.0, ui::colour::accent };
        ui::Knob hmfFreqKnob { 600.0, 7000.0, 2500.0, ui::colour::accent };
        ui::Knob hmfQKnob    { 0.4, 4.0, 1.2, ui::colour::accent };
        ui::Knob hfGainKnob  { -15.0, 15.0, 0.0, ui::colour::accent };
        ui::Knob hfFreqKnob  { 1500.0, 16000.0, 10000.0, ui::colour::accent };

        std::array<std::unique_ptr<ValueReadout>, numParams> readouts;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrSolidEqView)
    };
}
