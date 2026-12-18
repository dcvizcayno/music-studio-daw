#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrCompressor.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Native JUCE UI Framework v5.1 editor for Mr Compressor (dsp::EffectType::compressor).
        Logical 960 x 548 aspect-locked layout (50%-200% continuous zoom, compact abbreviations
        below 70%), permanent Mr Compero-style warm analog GR VU needle meter (High Contrast
        theme-native face, dimmed BYPASS state, -20 dB needle clamp with full-range numeric
        readout), 3.0 s scrolling History (Input / Output / GR toggles + Hold) and static wet
        transfer Curve views with knee shading and draggable threshold line/badge, all 7 legacy
        parameters preserved in order plus 5 appended extensions (wet Gain, Saturation, Sustain,
        Comp/Limit, Envelope curve), versioned A/B banks isolated from bypass/sidechain/display,
        host sidechain chooser with cycle check, 40 read-only factory presets + user presets,
        bounded scrollable 12-control drawer, and in-editor non-modal Help overlay.
        Zero hardcoded colour literals; 100% live theme tokens and pure ASCII source. */
    class MrCompressorView final : public juce::Component,
                                   private Studio::Listener,
                                   private juce::Timer
    {
    public:
        MrCompressorView (Studio&, model::Id effectId);
        ~MrCompressorView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 548;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept
        {
            return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale);
        }

        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Exact nonlinear GR VU needle calibration in radians clockwise from vertical:
            -20 dB -> -0.68 rad, 0 dB -> +0.42 rad (+3 dB red end -> +0.68 rad).
            Needle angle clamps to [-20, 0] dB; numeric readout remains unclamped. */
        [[nodiscard]] static float grDbToNeedleAngleRad (float grDb) noexcept;

        /** Signed gain reduction readout to one decimal place ("0.0 dB" avoiding -0.0, or "-X.X dB"). */
        [[nodiscard]] static juce::String formatGainReduction (float grDb) noexcept;

        /** Post-mix output peak readout ("-inf dB" below -100 dBFS, else signed dB). */
        [[nodiscard]] static juce::String formatOutputPeak (float peakDb) noexcept;

        /** Parameter display formatter bound by stored parameter index (0..11). */
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double val, bool limitMode = false);

        /** Called when the user drags the bottom-right corner handle or chooses a zoom level. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        [[nodiscard]] bool isCompactScale() const noexcept
        {
            return juce::roundToInt (currentScale() * 100.0f) < 70;
        }

        // Graph & display modes (kept outside A/B copies & preset recalls)
        void setGraphMode (int mode); // 0 = History, 1 = Curve
        [[nodiscard]] int graphMode() const noexcept { return currentGraphMode; }
        void setTraceVisible (int traceIndex, bool visible); // 0 = Input, 1 = Output, 2 = GR
        [[nodiscard]] bool isTraceVisible (int traceIndex) const noexcept;
        void setHistoryHold (bool hold);
        [[nodiscard]] bool isHistoryHeld() const noexcept { return historyHeld; }

        // Test & verification hooks (never auto-invoked in production)
        void setPreviewTelemetry (const dsp::mrCompressor::Telemetry& t,
                                  const std::vector<dsp::mrCompressor::HistoryBin>& history = {});
        void clearPreviewTelemetry();
        void setReducedMotionOverride (std::optional<bool> enabled);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;
        void runTimerTickForTest (double nowMs);

        // Overlays
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;

        void setHelpOpen (bool open);
        [[nodiscard]] bool isHelpOpen() const noexcept;

        // A/B banks, presets, parameters & sidechain
        void selectBank (int bankIndex);
        [[nodiscard]] int activeBankIndex() const noexcept { return activeAbSlot; }
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();

        void applyPresetByIndex (int index);
        void stepPreset (int delta);
        void resetToInit();
        void toggleActive();
        void setLimitMode (bool limitOn);
        void setReleaseShape (int shapeIndex);
        bool selectSidechainChannel (int ch);
        bool commitValueText (int paramIndex, const juce::String& text);

        // Programmatic threshold line drag (for keyboard/mouse & automated tests)
        void beginThresholdLineDrag();
        void updateThresholdLineDragDb (float newThresholdDb);
        void endThresholdLineDrag();

        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] juce::String sidechainDisplayText() const;
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }
        [[nodiscard]] bool isLimitMode() const noexcept { return limitMode; }
        [[nodiscard]] int releaseShapeIndex() const noexcept { return releaseShape; }
        [[nodiscard]] float displayedGrDb() const noexcept { return displayGrDb; }
        [[nodiscard]] float displayedOutputPeakDb() const noexcept { return displayOutPeakDb; }
        [[nodiscard]] float displayedDetectorDb() const noexcept { return displayDetectorDb; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct DialControl;
        struct ValueReadout;
        struct ActionButton;
        struct ToggleSwitch;
        struct SegmentedPair;
        struct ThresholdLineHandle;
        struct ResizeHandle;
        struct ControlsDrawer;
        struct HelpOverlay;

        struct PresetEntry
        {
            juce::String name;
            juce::String group;
            juce::String description;
            bool isFactory = true;
            std::vector<float> values;
            juce::File file;
        };

        struct LayoutGeom
        {
            float s = 1.0f;
            float ox = 0.0f;
            float oy = 0.0f;
            bool small = false;

            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + y * s),
                         std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
            }

            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { ox + x * s, oy + y * s, w * s, h * s };
            }

            [[nodiscard]] float px (float x) const noexcept { return ox + x * s; }
            [[nodiscard]] float py (float y) const noexcept { return oy + y * s; }
        };

        [[nodiscard]] LayoutGeom computeGeom() const noexcept;

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void pollTelemetryAndAutomation (double nowMs);
        void refresh();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        [[nodiscard]] juce::String channelLabelText() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        void wireDial (DialControl&, int paramIndex);
        void stepParamByKey (int paramIndex, int dir, bool fine);
        void invalidateGraphicCaches();

        // Versioned state serialization for A/B banks (stored in model::Effect::pluginState)
        void persistBankState();
        void restoreBankStateFromBlob (const std::string& blob, const model::Effect& e);

        // Presets
        void reloadPresets();
        void syncPresetSelection (const model::Effect&);
        void askToSaveUserPreset();
        void askToDeleteUserPreset();
        void openPresetBrowser();
        void openSidechainMenu();
        void openShapeMenu();
        void showScaleMenu (juce::Point<int> screenPoint);

        // A/B compare
        void captureActiveSlot (const model::Effect&);

        // Painting helpers
        void paintHeader (juce::Graphics&, const LayoutGeom&) const;
        void paintAnalyzerCard (juce::Graphics&, const LayoutGeom&) const;
        void paintVuCard (juce::Graphics&, const LayoutGeom&) const;
        void paintAnalogVuMeter (juce::Graphics&, const LayoutGeom&, juce::Rectangle<float> bounds,
                                 float grDb, bool active) const;
        void paintControlGroups (juce::Graphics&, const LayoutGeom&) const;
        void paintFooter (juce::Graphics&, const LayoutGeom&) const;
        void paintLiveDragOverlay (juce::Graphics&, const LayoutGeom&) const;

        [[nodiscard]] juce::Colour dialAccentColour (int visualSlot) const noexcept;

        Studio& studio;
        model::Id effectId;

        // Header interactive controls
        std::unique_ptr<ActionButton> prevPresetBtn;
        std::unique_ptr<ActionButton> presetBrowserBtn;
        std::unique_ptr<ActionButton> nextPresetBtn;
        std::unique_ptr<ActionButton> restoreBankBtn;
        std::unique_ptr<SegmentedPair> abSelector;
        std::unique_ptr<ActionButton> copyAbBtn;
        std::unique_ptr<ToggleSwitch> activeSwitch;

        // Analyzer card interactive controls
        std::unique_ptr<SegmentedPair> graphModeSelector;
        std::array<std::unique_ptr<ActionButton>, 3> traceToggleBtns;
        std::unique_ptr<ActionButton> holdBtn;
        std::unique_ptr<ThresholdLineHandle> thresholdHandle;

        // VU card interactive controls
        std::unique_ptr<ActionButton> sidechainBtn;

        // Lower deck interactive controls
        std::unique_ptr<SegmentedPair> compLimitSelector;
        std::unique_ptr<ActionButton> shapeBtn;
        // 10 rotary dials in visual left-to-right order:
        // 0:Gain(7), 1:Sat(8), 2:Threshold(0), 3:Knee(4), 4:Ratio(1),
        // 5:Attack(2), 6:Release(3), 7:Sustain(9), 8:Makeup(5), 9:Mix(6)
        std::array<std::unique_ptr<DialControl>, 10> dials;
        std::array<std::unique_ptr<ValueReadout>, 10> readouts;

        // Footer interactive controls
        std::unique_ptr<ActionButton> controlsDrawerBtn;
        std::unique_ptr<ActionButton> initBtn;
        std::unique_ptr<ActionButton> saveBtn;
        std::unique_ptr<ActionButton> deleteBtn;
        std::unique_ptr<ActionButton> helpBtn;
        std::unique_ptr<ActionButton> undoBtn;
        std::unique_ptr<ActionButton> redoBtn;
        std::unique_ptr<ActionButton> zoomBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Overlays
        std::unique_ptr<ControlsDrawer> controlsDrawer;
        std::unique_ptr<HelpOverlay> helpOverlay;

        // Synced DSP/model state
        bool bypassed = false;
        bool limitMode = false;
        int releaseShape = 0; // 0=Natural, 1=Fast tail, 2=Slow tail
        std::array<float, dsp::mrCompressor::paramCount> paramValues {};
        int sidechainChannel = -1;
        bool sidechainChannelValid = false;
        juce::String sidechainChannelName;

        // Analyzer view state (outside A/B copies & presets)
        int currentGraphMode = 0; // 0 = History, 1 = Curve
        std::array<bool, 3> traceVisible { true, true, true };
        bool historyHeld = false;
        std::array<dsp::mrCompressor::HistoryBin, dsp::mrCompressor::kHistoryWindowBins> liveHistory {};
        int liveHistoryCount = 0;
        std::array<dsp::mrCompressor::HistoryBin, dsp::mrCompressor::kHistoryWindowBins> heldHistory {};
        int heldHistoryCount = 0;

        // Telemetry & reduced-motion state
        dsp::mrCompressor::Telemetry telemetry {};
        std::optional<dsp::mrCompressor::Telemetry> previewTelemetry;
        bool hasPreviewHistory = false;
        std::optional<bool> reducedMotionOverride;
        double lastReducedSampleMs = -1000.0;
        float displayGrDb = 0.0f;
        float displayOutPeakDb = -120.0f;
        float displayDetectorDb = -120.0f;

        // Presets
        std::vector<PresetEntry> presets;
        int activePresetIndex = -1;
        bool presetDirty = false;
        std::array<int, 2> abPresetIndex { -1, -1 };

        // Versioned A/B compare state (sound params ONLY; bypass/sidechain/display stay outside)
        std::array<std::map<std::string, float>, 2> abSlots;
        int activeAbSlot = 0;
        bool abInitialized = false;
        std::string lastPluginStateBlob;

        // Live drag overlay & resize state
        juce::String activeDragLabel;
        juce::String activeDragValue;
        juce::Point<float> activeDragAnchor;
        bool showingDragTip = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        bool thresholdDragGestureOpen = false;

        // Cached static VU meter face
        struct MeterFaceCache
        {
            juce::Image image;
            int widthPx = 0;
            int heightPx = 0;
            float backingScale = 1.0f;
            bool lit = false;
            bool active = false;
            bool small = false;
            uint64_t lookGen = 0;
        };
        mutable MeterFaceCache meterCache;
        uint64_t lookGeneration = 1;

        // Cached static dial body image (r = 28)
        struct DialFaceCache
        {
            juce::Image image;
            int sizePx = 0;
            float backingScale = 1.0f;
            bool small = false;
            uint64_t lookGen = 0;
        };
        mutable DialFaceCache dialCache;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrCompressorView)
    };
}
