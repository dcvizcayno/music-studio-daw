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
#include <string>
#include <vector>

namespace ms::app
{
    /** Custom scalable native editor for Mr. Fab-pi (ADR-0192), "Mock-up 1 - Mastering Canvas" of the v2 design
        framework: a 960x508 vector chassis scalable 50%..200% by an aspect-locked bottom-right handle, with a
        Full Screen toggle. Pure vector drawing from design tokens only (no bitmaps, no literal colours; accent and
        text fall back to `text` whenever their contrast would drop below 3:1 / 4.5:1 in the active look):
          - Header (y 0..79): brand glyph, title, preset navigator, Undo / Redo, A / B compare, Active / Bypass,
            compact Size menu, Help and Full Screen.
          - Canvas (y 79..447): the full-bleed interactive 24-band EQ and Pre / Post / Side-chain spectrum, the
            display range pill, the optional 88-key piano strip, a floating band inspector pill under the selected
            node, an integrated stereo peak meter, and the Instance List and EQ Match panels.
          - Footer (y 460..494): EQ Sketch, Spectrum Grab, Piano, processing mode, Instance List, Analyzer,
            Character, Output, EQ Match, MIDI Learn and All controls.
        Below 75% an absolute-size compact header replaces the scaled one so no label overlaps or clips. */
    class MrFabPiView final : public juce::Component,
                              private Studio::Listener,
                              private juce::Timer
    {
    public:
        MrFabPiView (Studio&, model::Id effectId);
        ~MrFabPiView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 508;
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
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }
        [[nodiscard]] static bool scaleIsCompact (float s) noexcept { return s < compactBelow - 0.004f; }
        [[nodiscard]] bool isCompact() const noexcept { return scaleIsCompact (currentScale()); }

        /** Forces plausible live readouts (screenshots and tests): synthetic Pre / Post / Side-chain spectra and meters. */
        void setPreviewTelemetry (bool on);
        /** Static, non-animated plots (the default follows the MS_REDUCED_MOTION environment variable). */
        void setReducedMotion (bool reduced);
        /** Selects a band (-1 clears). */
        void selectBand (int band);
        [[nodiscard]] int selectedBand() const noexcept { return selBand; }
        /** Shows or hides the Instance List and the EQ Match panels (the first one wins when both are asked for). */
        void setInstanceListVisible (bool visible);
        void setMatchPanelVisible (bool visible);
        /** Applies a MIDI control change to the mapped parameter, if a mapping exists. Returns true when it was used. */
        bool handleMidiControlChange (int controller, int value);

        /** The Help guide page as a standalone component (for screenshots); null if the guide is missing. */
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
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

    private:
        struct ResizeHandle;
        struct Btn;
        struct Rack;
        struct Pill;
        struct SidePanel;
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

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();
        void syncControls();
        void syncModel();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setParams (const std::vector<std::pair<int, float>>& changes, bool checkpoint);
        void setChoice (int index, float value);
        void beginGesture (int index, bool begin);
        [[nodiscard]] float param (int index) const noexcept;
        [[nodiscard]] float bandValue (int band, int offset) const noexcept;
        void setBandValue (int band, int offset, float value, bool checkpoint);

        void reloadPresets();
        void applyPresetByIndex (int idx);
        void applyInit();
        void stepPreset (int delta);
        void showPresetMenu();
        void promptSaveUserPreset();
        void saveUserPreset (const juce::String& name);
        void updatePresetLabel (const std::map<std::string, float>& live);

        void captureActiveSlot();
        void switchAbSlot (int slot);
        void copyAbSlot();

        void togglePower();
        void showScaleMenu (juce::Component& anchor);
        void toggleFullScreen();
        void showHelp();
        void showAllControls();
        void showModeMenu();
        void showAnalyzerMenu();
        void showCharacterMenu();
        void showOutputMenu();
        void showRangeMenu();
        void showBandMenu (int band);

        // Bands
        [[nodiscard]] int addBandAt (double freqHz, double gainDb, bool checkpoint, int shape = 0);
        void removeBand (int band);
        void splitBand (int band);
        void toggleSolo (int band);
        void commitSketch();
        void commitGrab (const Hot& hot, double gainDb);
        void beginTextEntry (int band, int field, juce::Rectangle<int> where);

