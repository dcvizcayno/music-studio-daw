#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrSpectralDelay.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** F12 - Mr Spectral Delay v5.1 native editor (ADR-0163, UI Framework v5.1):
        960 x 680 logical artboard, aspect-locked 50%-200% scaling, all 14 factory Looks +
        custom JSON Looks (zero hardcoded colour literals), and owner-contained non-modal overlays:
          - Shared header (0, 0, 960, 58): identity badge + title/subtitle, < | searchable preset
            bar | >, restore active bank, A | B bank toggle, directional A -> B / B -> A copy,
            and Active/Bypass pill switch.
          - Analyzer panel (12, 68, 936, 232): Tempo sync toggle, host song BPM readout, Tail
            Policy selector, Input/Output/Gain trace legend, Freeze toggle, and always-dark split
            display well:
              * Left: ECHOES predicted timing & decay timeline (alternating stems, hover readout).
              * Right: Live off-audio-thread 4096-pt stereo-power Input & Output FFT spectra,
                3 colored Linkwitz-Riley 24 dB/oct band envelopes, summed gold wet gain guide,
                2 draggable crossover boundaries (120 Hz guard), and 3 numbered gain handles.
          - 3 equal band cards (x = 12, 327, 642; y = 310; w = 306, h = 150): Time/Division
            (40 px face), Feedback (40 px face), and larger Band Gain (56 px face) rotary dials
            with clickable editable value pills.
          - Bottom panel (12, 471, 936, 158): Low/Mid & Mid/High crossovers (50 px) at left,
            centered Overall Gain (90 px face, 122 px tick scale at x = 480) in center column,
            and Glide & Mix (50 px) at right.
          - Shared footer (12, 639, 936, 40): Controls - 19 drawer, Init, Save, user-only Delete,
            Help guide overlay, Look chooser, Undo/Redo, output Peak readout, Zoom menu, and
            50%-200% resize grip. */
    class MrSpectralDelayView final : public juce::Component,
                                      private Studio::Listener,
                                      private juce::Timer
    {
    public:
        static constexpr int numParams = dsp::spectralDelay::numParams; // 19
        static constexpr int numBands = dsp::spectralDelay::numRegions; // 3
        static constexpr int numVisibleKnobs = 14;
        static constexpr int spectrumPoints = 490; // 406..895 inclusive

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 680;
        static constexpr int defaultWidth = baseWidth;
        static constexpr int defaultHeight = baseHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;
        static constexpr int minWidth = 480;
        static constexpr int minHeight = 340;

        enum class OverlayKind
        {
            none = 0,
            controlsDrawer,
            presetPicker,
            numericEntry,
            choicePicker,
            savePreset,
            deletePreset,
            lookPicker,
            helpGuide
        };

        struct SpectrumFrame
        {
            std::array<float, spectrumPoints> preDb {};
            std::array<float, spectrumPoints> postDb {};
            std::array<float, numBands> bandEnergy {};
            float peakDbL = -140.0f;
            float peakDbR = -140.0f;
            double sampleRate = 48000.0;
            bool valid = false;
        };

        struct EchoTap
        {
            int band = 0;         // 0 = Low, 1 = Mid, 2 = High
            int repeat = 1;       // 1-based repeat index
            double timeMs = 0.0;  // exact repeat arrival time in ms
            double amp = 0.0;     // relative linear amplitude
            float logicalX = 0.0f;
        };

        MrSpectralDelayView (Studio&, model::Id effectId);
        ~MrSpectralDelayView() override;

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

        // Pure static geometry, math, formatting, and spectrum helpers (tested directly in headless tests)
        [[nodiscard]] static float freqToLogicalX (double freqHz) noexcept;
        [[nodiscard]] static double logicalXToFreq (float logicalX) noexcept;
        [[nodiscard]] static float gainDbToLogicalY (double gainDb) noexcept;
        [[nodiscard]] static double logicalYToGainDb (float logicalY) noexcept;
        [[nodiscard]] static float bandHandleLogicalX (int band, double lowMidHz, double midHighHz) noexcept;
        [[nodiscard]] static double computeEchoSpanMs (const std::array<float, numParams>& params, double bpm) noexcept;
        [[nodiscard]] static std::vector<EchoTap> computePredictedEchoes (const std::array<float, numParams>& params, double bpm);
        [[nodiscard]] static double computeWetGainEnvelopeDb (double freqHz,
                                                              const std::array<float, numParams>& params,
                                                              double sampleRate = 48000.0) noexcept;
        [[nodiscard]] static double snapParamValue (int paramIndex, double value) noexcept;
        [[nodiscard]] static juce::String formatFrequency (double hz);
        [[nodiscard]] static juce::String formatSignedDb (double db);
        [[nodiscard]] static juce::String formatPeakDb (float db);
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static std::optional<double> parseParamText (int paramIndex, const juce::String& text);
        [[nodiscard]] static SpectrumFrame analyzeStereoBuffers (const float* preL, const float* preR,
                                                                 const float* postL, const float* postR,
                                                                 int numSamples, double sampleRate,
                                                                 const std::array<float, numBands>& bandEnergy = {});

        // Interactive & headless verification API
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        void resetBankToInit();
        void stepPreset (int delta);
        bool applyFactoryPresetById (const std::string& presetId);
        bool saveUserPresetDirect (const juce::String& name);
        bool deleteCurrentUserPresetDirect();
        [[nodiscard]] int activeBankIndex() const noexcept { return activeBank; }
        [[nodiscard]] std::array<float, numParams> bankValues (int bankIndex) const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] bool canDeleteCurrentPreset() const noexcept;
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }
        [[nodiscard]] bool isActiveOn() const noexcept { return ! bypassed; }
        void setBypassedState (bool shouldBypass);

        void setTempoSyncEnabled (bool enabled);
        [[nodiscard]] bool isTempoSyncEnabled() const noexcept;
        void setTailPolicy (int choiceIndex);
        [[nodiscard]] int tailPolicyIndex() const noexcept;
        void setFreeze (bool on);
        [[nodiscard]] bool isFrozen() const noexcept { return freezeActive; }

        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept { return activeOverlay == OverlayKind::controlsDrawer; }
        [[nodiscard]] int controlsDrawerParamCount() const noexcept { return numParams; }
        void openOverlay (OverlayKind kind, int targetParam = -1);
        void closeOverlay();
        [[nodiscard]] OverlayKind currentOverlay() const noexcept { return activeOverlay; }
        [[nodiscard]] juce::Rectangle<int> activeOverlayBounds() const noexcept;

        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void beginBandGainDrag (int bandIndex);
        void updateBandGainDragLogicalY (int bandIndex, float logicalY);
        void endBandGainDrag (bool cancel);
        void beginCrossoverDrag (int splitIndex);
        void updateCrossoverDragLogicalX (int splitIndex, float logicalX);
        void endCrossoverDrag (bool cancel);
        void doubleClickKnobForTest (int knobSlot);

        void setHoverLogicalPointForTest (std::optional<juce::Point<float>> pt);
        [[nodiscard]] bool isHoverProbeVisible() const noexcept { return hoverVisible; }
        [[nodiscard]] juce::String hoverProbeText() const;

        void setReducedMotionOverride (std::optional<bool> state);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;
        void feedAnalysisBuffersForTest (const float* preL, const float* preR,
                                         const float* postL, const float* postR,
                                         int numSamples, double sampleRate,
                                         const std::array<float, numBands>& bandEnergy = {});
        void clearAnalysisForTest();
        [[nodiscard]] const SpectrumFrame& displayedSpectrum() const noexcept { return currentSpectrum; }
        void triggerTimerTickForTest();
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }
        [[nodiscard]] bool isAnalysisSubscribedForTest() const noexcept { return subscribedEffect != nullptr; }

        [[nodiscard]] juce::Rectangle<int> echoPlotRectPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> spectrumPlotRectPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> bandCardBoundsPixels (int bandIndex) const noexcept;
        [[nodiscard]] juce::Rectangle<int> knobBoundsPixels (int knobSlot) const noexcept;
        [[nodiscard]] juce::Rectangle<int> readoutBoundsPixels (int knobSlot) const noexcept;
        [[nodiscard]] juce::Rectangle<int> handleBoundsPixels (int bandIndex) const noexcept;
        [[nodiscard]] juce::Rectangle<int> crossoverGuideBoundsPixels (int splitIndex) const noexcept;
        [[nodiscard]] float knobFaceDiameterLogical (int knobSlot) const noexcept;
        [[nodiscard]] juce::Point<float> knobCenterLogical (int knobSlot) const noexcept;
        [[nodiscard]] int activeParamForKnobSlot (int knobSlot) const noexcept;
        [[nodiscard]] int totalChildComponentCount() const noexcept { return getNumChildComponents(); }

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void parentHierarchyChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct ViewTransform
        {
            float ox = 0.0f;
            float oy = 0.0f;
            float s = 1.0f;

            [[nodiscard]] float px (float lx) const noexcept { return ox + lx * s; }
            [[nodiscard]] float py (float ly) const noexcept { return oy + ly * s; }
            [[nodiscard]] float lx (float x) const noexcept { return (x - ox) / std::max (0.01f, s); }
            [[nodiscard]] float ly (float y) const noexcept { return (y - oy) / std::max (0.01f, s); }
            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { px (x), py (y), w * s, h * s };
            }
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (px (x)),
                         juce::roundToInt (py (y)),
                         std::max (1, juce::roundToInt (w * s)),
                         std::max (1, juce::roundToInt (h * s)) };
            }
        };

        struct PresetEntry
        {
            juce::String id;
            juce::String name;
            juce::String group;
            juce::String description;
            std::array<float, numParams> values {};
            bool isFactory = true;
            bool isInit = false;
            juce::File file;
        };

        struct HeaderButton;
        struct PresetSelectorButton;
        struct BankToggleButton;
        struct ActiveSwitchButton;
        struct ToolbarButton;
        struct DialControl;
        struct ReadoutPillButton;
        struct BandGainHandle;
        struct CrossoverGuideHandle;
        struct FooterActionButton;
        struct ResizeGripControl;
        struct OwnerOverlay;

        [[nodiscard]] ViewTransform computeTransform() const noexcept;
        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void updateTimerCadence();
        void syncAnalysisSubscription();
        void releaseAnalysisSubscription();
        void pollLiveAnalysis();
        void refresh();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] double effectiveBpm() const noexcept;
        void edit (const std::function<void (model::Effect&)>& fn, bool checkpoint);
        void writeParam (int paramIndex, float value, bool checkpoint);
        void writeParamPair (int idxA, float valA, int idxB, float valB, bool checkpoint);
        void stepParamByKey (int paramIndex, int delta, bool fine);
        void toggleActiveBypass();

        void reloadPresetList();
        void applyPresetAtIndex (int index, bool preserveOverallGain);
        void matchCurrentPresetFromParams();
        void applyLookSelection (const std::string& lookId);
        void showZoomMenu (juce::Point<int> screenPos);
        void updateInteractivePlotHandles();
        void updateHoverAtLogical (juce::Point<float> logicalPt);

        // Token-only theme-adaptive colours (zero hardcoded colour literals)
        [[nodiscard]] juce::Colour scopeBgTopColour() const noexcept;
        [[nodiscard]] juce::Colour scopeBgMidColour() const noexcept;
        [[nodiscard]] juce::Colour scopeBgBottomColour() const noexcept;
        [[nodiscard]] juce::Colour scopeAxisTextColour() const noexcept;
        [[nodiscard]] juce::Colour scopeGridMajorColour() const noexcept;
        [[nodiscard]] juce::Colour scopeGridMinorColour() const noexcept;
        [[nodiscard]] juce::Colour bandScopeColour (int band) const noexcept;
        [[nodiscard]] juce::Colour bandPanelColour (int band) const noexcept;
        [[nodiscard]] juce::Colour goldScopeColour() const noexcept;
        [[nodiscard]] juce::Colour goldLegendColour() const noexcept;
        [[nodiscard]] juce::Colour outputTraceColour() const noexcept;
        [[nodiscard]] juce::Colour inputTraceColour() const noexcept;
        [[nodiscard]] juce::Colour knobAccentColour (int knobSlot) const noexcept;
        [[nodiscard]] juce::Colour cardHairlineColour() const noexcept;
        [[nodiscard]] juce::Colour cardStrokeColour() const noexcept;

        void paintChassisAndHeader (juce::Graphics&, const ViewTransform&) const;
        void paintAnalyzerPanel (juce::Graphics&, const ViewTransform&) const;
        void paintEchoTimeline (juce::Graphics&, const ViewTransform&) const;
        void paintSpectrumPlot (juce::Graphics&, const ViewTransform&) const;
        void paintBandCards (juce::Graphics&, const ViewTransform&) const;
        void paintBottomPanel (juce::Graphics&, const ViewTransform&) const;
        void paintFooter (juce::Graphics&, const ViewTransform&) const;
        void paintHoverProbe (juce::Graphics&, const ViewTransform&) const;

        Studio& studio;
        model::Id effectId;

        std::array<float, numParams> cachedParams {};
        std::array<std::array<float, numParams>, 2> bankParams {};
        std::array<std::array<float, numParams>, 2> bankBaseline {};
        std::array<juce::String, 2> bankPresetName { "Default", "Default" };
        std::array<bool, 2> bankPresetIsUser { false, false };
        std::array<bool, 2> bankInitialised { false, false };
        int activeBank = 0;
        bool bypassed = false;
        bool freezeActive = false;

        std::vector<PresetEntry> presetList;
        int currentPresetIndex = 0;
        juce::String loadedPresetName { "Default" };
        std::array<float, numParams> loadedPresetBaseline {};
        bool currentPresetIsUser = false;
        juce::File currentUserFile;

        // Live off-audio-thread analysis state
        const dsp::Effect* subscribedEffect = nullptr;
        std::unique_ptr<dsp::spectralDelay::AnalysisSnapshot> tapSnapshot;
        std::uint64_t lastTapWritePos = 0;
        std::uint64_t lastTapGeneration = 0;
        SpectrumFrame currentSpectrum;
        float livePeakDb = -140.0f;
        bool usingTestSpectrum = false;
        std::optional<bool> reducedMotionOverride;

        // Drag state for spectrum handles & crossover guides
        int dragBand = -1;
        int dragSplit = -1;
        bool dragCheckpointed = false;
        int dragGestureChannel = -1;
        std::array<float, numParams> dragOriginParams {};

        // Hover tooltip state
        bool hoverVisible = false;
        bool hoverIsEcho = false;
        juce::Point<float> hoverLogicalPt {};
        juce::String hoverText;

        // Header controls
        std::unique_ptr<HeaderButton> identityBtn;
        std::unique_ptr<HeaderButton> prevPresetBtn;
        std::unique_ptr<PresetSelectorButton> presetSelectorBtn;
        std::unique_ptr<HeaderButton> nextPresetBtn;
        std::unique_ptr<HeaderButton> restoreBtn;
        std::unique_ptr<BankToggleButton> bankToggle;
        std::unique_ptr<HeaderButton> copyBankBtn;
        std::unique_ptr<ActiveSwitchButton> activeSwitch;

        // Analyzer toolbar controls
        std::unique_ptr<ToolbarButton> syncBtn;
        std::unique_ptr<ToolbarButton> tailBtn;
        std::unique_ptr<ToolbarButton> freezeBtn;

        // Interactive spectrum handles (crossover guides added first so numbered gain handles sit on top!)
        std::array<std::unique_ptr<CrossoverGuideHandle>, 2> crossoverHandles;
        std::array<std::unique_ptr<BandGainHandle>, numBands> bandHandles;

        // 14 Rotary dials + 14 clickable value readout pills
        std::array<std::unique_ptr<DialControl>, numVisibleKnobs> dials;
        std::array<std::unique_ptr<ReadoutPillButton>, numVisibleKnobs> readouts;

        // Footer controls
        std::unique_ptr<FooterActionButton> controlsBtn;
        std::unique_ptr<FooterActionButton> initBtn;
        std::unique_ptr<FooterActionButton> saveBtn;
        std::unique_ptr<FooterActionButton> deleteBtn;
        std::unique_ptr<FooterActionButton> helpBtn;
        std::unique_ptr<FooterActionButton> lookBtn;
        std::unique_ptr<FooterActionButton> undoBtn;
        std::unique_ptr<FooterActionButton> redoBtn;
        std::unique_ptr<FooterActionButton> zoomBtn;
        std::unique_ptr<ResizeGripControl> resizeGrip;

        // Owner-contained non-modal overlay
        OverlayKind activeOverlay = OverlayKind::none;
        std::unique_ptr<OwnerOverlay> overlay;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrSpectralDelayView)
    };
}
