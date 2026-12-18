#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrFabPi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr. Fab-pi (ADR-0192, v5.1 redesign):
        - Expanded logical artboard 960x646 with seamless support for the original 960x508 host size
          (plot panel 234, docked inspector 103, reclaimed gaps) and 50%-200% aspect-locked scaling.
        - Pure vector drawing from registered ms::ui::colour::* theme tokens and ms::ui::tabler icons
          across all 14 factory Looks plus custom JSON Looks, keeping the EQ data area and stereo
          output meter dark in light Looks.
        - Standard v5.1 header (identity badge, searchable preset bar, restore, A/B compare, directional
          copy, Active pill switch), prioritized EQ graph with restrained Pre/Post/SC analyzer,
          translucent numbered bands, dashed dynamic limits, crisp gold total curve and segmented L/R
          output meters, docked selected-band inspector (5 machined v5.1 dials + 8 actions), processing
          strip, and v5.1 footer (Controls 454, Init, Save, Delete, Help, Look, Undo/Redo, Peak, Zoom,
          resize grip).
        - All dialogs and overlays (Help, All controls Rack, Save/Delete user preset, Look picker,
          Band/Dynamic/Spectral settings, Output settings, Instance List, EQ Match) are strictly
          owner-contained non-modal child components (never spawning top-level native OS windows). */
    class MrFabPiView final : public juce::Component,
                              private Studio::Listener,
                              private juce::Timer
    {
    public:
        MrFabPiView (Studio&, model::Id effectId);
        ~MrFabPiView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 646;
        static constexpr int legacyBaseHeight = 508;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;
        static constexpr float compactBelow = 0.75f;

        [[nodiscard]] static float clampScale (float s) noexcept
        {
            return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale);
        }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Called when the user drags the corner handle or picks a size. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            const float w = static_cast<float> (std::max (1, getWidth()));
            const float h = static_cast<float> (std::max (1, getHeight()));
            const float aspect = w / h;
            const float refH = aspect > 1.68f ? static_cast<float> (legacyBaseHeight) : static_cast<float> (baseHeight);
            return clampScale (std::min (w / static_cast<float> (baseWidth), h / refH));
        }
        [[nodiscard]] static bool scaleIsCompact (float s) noexcept { return s < compactBelow - 0.004f; }
        [[nodiscard]] bool isCompact() const noexcept { return scaleIsCompact (currentScale()); }
        [[nodiscard]] bool isLegacyHeightLayout() const noexcept { return layoutMetrics.legacyHeight; }

        /** Forces plausible live readouts (screenshots and tests): synthetic Pre / Post / Side-chain spectra and meters. */
        void setPreviewTelemetry (bool on);
        /** Static, non-animated plots (the default follows setup::reducedMotion and MS_REDUCED_MOTION). */
        void setReducedMotion (bool reduced);
        [[nodiscard]] bool isReducedMotionActive() const noexcept { return reducedMotion; }

        /** Selects a band (-1 clears). */
        void selectBand (int band);
        [[nodiscard]] int selectedBand() const noexcept { return selBand; }
        void cycleSelectedBand (int delta);
        [[nodiscard]] int occupiedBandCount() const noexcept;

        /** Shows or hides the Instance List and the EQ Match panels (the first one wins when both are asked for). */
        void setInstanceListVisible (bool visible);
        void setMatchPanelVisible (bool visible);
        [[nodiscard]] bool isInstanceListVisible() const noexcept { return showInstances; }
        [[nodiscard]] bool isMatchPanelVisible() const noexcept { return showMatch; }

        /** Applies a MIDI control change to the mapped parameter, if a mapping exists. Returns true when it was used. */
        bool handleMidiControlChange (int controller, int value);

        /** The Help guide page as a standalone component (for screenshots); null if the guide is missing. */
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        // Programmatic & QA inspection API (all strictly owner-contained, zero native dialogs)
        void setSketchMode (bool on);
        void setGrabMode (bool on);
        [[nodiscard]] bool isSketchMode() const noexcept { return sketchMode; }
        [[nodiscard]] bool isGrabMode() const noexcept { return grabMode; }
        void setSketchPreviewDesignPoints (std::vector<juce::Point<float>> pts);
        void cancelSketch();
        void commitSketch();

        void openHelpOverlay();
        void openRackOverlay();
        void openLookOverlay();
        void openDynamicsOverlay();
        void openBandSettingsOverlay (int band);
        void openSavePresetOverlay();
        void openDeletePresetOverlay();
        void closeOverlays();
        [[nodiscard]] bool isAnyOverlayOpen() const noexcept;

        void restoreActivePreset();
        void applyInit();
        void stepPreset (int delta);
        void applyPresetByIndex (int idx);
        void saveUserPreset (const juce::String& name);
        bool deleteActiveUserPreset();
        [[nodiscard]] bool canDeleteActivePreset() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const { return presetLabel; }

        void switchAbSlot (int slot);
        void copyAbSlot();
        [[nodiscard]] int activeAbSlotIndex() const noexcept { return activeAbSlot; }

        [[nodiscard]] int addBandAt (double freqHz, double gainDb, bool checkpoint, int shape = 0);
        void removeBand (int band);
        bool splitBand (int band);
        void toggleSolo (int band);
        [[nodiscard]] bool commitNumericEntry (int band, int field, const juce::String& text);

        [[nodiscard]] int inspectPlacementFilter() const noexcept;
        void cycleInspectPlacement();
        [[nodiscard]] juce::String sumLegendLabel() const;

        [[nodiscard]] double hostSampleRate() const noexcept;
        void setForcedSampleRateForTest (std::optional<double> sr);
        void setSidechainAvailableForTest (std::optional<bool> available);
        [[nodiscard]] bool isSidechainMissing() const noexcept;
        [[nodiscard]] bool areDynamicsSuspended() const noexcept;
        void triggerTimerTickForTest() { timerCallback(); }
        [[nodiscard]] bool isTimerRunningForTest() const noexcept { return isTimerRunning(); }

        // Single shared geometry map (design units) for painting, hit-testing, and tests
        [[nodiscard]] juce::Rectangle<float> plotRect() const noexcept;
        [[nodiscard]] juce::Rectangle<float> gridRect() const noexcept;
        [[nodiscard]] juce::Rectangle<float> meterRect() const noexcept;
        [[nodiscard]] juce::Rectangle<float> inspectorRect() const noexcept;
        [[nodiscard]] juce::Rectangle<float> pianoRect() const noexcept;
        [[nodiscard]] float freqToX (double hz) const noexcept;
        [[nodiscard]] double xToFreq (float x) const noexcept;
        [[nodiscard]] float dbToY (double db) const noexcept;
        [[nodiscard]] double yToDb (float y) const noexcept;
        [[nodiscard]] double rangeDb() const noexcept;
        [[nodiscard]] juce::Point<float> nodePosition (int band) const noexcept;
        [[nodiscard]] juce::Point<float> clampedNodePosition (int band) const noexcept;
        [[nodiscard]] int hitBand (juce::Point<float> design) const noexcept;

        // EQ Match preview/commit/cancel API
        [[nodiscard]] int previewEqMatch (const std::array<float, dsp::mrFabPi::spectrumPoints>& inputSpec,
                                          const std::array<float, dsp::mrFabPi::spectrumPoints>& refSpec,
                                          int maxBands);
        void cancelEqMatchPreview();
        int commitEqMatchPreview();
        [[nodiscard]] bool hasEqMatchPreview() const noexcept { return ! pendingMatchBands.empty(); }

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void lookAndFeelChanged() override;

    private:
        struct ResizeHandle;
        struct Btn;
        struct Rack;
        struct Pill;
        struct SidePanel;
        struct OverlayFrame;
        struct LookPickerContent;
        struct SavePresetContent;
        struct DeletePresetContent;
        struct BandDetailContent;
        struct PresetEntry
        {
            juce::String name, group;
            std::map<std::string, float> params;
            bool readOnly = true;
        };
        struct Hot
        {
            double hz = 0.0;
            float levelDb = 0.0f;
        };
        struct LayoutMetrics
        {
            float designH = 646.0f;
            bool legacyHeight = false;
            float headerH = 56.0f;
            float graphY = 68.0f, graphH = 340.0f;
            float toolbarY = 78.0f, toolbarH = 27.0f;
            float plotY = 114.0f, plotH = 284.0f;
            float gridY = 115.0f, gridH = 261.0f;
            float meterY = 114.0f, meterH = 284.0f;
            float inspY = 418.0f, inspH = 129.0f;
            float stripY = 559.0f, stripH = 34.0f;
            float footY = 605.0f, footH = 39.0f;
        };

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();
        void syncControls();
        void syncModel();
        void rebuildStaticGridCache();
        void rebuildCurveGeometryCache();
        void updateTimerState();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setParams (const std::vector<std::pair<int, float>>& changes, bool checkpoint);
        void setChoice (int index, float value);
        void beginGesture (int index, bool begin);
        void releaseActiveDragGestures();
        [[nodiscard]] float param (int index) const noexcept;
        [[nodiscard]] float bandValue (int band, int offset) const noexcept;
        void setBandValue (int band, int offset, float value, bool checkpoint);

        void reloadPresets();
        void showPresetMenu();
        void updatePresetLabel (const std::map<std::string, float>& live);
        void captureActiveSlot();

        void togglePower();
        void showScaleMenu (juce::Component& anchor);
        void toggleFullScreen();
        void showHelp() { openHelpOverlay(); }
        void showAllControls() { openRackOverlay(); }
        void showModeMenu();
        void showAnalyzerMenu (juce::Component& anchor);
        void showCharacterMenu();
        void showOutputMenu();
        void showRangeMenu();
        void showBandMenu (int band);
        void showBandJumpMenu();

        void commitGrab (const Hot& hot, double gainDb);
        void beginTextEntry (int band, int field, juce::Rectangle<int> where);
        void dismissTextEntry();
        void showOverlay (const juce::String& title, std::unique_ptr<juce::Component> content, float maxW, float maxH);

        // Layout and drawing
        void computeLayoutMetrics (float logicalH) noexcept;
        void layoutAll();
        void layoutPill();
        void layoutOverlay();
        void paintBody (juce::Graphics&);
        void paintHeader (juce::Graphics&);
        void paintGraphHeader (juce::Graphics&);
        void paintCanvas (juce::Graphics&, juce::Rectangle<float> plot);
        void paintSpectrum (juce::Graphics&, juce::Rectangle<float> grid);
        void paintCurves (juce::Graphics&, juce::Rectangle<float> grid);
        void paintNodes (juce::Graphics&, juce::Rectangle<float> grid);
        void paintPiano (juce::Graphics&, juce::Rectangle<float> strip);
        void paintMeter (juce::Graphics&, juce::Rectangle<float> meter);
        void paintFooterDecor (juce::Graphics&);
        [[nodiscard]] bool animating() const noexcept;

        [[nodiscard]] juce::Point<float> toDesign (juce::Point<float> device) const noexcept;
        [[nodiscard]] int firstFreeBand() const noexcept;
        [[nodiscard]] bool bandOn (int band) const noexcept
        {
            const float e = bandValue (band, dsp::mrFabPi::bEnabled);
            return e > 0.5f && e < 1.5f;
        }
        [[nodiscard]] bool bandExists (int band) const noexcept { return bandValue (band, dsp::mrFabPi::bEnabled) > 0.5f; }
        [[nodiscard]] double snapFreq (double hz) const noexcept;
        [[nodiscard]] static double snapFreqRaw (double hz) noexcept
        {
            const double midi = 69.0 + 12.0 * std::log2 (std::max (1.0, hz) / 440.0);
            return dsp::mrFabPi::noteFrequency (juce::roundToInt (midi));
        }
        [[nodiscard]] int firstBandOn() const noexcept
        {
            for (int b = 0; b < dsp::mrFabPi::bandCount; ++b)
                if (bandExists (b))
                    return b;
            return -1;
        }
        [[nodiscard]] std::vector<Hot> hotSpots() const;
        void midiArm (int paramIndex);
        void midiStore();
        void storeState();

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        bool reducedMotion = false;
        std::optional<double> forcedSampleRate;
        std::optional<bool> forcedSidechainAvailable;
        bool fullScreenActive = false;
        juce::Rectangle<int> preFullScreenBounds;

        std::array<float, static_cast<size_t> (dsp::mrFabPi::paramCount)> values {};
        std::unique_ptr<dsp::Effect> model;

        // Live telemetry (smoothed at 30 Hz on message thread).
        dsp::mrFabPi::Telemetry lastTel;
        bool previewActive = false, liveAudio = false;
        float meterL = 0.0f, meterR = 0.0f, holdL = 0.0f, holdR = 0.0f;
        float peakHoldDbL = -120.0f, peakHoldDbR = -120.0f;
        std::array<float, dsp::mrFabPi::spectrumPoints> preDb {}, postDb {}, scDb {};

        // Cached curve data & geometry
        std::vector<double> curveFreqs;
        std::vector<double> curveDb;
        std::array<std::vector<double>, dsp::mrFabPi::bandCount> bandCurveDb {};
        std::array<std::vector<double>, dsp::mrFabPi::bandCount> bandDynCurveDb {};
        std::array<bool, dsp::mrFabPi::bandCount> bandHasDynCurve {};
        bool curveDirty = true;
        bool geometryDirty = true;
        juce::Rectangle<float> cachedGridRect;
        double cachedRangeDb = 12.0;
        juce::Path cachedGridMajor, cachedGridMinor, cachedGridZero;
        juce::Path cachedSumPath;
        std::array<juce::Path, dsp::mrFabPi::bandCount> cachedBandStroke {};
        std::array<juce::Path, dsp::mrFabPi::bandCount> cachedBandFill {};
        std::array<juce::Path, dsp::mrFabPi::bandCount> cachedBandDynStroke {};
        std::array<juce::Path, dsp::mrFabPi::bandCount> cachedBandDynFill {};

        // Placement inspection (-2 = auto follow selected band if mixed, -1 = all, >=0 = explicit placement)
        int manualInspectPlace = -2;

        // Selection and gestures
        int selBand = -1, hoverBand = -1;
        juce::Point<float> hoverPlotDesign { -1.0f, -1.0f };
        bool hoverInPlot = false;
        enum class Drag { none, node, sketch, grab } drag = Drag::none;
        int dragBand = -1;
        juce::Point<float> dragStartDesign, dragOffset;
        float dragStartGain = 0.0f, dragStartFreq = 1000.0f;
        bool dragGesture = false;
        std::vector<juce::Point<float>> sketchPts;
        Hot grabHot;
        bool sketchMode = false, grabMode = false, midiLearn = false;
        bool showInstances = false, showMatch = false;
        int armedParam = -1, sideTick = 0;
        std::map<int, int> midiMap;
        std::map<int, int> activeMidi;
        bool armActive = false;
        std::array<float, static_cast<size_t> (dsp::mrFabPi::spectrumPoints)> savedRef {};
        bool hasSavedRef = false;
        std::string midiText, lastBlob;
        std::vector<Hot> frozenHots;
        std::vector<dsp::mrFabPi::MatchBand> pendingMatchBands;
        juce::String entryErrorText;
        int entryErrorTicks = 0;

        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1;
        juce::String lastLoadedPresetName { "Init - Default" };
        juce::String presetLabel { "Init - Default" };
        std::map<std::string, float> lastLoadedPresetParams;

        std::array<std::map<std::string, float>, 2> abSlots;
        int activeAbSlot = 0;
        bool abInitialized = false;

        // Header buttons
        std::unique_ptr<Btn> prevBtn, presetBtn, nextBtn, restoreBtn;
        std::unique_ptr<Btn> slotABtn, slotBBtn, copyBtn, powerBtn;

        // Graph toolbar buttons
        std::unique_ptr<Btn> sketchBtn, grabBtn, pianoBtn, addBandBtn;
        std::unique_ptr<Btn> preBtn, postBtn, scBtn, holdBtn, rangeBtn;

        // Processing strip buttons
        std::unique_ptr<Btn> modeBtn, charBtn, outBtn, instBtn, matchBtn, midiBtn, controlsBtn, fullBtn;

        // Footer buttons
        std::unique_ptr<Btn> controlsFootBtn, initBtn, saveBtn, deletePresetBtn;
        std::unique_ptr<Btn> helpBtn, lookBtn, undoBtn, redoBtn, sizeBtn;

        std::unique_ptr<ResizeHandle> resizeHandle;
        std::unique_ptr<Pill> pill;
        std::unique_ptr<SidePanel> side;
        std::unique_ptr<OverlayFrame> overlay;
        std::unique_ptr<juce::TextEditor> entry;
        int entryBand = -1, entryField = -1;

        LayoutMetrics layoutMetrics;

        struct Map
        {
            float s = 1.0f, ox = 0.0f, oy = 0.0f, yTop = 0.0f;
            bool compact = false;
            int headerH = 0;
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const
            {
                return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + (y - yTop) * s),
                         std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
            }
            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const
            {
                return { ox + x * s, oy + (y - yTop) * s,
                         std::max (1.0f, w * s), std::max (1.0f, h * s) };
            }
        } map;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrFabPiView)
    };
}
