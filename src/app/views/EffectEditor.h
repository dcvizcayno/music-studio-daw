#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"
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
        static constexpr int standardWidth = PluginChrome::standardWidth;
        static constexpr int standardHeight = PluginChrome::standardHeight;
        static constexpr float minScale = 0.5f, maxScale = 2.0f, defaultScale = 1.0f;
        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }

        /** Exposed for tests & header verification: switches active A/B bank (never overwrites). */
        void selectBank (int bankIndex);
        /** Copies active bank into inactive bank (A -> B or B -> A). */
        void copyActiveBankToOther();
        /** Restores ONLY the active bank to the currently loaded preset (preserves other bank & outer bypass + native Undo). */
        void restoreActiveBankToPreset();
        [[nodiscard]] int activeBankIndex() const noexcept;
        /** Opens/closes the bounded scrollable Controls Drawer listing all 1..N parameters. */
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] int visiblePrimaryControlCount() const noexcept { return cells.size(); }
        [[nodiscard]] juce::String currentPresetLabel() const;

    private:
        struct Cell;

        void projectChanged() override;
        void timerCallback() override;
        void refresh();
        model::Effect* effect();
        int channel() const;
        float readParam (const char* id, float fallback) const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);

        void paintVisualizationDeck (juce::Graphics& g, juce::Rectangle<float> deck, float scale) const;
        void paintEqVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintFilterVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintDynamicsVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintAnalogVuVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintReverbVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintDelayVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintModulationVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintSaturatorVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;
        void paintPitchVisualization (juce::Graphics& g, juce::Rectangle<float> inner, float scale) const;

        Studio& studio;
        model::Id effectId;
        dsp::EffectType fxType;
        std::unique_ptr<PluginChrome> chrome;
        juce::OwnedArray<Cell> cells;

        float reductionDb = 0.0f;
        bool hasReduction = false;
        float uiScale = 1.0f;
        int baseWidth = standardWidth, baseHeight = standardHeight;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectEditor)
    };
}
