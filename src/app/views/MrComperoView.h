#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrCompero.h>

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
#include <utility>
#include <vector>

namespace ms::app
{
    /** Native JUCE UI Framework v5.1 dual-stage serial compressor editor for "Mr Compero" (ADR-0187).
        Preserves the exact 860x460 aspect-locked client geometry (50%-200% continuous scale,
        compact abbreviations below 70%), all 23 parameter IDs in stored order, 12 read-only factory
        presets + user .mseffect presets, serial Stage 1 -> Stage 2 routing, all 8 parallel 1/N
        circuit subsets per stage (VCA, FET, OPTO; 0 = stage bypass), 1:1 color mode, Stage 2 host
        sidechain chooser with cycle check and Internal fallback, bidirectional Active <-> Power
        host bypass sync, clickable identity & 1x/4x oversampling selector (0 / 16 smp APDC),
        cached static dial faces & dual warm analog GR VU meters (30 Hz smooth / 4 Hz stepped in
        reduced motion; flat High Contrast variant), scrollable 23-parameter Controls drawer, and
        local Help dialog. Zero hardcoded hex literals; 100% live theme tokens and pure ASCII source. */
    class MrComperoView final : public juce::Component,
                                private Studio::Listener,
                                private juce::Timer
    {
    public:
        MrComperoView (Studio&, model::Id effectId);
        ~MrComperoView() override;

        static constexpr int baseWidth = 860;
        static constexpr int baseHeight = 460;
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

        /** Exact native nonlinear GR meter needle calibration in radians from vertical:
            -20 dB -> -0.68 rad, 0 dB -> +0.42 rad (+3 dB red end -> +0.68 rad). */
        [[nodiscard]] static float grDbToNeedleAngleRad (float grDb) noexcept;
        /** Signed GR header/footer formatter ("0.0 dB" avoiding -0.0, or "-X.X dB"). */
        [[nodiscard]] static juce::String formatGainReduction (float grDb) noexcept;
        /** Parameter display formatter bound by stored parameter index (0..22). */
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, double val, bool compact = false);
        /** Equal-weight circuit blend summary ("Stage bypassed", "100% VCA", "50 / 50", "1/3 each"). */
        [[nodiscard]] static juce::String blendSummaryText (bool vca, bool fet, bool opto, bool compact = false);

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

        // Test & host verification hooks (production never calls preview fixtures)
        void setPreviewTelemetry (float s1GrDb, float s2GrDb, float totalGrDb,
                                  bool extScActive, bool os4x);
        void clearPreviewTelemetry();
        void setReducedMotionOverride (std::optional<bool> enabled);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;
        void runTimerTickForTest (double nowMs);

        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;

        void setHelpOpen (bool open);
        [[nodiscard]] bool isHelpOpen() const noexcept;

        void selectBank (int bankIndex);
        [[nodiscard]] int activeBankIndex() const noexcept { return activeAbSlot; }
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();

