#pragma once

#include "ViewUtils.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/Effects.h>

#include <map>
#include <string>
#include <vector>

namespace ms::app
{
    /** Editor for one built-in effect: a knob per parameter, on/off, sidechain key and a
        gain-reduction meter for dynamics. Edits go through Studio, so they undo.
        Shown in its own window that stays above the app (ADR-0088). */
    class EffectEditor final : public juce::Component,
                               private Studio::Listener,
                               private juce::Timer
    {
    public:
        EffectEditor (Studio&, model::Id effectId);
        ~EffectEditor() override;

        /** Opens the editor for a built-in effect in its own window, or the plugin window for a
            plugin effect (ADR-0088). Several stay open at once, above the app; an editor already
            open comes to the front. It reopens where it was last, else near `anchor`. */
        static void open (Studio&, model::Id effectId, juce::Component& anchor);
        /** Closes one built-in effect window if open (used when the effect is removed or undone). */
        static void close (model::Id effectId);
        /** Closes every built-in effect window (a new or opened song, quitting). */
        static void closeAll();
        /** Effects whose window is open. */
        [[nodiscard]] static std::vector<model::Id> openEffects();

        /** A setting as the editor shows it ("90 Hz", "-2.5 dB", "45%"). */
        static juce::String formatValue (const dsp::ParamSpec&, double);

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;

        /** Scale callback invoked when resizing 50%..200% via grip or Zoom menu. */
        std::function<void (float)> onScaleRequested;
        [[nodiscard]] float currentScale() const noexcept { return uiScale; }
        static constexpr float minScale = 0.5f, maxScale = 2.0f, defaultScale = 1.0f;
        [[nodiscard]] static float clampScale (float s) noexcept { return juce::jlimit (minScale, maxScale, s); }

        /** Exposed for tests & header verification: switches active A/B bank (never overwrites). */
        void selectBank (int bankIndex);
        /** Copies active bank into inactive bank (A -> B or B -> A). */
        void copyActiveBankToOther();
        /** Restores ONLY the active bank to the currently loaded preset (preserves other bank & outer bypass + native Undo). */
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept { return activeBank; }

    private:
        struct Cell;
        struct ResizeGrip;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        void reloadPresetList();
        void stepPreset (int delta);
        void showZoomMenu (juce::Point<int> screenPos);
        void syncBankActionLabels();
        model::Effect* effect();
        int channel() const;
        juce::String channelLabel() const;
        ui::tabler::Icon familyIcon() const noexcept;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        Studio& studio;
        model::Id effectId;
        dsp::EffectType fxType;
        juce::OwnedArray<Cell> cells;

        // Shared v5 header controls (ADR-0195)
        juce::TextButton prevPresetBtn { "<" };
        juce::TextButton presetsButton { "Presets" };
        juce::TextButton nextPresetBtn { ">" };
        juce::TextButton restorePresetBtn { "Restore" };
        ui::Segmented abSelector { { { "A", {}, "Bank A" }, { "B", {}, "Bank B" } } };
        juce::TextButton copyAbBtn { "A -> B" };
        ui::PillSwitch onButton { "Active", "Bypassed", ui::colour::success };
        juce::TextButton zoomBtn { "100%" };
        std::unique_ptr<ResizeGrip> resizeGrip;
        juce::ComboBox keyBox;

        // A/B comparison & preset restore state
        int activeBank = 0; // 0 = A, 1 = B
        std::map<std::string, float> bankParams[2];
        bool bankInitialised[2] { false, false };
        struct PresetEntry { juce::String name; std::map<std::string, float> params; };
        std::vector<PresetEntry> presetList;
        int currentPresetIndex = -1;
        std::map<std::string, float> loadedPresetBaseline;
        juce::String loadedPresetName { "Init / Default" };

        float reductionDb = 0.0f;
        bool hasReduction = false;
        float uiScale = 1.0f;
        int baseWidth = 0, baseHeight = 0;

        static constexpr int cellWidth = 84, cellHeight = 104, columns = 4, pad = 16, headerHeight = 86;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectEditor)
    };
}
