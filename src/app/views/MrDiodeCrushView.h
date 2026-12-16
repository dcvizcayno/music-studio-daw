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
#include <string>
#include <vector>

namespace ms::app
{
    /** Custom pure-vector scalable native editor for Mr Di-ODECrush (ADR-0186):
        "Versatile Diode-Bridge Compressor!"
        - Base size: 720 x 360 px (2:1), smooth aspect-locked 50%-200% corner handle resizer
          persisted via setup::key::mrDiodeCrushDefaultScale and model::Effect::windowScale.
        - Top DAW Header Bar (y: 0..34): Prev/Next preset cycling, Preset selector with dirty (*)
          indicator, Save / Delete user preset (factory presets protected), Presets... browser,
          Undo-safe A/B Compare + Copy, live GR readout, and Host Bypass pill synced bidirectionally
          with the faceplate POWER switch.
        - Weathered slate-blue vintage steel faceplate (y: 34..360) with cream technical border
          boxes, 7 custom fluted ivory-cap vector knobs (ratio, threshold, attack, recovery,
          sc filter, gain, mix), illuminated ruby-red square POWER switch, vintage silkscreen
          branding, and dark-bezel dB COMPRESSION VU meter (0..20 dB) with smooth 30 Hz ballistics. */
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

        /** Called when the user drags the bottom-right corner handle or picks a zoom level. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;

    private:
        struct DiodeKnob;
        struct PowerSwitch;
        struct PresetMenuButton;
        struct HeaderButton;
        struct ResizeHandle;

        struct PresetEntry
        {
            juce::String name;
            juce::String group;
            juce::String description;
            std::vector<float> values;
            bool isFactory = true;
            juce::File file;
        };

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
        [[nodiscard]] bool isEffectActive() const noexcept { return ! hostBypassed && powerParam >= 0.5f; }

        void reloadPresetList();
        void updatePresetDirtyState();
        void applyPresetByIndex (int idx);
        void stepPreset (int delta);
        void openPresetDropdown (juce::Component& anchor);
        void askToSaveUserPreset();
        void askToDeleteUserPreset();
        [[nodiscard]] std::map<std::string, float> captureCurrentParams() const;

        void selectAbSlot (int slotIndex);
        void copyAbSlot();

        void showScaleMenu (juce::Point<int> screenPoint);
        [[nodiscard]] juce::String formatParamValue (int knobIdx, double v) const;

        void drawFaceplateTexture (juce::Graphics&, juce::Rectangle<float> plate, float s) const;
        void drawKnobScaleAndTicks (juce::Graphics&, int knobIdx, float ox, float oy, float s, bool active) const;
        void drawVuMeter (juce::Graphics&, juce::Rectangle<float> bounds, float s, bool active) const;

        Studio& studio;
        model::Id effectId;

        // Live state
        bool hostBypassed = false;
        float powerParam = 1.0f;
        float vuReductionDb = 0.0f;   ///< smoothed positive dB compression 0..20
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        // Preset bar state
        std::vector<PresetEntry> presets;
        int currentPresetIndex = -1;
        bool presetDirty = false;
        bool internalMutation = false;

        // A/B compare state (0 = A, 1 = B)
        std::array<std::map<std::string, float>, 2> abSlots;
        bool abInitialized = false;
        int activeAbSlot = 0;

        // Top DAW header bar controls
        std::unique_ptr<HeaderButton> prevPresetButton;
        std::unique_ptr<PresetMenuButton> presetMenuButton;
        std::unique_ptr<HeaderButton> nextPresetButton;
        std::unique_ptr<HeaderButton> savePresetButton;
        std::unique_ptr<HeaderButton> deletePresetButton;
        std::unique_ptr<HeaderButton> browserPresetsButton;
        std::unique_ptr<HeaderButton> abSlotAButton;
        std::unique_ptr<HeaderButton> abSlotBButton;
        std::unique_ptr<HeaderButton> abCopyButton;
        ui::PillToggle hostBypassButton { "ACTIVE", ui::colour::success };

        // Faceplate controls (indices 0..6 correspond to ratio..mix)
        std::array<std::unique_ptr<DiodeKnob>, 7> knobs;
        std::unique_ptr<PowerSwitch> powerSwitch;
        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrDiodeCrushView)
    };
}
