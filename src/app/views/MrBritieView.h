#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrBritie.h>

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
    /** Scalable native v5.1 editor for Mr Britie (ADR-0189): a classic British channel strip
        and dynamics processor in three stages laid out in signal order (Preamp | Channel | Dynamics).
        Pure vector drawing derived strictly from registered design tokens (zero hardcoded colours,
        zero non-ASCII source bytes) in a 940x440 base chassis scalable 50%..200%:
          - 75%..200%: all three module cards side by side (full rack).
          - 50%..74%: compact header, stage tabs (Preamp | Channel | Dynamics, Alt+1/2/3) and
            a bounded scroll viewport so every control stays legible and reachable.
        The host owns global Active/Bypass, the external sidechain source and the window scale;
        presets only ever change the 34 sound parameters. */
    class MrBritieView final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        MrBritieView (Studio&, model::Id effectId);
        ~MrBritieView() override;

        static constexpr int baseWidth = 940;
        static constexpr int baseHeight = 440;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;
        static constexpr float compactBelow = 0.75f;   ///< below this scale the tabbed compact layout is used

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
        [[nodiscard]] bool isCompact() const noexcept { return currentScale() < compactBelow; }

        /** Shows section tab 0..2 (compact layout only; never mutates processor state). */
        void selectTab (int index);
        [[nodiscard]] int activeTabIndex() const noexcept { return activeTab; }

        /** Controls drawer (all 34 parameters grouped by stage). */
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept { return dsp::mrBritie::paramCount; }

        /** Direct formatted value and exact entry helpers (shared by UI controls and tests). */
        [[nodiscard]] static juce::String formatParamValue (int paramIndex, float value);
        bool commitParamText (int paramIndex, const juce::String& text);
        [[nodiscard]] juce::String extKeyStatusText() const;
        [[nodiscard]] juce::String currentPresetLabel() const { return presetDisplayName; }
        [[nodiscard]] bool isHelpAvailable() const noexcept { return helpAvailable; }

        /** Test-only live telemetry injection (never driven by any clock or production demo). */
        void injectTelemetryForTest (const dsp::mrBritie::Telemetry& telemetry, bool live);
        void clearTelemetryOverrideForTest();

        /** Programmatic preset stepping, sidechain routing and user preset helpers for headless tests. */
        void stepPreset (int delta);
        void saveUserPreset (const juce::String& name);
        bool selectSidechainChannel (int mixerChannel);
        void clearOverload();

        /** The Help guide page as a standalone component (for screenshots); null if the guide is missing. */
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void lookAndFeelChanged() override;

    private:
        struct HeaderButton;
        struct PresetBar;
        struct KeySelectorButton;
        struct ActiveSwitch;
        struct ResizeHandle;
        struct Dial;
        struct Pill;
        struct GrMeter;
        struct IoMeter;
        struct Pane;
        struct ControlsDrawer;
        struct PresetEntry
        {
            juce::String name;
            std::map<std::string, float> params;
            bool readOnly = true;
        };

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();
        void layoutHeader (float s, bool compact);
        void rebuildSidechainItems();
        void showSidechainMenu (juce::Component& anchor);
        void reloadPresets();
        void applyPresetByIndex (int idx);
        void promptSaveUserPreset();
        void updatePresetLabel (const std::map<std::string, float>& live);
        void showScaleMenu (juce::Component& anchor);
        void showHelp();
        void syncTelemetryDisplay (const dsp::mrBritie::Telemetry& tel, bool live, bool instant);

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effectConst() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setParamWithGesture (int index, float value);
        void toggleParam (int index);
        void beginGesture (int index, bool begin);
        [[nodiscard]] float param (int index) const noexcept;
        [[nodiscard]] bool stageEngaged (int paramIndex) const noexcept;
        [[nodiscard]] juce::Colour stageAccent (int sectionIndex) const noexcept;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool helpAvailable = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        int activeTab = 0;
        int sidechainSource = -1;
        float compShown = 0.0f, limShown = 0.0f, inShown = -96.0f, outShown = -96.0f;
        dsp::mrBritie::Telemetry lastTel;
        bool lastLive = false;
        bool telemetryOverride = false;
        dsp::mrBritie::Telemetry overrideTel;
        bool overrideLive = false;
        std::array<float, 34> values {};
        juce::String sidechainSignature;
        juce::String sidechainDisplayText { "Internal" };
        juce::String presetDisplayName { "Init / Clean" };
        bool presetModified = false;

        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1;
        juce::String lastLoadedPresetName;

        // Header controls (single 42 px v5.1 top bar)
        std::unique_ptr<Pill> pathPill;
        std::unique_ptr<PresetBar> presetBar;
        std::unique_ptr<HeaderButton> savePresetButton;
        std::unique_ptr<KeySelectorButton> keyButton;
        std::unique_ptr<HeaderButton> sizeButton;
        std::unique_ptr<HeaderButton> helpButton;
        std::unique_ptr<HeaderButton> controlsButton;
        std::unique_ptr<ActiveSwitch> activeSwitch;
        std::array<std::unique_ptr<Pill>, 3> tabPills;

        juce::Viewport viewport;
        std::unique_ptr<Pane> pane;
        std::unique_ptr<ControlsDrawer> controlsDrawer;
        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrBritieView)
    };
}
