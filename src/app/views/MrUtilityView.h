#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrUtility.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr Utility (ADR-0136 / v5.1).
        960x588 unified layout using shared PluginChrome (compact 58px header, 40px footer)
        and 100% registered semantic Look tokens across all 14 factory + custom JSON Looks:
          - Vectorscope card (12, 69, 428x283): Polar Sample, Polar Level, Lissajous, Hold
            (freezes graphical plots only), and live post-output Correlation meter (-1..+1).
          - Band Width card (452, 69, 496x283): Master Band Width toggle, Reset bands (indices
            10..21 in one undo step), centered 4096-pt Hann FFT L/R spectrum on piecewise-log
            frequency scale (>=40 logical px per band), 4 per-band toggles, paired mirrored
            width handles, clickable width readouts, and 3 draggable/editable crossover splits.
          - Master card (12, 363, 428x175): Trim, global Width, Balance with layered v5.1 dials
            and clickable numeric readouts.
          - Stereoize card (452, 363, 192x175): Stereoize switch, Amount and Delay dials.
          - Phase & Channel card (656, 363, 292x175): Invert L, Invert R, Mono, Swap L/R with
            checkmark active state and dual post-balance segmented sample-peak meters.
          - Footer (0, 548, 960x40): Controls - 22 drawer, Init, Save, Delete, in-editor
            non-modal Help overlay, channel name, Undo/Redo, live phase status, Zoom & grip. */
    class MrUtilityView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrUtilityView (Studio&, model::Id effectId);
        ~MrUtilityView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 588;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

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
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        // Pure analyzer & layout math (callable in headless tests)
        static constexpr int spectrumPoints = 129;
        static constexpr int polarBins = 145;

        [[nodiscard]] static float freqToLogicalY (float freqHz) noexcept;
        [[nodiscard]] static std::array<float, 5> computeBandEdges (float split1Hz, float split2Hz, float split3Hz) noexcept;
        [[nodiscard]] static float mapSpectrumIndexToLogicalY (int idx, float split1Hz, float split2Hz, float split3Hz,
                                                               const std::array<float, 5>& edges) noexcept;
        [[nodiscard]] static std::array<float, spectrumPoints> computeHannSpectrum (const float* samples, int numSamples,
                                                                                    double sampleRate) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatPeakDb (float peakLinear);
        [[nodiscard]] static juce::String formatCorrelation (float corr, bool signalPresent);

        // Local UI state & test hooks (never written to audio parameters or presets)
        void setScopeMode (int mode);       ///< 0 = Polar Sample, 1 = Polar Level, 2 = Lissajous
        [[nodiscard]] int scopeMode() const noexcept { return currentScopeMode; }
        void setHold (bool shouldHold);
        [[nodiscard]] bool isHeld() const noexcept { return holdActive; }
        void setReducedMotion (bool reduced);
        [[nodiscard]] bool isReducedMotion() const noexcept { return reducedMotion; }

        /** Injects an authoritative post-output stereo snapshot for deterministic QA captures/tests. */
        void setPreviewSnapshotForTest (const dsp::mrUtility::AnalyzerSnapshot& snapshot);
        void clearPreviewSnapshotForTest();

        // Action & parameter entry helpers (exercised by UI and tests)
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void resetBandsToDefault();
        void initBankToDefault();
        void setBandWidthFromHandle (int bandIdx, float width, bool checkpoint);
        void setSplitFrequency (int splitIdx, float hz, bool checkpoint);
        void toggleParam (int paramIndex);
        void syncAutomationNow();
        void stepTimerForTest();

        // PluginChrome forwarding
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] bool isBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool isEditorTimerRunning() const noexcept { return isTimerRunning(); }

        // In-editor non-modal Help & preset overlays (never spawns native DialogWindow)
        void setHelpOpen (bool open);
        [[nodiscard]] bool isHelpOpen() const noexcept;
        void openSavePresetOverlay();
        void openDeletePresetOverlay();
        [[nodiscard]] bool isSavePresetOverlayOpen() const noexcept;
        [[nodiscard]] bool saveUserPresetByName (const juce::String& name);
        [[nodiscard]] bool deleteCurrentUserPreset();

        // Geometry inspection for automated layout & non-overlap verification
        [[nodiscard]] juce::Rectangle<int> vectorscopeCardBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> bandWidthCardBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> masterCardBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> stereoizeCardBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> phaseCardBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> helpButtonBounds() const noexcept;

    private:
        struct KnobLookAndFeel;
        struct ValueReadout;
        struct ModeButton;
        struct PillActionButton;
        struct MiniSwitch;
        struct FooterIconButton;
        struct VectorscopeWidget;
        struct BandWidthWidget;
        struct HelpOverlay;
        struct PresetDialogOverlay;

        struct LayoutTransform
        {
            float ox = 0.0f;
            float oy = 0.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s  = 1.0f;

            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { ox + x * sx, oy + y * sy, w * sx, h * sy };
            }
            [[nodiscard]] juce::Rectangle<int> rectI (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (ox + x * sx), juce::roundToInt (oy + y * sy),
                         std::max (1, juce::roundToInt (w * sx)), std::max (1, juce::roundToInt (h * sy)) };
            }
            [[nodiscard]] float px (float x) const noexcept { return ox + x * sx; }
            [[nodiscard]] float py (float y) const noexcept { return oy + y * sy; }
        };

        struct AnalyzerFrame
        {
            std::array<float, polarBins> polarLevels {};
            std::array<float, polarBins> polarEnergy {};
            std::vector<juce::Point<float>> samplePoints; // (side, mid)
            float maxDist = 1.0e-6f;
            std::array<float, spectrumPoints> specL {};
            std::array<float, spectrumPoints> specR {};
            bool hasSignal = false;
        };

        [[nodiscard]] LayoutTransform computeLayout (juce::Rectangle<int> bounds) const noexcept;
        [[nodiscard]] model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] juce::String channelDisplayLabel() const;
        [[nodiscard]] float paramValue (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour bandAccentColour (int bandIndex) const noexcept;
        [[nodiscard]] juce::Colour readableAccent (juce::Colour base) const noexcept;
        [[nodiscard]] juce::Colour correlationColour (float corr, bool activeSignal) const noexcept;
        [[nodiscard]] juce::String phaseStatusText() const;
        [[nodiscard]] juce::Colour phaseStatusColour() const noexcept;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void updateTimerCadence();
        void rebuildAnalyzerFrame (const dsp::mrUtility::AnalyzerSnapshot& snap, AnalyzerFrame& dst) const;
        void pollLiveTelemetry();
        void edit (const std::function<void (model::Effect&)>& fn, bool checkpoint);
        void wireDial (juce::Slider& dial, int paramIndex);
        void stepParamByKey (int paramIndex, int deltaSteps, bool fine);
        void showInlineEditorForBandOrSplit (int paramIndex, juce::Rectangle<int> anchorInView);
        void dismissFloatingEditor();

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool reducedMotion = false;
        int currentScopeMode = 1; // Polar Level default
        bool holdActive = false;

        // Cached parameters (22)
        std::array<float, static_cast<size_t> (dsp::mrUtility::paramCount)> cachedParams {};

        // Live post-output telemetry (NEVER frozen by Hold)
        bool liveHasSignal = false;
        float liveCorrelation = 0.0f;
        float livePeakL = 0.0f;
        float livePeakR = 0.0f;
        std::uint64_t lastSampleCounter = 0u;

        // Graphical plot frame (frozen when holdActive is true)
        AnalyzerFrame liveFrame;
        AnalyzerFrame heldFrame;
        std::unique_ptr<dsp::mrUtility::AnalyzerSnapshot> previewOverride;
        std::unique_ptr<dsp::mrUtility::AnalyzerSnapshot> scratchSnapshot;

        std::unique_ptr<PluginChrome> chrome;
        std::unique_ptr<KnobLookAndFeel> knobLnf;

        // Upper cards
        std::array<std::unique_ptr<ModeButton>, 3> scopeModeBtns;
        std::unique_ptr<ModeButton> holdBtn;
        std::unique_ptr<VectorscopeWidget> vectorscopeWidget;

        std::unique_ptr<MiniSwitch> bandMasterSwitch;
        std::unique_ptr<FooterIconButton> resetBandsBtn;
        std::unique_ptr<BandWidthWidget> bandWidthWidget;

        // Lower cards: 5 dials (Trim, Width, Balance, Amount, Delay) + readouts
        std::array<juce::Slider, 5> dials;
        std::array<std::unique_ptr<ValueReadout>, 5> dialReadouts;
        std::unique_ptr<MiniSwitch> stereoizeSwitch;
        std::array<std::unique_ptr<PillActionButton>, 4> phaseBtns; // Invert L, Invert R, Mono, Swap L/R

        // Footer buttons
        std::unique_ptr<FooterIconButton> initBtn;
        std::unique_ptr<FooterIconButton> saveBtn;
        std::unique_ptr<FooterIconButton> deleteBtn;
        std::unique_ptr<FooterIconButton> helpBtn;
        std::unique_ptr<FooterIconButton> undoBtn;
        std::unique_ptr<FooterIconButton> redoBtn;

        // Inline numeric editor for Band Width percentages & Split Hz labels
        std::unique_ptr<juce::TextEditor> floatingEditor;
        int floatingParamIndex = -1;

        // In-editor non-modal overlays (never spawn native DialogWindow)
        std::unique_ptr<HelpOverlay> helpOverlay;
        std::unique_ptr<PresetDialogOverlay> presetOverlay;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrUtilityView)
    };
}
