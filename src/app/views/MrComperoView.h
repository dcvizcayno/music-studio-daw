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
#include <string>
#include <utility>
#include <vector>

namespace ms::app
{
    /** Custom pure-vector dual-stage rack editor for "Mr Compero" (ADR-0187).
        Two serial compressor stages (STAGE 1 INTERNAL, STAGE 2 INTERNAL / EXTERNAL) with
        independently blendable VCA, FET, and OPTO circuits per stage, warm cream-backlit
        analog GR VU meters driven at 30 Hz from lock-free telemetry, global gain-compensated
        INPUT drive, PDC-aligned MIX, clickable "MR COMPERO" logo toggling 4x oversampling,
        DAW preset bar (12 factory + user .mseffect presets, Init/Save/Delete/Browser),
        Stage 2 external sidechain routing, Undo-safe A/B compare + Copy, bidirectional
        POWER <-> host bypass sync, and 50%-200% aspect-locked corner resizer. */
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

        /** Called when the user drags the bottom-right corner handle or chooses a zoom level. */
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
        struct ResizeHandle;
        struct HardwareKnob;
        struct HardwarePushButton;
        struct OversampleLogoButton;

        struct PresetEntry
        {
            juce::String name;
            juce::String group;
            bool isFactory = true;
            std::vector<float> values;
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

        void wireKnob (HardwareKnob&, const char* paramId);
        void togglePower();
        void toggleBoolParam (const char* paramId);

        // Preset bar & user preset management
        void reloadPresets();
        void syncPresetSelection (const model::Effect&);
        void applyPreset (int index);
        void stepPreset (int delta);
        void resetToInit();
        void askToSaveUserPreset();
        void askToDeleteUserPreset();

        // Undo-safe A/B compare & copy
        void captureActiveSlot (const model::Effect&);
        void switchAbSlot (int targetSlot);
        void copyAbSlot();

        // Painting helpers
        void paintHeader (juce::Graphics&, float ox, float oy, float s) const;
        void paintRackChassis (juce::Graphics&, float ox, float oy, float s) const;
        void paintStagePanel (juce::Graphics&, int stageIndex, float ox, float oy, float s) const;
        void paintAnalogVuMeter (juce::Graphics&, juce::Rectangle<float> bounds, float grDb,
                                 bool stageActive, bool unitBypassed, float s) const;
        void paintLiveDragOverlay (juce::Graphics&, float ox, float oy, float s) const;
        void showScaleMenu (juce::Point<int> screenPoint);

        [[nodiscard]] juce::String blendSummaryText (bool vca, bool fet, bool opto) const;
        [[nodiscard]] juce::String formatParamValue (const char* paramId, double val) const;

        Studio& studio;
        model::Id effectId;

        // Top DAW header bar controls
        juce::TextButton prevPresetBtn { "<" };
        juce::TextButton nextPresetBtn { ">" };
        juce::ComboBox presetBox;
        juce::TextButton initPresetBtn { "Init" };
        juce::TextButton savePresetBtn { "Save" };
        juce::TextButton deletePresetBtn { "Del" };
        juce::TextButton presetsBrowserBtn { "Presets..." };
        juce::ComboBox keyBox;
        ui::PillToggle slotABtn { "A", ui::colour::accent };
        ui::PillToggle slotBBtn { "B", ui::colour::accent };
        juce::TextButton copyABBtn { "Copy" };
        ui::PillToggle headerPowerBtn { "ACTIVE", ui::colour::success };

        // Stage 1 hardware controls
        std::unique_ptr<HardwareKnob> s1ThreshKnob;
        std::unique_ptr<HardwareKnob> s1RatioKnob;
        std::unique_ptr<HardwareKnob> s1AttackKnob;
        std::unique_ptr<HardwareKnob> s1ReleaseKnob;
        std::unique_ptr<HardwareKnob> s1MakeupKnob;
        std::unique_ptr<HardwareKnob> s1HpfKnob;
        std::unique_ptr<HardwareKnob> inputGainKnob;
        std::unique_ptr<HardwareKnob> mixKnob;
        std::unique_ptr<HardwarePushButton> s1PowerBtn;
        std::unique_ptr<HardwarePushButton> s1VcaBtn;
        std::unique_ptr<HardwarePushButton> s1FetBtn;
        std::unique_ptr<HardwarePushButton> s1OptoBtn;

        // Stage 2 hardware controls
        std::unique_ptr<HardwareKnob> s2ThreshKnob;
        std::unique_ptr<HardwareKnob> s2RatioKnob;
        std::unique_ptr<HardwareKnob> s2AttackKnob;
        std::unique_ptr<HardwareKnob> s2ReleaseKnob;
        std::unique_ptr<HardwareKnob> s2MakeupKnob;
        std::unique_ptr<HardwareKnob> s2HpfKnob;
        std::unique_ptr<HardwarePushButton> s2ExtBtn;
        std::unique_ptr<HardwarePushButton> s2VcaBtn;
        std::unique_ptr<HardwarePushButton> s2FetBtn;
        std::unique_ptr<HardwarePushButton> s2OptoBtn;

        // Bottom-right logo 4x OS toggle & corner resizer
        std::unique_ptr<OversampleLogoButton> oversampleBtn;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Synced UI state
        bool bypassed = false;
        bool s1Vca = true, s1Fet = false, s1Opto = false;
        bool s2Vca = false, s2Fet = false, s2Opto = true;
        bool s2Ext = false;
        bool oversample4x = false;
        int sidechainChannel = -1;
        juce::String sidechainName;

        // Lock-free telemetry & smoothed VU ballistics
        dsp::mrCompero::Telemetry telemetry {};
        float s1MeterGrDb = 0.0f;
        float s2MeterGrDb = 0.0f;

        // Preset state
        std::vector<PresetEntry> presets;
        int activePresetIndex = -1;
        bool presetDirty = false;
        bool syncingPresetUi = false;

        // Undo-safe A/B compare state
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

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrComperoView)
    };
}
