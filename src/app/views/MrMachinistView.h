#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrMachinist.h>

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
    /** Custom scalable native v5.1 editor for Mr Machinist (ADR-0190):
        900x390 logical client area, aspect-locked 50%..200% with compact presentation below 75%.
        Pure vector drawing derived solely from registered design tokens (no bitmaps, no literal hex colours):
          - Header (y 0..55): Tabler tape badge, title/subtitle, < | searchable preset browser | >,
            Reset (Init / Clean), A|B comparison banks, directional A->B / B->A copy, single host Active/Bypassed switch.
          - Top strip (y 65..227): read-only twin-reel transport deck (animates only during active host playback,
            half speed at 7.5 IPS, differential hub ratio, frozen on bypass/hidden/reduced motion),
            illuminated analog tape VU meter (-20..+3 VU, 0 VU = -18 dBFS, High Contrast dark face, parked on bypass),
            and Tape speed (7.5 / 15 IPS) + 20-segment Drive activity + Output peak + clickable latching Overload row.
          - Lower control row (y 235..352): Signal Path (Input, Drive, Output) + Calibration (Wow / flutter, Noise, Bias),
            6 vector dials with clickable inline numeric value fields and keyboard/fine-drag/undo/automation bindings.
          - Footer (y 358..389): Controls - 7 inline scrollable drawer, Save, user-only Delete, Help guide,
            real host channel context, family label (or 0 VU = -18 dBFS in compact), scale menu, and corner resize grip.
        The host owns bypass and window scale; presets, Reset, and A/B banks modify only the 7 sound parameters. */
    class MrMachinistView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        MrMachinistView (Studio&, model::Id effectId);
        ~MrMachinistView() override;

        static constexpr int baseWidth = 900;
        static constexpr int baseHeight = 390;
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
        /** Compact below 75%; a small tolerance absorbs integer rounding at exactly 75%. */
        [[nodiscard]] static bool scaleIsCompact (float s) noexcept { return s < compactBelow - 0.004f; }
        [[nodiscard]] bool isCompact() const noexcept { return scaleIsCompact (currentScale()); }

        /** Forces meter and OVERLOAD state for screenshots and tests; stays active until cleared. */
        void setPreviewTelemetry (float vuDb, bool overload, float driveActivity);
        void setPreviewTelemetryFull (float vuDb, float outputPeakDb, bool overload, float driveActivity, bool transportPlaying = false);
        void clearPreviewTelemetry();

        /** The Help guide page as a standalone component (for screenshots); null if missing. */
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        // Pure v5.1 formatting, parsing & geometry helpers (callable in headless tests)
        [[nodiscard]] static float vuNeedleAngleDeg (float vuDb) noexcept;
        [[nodiscard]] static juce::String formatParamDisplay (int index, float value);
        [[nodiscard]] static std::optional<float> parseParamInput (int index, const juce::String& text);
        [[nodiscard]] static juce::String formatVuReadout (float vuDb, bool isBypassed);
        [[nodiscard]] static juce::String formatPeakReadout (float peakDb, bool isBypassed);

        // Programmatic UI actions & read-only state inspection (used by UI tests)
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        [[nodiscard]] int activeBankIndex() const noexcept { return activeBank; }
        void resetToInitClean();
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept { return 7; }
        [[nodiscard]] bool canDeleteCurrentPreset() const noexcept;
        bool saveUserPresetDirect (const juce::String& name);
        bool deleteCurrentUserPresetDirect();
        void triggerClearOverload();
        void stepTimerForTest (double dtMs);

        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] juce::String currentChannelContextLabel() const;
        [[nodiscard]] float supplyReelAngleDeg() const noexcept;
        [[nodiscard]] float takeupReelAngleDeg() const noexcept;
        [[nodiscard]] float displayedVuDb() const noexcept { return vuShown; }
        [[nodiscard]] bool displayedOverload() const noexcept { return ! bypassed && lastLive && lastTel.overload; }
        [[nodiscard]] bool isBypassedState() const noexcept { return bypassed; }

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void lookAndFeelChanged() override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct ResizeHandle;
        struct ActionButton;
        struct PresetPickerButton;
        struct BankToggle;
        struct ActiveSwitch;
        struct SpeedSwitch;
        struct OverloadButton;
        struct ReelDeck;
        struct VuMeter;
        struct StatusPanel;
        struct DialControl;
        struct ControlsDrawer;

        struct PresetEntry
        {
            juce::String name;
            std::map<std::string, float> params;
            bool readOnly = true;
            juce::File file;
        };

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void advanceMetersAndReels (double dtMs, bool forceImmediate);
        void refresh();
        void reloadPresets();
        void applyPresetByIndex (int idx);
        void stepPreset (int delta);
        void promptSaveUserPreset();
        void promptDeleteUserPreset();
        void updatePresetLabel (const std::map<std::string, float>& live);
        void showScaleMenu (juce::Component& anchor);
        void showHelp();
        void clearOverload();
        void syncControls();
        void invalidateStaticCaches();

        [[nodiscard]] model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setChoice (int index, float value);
        void beginGesture (int index, bool begin);
        [[nodiscard]] float param (int index) const noexcept;
        void syncActiveBankFromValues();

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        float vuShown = -40.0f;
        float peakShown = -96.0f;
        float activityShown = 0.0f;
        double reelRollDeg = 0.0;
        double reducedMotionAccumMs = 0.0;
        juce::uint32 lastTickMs = 0;

        dsp::mrMachinist::Telemetry lastTel;
        bool lastLive = false;
        bool previewActive = false;
        bool previewTransportPlaying = false;
        dsp::mrMachinist::Telemetry previewTel;

        std::array<float, 7> values {};
        int activeBank = 0;
        std::array<std::array<float, 7>, 2> bankValues {};
        std::array<bool, 2> bankInitialised { false, false };

        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1;
        juce::String lastLoadedPresetName { "Init / Clean" };
        juce::String shownPresetLabel { "Init / Clean" };

        // Header controls
        std::unique_ptr<ActionButton> prevPresetBtn;
        std::unique_ptr<PresetPickerButton> presetBtn;
        std::unique_ptr<ActionButton> nextPresetBtn;
        std::unique_ptr<ActionButton> resetBtn;
        std::unique_ptr<BankToggle> bankToggle;
        std::unique_ptr<ActionButton> copyBankBtn;
        std::unique_ptr<ActiveSwitch> activeSwitch;

        // Upper deck panels
        std::unique_ptr<ReelDeck> reelDeck;
        std::unique_ptr<VuMeter> vuMeter;
        std::unique_ptr<StatusPanel> statusPanel;

        // Lower 6 rotary dials
        std::array<std::unique_ptr<DialControl>, 6> dials; // order: input, drive, output, wowFlutter, noise, bias

        // Footer controls
        std::unique_ptr<ActionButton> controlsBtn;
        std::unique_ptr<ActionButton> saveBtn;
        std::unique_ptr<ActionButton> deleteBtn;
        std::unique_ptr<ActionButton> helpBtn;
        std::unique_ptr<ActionButton> sizeBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Inline Controls - 7 drawer
        std::unique_ptr<ControlsDrawer> controlsDrawer;

        // Cached transform from last resized() so paint(), layout, and hit-testing share one coordinate space.
        float uiScale = 1.0f;
        float originX = 0.0f;
        float originY = 0.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrMachinistView)
    };
}
