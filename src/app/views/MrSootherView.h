#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrSoother.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ms::app
{
    /** Native scalable v5.1 editor for Mr. Soother (ADR-0193).
        One processor, one 80-parameter set and one 44-entry read-only factory bank in a 960x646
        logical chassis scalable 50%..200%:
          - Unified v5.1 header (identity badge, searchable preset bar with stepping, restore,
            solid-accent A/B compare, directional A->B / B->A copy, Active/Bypass switch).
          - Spectrum Desk (default): 20 Hz .. 20 kHz log plot (54, 126, 632 x 170, zero at y=211)
            showing input spectrum, combined sensitivity curve, dashed selected-band trace,
            downward amber effective cut, shaded out-of-window zones, draggable detector window
            boundaries, 8 numbered band handles, Hold freeze, display range, and band strip.
          - Mastering Monitor: replaces the central plot with dual warm analog VU meters
            (0 VU = -18 dBFS, 300 ms RMS, peak & resettable clip latch) and 6 seconds (180 pts)
            of amber reduction history.
          - Routing & engine column: Soft/Hard, Mix/Delta/Key/Band, L/R or M/S, Link, Focus,
            Internal/External + host sidechain key selector, Quality + Lock, Phase + Low Lat
            (zero-latency tracking) + LL lock, live latency readout.
          - Persistent Band Inspector strip: On/Off, Shape, Frequency, Sensitivity, Q, Slope,
            Focus and Remove (never renumbers automation slots).
          - Main Controls deck: 6 machined rotary dials (Depth, Detail, Attack, Release, Max Cut,
            Mix) with clickable exact-entry readouts, Tilt/range/gain overlay, All controls
            (80-param owner-contained drawer), and clickable Output readout.
          - Unified footer: Controls (80), Init, Save, Delete, Help (owner-contained guide),
            Look selector, Undo/Redo, live Peak/Clip pill, Zoom menu and resize grip.
        100% pure vector drawing derived strictly from registered design tokens (zero hardcoded
        colours, zero top-level modal window spawns, pure ASCII, LF-only). */
    class MrSootherView final : public juce::Component,
                                public juce::TooltipClient,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrSootherView (Studio&, model::Id effectId);
        ~MrSootherView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 646;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;
        static constexpr float compactBelow = 0.70f;

        [[nodiscard]] static float clampScale (float s) noexcept
        {
            return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale);
        }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Called when the user drags the corner handle, double-clicks it, zooms or picks a size. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }
        [[nodiscard]] static bool scaleIsCompact (float s) noexcept { return s < compactBelow - 0.004f; }
        [[nodiscard]] bool isCompact() const noexcept { return scaleIsCompact (currentScale()); }

        // ---- Public view / test / screenshot controls ------------------------------------------
        /** Forces plausible live readouts (screenshots and tests): synthetic spectrum, cut, meters and history. */
        void setPreviewTelemetry (bool on);
        /** Overrides the key status shown while preview is active. */
        void setPreviewKeyStatus (dsp::mrSoother::KeyStatus status);
        /** Injects a concrete telemetry snapshot for headless UI tests (never used in production). */
        void injectTelemetryForTest (const dsp::mrSoother::Telemetry& snapshot, bool live);
        void clearTelemetryOverrideForTest();
        /** Static, non-animated plots (default follows MS_REDUCED_MOTION / setup::reducedMotionEnabled). */
        void setReducedMotion (bool reduced);

        void selectBand (int band);
        [[nodiscard]] int selectedBand() const noexcept { return selBand; }
        void setPresetStudioOpen (bool open);
        [[nodiscard]] bool isPresetStudioOpen() const noexcept { return uiSt.presetDrawerOpen; }
        void setMonitorView (bool monitor);
        [[nodiscard]] bool isMonitorView() const noexcept { return uiSt.viewMode == 1; }
        void setTiltDrawerOpen (bool open);
        [[nodiscard]] bool isTiltDrawerOpen() const noexcept { return tiltOpen; }
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept { return dsp::mrSoother::paramCount; }
        void setHelpOpen (bool open);
        [[nodiscard]] bool isHelpOpen() const noexcept;
        void setHold (bool held);
        [[nodiscard]] bool isHold() const noexcept { return holdActive; }
        void setShowInput (bool show);
        [[nodiscard]] bool isShowInput() const noexcept { return showInput; }
        void setPlotRangeDb (int rangeDb);
        [[nodiscard]] int plotRangeDb() const noexcept { return uiSt.plotRangeDb; }
        void setQualityLock (bool locked);
        [[nodiscard]] bool isQualityLock() const noexcept { return uiSt.qualityLock; }
        void setLowLatencyLock (bool locked);
        [[nodiscard]] bool isLowLatencyLock() const noexcept { return uiSt.lowLatencyLock; }
        void setAuditionModeForUi (dsp::mrSoother::AuditionMode mode);
        [[nodiscard]] dsp::mrSoother::AuditionMode currentAuditionMode() const noexcept { return audition; }
        void setPresetDisplayOverrideForTest (const juce::String& labelOverride);

        // Programmatic interaction helpers (shared with production paths & headless tests)
        void stepPreset (int delta);
        void restorePreset();
        void initDefaults();
        void switchAbSlot (int slot);
        void copyAbSlot();
        [[nodiscard]] int activeBankIndex() const noexcept { return activeAbSlot; }
        [[nodiscard]] juce::String currentPresetLabel() const { return presetLabel; }
        [[nodiscard]] juce::String statusBannerText() const;
        [[nodiscard]] juce::String latencyLabelText() const;
        bool commitParamText (int paramIndex, const juce::String& text);
        bool selectSidechainChannel (int mixerChannel);
        void saveUserPreset (const juce::String& name);
        bool deleteUserPresetByName (const juce::String& name);
        int addBandAt (double freqHz, double sensDb);
        void removeBand (int band);
        void clearClip();
        void triggerTimerTickForTest();

        /** Pure coordinate transforms (shared by drawing, hit testing, and tests). */
        [[nodiscard]] static float freqToPlotX (double hz) noexcept;
        [[nodiscard]] static double plotXToFreq (float x) noexcept;
        [[nodiscard]] static float dbToPlotY (double db, double rangeDb) noexcept;
        [[nodiscard]] static double plotYToDb (float y, double rangeDb) noexcept;
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, float value);

        /** The Help guide page as a standalone component (for screenshots); null if missing. */
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void lookAndFeelChanged() override;
        juce::String getTooltip() override;

    private:
        enum class Kind { chip, seg, dial, slider, field, label };
        enum class Act
        {
            none, prev, next, presetMenu, restore, slotA, slotB, copyAb, power,
            viewDesk, viewMonitor, toggleInput, hold, rangeMenu,
            auditNormal, auditDelta, auditKey, auditBand,
            qualityLock, latencyLock, lowLatencyToggle, keyMenu, clipReset,
            bandSelect, addBand, bandOn, shapeMenu, removeBand,
            tilt, allControls, initPreset, savePreset, deletePreset,
            help, lookMenu, undo, redo, zoomMenu,
            presetRow, presetStar, category, presetSave, presetRename,
            presetDelete, presetDefault, presetRestore, presetCommit, presetCancel, presetClose
        };

        struct Hit
        {
            juce::Rectangle<float> r;
            Kind kind = Kind::chip;
            Act act = Act::none;
            int arg = 0;
            int param = -1;
            juce::String text, tip;
            bool on = false, enabled = true, dim = false, overlay = false;
            int accentKind = 0;   // 0 accent, 1 aqua, 2 warning/gold, 3 band colour (arg or selBand)
            int seg = 0;
        };

        struct PresetEntry
        {
            juce::String id, name, group, description;
            std::map<std::string, float> params;
            bool readOnly = true;
        };

        struct Metrics
        {
            float s = 1.0f, ox = 0.0f, oy = 0.0f;
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                         std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
            }
        };

        struct ResizeHandle;
        struct ControlsOverlay;
        struct HelpOverlay;
        struct SavePromptOverlay;

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();
        void syncModel();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effectConst() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] dsp::Effect* liveEffect() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setParams (const std::vector<std::pair<int, float>>& changes, bool checkpoint);
        void setChoice (int index, float value);
        void beginGesture (int index, bool begin);
        void endActiveDrag (bool cancel);
        [[nodiscard]] float param (int index) const noexcept;
        [[nodiscard]] float bandValue (int band, int offset) const noexcept;
        void storeUiState();
        void setAudition (dsp::mrSoother::AuditionMode);

        // Presets
        void reloadPresets();
        void applyPreset (int idx, bool asPreview);
        void commitPreview();
        void cancelPreview();
        void openSavePrompt (bool rename);
        void closeSavePrompt();
        void deleteSelectedUserPreset();
        void setDefaultPreset();
        void toggleFavourite (const juce::String& id);
        [[nodiscard]] bool isFavourite (const juce::String& id) const;
        void updatePresetLabel (const std::map<std::string, float>& live);
        [[nodiscard]] std::vector<int> visiblePresets() const;
        [[nodiscard]] juce::StringArray categories() const;
        [[nodiscard]] bool activePresetIsUser() const noexcept;

        // Menus & overlays (all owner-contained or PopupMenu)
        void captureActiveSlot();
        void togglePower();
        void showScaleMenu();
        void toggleFullScreen();
        void showLookMenu();
        void showShapeMenu();
        void showRangeMenu();
        void showSidechainMenu();
        void doAction (const Hit&);

        // Bands
        [[nodiscard]] int firstFreeBand() const noexcept;
        [[nodiscard]] int bandsInUse() const noexcept;
        [[nodiscard]] bool bandOnNow (int band) const noexcept { return bandValue (band, dsp::mrSoother::bEnabled) > 0.5f; }
        [[nodiscard]] bool shapeUsesSens (int shape) const noexcept;
        [[nodiscard]] bool shapeUsesQ (int shape) const noexcept;
        [[nodiscard]] bool shapeUsesSlope (int shape) const noexcept;
        void resetBand (int band);
        void nudgeBand (int band, double octaves, double sensDelta);
        void beginTextEntry (const Hit&);
        void dismissTextEntry (bool commit);

        // Layout & painting
        void buildLayout();
        void addChip (juce::Rectangle<float> r, Act a, const juce::String& text, const juce::String& tip,
                      bool on = false, int arg = 0, bool enabled = true, int accentKind = 0);
        void addParamSeg (juce::Rectangle<float> r, int paramIndex, int value, const juce::String& text,
                          const juce::String& tip, bool enabled = true, bool forceOn = false, int accentKind = 0);
        void addDial (juce::Rectangle<float> r, int paramIndex, const juce::String& label, const juce::String& tip, int accentKind);
        void addSlider (juce::Rectangle<float> r, int paramIndex, const juce::String& label, const juce::String& tip, bool dim = false);
        void addField (juce::Rectangle<float> r, int paramIndex, const juce::String& label, const juce::String& tip, bool dim = false);

        void paintHeader (juce::Graphics&);
        void paintDeskAndMonitorCard (juce::Graphics&);
        void paintSpectrumPlot (juce::Graphics&);
        void paintMonitorPlot (juce::Graphics&);
        void paintBandStrip (juce::Graphics&);
        void paintRoutingCard (juce::Graphics&);
        void paintBandInspectorCard (juce::Graphics&);
        void paintMainDialsCard (juce::Graphics&);
        void paintFooter (juce::Graphics&);
        void paintHit (juce::Graphics&, const Hit&, int index);
        void paintMachinedDial (juce::Graphics&, float cx, float cy, float r, int paramIndex, juce::Colour col, bool hovering, bool focused);
        void paintPresetOverlay (juce::Graphics&);
        void paintTiltOverlay (juce::Graphics&);

        [[nodiscard]] juce::Point<float> toDesign (juce::Point<float> device) const noexcept;
        [[nodiscard]] juce::Point<float> nodePosition (int band) const noexcept;
        [[nodiscard]] int hitNode (juce::Point<float> design) const noexcept;
        [[nodiscard]] int hitIndexAt (juce::Point<float> design) const noexcept;
        [[nodiscard]] bool animating() const noexcept { return ! reducedMotion && ! previewActive && ! holdActive && liveAudio && ! bypassed; }
        [[nodiscard]] dsp::mrSoother::KeyStatus keyStatusNow() const noexcept;
        [[nodiscard]] juce::Colour accentForKind (int accentKind, int bandArg = -1) const noexcept;
        [[nodiscard]] const dsp::mrSoother::Telemetry& displayedTelemetry() const noexcept { return holdActive ? heldTel : tel; }
        void applyDragValue (int paramIndex, float normalized);
        void relayout();
        void updateMap();
        void gesture (int index, bool begin);
        void layoutChildOverlays();
        [[nodiscard]] bool anyModalOverlayOpen() const noexcept;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool reducedMotion = false;
        bool showInput = true;
        bool holdActive = false;
        std::array<float, static_cast<size_t> (dsp::mrSoother::paramCount)> values {};
        std::unique_ptr<dsp::Effect> model;
        dsp::mrSoother::UiState uiSt;
        std::string lastBlob;

        dsp::mrSoother::Telemetry tel;
        dsp::mrSoother::Telemetry heldTel;
        bool previewActive = false, liveAudio = false;
        bool testTelInjected = false;
        dsp::mrSoother::KeyStatus previewKey = dsp::mrSoother::KeyStatus::connectedActive;
        bool previewKeyForced = false;
        dsp::mrSoother::AuditionMode audition = dsp::mrSoother::AuditionMode::normal;
        std::array<float, dsp::mrSoother::spectrumPoints> smoothIn0 {}, smoothIn1 {}, smoothCut0 {}, smoothCut1 {};
        std::array<float, dsp::mrSoother::spectrumPoints> heldIn0 {}, heldIn1 {}, heldCut0 {}, heldCut1 {};
        std::array<double, 256> sensCurve {};
        std::array<double, 256> selBandCurve {};
        std::array<double, 256> sensCurveFreq {};
        float vuL = -120.0f, vuR = -120.0f;
        float heldVuL = -120.0f, heldVuR = -120.0f;
        bool curveDirty = true;

        // Selection and gestures
        int selBand = 0, hoverBand = -1;
        enum class Drag { none, node, windowLow, windowHigh, control } drag = Drag::none;
        int dragBand = -1, dragHit = -1, dragParam = -1;
        juce::Point<float> dragStart;
        float dragStartNorm = 0.0f, dragStartFreqNorm = 0.0f, dragStartSens = 0.0f;
        float dragStartVal = 0.0f, dragStartBandFreq = 1000.0f, dragStartBandSens = 0.0f;
        bool dragGesture = false;
        juce::Point<float> hoverPos;
        bool hoverInPlot = false;
        int hoverHit = -1, focusHit = -1, pressedHit = -1;

        // Overlay & preset drawer state
        bool tiltOpen = false;
        int presetScroll = 0;
        int categoryIndex = 0;
        juce::String searchText;
        std::vector<Hit> hits;
        Metrics map;
        juce::Rectangle<float> plotBoxRect, plotGridRect, presetOverlayRect, tiltRect;
        juce::Rectangle<float> windowLowHandle, windowHighHandle;
        juce::Rectangle<float> monitorReadoutRect;

        // Presets and A/B compare
        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1, selectedPresetRow = -1;
        juce::String lastLoadedPresetName, presetLabel { "R01 Mic edge" };
        juce::String presetLabelOverride;
        std::map<std::string, float> previewSnapshot;
        bool previewing = false;
        juce::StringArray favourites;
        juce::String defaultPresetId;
        std::array<std::map<std::string, float>, 2> abSlots;
        int activeAbSlot = 0;
        bool abInitialized = false;

        std::unique_ptr<juce::TextEditor> search, entry;
        std::unique_ptr<ResizeHandle> resizeHandle;
        std::unique_ptr<ControlsOverlay> controlsOverlay;
        std::unique_ptr<HelpOverlay> helpOverlay;
        std::unique_ptr<SavePromptOverlay> savePrompt;
        Hit entryHit;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrSootherView)
    };
}