        void applyPresetByIndex (int index);
        void stepPreset (int delta);
        void resetToInit();
        void togglePower();
        void toggleBoolParam (const char* paramId);
        void setOversample4x (bool enable4x);
        bool selectSidechainChannel (int ch);
        bool commitValueText (int paramIndex, const juce::String& text);

        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] juce::String effectiveKeyStatusText() const;
        [[nodiscard]] juce::String stageStatusText (int stageIndex) const;
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }
        [[nodiscard]] bool isExtSidechainConnected() const noexcept;
        [[nodiscard]] float displayedStageGrDb (int stageIndex) const noexcept
        {
            return stageIndex == 0 ? s1DisplayGrDb : s2DisplayGrDb;
        }
        [[nodiscard]] float displayedTotalGrDb() const noexcept { return totalDisplayGrDb; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct DialControl;
        struct ValueReadout;
        struct CircuitToggle;
        struct ActionButton;
        struct ToggleSwitch;
        struct SegmentedPair;
        struct ResizeHandle;
        struct ControlsDrawer;
        struct HelpOverlay;

        struct PresetEntry
        {
            juce::String name;
            juce::String group;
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
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        void wireDial (DialControl&, int paramIndex);
        void stepParamByKey (int paramIndex, int dir, bool fine);
        void invalidateGraphicCaches();

        // Presets
        void reloadPresets();
        void syncPresetSelection (const model::Effect&);
        void askToSaveUserPreset();
        void askToDeleteUserPreset();
        void openPresetBrowser();
        void openKeyMenu();
        void showScaleMenu (juce::Point<int> screenPoint);

        // A/B compare & restore
        void captureActiveSlot (const model::Effect&);

        // Painting helpers
        void paintHeader (juce::Graphics&, const LayoutGeom&) const;
        void paintGlobalRow (juce::Graphics&, const LayoutGeom&) const;
        void paintStageRow (juce::Graphics&, int stageIndex, const LayoutGeom&) const;
        void paintAnalogVuMeter (juce::Graphics&, int stageIndex, const LayoutGeom&,
                                 juce::Rectangle<float> bounds, float grDb,
                                 bool stageEnabled) const;
        void paintFooter (juce::Graphics&, const LayoutGeom&) const;
        void paintLiveDragOverlay (juce::Graphics&, const LayoutGeom&) const;

        [[nodiscard]] juce::Colour stageAccentColour (int stageIndex) const noexcept;
        [[nodiscard]] juce::Colour circuitColour (int circuitIdx) const noexcept;
        [[nodiscard]] bool hasValidRoutedKey() const noexcept;
        [[nodiscard]] juce::String keyBoxDisplayText() const;
        [[nodiscard]] int currentReportedLatencySamples() const noexcept;

        Studio& studio;
        model::Id effectId;

        // Header interactive controls
        std::unique_ptr<ActionButton> logoOsBtn;
        std::unique_ptr<ActionButton> prevPresetBtn;
        std::unique_ptr<ActionButton> presetBrowserBtn;
        std::unique_ptr<ActionButton> nextPresetBtn;
        std::unique_ptr<ActionButton> restoreBankBtn;
        std::unique_ptr<SegmentedPair> abSelector;
        std::unique_ptr<ActionButton> copyAbBtn;
        std::unique_ptr<ToggleSwitch> headerActiveSwitch;

        // Global row controls
        std::unique_ptr<ToggleSwitch> globalPowerSwitch;
        std::unique_ptr<DialControl> inputDial;
        std::unique_ptr<ValueReadout> inputReadout;
        std::unique_ptr<DialControl> mixDial;
        std::unique_ptr<ValueReadout> mixReadout;
        std::unique_ptr<ActionButton> s2ExtBtn;
        std::unique_ptr<ActionButton> keyChooserBtn;
        std::unique_ptr<SegmentedPair> osSelector;

        // Stage 1 & 2 controls (indexed by stage 0/1; dials indexed in visual order 0..5)
        // Visual order: 0=Threshold, 1=Ratio, 2=Attack, 3=Release, 4=Make-up, 5=SC HPF
        std::array<std::array<std::unique_ptr<CircuitToggle>, 3>, 2> circuitBtns;
        std::array<std::array<std::unique_ptr<DialControl>, 6>, 2> stageDials;
        std::array<std::array<std::unique_ptr<ValueReadout>, 6>, 2> stageReadouts;

        // Footer controls
        std::unique_ptr<ActionButton> controlsDrawerBtn;
        std::unique_ptr<ActionButton> initBtn;
        std::unique_ptr<ActionButton> saveBtn;
        std::unique_ptr<ActionButton> deleteBtn;
        std::unique_ptr<ActionButton> helpBtn;
        std::unique_ptr<ActionButton> zoomBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Overlays
        std::unique_ptr<ControlsDrawer> controlsDrawer;
        std::unique_ptr<HelpOverlay> helpOverlay;

        // Synced DSP/model state
        bool bypassed = false;
        bool s1Vca = true, s1Fet = false, s1Opto = false;
        bool s2Vca = false, s2Fet = false, s2Opto = true;
        bool s2Ext = false;
        bool oversample4x = false;
        int sidechainChannel = -1;
        bool sidechainChannelValid = false;
        juce::String sidechainName;

        // Lock-free telemetry & display values
        dsp::mrCompero::Telemetry telemetry {};
        std::optional<dsp::mrCompero::Telemetry> previewTelemetry;
        std::optional<bool> reducedMotionOverride;
        double lastReducedSampleMs = -1000.0;
        float s1DisplayGrDb = 0.0f;
        float s2DisplayGrDb = 0.0f;
        float totalDisplayGrDb = 0.0f;

        // Preset state
        std::vector<PresetEntry> presets;
        int activePresetIndex = -1;
        bool presetDirty = false;
        std::array<int, 2> abPresetIndex { -1, -1 };

        // Undo-safe A/B compare state (sound + bypass per bank)
        std::array<std::map<std::string, float>, 2> abSlots;
        std::array<bool, 2> abBypassed { false, false };
        int activeAbSlot = 0;
        bool abInitialized = false;

        // Live drag feedback & corner resize state
        juce::String activeDragLabel;
        juce::String activeDragValue;
        juce::Point<float> activeDragAnchor;
        bool showingDragTip = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        // Cached static meter faces (invalidated on look/size/state changes)
        struct MeterFaceCache
        {
            juce::Image image;
            int widthPx = 0;
            int heightPx = 0;
            float backingScale = 1.0f;
            bool lit = false;
            bool enabled = false;
            bool small = false;
            uint64_t lookGen = 0;
        };
        mutable std::array<MeterFaceCache, 2> meterCaches;
        uint64_t lookGeneration = 1;

        // Cached static dial body images (global r=19 and stage r=22)
        struct DialFaceCache
        {
            juce::Image image;
            int sizePx = 0;
            float backingScale = 1.0f;
            bool small = false;
            uint64_t lookGen = 0;
        };
        mutable std::array<DialFaceCache, 2> dialCaches; // 0 = global (r=19), 1 = stage (r=22)

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrComperoView)
    };
}
