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
    /** Custom scalable native editor for Mr Britie (ADR-0189): a classic British compressor
        strip in three stages, laid out in signal order (Preamp | Channel | Dynamics).
        Pure vector drawing from design tokens only (no bitmaps, no literal colours), in a
        940x440 base chassis scalable 50%..200%:
          - 75%..200%: all three modules side by side (full rack).
          - 50%..74%: compact header, section tabs (Preamp | Channel | Dynamics) and a bounded
            scrolling viewport, so no label overlaps and every control stays reachable.
        The host owns global bypass, the external key source and the window scale; presets only
        ever change sound parameters. */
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

        /** Shows section tab 0..2 (compact layout only; used by the tab buttons and screenshots). */
        void selectTab (int index);
        /** The Help guide page as a standalone component (for screenshots); null if the guide is missing. */
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void lookAndFeelChanged() override;

    private:
        struct ResizeHandle;
        struct Dial;
        struct Pill;
        struct GrMeter;
        struct IoMeter;
        struct Pane;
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
        void reloadPresets();
        void applyPresetByIndex (int idx);
        void stepPreset (int delta);
        void promptSaveUserPreset();
        void saveUserPreset (const juce::String& name);
        void updatePresetLabel (const std::map<std::string, float>& live);
        void showScaleMenu (juce::Component& anchor);
        void showHelp();
        void clearOverload();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void toggleParam (int index);
        void beginGesture (int index, bool begin);
        [[nodiscard]] float param (int index) const noexcept;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        int activeTab = 0;
        int sidechainSource = -1;
        float compShown = 0.0f, limShown = 0.0f, inShown = -96.0f, outShown = -96.0f;
        dsp::mrBritie::Telemetry lastTel;
        bool lastLive = false;
        std::array<float, 34> values {};
        juce::String sidechainSignature;

        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1;
        juce::String lastLoadedPresetName;

        // Header
        juce::TextButton prevPresetButton { "<" };
        juce::TextButton presetButton { "Init / Clean" };
        juce::TextButton nextPresetButton { ">" };
        juce::TextButton savePresetButton { "Save" };
        juce::ComboBox keyBox;
        juce::TextButton sizeButton { "100%" };
        juce::TextButton helpButton { "Help" };
        std::unique_ptr<Pill> pathPill;
        std::unique_ptr<Pill> bypassPill;
        std::array<std::unique_ptr<Pill>, 3> tabPills;

        juce::Viewport viewport;
        std::unique_ptr<Pane> pane;
        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrBritieView)
    };
}
