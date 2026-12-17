#pragma once

#include "ViewUtils.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>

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
    /** Native v5.1 scalable editor for Mr Di-ODECrush (ADR-0186, UI Framework v5.1):
        "Diode-bridge compressor"
        - Nominal client size: 720 x 360 px (2:1), design canvas 1080 x 540 (150%), aspect-locked
          50%-200% scaling persisted via setup::key::mrDiodeCrushDefaultScale and Effect::windowScale.
        - Single-row v5.1 header: gauge badge + identity, unified preset bar (< / selector / >),
          Save, Delete (factory presets protected), full EffectPresetView browser, A/B compare
          + directional copy, and one unified Active / Bypass switch wired via togglePowerAndBypass().
        - Upper main card: Threshold (left), large central analog Gain Reduction VU meter (0..20 dB,
          zero left, heavy-compression red zone 16..20 dB, flat dark High Contrast variant, cached
          static artwork) + synchronized GR readout, Makeup Gain (right).
        - Lower control deck: Ratio, Attack, Recovery (param release), SC Filter (detector-only log
          HPF 10..200 Hz, Off <= 10.5 Hz), and Mix (0..1 stored, 0..100% displayed).
        - Footer: Controls - 8 scrollable drawer, real mixer channel context, Dynamics family tag,
          Look selector (ThemeManager path), Zoom menu, Help dialog (checks guides::find first),
          and aspect-locked corner resize grip. Compact reflow at 50%-75% keeps all controls reachable. */
    class MrDiodeCrushView final : public juce::Component,
                                   private Studio::Listener,
                                   private juce::Timer
    {
    public:
        MrDiodeCrushView (Studio&, model::Id effectId);
        ~MrDiodeCrushView() override;

        static constexpr int baseWidth = 720;
        static constexpr int baseHeight = 360;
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

        /** Pure 30 Hz VU ballistics helper: rejects non-finite values, negates signed processor GR
            to positive 0..20 dB, smooths rise (0.45) and fall (0.20), settles cleanly to 0.0 dB. */
        [[nodiscard]] static float smoothGainReductionStep (float currentDb, float rawProcessorDb, bool active) noexcept;

        /** Called when the user drags the bottom-right corner handle or picks a zoom level. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        // Public state & programmatic helpers for automated UI/regression tests (production uses standard UI callbacks)
        [[nodiscard]] bool isEffectActive() const noexcept { return ! hostBypassed && powerParam >= 0.5f; }
        [[nodiscard]] float displayedReductionDb() const noexcept { return vuReductionDb; }
        [[nodiscard]] int activeAbSlotIndex() const noexcept { return activeAbSlot; }
        [[nodiscard]] bool isPresetDirty() const noexcept { return presetDirty; }
        [[nodiscard]] juce::String currentPresetName() const;
        [[nodiscard]] int presetCount() const noexcept { return static_cast<int> (presets.size()); }
        [[nodiscard]] bool canDeleteCurrentPreset() const noexcept;
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] int compactDeckPage() const noexcept { return compactPage; }
        void setCompactDeckPage (int page);
        [[nodiscard]] juce::String channelContextText() const;
        [[nodiscard]] juce::String formattedParamValue (int paramIndex) const;
        [[nodiscard]] bool commitValueText (int paramIndex, const juce::String& text);
        void triggerPowerToggle();
        void selectAbSlot (int slotIndex);
        void copyAbSlot();
        void stepPreset (int delta);
        void applyPresetByIndex (int idx);
        bool saveUserPresetByName (const juce::String& name);
        bool deleteCurrentUserPreset();
        void stepMeterTickForTest();

        /** Deterministic meter pose fixture for headless screenshot tests; production never calls this. */
        void setPreviewMeterDb (float positiveGrDb);
        void clearPreviewMeterDb();
        [[nodiscard]] int meterCacheRebuildCount() const noexcept { return meterCacheRebuilds; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct RotaryDial;
        struct ValuePill;
        struct ActiveSwitch;
        struct PresetMenuButton;
        struct ActionButton;
        struct ResizeHandle;
        struct ControlsDrawer;

        struct PresetEntry
        {
            juce::String name;
            juce::String group;
            juce::String description;
            std::vector<float> values;
            bool isFactory = true;
            juce::File file;
        };

        struct LayoutFrame
        {
            float ox = 0.0f;
            float oy = 0.0f;
            float drawW = 720.0f;
            float drawH = 360.0f;
            float s = 1.0f;   ///< currentScale() relative to 720x360
            float u = 1.0f;   ///< design-canvas unit scale relative to 1080x540 (u = s / 1.5)
            bool compact75 = false;
            bool compact50 = false;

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

        [[nodiscard]] LayoutFrame computeFrame() const noexcept;

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        void togglePowerAndBypass();
        void syncBypassVisuals();

        void reloadPresetList();
        void updatePresetDirtyState();
        void openPresetDropdown (juce::Component& anchor);
        void askToSaveUserPreset();
        void askToDeleteUserPreset();
        [[nodiscard]] std::map<std::string, float> captureCurrentParams() const;

        void showScaleMenu (juce::Point<int> screenPoint);
        void showLookMenu (juce::Component& anchor);
        void showOverflowMenu (juce::Component& anchor);
        void showHelpDialog();
        void commitKnobParam (int knobIdx, double value, bool withCheckpoint);
        void stepKnobByKey (int knobIdx, int dir, bool fine);
        void openReadoutEditor (int knobIdx);
        void refreshReadouts();

        [[nodiscard]] juce::String formatParamValue (int knobIdx, double v) const;

        void invalidateStaticCaches() noexcept;
        void ensureMeterStaticCache (juce::Rectangle<int> pixelBounds, float displayScale, bool active) const;
        void drawHeaderChrome (juce::Graphics&, const LayoutFrame&) const;
        void drawKnobScaleAndTicks (juce::Graphics&, int knobIdx, float cx, float cy, float faceR,
                                    bool big, float u, bool active) const;
        void drawVuMeter (juce::Graphics&, juce::Rectangle<float> bezelBounds, float u, bool active) const;
        void drawFooterChrome (juce::Graphics&, const LayoutFrame&) const;

        Studio& studio;
        model::Id effectId;

        // Live state
        bool hostBypassed = false;
        float powerParam = 1.0f;
        float vuReductionDb = 0.0f;   ///< smoothed positive dB compression 0..20
        std::optional<float> previewMeterDb;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        int compactPage = 0;          ///< at 50% scale: 0 = Upper (Threshold/Meter/Makeup), 1 = Lower (5 dials)

        // Preset bar state
        std::vector<PresetEntry> presets;
        int currentPresetIndex = -1;
        bool presetDirty = false;
        bool internalMutation = false;

        // A/B compare state (0 = A, 1 = B)
        std::array<std::map<std::string, float>, 2> abSlots;
        bool abInitialized = false;
        int activeAbSlot = 0;

        // Cached static VU meter artwork (invalidated on bounds, display scale, Look, or active change)
        mutable juce::Image meterStaticCache;
        mutable juce::Rectangle<int> cachedMeterPxBounds;
        mutable float cachedMeterDisplayScale = 0.0f;
        mutable juce::String cachedMeterLookId;
        mutable bool cachedMeterActive = true;
        mutable int meterCacheRebuilds = 0;
        juce::Rectangle<int> cachedMeterDirtyRect;

        // Header controls
        std::unique_ptr<ActionButton> prevPresetButton;
        std::unique_ptr<PresetMenuButton> presetMenuButton;
        std::unique_ptr<ActionButton> nextPresetButton;
        std::unique_ptr<ActionButton> savePresetButton;
        std::unique_ptr<ActionButton> deletePresetButton;
        std::unique_ptr<ActionButton> browserPresetsButton;
        std::unique_ptr<ActionButton> abSlotAButton;
        std::unique_ptr<ActionButton> abSlotBButton;
        std::unique_ptr<ActionButton> abCopyButton;
        std::unique_ptr<ActionButton> headerOverflowButton;
        std::unique_ptr<ActiveSwitch> activeSwitch;

        // 7 Rotary Dials & 7 Editable Value Pills (indexed 0..6 matching ParamSpec 0..6: ratio..mix)
        std::array<std::unique_ptr<RotaryDial>, 7> knobs;
        std::array<std::unique_ptr<ValuePill>, 7> readouts;

        // Footer controls
        std::unique_ptr<ActionButton> controlsButton;
        std::unique_ptr<ActionButton> compactPageButton;
        std::unique_ptr<ActionButton> lookButton;
        std::unique_ptr<ActionButton> zoomButton;
        std::unique_ptr<ActionButton> helpButton;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Inline Controls Drawer covering all 8 parameters
        std::unique_ptr<ControlsDrawer> controlsDrawer;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrDiodeCrushView)
    };
}
