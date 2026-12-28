#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/StudioEq.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Native 960 x 646 scalable v5.1 editor for Mr Studio EQ (dsp::EffectType::studioEq).
        Centers a large, stable Output Gain knob (bound directly to outputIndex = 3, -18..+18 dB,
        0 dB default) at logical (480, 504) inside a dedicated 246 px center column below the
        interactive frequency response graph. The left inspector wing tracks the selected band,
        the right wing owns Amount, Match level, and live stereo L/R output metering, and all
        secondary editors (searchable Preset Gallery with miniature response cards & reversible
        hover audition, Edit band, Adaptive Resonance settings, Controls - 98 drawer, numeric
        entry, Save/Delete user presets, Look picker, and Help guide) open as bounded
        owner-contained non-modal overlays. Preserves all 98 parameter IDs/bindings, 152 factory
        presets, classic + dynamic + 8 free bands, Mid/Side, Hits/Tails, Linear phase, Adaptive
        Resonance, A/B banks, undo/redo, bypass, 14+ Looks, and 50%-200% scaling. */
    class StudioEqView final : public juce::Component,
                               public juce::TooltipClient,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        static constexpr int paramCount = 98;
        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 646;
        static constexpr int defaultWidth = baseWidth;
        static constexpr int defaultHeight = baseHeight;
        static constexpr int minWidth = 480;
        static constexpr int minHeight = 323;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        enum class OverlayKind
        {
            none = 0,
            presetBrowser,
            editBand,
            resonanceSettings,
            controlsDrawer,
            numericEntry,
            savePreset,
            deletePreset,
            lookPicker,
            helpGuide
        };

        /** A spot that stands out of the input spectrum (Watch mode). */
        struct HotSpot
        {
            double hz = 0.0;
            float levelDb = 0.0f;
            float excessDb = 0.0f;
            bool narrow = false;
            juce::String name;
            int dippedBy = -1;
        };

        StudioEqView (Studio&, model::Id effectId);
        ~StudioEqView() override;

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

        // ---- Existing public API (preserved for MainComponent and tests) ----
        void holdSpectrum (const std::vector<float>& mono, double sampleRate);
        void setWatching (bool on);
        void selectBand (int visibleIndex);
        void setHover (juce::Point<float> p);
        void setRange (int index);
        void setPreviewResonanceCurve (const std::vector<float>& curveDb);
        [[nodiscard]] const std::vector<HotSpot>& hotSpots() const { return spots; }
        /** Adds a dip at a hot spot as a new free band; false when all eight free bands are in use. */
        bool addDipAt (const HotSpot&);

        // ---- v5.1 Programmatic & QA inspection API ----
        void setPreviewOutputPeaks (float peakDbL, float peakDbR);
        void setPreviewLiveState (float dynGainDb, float hitWeight);
        void setHintsEnabled (bool on);
        [[nodiscard]] bool isHintsEnabled() const noexcept { return hintsEnabled; }
        [[nodiscard]] bool isWatching() const noexcept { return watching; }
        [[nodiscard]] int rangeIndex() const noexcept { return plotRangeIndex; }
        [[nodiscard]] float rangeDbValue() const noexcept { return rangeDb; }

        void setOutputGainDb (float db, bool checkpoint = true);
        [[nodiscard]] float outputGainDb() const;
        void resetOutputGain (bool checkpoint = true);

        void setAmountPercent (float pct, bool checkpoint = true);
        [[nodiscard]] float amountPercent() const;
        void setMatchLevel (bool on);
        void setHearChange (bool on);
        void setLinearPhase (bool on);
        void setResonanceEnabled (bool on);
        void setResonanceListen (bool on);

        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        void initializeBank();
        void stepPreset (int delta);
        bool applyFactoryPresetById (const std::string& presetId);
        bool saveUserPresetDirect (const juce::String& name);
        bool deleteCurrentUserPresetDirect();
        [[nodiscard]] int activeBankIndex() const noexcept { return activeBank; }
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] bool canDeleteCurrentPreset() const noexcept;
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }
        void toggleActiveBypass();

        void openOverlay (OverlayKind kind, int targetParam = -1);
        void closeOverlay();
        [[nodiscard]] OverlayKind currentOverlay() const noexcept { return activeOverlay; }
        [[nodiscard]] juce::Rectangle<int> activeOverlayBounds() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept { return activeOverlay == OverlayKind::controlsDrawer; }
        [[nodiscard]] int controlsDrawerParamCount() const noexcept { return paramCount; }

        // Preset gallery programmatic controls (for reversible hover audition & filtering tests)
        void setPresetBrowserGroup (int groupIndex);
        void setPresetBrowserSearch (const juce::String& query);
        void setPresetBrowserHearOnHover (bool on);
        [[nodiscard]] int presetBrowserShownCount() const noexcept;
        [[nodiscard]] juce::String presetBrowserShownName (int shownIndex) const;
        void presetBrowserHoverPreview (int shownIndex);
        void presetBrowserCancelPreview();
        bool presetBrowserCommit (int shownIndex);

        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        [[nodiscard]] int visibleBandCount() const noexcept { return static_cast<int> (visible.size()); }
        [[nodiscard]] int selectedBandIndex() const noexcept { return selected; }
        [[nodiscard]] int bandStripOffset() const noexcept { return stripOffset; }
        int addFreeBandAt (double hz, float gainDb, float q = 1.0f);
        void removeSelectedBand();

        void setReducedMotionOverride (std::optional<bool> state);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }

        // Geometry inspection helpers (for centered Gain & non-overlap verification)
        [[nodiscard]] juce::Point<float> gainKnobCenterPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> gainColumnBoundsPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> gainReadoutBoundsPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> leftWingBoundsPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> rightWingBoundsPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> plotRectPixels() const noexcept;
        [[nodiscard]] juce::Rectangle<int> stripRectPixels() const noexcept;

        // Static coordinate & formatting helpers
        [[nodiscard]] static float freqToLogicalX (double hz) noexcept;
        [[nodiscard]] static double logicalXToFreq (float lx) noexcept;
        [[nodiscard]] static float dbToLogicalY (float db, float range) noexcept;
        [[nodiscard]] static float logicalYToDb (float ly, float range) noexcept;
        [[nodiscard]] static juce::String formatHz (double hz);
        [[nodiscard]] static juce::String formatSignedDb (float db, int decimals = 1);
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, float val);
        [[nodiscard]] static std::optional<float> parseParamText (int paramIndex, const juce::String& text);

        // juce::Component overrides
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
        bool keyPressed (const juce::KeyPress&) override;
        juce::String getTooltip() override;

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

        struct Slot
        {
            enum class Kind { freeBand, classicLowCut, classicHighCut, classicBand, dynamicBand } kind = Kind::freeBand;
            int index = 0;
            [[nodiscard]] bool operator== (const Slot&) const = default;
            [[nodiscard]] int stableId() const noexcept;
        };

        struct PresetEntry
        {
            std::string id;
            juce::String name;
            juce::String group;
            juce::String description;
            std::array<float, paramCount> values {};
            bool isFactory = true;
            bool isInit = false;
            juce::File file;
            std::array<float, 96> thumbDb {};
            bool thumbHasDynamic = false;
            float thumbDynHz = 3000.0f;
        };

        struct BankState
        {
            std::array<float, paramCount> params {};
            std::array<float, paramCount> presetBaseline {};
            std::string presetId { "init" };
            juce::String presetName { "Init" };
            bool isUserPreset = false;
            juce::File userPresetFile;
            bool initialized = false;
        };

        struct BandFieldDesc
        {
            juce::String label;
            int paramIndex = -1;
        };

        struct GainKnobControl;
        struct GainReadoutButton;
        struct AmountSliderControl;
        struct BandFieldPill;
        struct HeaderActionButton;
        struct PresetBarButton;
        struct BankSwitchButton;
        struct ActivePillButton;
        struct ToolbarButton;
        struct RangeSegmentedControl;
        struct FooterButton;
        struct ResizeGrip;
        struct OwnerOverlay;

        [[nodiscard]] ViewTransform computeTransform() const noexcept;
        void projectChanged() override;
        void transportChanged() override { updateTimerState(); }   // play starts the display (ADR-0208)
        void libraryChanged() override;
        void timerCallback() override;
        void updateTimerState();
        void refresh();
        void rebuildCurves();
        void ensureGridCache (const ViewTransform& vt) const;
        void takeSpectrum (const std::vector<float>& mono, double sampleRate);

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] float value (int index) const;
        void setValue (int index, float v);
        void writeParam (int index, float v, bool checkpoint);
        void stepParamByKey (int index, int delta, bool fine);
        void edited (bool checkpointFirst);
        void beginAutomationGesture (int paramIndex);
        void endAutomationGesture (int paramIndex);

        void reloadPresets();
        void syncBankFromEffect (const model::Effect&);
        void identifyPresetForBank (BankState&) const;
        void applyPresetEntry (const PresetEntry& entry, bool isInitReset, bool checkpoint);
        void applyLookSelection (const std::string& lookId);
        void showZoomMenu (juce::Point<int> screenPos);

        // Plot & band coordinate helpers
        [[nodiscard]] juce::Rectangle<float> plotArea() const;
        [[nodiscard]] juce::Rectangle<int> stripArea() const;
        [[nodiscard]] float xFor (double hz) const;
        [[nodiscard]] double hzFor (float x) const;
        [[nodiscard]] float yFor (float db) const;
        [[nodiscard]] float dbFor (float y) const;
        [[nodiscard]] float ySpectrum (float dbfs, double hz) const;

        [[nodiscard]] int freqParam (const Slot&) const noexcept;
        [[nodiscard]] int gainParam (const Slot&) const noexcept;
        [[nodiscard]] int qParam (const Slot&) const noexcept;
        [[nodiscard]] int slopeParam (const Slot&) const noexcept;
        [[nodiscard]] int placeParam (const Slot&) const noexcept;
        [[nodiscard]] int timingParam (const Slot&) const noexcept;
        [[nodiscard]] std::vector<BandFieldDesc> fieldsForSlot (const Slot&) const;
        [[nodiscard]] std::vector<int> editParamIndicesForSlot (const Slot&) const;
        [[nodiscard]] juce::Colour slotColour (const Slot&) const noexcept;
        [[nodiscard]] juce::Colour slotTextColour (const Slot&) const noexcept;
        [[nodiscard]] juce::String slotShortName (const Slot&) const;
        [[nodiscard]] juce::String slotClassLabel (const Slot&) const;
        [[nodiscard]] juce::String slotDetail (const Slot&) const;

        [[nodiscard]] juce::Point<float> nodePoint (size_t visibleIndex) const;
        [[nodiscard]] int nodeAt (juce::Point<float> p) const;
        [[nodiscard]] int cardAt (juce::Point<int> p) const;
        [[nodiscard]] int spotAt (juce::Point<float> p) const;
        [[nodiscard]] int freeSlotForNewBand() const noexcept;
        int addBand (dsp::studioEq::Shape shape, double hz, float gainDb, float q);
        void removeBand (const Slot& s);
        void normalizeSelection();
        void syncLeftInspectorControls();

        // 100% theme-token derived colours (zero hardcoded hex)
        [[nodiscard]] juce::Colour cardHairlineColour() const noexcept;
        [[nodiscard]] juce::Colour cardStrokeColour() const noexcept;
        [[nodiscard]] juce::Colour plotScreenTopColour() const noexcept;
        [[nodiscard]] juce::Colour plotScreenBottomColour() const noexcept;
        [[nodiscard]] juce::Colour plotGridMajorColour() const noexcept;
        [[nodiscard]] juce::Colour plotGridMinorColour() const noexcept;
        [[nodiscard]] juce::Colour plotZeroLineColour() const noexcept;
        [[nodiscard]] juce::Colour plotAxisLabelColour() const noexcept;
        [[nodiscard]] juce::Colour plotCurveAccentColour() const noexcept;
        [[nodiscard]] juce::Colour plotSideCurveColour() const noexcept;
        [[nodiscard]] juce::Colour plotSpectrumMintColour() const noexcept;
        [[nodiscard]] juce::Colour plotResonanceColour() const noexcept;
        [[nodiscard]] juce::Colour plotBadgeBgColour() const noexcept;
        [[nodiscard]] juce::Colour plotBadgeBorderColour() const noexcept;

        void paintHeader (juce::Graphics& g, const ViewTransform& vt) const;
        void paintPlotPanel (juce::Graphics& g, const ViewTransform& vt);
        void paintPlot (juce::Graphics& g, const ViewTransform& vt);
        void paintStrip (juce::Graphics& g, const ViewTransform& vt) const;
        void paintInspector (juce::Graphics& g, const ViewTransform& vt) const;
        void paintFooter (juce::Graphics& g, const ViewTransform& vt) const;

        Studio& studio;
        model::Id effectId;
        dsp::studioEq::Settings settings {};
        std::array<float, paramCount> cachedParams {};
        bool bypassed = false;
        bool internalUpdate = false;

        // A/B comparison banks & preset catalog
        int activeBank = 0;
        std::array<BankState, 2> banks {};
        std::vector<PresetEntry> presetCatalog;
        bool hearOnHoverPref = true;
        std::optional<std::map<std::string, float>> hoverPreviewBase;
        int hoverPreviewIndex = -1;

        // Bands, curves, and graph interaction
        std::vector<Slot> visible;
        std::optional<Slot> retainedSlot;
        std::vector<std::vector<float>> bandCurves;
        std::vector<float> midCurve;
        std::vector<float> sideCurve;
        bool hasMidSideSplit = false;
        int selected = -1;
        int stripOffset = 0;
        int draggingNode = -1;
        bool nodeDragMoved = false;
        int nodeDragGestureChannel = -1;
        juce::Point<float> nodeDragStart;
        int plotRangeIndex = 2;
        float rangeDb = 12.0f;
        juce::Point<float> hoverPoint { -1.0f, -1.0f };
        bool hoverInPlot = false;

        // Watch analyzer, corrective hints, and live telemetry
        bool watching = true;
        bool hintsEnabled = true;
        bool spectrumLive = false;
        bool hasSpectrumData = false;
        std::vector<float> spectrumDb;
        std::vector<float> holdDb;
        std::vector<double> holdUntil;
        std::vector<HotSpot> spots;
        std::vector<juce::Rectangle<float>> spotBoxes;
        double spectrumRate = 48000.0;

        std::array<float, dsp::studioEq::resCurvePoints> resCurveDb {};
        bool resPreviewOverride = false;
        float meterPeakDbL = -120.0f;
        float meterPeakDbR = -120.0f;
        bool meterPreviewOverride = false;
        float liveDynamicGainDb = 0.0f;
        float liveHitWeight = 1.0f;
        float liveResMaxCutDb = 0.0f;
        bool liveStatePreviewOverride = false;

        std::optional<bool> reducedMotionOverride;
        int activeTimerHz = 0;
        juce::Component::SafePointer<juce::Component> focusBeforeOverlay;   ///< may be deleted while a panel is open

        // Cached static plot grid image (rebuilt only on size, range, or Look change)
        mutable juce::Image cachedGridImage;
        mutable int cachedGridW = 0;
        mutable int cachedGridH = 0;
        mutable float cachedGridRange = 0.0f;
        mutable juce::String cachedGridLookId;

        // Child controls: Header
        std::unique_ptr<HeaderActionButton> identityBtn;
        std::unique_ptr<HeaderActionButton> prevPresetBtn;
        std::unique_ptr<PresetBarButton> presetBtn;
        std::unique_ptr<HeaderActionButton> nextPresetBtn;
        std::unique_ptr<HeaderActionButton> restoreBtn;
        std::unique_ptr<BankSwitchButton> abBtn;
        std::unique_ptr<HeaderActionButton> copyBankBtn;
        std::unique_ptr<ActivePillButton> activeBtn;

        // Child controls: Plot toolbar & band strip buttons
        std::unique_ptr<ToolbarButton> watchBtn;
        std::unique_ptr<ToolbarButton> hearBtn;
        std::unique_ptr<ToolbarButton> linearBtn;
        std::unique_ptr<ToolbarButton> resonanceBtn;
        std::unique_ptr<ToolbarButton> resSettingsBtn;
        std::unique_ptr<ToolbarButton> hintsBtn;
        std::unique_ptr<RangeSegmentedControl> rangeControl;
        std::unique_ptr<ToolbarButton> stripPrevBtn;
        std::unique_ptr<ToolbarButton> stripNextBtn;
        std::unique_ptr<ToolbarButton> addBandBtn;

        // Child controls: Inspector (Left wing, Centered Gain, Right wing)
        std::array<std::unique_ptr<BandFieldPill>, 3> bandFields;
        std::unique_ptr<ToolbarButton> editBandBtn;
        std::unique_ptr<ToolbarButton> removeBandBtn;
        std::unique_ptr<ToolbarButton> emptyAddBandBtn;

        std::unique_ptr<GainKnobControl> gainKnob;
        std::unique_ptr<GainReadoutButton> gainReadout;

        std::unique_ptr<AmountSliderControl> amountSlider;
        std::unique_ptr<ToolbarButton> amountReadoutBtn;
        std::unique_ptr<ActivePillButton> matchSwitch;

        // Child controls: Footer
        std::unique_ptr<FooterButton> controlsBtn;
        std::unique_ptr<FooterButton> initBtn;
        std::unique_ptr<FooterButton> saveBtn;
        std::unique_ptr<FooterButton> deleteBtn;
        std::unique_ptr<FooterButton> helpBtn;
        std::unique_ptr<FooterButton> lookBtn;
        std::unique_ptr<FooterButton> undoBtn;
        std::unique_ptr<FooterButton> redoBtn;
        std::unique_ptr<FooterButton> zoomBtn;
        std::unique_ptr<ResizeGrip> resizeGrip;

        // Owner-contained non-modal overlay
        OverlayKind activeOverlay = OverlayKind::none;
        int overlayTargetParam = -1;
        std::unique_ptr<OwnerOverlay> overlay;

        static constexpr int points = 360;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StudioEqView)
    };
}
