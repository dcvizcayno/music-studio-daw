#pragma once

#include "ViewUtils.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrMuComp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Native v5.1 scalable editor for Mr MUComp (ADR-0185, UI Framework v5.1):
        "Vari-Mu tube compressor"
        - Nominal client size: 720 x 360 px (2:1), design canvas 960 x 480 viewBox,
          single aspect-locked coordinate transform for paint, layout, focus, tooltips,
          and hit-testing across 50%-200% scaling (persisted via setup::key::mrMuCompDefaultScale).
        - Unified v5.1 header: gauge badge + identity, preset capsule (< / search selector / >),
          Restore button, A/B bank compare + directional copy (A -> B / B -> A), and Active/Bypass
          switch synced 1:1 with the faceplate hardware I/O bat-handle toggle (host e.bypassed).
        - Token-derived blue rack faceplate with 4 corner screws, I/O hardware switch + amber lamp,
          stable instrument bezel hosting both Classic (warm backlit elliptical GR VU needle,
          0..-20 dB) and Modern (6-second timestamped red Wet GR + blue Needle history, dynamic
          8/16/20/32 dB scale) toggled via display-only Classic/Modern tabs, plus Linked GR readout
          and Stereo linked / 0 smp latency context.
        - Lower 8-column control deck in exact visual order: Input, Threshold, DC Bias,
          Time Constant (6-pos stepped), SC Filter, Ext SC (bat-handle switch + key status),
          Output, and Mix.
        - Unified footer: Controls - 8 scrollable drawer, Init, Save, Delete (factory protected),
          real host track context, Help dialog, Key sidechain routing selector (cycle-guarded),
          Dynamics family tag, Zoom selector, and aspect-locked corner resize grip. */
    class MrMuCompView final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        MrMuCompView (Studio&, model::Id effectId);
        ~MrMuCompView() override;

        static constexpr int baseWidth = 720;
        static constexpr int baseHeight = 360;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        struct HistorySample
        {
            double timeSec = 0.0;
            float rawWetDb = 0.0f;
            float meterDb = 0.0f;
            bool valid = false;
        };

        [[nodiscard]] static float clampScale (float s) noexcept
        {
            return juce::jlimit (minScale, maxScale, std::isfinite (s) ? s : defaultScale);
        }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Pure GR calibration mapping: [-20..0] dB -> [0..1] normalized VU arc position. */
        [[nodiscard]] static float grDbToVuNorm (float grDb) noexcept;

        /** Pure elliptical needle angle mapping in radians: -0.68 + 1.34 * norm. */
        [[nodiscard]] static float vuNormToAngleRad (float norm) noexcept;

        /** Pure 30 Hz meter ballistics step: rejects non-finite, clamps target [-20..0] dB,
            attack 0.65 / recovery 0.18, near-zero snap (< 0.02 dB -> 0.0). */
        [[nodiscard]] static float smoothMeterStep (float currentDb, float rawProcessorDb, bool active) noexcept;

        /** Formats linked GR readout with negative-zero suppression ("0.0 dB" when |x| < 0.05). */
        [[nodiscard]] static juce::String formatGrDb (float grDb);

        /** Chooses Modern history vertical span (8, 16, 20, or 32 dB) from peak depth. */
        [[nodiscard]] static int chooseHistorySpanDb (float deepestAbsDb) noexcept;

        /** Called when the user drags the bottom-right corner handle or picks a zoom level. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        // Programmatic state & QA accessors (production uses standard UI callbacks)
        [[nodiscard]] bool isBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool isModernMeterView() const noexcept { return modernView; }
        void setModernMeterView (bool modern);
        [[nodiscard]] float displayedReductionDb() const noexcept { return reductionDb; }
        [[nodiscard]] float rawReductionDb() const noexcept { return lastRawGrDb; }
        [[nodiscard]] bool isOverAnalogStop() const noexcept { return ! bypassed && lastRawGrDb < -20.05f; }
        [[nodiscard]] int historySpanDb() const noexcept { return currentHistorySpanDb; }
        [[nodiscard]] int historyValidCount() const noexcept;
        [[nodiscard]] int activeAbSlotIndex() const noexcept { return activeSlot; }
        [[nodiscard]] bool isPresetDirty() const noexcept { return presetDirty; }
        [[nodiscard]] juce::String currentPresetName() const;
        [[nodiscard]] int presetCount() const noexcept { return static_cast<int> (presetEntries.size()); }
        [[nodiscard]] bool canDeleteCurrentPreset() const noexcept;
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String channelContextText() const;
        [[nodiscard]] juce::String keyButtonText() const;
        [[nodiscard]] juce::String extScStatusText() const;
        [[nodiscard]] bool hasValidExternalKey() const noexcept;
        [[nodiscard]] juce::String formattedParamValue (int paramIndex, bool compact = false) const;
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void toggleBypass();
        void toggleExtSc();
        void selectSlot (int targetSlot);
        void copyActiveSlotToOther();
        void restoreActivePreset();
        void stepPreset (int delta);
        void applyPresetByIndex (int idx);
        bool saveUserPresetByName (const juce::String& name);
        bool deleteCurrentUserPreset();
        void setSidechainChannel (int ch);
        void setReducedMotionOverride (std::optional<bool> enabled);
        [[nodiscard]] bool isReducedMotionActive() const noexcept;
        void stepMeterTickForTest (float simulatedRawGrDb, double timestampSec);
        void resetMeterHistory();
        void setPreviewTelemetryForTest (float rawGrDb, float smoothedGrDb);
        void setPreviewHistoryForTest (const std::vector<HistorySample>& samples, double nowSec);
        void clearPreviewTelemetryForTest();
        [[nodiscard]] int rackCacheRebuildCount() const noexcept { return rackCacheRebuilds; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void visibilityChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct LayoutFrame
        {
            float ox = 0.0f;
            float oy = 0.0f;
            float drawW = 720.0f;
            float drawH = 360.0f;
            float s = 1.0f;     ///< currentScale() relative to 720x360
            float u = 0.75f;    ///< design-canvas unit scale relative to 960x480
            bool small = false; ///< true when zoom < 85%

            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return { juce::roundToInt (ox + x * u), juce::roundToInt (oy + y * u),
                         std::max (1, juce::roundToInt (w * u)), std::max (1, juce::roundToInt (h * u)) };
            }
            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { ox + x * u, oy + y * u, w * u, h * u };
            }
            [[nodiscard]] float px (float x) const noexcept { return ox + x * u; }
            [[nodiscard]] float py (float y) const noexcept { return oy + y * u; }
        };

        struct ActionButton;
        struct PresetMenuButton;
        struct ActiveSwitch;
        struct ModeTabButton;
        struct LinkedGrReadout;
        struct RotaryDial;
        struct ValuePill;
        struct HardwareToggle;
        struct ResizeHandle;
        struct ControlsDrawer;

        struct PresetEntry
        {
            juce::String name;
            juce::String group;
            juce::String description;
            std::map<std::string, float> params;
            bool readOnly = true;
            juce::File file;
        };

        static constexpr size_t kHistoryCapacity = 256;

        [[nodiscard]] LayoutFrame computeFrame() const noexcept;
        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        void reloadPresets();
        void updatePresetIndicator (const std::map<std::string, float>& liveParams);
        void openPresetDropdown (juce::Component& anchor);
        void promptSaveUserPreset();
        void deleteSelectedUserPreset();
        void showKeyMenu (juce::Component& anchor);
        void showScaleMenu (juce::Point<int> screenPoint);
        void showHelpDialog();
        void commitKnobParam (int paramIndex, double value, bool withCheckpoint);
        void stepKnobByKey (int paramIndex, int dir, bool fine);
        void refreshReadouts();

        void pushHistorySample (double timeSec, float rawWetDb, float meterDb);
        void recomputeHistorySpan (double nowSec) noexcept;
        void invalidateStaticCaches() noexcept;
        void ensureRackStaticCache (const LayoutFrame& f, float displayScale) const;
        void paintHeader (juce::Graphics&, const LayoutFrame&) const;
        void paintRackStatic (juce::Graphics&, float ox, float oy, float u) const;
        void paintClassicNeedle (juce::Graphics&, const LayoutFrame&) const;
        void paintModernTraces (juce::Graphics&, const LayoutFrame&) const;
        void paintLowerDeckChrome (juce::Graphics&, const LayoutFrame&) const;
        void paintFooter (juce::Graphics&, const LayoutFrame&) const;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool extScOn = false;
        int sidechainChannel = -1;
        bool modernView = false;

        float reductionDb = 0.0f;
        float lastRawGrDb = 0.0f;
        const dsp::Effect* lastObservedFxPtr = nullptr;
        double lastSampleTimeSec = 0.0;
        int currentHistorySpanDb = 8;
        std::array<HistorySample, kHistoryCapacity> historyRing {};
        size_t historyWritePos = 0;
        size_t historyCount = 0;

        bool previewActive = false;
        float previewRawGrDb = 0.0f;
        float previewMeterGrDb = 0.0f;
        double previewNowSec = 0.0;
        std::vector<HistorySample> previewHistory;

        std::optional<bool> reducedMotionOverride;
        int reducedMotionTickAccum = 0;

        bool draggingScale = false;
        float liveDragScale = 1.0f;

        // Per-editor A/B compare slots (Undo-safe via studio.checkpoint())
        std::array<std::map<std::string, float>, 2> abSlots {};
        int activeSlot = 0;
        bool abInitialized = false;
        bool switchingSlot = false;

        // Preset state
        std::vector<PresetEntry> presetEntries;
        int activePresetIndex = -1;
        int lastLoadedPresetIndex = -1;
        juce::String activePresetName;
        juce::String lastLoadedPresetName;
        bool presetDirty = false;

        // Cached static rack artwork (invalidated on size, displayScale, Look, bypass, or mode change)
        mutable juce::Image rackStaticCache;
        mutable juce::Rectangle<int> cachedRackPxBounds;
        mutable float cachedRackDisplayScale = 0.0f;
        mutable juce::String cachedRackLookId;
        mutable bool cachedRackBypassed = false;
        mutable bool cachedRackModern = false;
        mutable bool cachedRackSmall = false;
        mutable int rackCacheRebuilds = 0;
        juce::Rectangle<int> cachedMeterDirtyRect;

        // Header controls
        std::unique_ptr<ActionButton> prevPresetButton;
        std::unique_ptr<PresetMenuButton> presetMenuButton;
        std::unique_ptr<ActionButton> nextPresetButton;
        std::unique_ptr<ActionButton> restorePresetButton;
        std::unique_ptr<ActionButton> slotAButton;
        std::unique_ptr<ActionButton> slotBButton;
        std::unique_ptr<ActionButton> abCopyButton;
        std::unique_ptr<ActiveSwitch> activeSwitch;

        // Rack faceplate controls
        std::unique_ptr<HardwareToggle> ioToggle;
        std::unique_ptr<ModeTabButton> classicModeButton;
        std::unique_ptr<ModeTabButton> modernModeButton;
        std::unique_ptr<LinkedGrReadout> linkedGrReadout;

        // Lower 8-column controls (indexed by canonical ParamSpec index 0..7; index 6 uses extScToggle)
        std::array<std::unique_ptr<RotaryDial>, 8> knobs;
        std::array<std::unique_ptr<ValuePill>, 8> readouts;
        std::unique_ptr<HardwareToggle> extScToggle;

        // Footer controls
        std::unique_ptr<ActionButton> controlsButton;
        std::unique_ptr<ActionButton> initButton;
        std::unique_ptr<ActionButton> saveButton;
        std::unique_ptr<ActionButton> deleteButton;
        std::unique_ptr<ActionButton> helpButton;
        std::unique_ptr<ActionButton> keyButton;
        std::unique_ptr<ActionButton> zoomButton;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Scrollable 8-parameter Controls drawer
        std::unique_ptr<ControlsDrawer> controlsDrawer;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrMuCompView)
    };
}
