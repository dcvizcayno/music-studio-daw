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
    /** Native scalable editor for Mr. Soother (ADR-0193). One processor, one parameter set and one bank, three ways to look
        at it that never change the sound:
          - Spectrum Desk (default): the interactive 20 Hz - 20 kHz plot with live input spectrum, the sensitivity curve
            (what the detector listens for) drawn apart from the live cut (what is actually removed), eight band nodes,
            routing and engine controls on the right and the six primary dials below.
          - Preset Studio: a searchable drawer on the left (search, category filter, favourites, factory read-only,
            user Save As / Rename / Delete, default and restore, bounded preview with commit and cancel).
          - Mastering Monitor: an optional right panel with the post-output stereo VU, peak and clip readings, the deepest
            cut and a six-second reduction history.
        A 960x520 vector chassis scalable 50%..200% by an aspect-locked bottom-right handle. Pure vector drawing from
        design tokens only. Every control is painted and hit-tested here, so scaling is exact at every size. */
    class MrSootherView final : public juce::Component,
                                public juce::TooltipClient,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrSootherView (Studio&, model::Id effectId);
        ~MrSootherView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 520;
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

        /** Called when the user drags the corner handle, double-clicks it, zooms from the keyboard or picks a size. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }
        [[nodiscard]] static bool scaleIsCompact (float s) noexcept { return s < compactBelow - 0.004f; }
        [[nodiscard]] bool isCompact() const noexcept { return scaleIsCompact (currentScale()); }

        /** Forces plausible live readouts (screenshots and tests): a synthetic spectrum, cut, meters and history. */
        void setPreviewTelemetry (bool on);
        /** Overrides the key status shown while the preview is active (screenshots). */
        void setPreviewKeyStatus (dsp::mrSoother::KeyStatus status);
        /** Static, non-animated plots (the default follows the MS_REDUCED_MOTION environment variable). */
        void setReducedMotion (bool reduced);
        void selectBand (int band);
        [[nodiscard]] int selectedBand() const noexcept { return selBand; }
        void setPresetStudioOpen (bool open);
        void setMonitorView (bool monitor);
        void setTiltDrawerOpen (bool open);

        /** The Help guide page as a standalone component (for screenshots); null if the guide is missing. */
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
        enum class Kind { chip, seg, dial, slider, label };
        enum class Act
        {
            none, prev, next, presetMenu, undo, redo, slotA, slotB, copyAb, power, sizeMenu, help, drawer, viewDesk, viewMonitor,
            tilt, allControls, auditNormal, auditDelta, auditKey, auditBand, addBand, removeBand, bandOn, bandSelect, shapeMenu,
            qualityLock, latencyLock, clipReset, rangeMenu, keyChoice, presetRow, presetStar, category, presetSave, presetRename,
            presetDelete, presetDefault, presetRestore, presetCommit, presetCancel, searchClear
        };
        struct Hit
        {
            juce::Rectangle<float> r;
            Kind kind = Kind::chip;
            Act act = Act::none;
            int arg = 0;                 ///< action argument (band, row, category, choice value)
            int param = -1;              ///< parameter index: dial, slider, or a choice that sets it
            juce::String text, tip;
            bool on = false, enabled = true, dim = false, overlay = false;
            int seg = 0;                 ///< 0 single, 1 first, 2 middle, 3 last of a group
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
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const
            {
                return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                         std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
            }
        };
        struct ResizeHandle;

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();
        void syncModel();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        [[nodiscard]] dsp::Effect* liveEffect() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setParams (const std::vector<std::pair<int, float>>& changes, bool checkpoint);
        void setChoice (int index, float value);
        void beginGesture (int index, bool begin);
        [[nodiscard]] float param (int index) const noexcept;
        [[nodiscard]] float bandValue (int band, int offset) const noexcept;
        void setBandValue (int band, int offset, float value, bool checkpoint);
        void storeUiState();
        void setAudition (dsp::mrSoother::AuditionMode);

        // presets
        void reloadPresets();
        void applyPreset (int idx, bool asPreview);
        void commitPreview();
        void cancelPreview();
        void stepPreset (int delta);
        void showPresetMenu();
        void promptSavePreset (bool rename);
        void saveUserPreset (const juce::String& name);
        void deleteUserPreset();
        void restorePreset();
        void setDefaultPreset();
        void toggleFavourite (const juce::String& id);
        [[nodiscard]] bool isFavourite (const juce::String& id) const;
        void updatePresetLabel (const std::map<std::string, float>& live);
        [[nodiscard]] std::vector<int> visiblePresets() const;
        [[nodiscard]] juce::StringArray categories() const;

        void captureActiveSlot();
        void switchAbSlot (int slot);
        void copyAbSlot();
        void togglePower();
        void showScaleMenu();
        void toggleFullScreen();
        void showHelp();
        void showAllControls();
        void showShapeMenu();
        void showRangeMenu();
        void showKeyMenu();
        void doAction (const Hit&);

        // bands
        [[nodiscard]] int firstFreeBand() const noexcept;
        [[nodiscard]] int bandsInUse() const noexcept;
        [[nodiscard]] bool bandOnNow (int band) const noexcept { return bandValue (band, dsp::mrSoother::bEnabled) > 0.5f; }
        int addBandAt (double freqHz, double sensDb);
        void removeBand (int band);
        void resetBand (int band);
        void nudgeBand (int band, double octaves, double sensDelta);
        void beginTextEntry (const Hit&);

        // layout and drawing
        void buildLayout();
        void addChip (juce::Rectangle<float> r, Act a, const juce::String& text, const juce::String& tip, bool on = false, int arg = 0, bool enabled = true, int seg = 0);
        void addParamSeg (juce::Rectangle<float> r, int param, int value, const juce::String& text, const juce::String& tip, int seg, bool enabled = true, bool forceOn = false);
        void addDial (juce::Rectangle<float> r, int param, const juce::String& label, const juce::String& tip);
        void addSlider (juce::Rectangle<float> r, int param, const juce::String& label, const juce::String& tip, bool dim = false);
        void paintHit (juce::Graphics&, const Hit&, int index);
        void paintHeaderTexts (juce::Graphics&);
        void paintCanvas (juce::Graphics&);
        void paintSpectrum (juce::Graphics&, juce::Rectangle<float> grid);
        void paintCurves (juce::Graphics&, juce::Rectangle<float> grid);
        void paintNodes (juce::Graphics&, juce::Rectangle<float> grid);
        void paintPresetStudio (juce::Graphics&);
        void paintMonitor (juce::Graphics&);
        void paintTiltDrawer (juce::Graphics&);
        void paintRoutingTexts (juce::Graphics&);
        [[nodiscard]] float freqToX (double hz) const noexcept;
        [[nodiscard]] double xToFreq (float x) const noexcept;
        [[nodiscard]] float dbToY (double db) const noexcept;
        [[nodiscard]] double yToDb (float y) const noexcept;
        [[nodiscard]] double rangeDb() const noexcept { return static_cast<double> (uiSt.plotRangeDb); }
        [[nodiscard]] juce::Rectangle<float> gridRect() const noexcept;
        [[nodiscard]] juce::Point<float> toDesign (juce::Point<float> device) const noexcept;
        [[nodiscard]] juce::Point<float> nodePosition (int band) const noexcept;
        [[nodiscard]] int hitNode (juce::Point<float> design) const noexcept;
        [[nodiscard]] int hitIndexAt (juce::Point<float> design) const noexcept;
        [[nodiscard]] bool animating() const noexcept { return ! reducedMotion && ! previewActive && liveAudio && ! bypassed; }
        [[nodiscard]] dsp::mrSoother::KeyStatus keyStatusNow() const noexcept;
        [[nodiscard]] juce::String keyStatusText() const;
        [[nodiscard]] juce::String valueText (int paramIndex, float value) const;
        void applyDragValue (const Hit& h, float normalized, bool checkpoint);
        void relayout();
        void updateMap();
        void gesture (int index, bool begin);

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool reducedMotion = false;
        std::array<float, static_cast<size_t> (dsp::mrSoother::paramCount)> values {};
        std::unique_ptr<dsp::Effect> model;     ///< detached copy of the parameters: curves are evaluated from it
        dsp::mrSoother::UiState uiSt;
        std::string lastBlob;

        dsp::mrSoother::Telemetry tel;
        bool previewActive = false, liveAudio = false;
        dsp::mrSoother::KeyStatus previewKey = dsp::mrSoother::KeyStatus::connectedActive;
        bool previewKeyForced = false;
        dsp::mrSoother::AuditionMode audition = dsp::mrSoother::AuditionMode::normal;
        std::array<float, dsp::mrSoother::spectrumPoints> smoothIn0 {}, smoothIn1 {}, smoothCut0 {}, smoothCut1 {};
        std::array<double, 160> sensCurve {};
        std::array<double, 160> sensCurveFreq {};
        float vuL = -120.0f, vuR = -120.0f;
        bool curveDirty = true;

        // selection and gestures
        int selBand = -1, hoverBand = -1;
        enum class Drag { none, node, windowLow, windowHigh, control } drag = Drag::none;
        int dragBand = -1, dragHit = -1;
        juce::Point<float> dragStart;
        float dragStartNorm = 0.0f, dragStartFreqNorm = 0.0f, dragStartSens = 0.0f;
        bool dragGesture = false;
        juce::Point<float> hoverPos;
        bool hoverInCanvas = false;
        int hoverHit = -1, focusHit = -1;
        int pressedHit = -1;
        bool draggingScale = false;

        // layout state
        bool tiltOpen = false;
        int presetScroll = 0;
        int categoryIndex = 0;
        juce::String searchText;
        std::vector<Hit> hits;
        Metrics map;
        juce::Rectangle<float> canvasRect, rightPanel, monitorRect, drawerRect, tiltRect, windowLowHandle, windowHighHandle;

        // presets and compare
        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1, selectedPresetRow = -1;
        juce::String lastLoadedPresetName, presetLabel { "R01 Mic edge" };
        std::map<std::string, float> previewSnapshot;
        bool previewing = false;
        juce::StringArray favourites;
        juce::String defaultPresetId;
        std::array<std::map<std::string, float>, 2> abSlots;
        int activeAbSlot = 0;
        bool abInitialized = false;

        std::unique_ptr<juce::TextEditor> search, entry;
        std::unique_ptr<ResizeHandle> resizeHandle;
        Hit entryHit;
        juce::Rectangle<float> clipHitRect;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrSootherView)
    };
}
