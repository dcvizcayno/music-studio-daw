#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrToneEq.h>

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
    /** Custom scalable native v5.1 editor for Mr Tone EQ (ADR-0123, UI Framework v5.1):
        960 x 560 logical client area, aspect-locked 50%-200% scaling, all 14 factory Looks +
        custom JSON Looks (zero hardcoded colour literals), and owner-contained non-modal overlays:
          - Header (0, 0, 960, 58): identity badge + title/subtitle, < | searchable preset bar | >,
            restore active bank, A | B bank toggle, directional A -> B / B -> A copy, Active switch.
          - EQ Response panel (12, 69, 936, 275): Low/High/Sum legend, Compare B/A overlay,
            Pre/Post 8192-pt Hann stereo-power FFT, Hold freeze, +/-6/12/18/24 dB range selector,
            exact mrToneEq::shelfMagnitudeDb plot with two-axis draggable handles on the combined
            curve (half-gain turnover), hover Hz/dB probe, Bypassed badge, and L/R stereo peak meters.
          - Controls panel (12, 354, 936, 155): Low Shelf (Low Gain, Low Freq), Transformer I/O
            (In Drive, Output), and High Shelf (High Freq, High Gain) dials with editable readouts.
          - Footer (12, 519, 936, 41): Controls - 6 drawer, Init, Save, user-only Delete, Help
            guide overlay, Look chooser, Undo/Redo, Peak readout, Zoom menu, and resize grip. */
    class MrToneEqView final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        static constexpr int numParams = 6;
        static constexpr int spectrumPoints = 479;
        static constexpr int curveIntervals = 310;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 560;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        enum class OverlayKind
        {
            none = 0,
            controlsDrawer,
            presetPicker,
            numericEntry,
            savePreset,
            deletePreset,
            rangePicker,
            lookPicker,
            helpGuide
        };

        struct SpectrumFrame
        {
            std::array<float, spectrumPoints> preDb {};
            std::array<float, spectrumPoints> postDb {};
            float peakDbL = -140.0f;
            float peakDbR = -140.0f;
            double sampleRate = 48000.0;
            bool valid = false;
        };

        MrToneEqView (Studio&, model::Id effectId);
        ~MrToneEqView() override;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Called when the user drags the bottom-right corner handle or picks a zoom level. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        // Pure static geometry, math, formatting, and spectrum helpers (tested directly in headless tests)
        [[nodiscard]] static float freqToLogicalX (double freqHz) noexcept;
        [[nodiscard]] static double logicalXToFreq (float logicalX) noexcept;
        [[nodiscard]] static float gainToLogicalY (double gainDb, int rangeDb) noexcept;
        [[nodiscard]] static double logicalYToGain (float logicalY, int rangeDb) noexcept;
        [[nodiscard]] static double solveShelfGainForTargetCombined (int shelfIndex,
                                                                     double targetFreqHz,
                                                                     double targetCombinedDb,
                                                                     const std::array<float, numParams>& params) noexcept;
        [[nodiscard]] static juce::Point<float> shelfHandleLogicalPos (int shelfIndex,
                                                                       const std::array<float, numParams>& params,
                                                                       int rangeDb) noexcept;
        [[nodiscard]] static double snapParamStep (int paramIndex, double value) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double value);
        [[nodiscard]] static juce::String formatFrequency (double hz);
        [[nodiscard]] static juce::String formatSignedDb (double db);
        [[nodiscard]] static juce::String formatPeakDb (float db);
        [[nodiscard]] static std::optional<double> parseParamText (int paramIndex, const juce::String& text);
        [[nodiscard]] static SpectrumFrame analyzeStereoBuffers (const float* preL, const float* preR,
                                                                 const float* postL, const float* postR,
                                                                 int numSamples, double sampleRate,
                                                                 bool computePre = true, bool computePost = true);

        // Interactive & verification API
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

        void setShowPre (bool on);
        void setShowPost (bool on);
        void setHold (bool on);
        void setCompare (bool on);
        void setRangeDb (int range);
        [[nodiscard]] bool isShowPre() const noexcept { return showPre; }
        [[nodiscard]] bool isShowPost() const noexcept { return showPost; }
        [[nodiscard]] bool isHold() const noexcept { return holdActive; }
        [[nodiscard]] bool isCompare() const noexcept { return compareOtherBank; }
        [[nodiscard]] int rangeDb() const noexcept { return plotRangeDb; }

        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept { return activeOverlay == OverlayKind::controlsDrawer; }
        [[nodiscard]] int controlsDrawerParamCount() const noexcept { return numParams; }
        void openOverlay (OverlayKind kind, int targetParam = -1);
        void closeOverlay();
        [[nodiscard]] OverlayKind currentOverlay() const noexcept { return activeOverlay; }
        [[nodiscard]] juce::Rectangle<int> activeOverlayBounds() const noexcept;

        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        [[nodiscard]] bool commitShelfPairText (int shelfIndex, const juce::String& freqText, const juce::String& gainText);
        void beginNodeDrag (int shelfIndex);
        void updateNodeDragLogical (int shelfIndex, float logicalX, float logicalY);
        void endNodeDrag (bool cancel);
        [[nodiscard]] bool isNodeDragging() const noexcept { return dragShelf >= 0; }
        void resetShelfPair (int shelfIndex);

        void setHoverLogicalPointForTest (std::optional<juce::Point<float>> pt);
        [[nodiscard]] bool isHoverProbeVisible() const noexcept { return hoverVisible; }
        [[nodiscard]] juce::String hoverProbeText() const;

        void setReducedMotionOverride (std::optional<bool> state);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;
        void feedAnalysisBuffersForTest (const float* preL, const float* preR,
                                         const float* postL, const float* postR,
                                         int numSamples, double sampleRate);
        void clearAnalysisForTest();
        [[nodiscard]] const SpectrumFrame& displayedSpectrum() const noexcept { return currentSpectrum; }
        void triggerTimerTickForTest();
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }
        [[nodiscard]] bool isAnalysisSubscribedForTest() const noexcept { return subscribedEffect != nullptr; }

        [[nodiscard]] juce::Rectangle<int> plotRectPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> nodeBoundsPixels (int shelfIndex) const noexcept;
        [[nodiscard]] juce::Rectangle<int> dialBoundsPixels (int paramIndex) const noexcept;
        [[nodiscard]] juce::Rectangle<int> readoutBoundsPixels (int paramIndex) const noexcept;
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
            std::array<float, numParams> values {};
            bool isFactory = true;
            juce::File file;
        };

        struct HeaderButton;
        struct PresetSelectorButton;
        struct BankToggleButton;
        struct ActiveSwitchButton;
        struct ToolbarToggleButton;
        struct DialControl;
        struct ReadoutPillButton;
        struct ShelfNodeHandle;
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
        void edit (const std::function<void (model::Effect&)>& fn, bool checkpoint);
        void writeParam (int paramIndex, float value, bool checkpoint);
        void writeParamPair (int idxA, float valA, int idxB, float valB, bool checkpoint);
        void stepParamByKey (int paramIndex, int delta, bool fine);
        void toggleActiveBypass();
        void ensureRangeKeepsHandlesReachable();

        void reloadPresets();
        void applyPresetAtIndex (int index);
        void syncPresetMetadata();
        void syncBankSnapshot (const model::Effect& e);
        void showZoomMenu (juce::Point<int> screenPos);
        void applyLookSelection (const std::string& lookId);

        void closeNodeDragGesture (bool cancel);
        void updateNodeHandleBounds();
        void invalidateCurveCache() noexcept { curveCacheDirty = true; }
        void ensureCurveCache (const ViewTransform& vt) const;

        // 100% theme-token colour derivations (zero hardcoded literals)
        [[nodiscard]] juce::Colour lowShelfColour() const noexcept;
        [[nodiscard]] juce::Colour highShelfColour() const noexcept;
        [[nodiscard]] juce::Colour sumGoldColour() const noexcept;
        [[nodiscard]] juce::Colour compareBlueColour() const noexcept;
        [[nodiscard]] juce::Colour paramToneColour (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour cardHairlineColour() const noexcept;
        [[nodiscard]] juce::Colour cardStrokeColour() const noexcept;

        void paintHeader (juce::Graphics& g, const ViewTransform& vt) const;
        void paintResponsePanel (juce::Graphics& g, const ViewTransform& vt) const;
        void paintMeterBox (juce::Graphics& g, const ViewTransform& vt) const;
        void paintControlsPanel (juce::Graphics& g, const ViewTransform& vt) const;
        void paintFooter (juce::Graphics& g, const ViewTransform& vt) const;

        Studio& studio;
        model::Id effectId;

        std::array<float, numParams> cachedParams {{ 0.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f }};
        bool bypassed = false;

        // A/B comparison banks & preset state
        int activeBank = 0;
        std::array<std::array<float, numParams>, 2> bankParams {{
            { 0.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f },
            { 0.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f }
        }};
        std::array<bool, 2> bankInitialised {{ false, false }};
        std::vector<PresetEntry> presetList;
        int currentPresetIndex = 0;
        std::array<float, numParams> loadedPresetBaseline {{ 0.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f }};
        juce::String loadedPresetName { "Default" };
        bool loadedPresetIsUser = false;
        juce::File loadedPresetFile;

        // View-only analyzer & display toggles
        bool showPre = true;
        bool showPost = true;
        bool holdActive = false;
        bool compareOtherBank = false;
        int plotRangeDb = 12;

        // Interactive shelf-handle drag & hover probe state
        int dragShelf = -1;
        bool dragGestureOpen = false;
        int dragGestureChannel = -1;
        int dragStartRangeDb = 12;
        std::array<float, numParams> dragStartParams {{ 0.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f }};
        juce::Point<float> dragGrabOffsetLogical {};
        bool hoverVisible = false;
        juce::Point<float> hoverLogicalPt {};
        double hoverFreqHz = 1000.0;
        double hoverCombinedDb = 0.0;

        // Live read-only analysis tap & off-audio-thread FFT state
        const dsp::Effect* subscribedEffect = nullptr;
        std::unique_ptr<dsp::mrToneEq::AnalysisSnapshot> tapSnapshot;
        std::uint64_t lastTapWritePos = 0;
        std::uint64_t lastTapGeneration = 0;
        double lastTapSampleRate = 48000.0;
        int idlePollTicks = 0;
        SpectrumFrame currentSpectrum;
        bool usingTestSpectrum = false;
        std::optional<bool> reducedMotionOverride;
        int activeTimerHz = 0;

        // Cached response curve paths (rebuilt only on parameter/range/scale change)
        mutable bool curveCacheDirty = true;
        mutable float cachedOx = -1.0f;
        mutable float cachedOy = -1.0f;
        mutable float cachedScale = -1.0f;
        mutable int cachedRangeDb = 12;
        mutable bool cachedCompareOn = false;
        mutable std::array<float, numParams> cachedCurveParams {};
        mutable std::array<float, numParams> cachedOtherParams {};
        mutable juce::Path cachedLowStroke;
        mutable juce::Path cachedLowFill;
        mutable juce::Path cachedHighStroke;
        mutable juce::Path cachedHighFill;
        mutable juce::Path cachedSumStroke;
        mutable juce::Path cachedCompareStroke;

        // Child controls
        std::unique_ptr<HeaderButton> identityBtn;
        std::unique_ptr<HeaderButton> prevPresetBtn;
        std::unique_ptr<PresetSelectorButton> presetBtn;
        std::unique_ptr<HeaderButton> nextPresetBtn;
        std::unique_ptr<HeaderButton> restoreBtn;
        std::unique_ptr<BankToggleButton> abBtn;
        std::unique_ptr<HeaderButton> copyBankBtn;
        std::unique_ptr<ActiveSwitchButton> activeBtn;

        std::unique_ptr<ToolbarToggleButton> compareBtn;
        std::unique_ptr<ToolbarToggleButton> preBtn;
        std::unique_ptr<ToolbarToggleButton> postBtn;
        std::unique_ptr<ToolbarToggleButton> holdBtn;
        std::unique_ptr<ToolbarToggleButton> rangeBtn;

        std::array<std::unique_ptr<ShelfNodeHandle>, 2> shelfNodes;
        std::array<std::unique_ptr<DialControl>, numParams> dials;
        std::array<std::unique_ptr<ReadoutPillButton>, numParams> readouts;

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

        // Owner-contained non-modal overlay (Controls drawer, Preset picker, Numeric entry, Save, Delete, Range, Look, Help)
        OverlayKind activeOverlay = OverlayKind::none;
        int overlayTargetParam = -1;
        std::unique_ptr<OwnerOverlay> overlay;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrToneEqView)
    };
}