        // Layout and drawing
        void layoutAll();
        void layoutPill();
        void paintBody (juce::Graphics&);
        void paintHeader (juce::Graphics&);
        void paintCanvas (juce::Graphics&, juce::Rectangle<float> plot);
        void paintSpectrum (juce::Graphics&, juce::Rectangle<float> grid);
        void paintCurves (juce::Graphics&, juce::Rectangle<float> grid);
        void paintNodes (juce::Graphics&, juce::Rectangle<float> grid);
        void paintPiano (juce::Graphics&, juce::Rectangle<float> strip);
        void paintMeter (juce::Graphics&, juce::Rectangle<float> meter);
        [[nodiscard]] bool animating() const noexcept;

        // Canvas geometry (design units)
        [[nodiscard]] juce::Rectangle<float> plotRect() const noexcept;   ///< the whole canvas panel interior
        [[nodiscard]] juce::Rectangle<float> gridRect() const noexcept;   ///< where frequency / gain are mapped
        [[nodiscard]] juce::Rectangle<float> pianoRect() const noexcept;
        [[nodiscard]] juce::Rectangle<float> rangeRect() const noexcept;
        [[nodiscard]] float freqToX (double hz) const noexcept;
        [[nodiscard]] double xToFreq (float x) const noexcept;
        [[nodiscard]] float dbToY (double db) const noexcept;
        [[nodiscard]] double yToDb (float y) const noexcept;
        [[nodiscard]] double rangeDb() const noexcept;
        [[nodiscard]] juce::Point<float> toDesign (juce::Point<float> device) const noexcept;
        [[nodiscard]] juce::Point<float> nodePosition (int band) const noexcept;
        [[nodiscard]] int hitBand (juce::Point<float> design) const noexcept;
        [[nodiscard]] int firstFreeBand() const noexcept;
        [[nodiscard]] bool bandOn (int band) const noexcept { return bandValue (band, dsp::mrFabPi::bEnabled) > 0.5f && bandValue (band, dsp::mrFabPi::bEnabled) < 1.5f; }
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

        bool bypassed = false;     ///< host bypass or the Active parameter at 0
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        bool reducedMotion = false;
        std::array<float, static_cast<size_t> (dsp::mrFabPi::paramCount)> values {};
        std::unique_ptr<dsp::Effect> model;            ///< detached copy of the parameters: curves are evaluated from it

        // Live telemetry (smoothed at 30 Hz).
        dsp::mrFabPi::Telemetry lastTel;
        bool previewActive = false, liveAudio = false;
        float meterL = 0.0f, meterR = 0.0f, holdL = 0.0f, holdR = 0.0f;
        float phase = 0.8f;
        std::array<float, dsp::mrFabPi::spectrumPoints> preDb {}, postDb {}, scDb {};
        std::array<double, 96> curveDbSum {};
        std::vector<double> curveFreqs;
        std::vector<double> curveDb;
        bool curveDirty = true;

        // Selection and gestures
        int selBand = -1, hoverBand = -1;
        enum class Drag { none, node, sketch, grab, range } drag = Drag::none;
        int dragBand = -1;
        juce::Point<float> dragStartDesign, dragOffset;
        float dragStartGain = 0.0f, dragStartFreq = 1000.0f;
        bool dragGesture = false;
        std::vector<juce::Point<float>> sketchPts;
        Hot grabHot;
        bool sketchMode = false, grabMode = false, midiLearn = false;
        bool showInstances = false, showMatch = false;
        int armedParam = -1, sideTick = 0;
        std::map<int, int> midiMap;                     ///< controller -> parameter index
        std::map<int, int> activeMidi;                  ///< controller -> band parameter offset (follows the selected band)
        bool armActive = false;
        std::array<float, static_cast<size_t> (dsp::mrFabPi::spectrumPoints)> savedRef {};
        bool hasSavedRef = false;
        std::string midiText, lastBlob;
        std::vector<Hot> frozenHots;

        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1;
        juce::String lastLoadedPresetName;
        juce::String presetLabel { "Init - Default" };

        std::array<std::map<std::string, float>, 2> abSlots;
        int activeAbSlot = 0;
        bool abInitialized = false;

        std::unique_ptr<Btn> prevBtn, presetBtn, nextBtn, undoBtn, redoBtn, slotABtn, slotBBtn, copyBtn, powerBtn, sizeBtn, helpBtn, fullBtn;
        std::unique_ptr<Btn> sketchBtn, grabBtn, pianoBtn, modeBtn, instBtn, analyzerBtn, charBtn, outBtn, matchBtn, midiBtn, controlsBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;
        std::unique_ptr<Pill> pill;
        std::unique_ptr<SidePanel> side;
        std::unique_ptr<juce::TextEditor> entry;
        int entryBand = -1, entryField = -1;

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
        } map;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrFabPiView)
    };
}
