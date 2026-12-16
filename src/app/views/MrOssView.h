#pragma once

#include "ViewUtils.h"

#include <ms/dsp/MrOss.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ms::app
{
    /** Custom pure-vector vintage tube limiting amplifier editor for "Mr OSS" (ADR-0188).
        Features a matte charcoal-olive metallic hardware chassis, large skirted bakelite
        INPUT/OUTPUT dials with matte off-white caps, fluted RATIO/ATTACK/RELEASE/MIX and
        4-control DETECTOR (HPF, MID F., MID G., HF / FLAT) rotary knobs, machined metallic
        INTERSTAGE / POWER / EXT-SC toggle switches, center warm cream-backlit Analog GR VU
        meter driven at 30 Hz from lock-free telemetry, clickable MR OSS logo toggling 4x
        oversampling with non-blocking toast feedback, slim dark top bezel with categorized
        preset browser, Undo-safe A/B compare + Copy, external sidechain routing, bidirectional
        POWER <-> host bypass sync, and 50%-200% aspect-locked corner resizer. */
    class MrOssView final : public juce::Component,
                            private Studio::Listener,
                            private juce::Timer
    {
    public:
        MrOssView (Studio&, model::Id effectId);
        ~MrOssView() override;

        static constexpr int baseWidth = 840;
        static constexpr int baseHeight = 430;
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
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;

    private:
        struct ResizeHandle;
        struct HardwareKnob;
        struct MetallicToggle;
        struct OversampleBadge;
        struct PresetMenuButton;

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
        void toggleBoolParam (const char* paramId, float defaultVal);
        void toggleOversampling();

        // Preset bar & categorized popup menu
        void reloadPresets();
        void syncPresetSelection (const model::Effect&);
        void showCategorizedPresetMenu();
        void applyPreset (int index);
        void stepPreset (int delta);
        void resetToInit();
        void askToSaveUserPreset();
        void askToDeleteUserPreset();

        // Undo-safe A/B compare & copy
        void captureActiveSlot (const model::Effect&);
        void switchAbSlot (int targetSlot);
        void copyAbSlot();

        // Toast & Zoom menus
        void showToast (const juce::String& message);
        void showScaleMenu (juce::Point<int> screenPoint);

        // Painting helpers (pure vector JUCE)
        void paintTopBezel (juce::Graphics&, float ox, float oy, float s) const;
        void paintChassis (juce::Graphics&, float ox, float oy, float s) const;
        void paintRackScrew (juce::Graphics&, float cx, float cy, float r) const;
        void paintAnalogVuMeter (juce::Graphics&, juce::Rectangle<float> bezel, float s) const;
        void paintFaceplateMarkings (juce::Graphics&, float ox, float oy, float s) const;
        void paintStatusLeds (juce::Graphics&, float ox, float oy, float s) const;
        void paintOverlays (juce::Graphics&, float ox, float oy, float s) const;

        [[nodiscard]] juce::String formatParamValue (const char* paramId, double val, bool verbose) const;

        Studio& studio;
        model::Id effectId;

        // Slim dark top bezel controls
        juce::TextButton prevPresetBtn { "<" };
        std::unique_ptr<PresetMenuButton> presetMenuBtn;
        juce::TextButton nextPresetBtn { ">" };
        juce::TextButton savePresetBtn { "Save" };
        juce::TextButton initPresetBtn { "Init" };
        juce::TextButton deletePresetBtn { "Del" };
        ui::PillToggle slotABtn { "A", ui::colour::accent };
        ui::PillToggle slotBBtn { "B", ui::colour::accent };
        juce::TextButton copyABBtn { "A>B" };
        juce::ComboBox keyBox;
        juce::TextButton sizeMenuBtn { "Size 100%" };

        // Top row faceplate controls
        std::unique_ptr<MetallicToggle> interstageToggle;
        std::unique_ptr<HardwareKnob> inputKnob;
        std::unique_ptr<HardwareKnob> ratioKnob;
        std::unique_ptr<HardwareKnob> attackKnob;
        std::unique_ptr<HardwareKnob> outputKnob;
        std::unique_ptr<HardwareKnob> releaseKnob;
        std::unique_ptr<MetallicToggle> powerToggle;

        // Bottom row faceplate controls (Detector strip, 4x OS badge, Mix, Ext-SC)
        std::unique_ptr<HardwareKnob> hpfKnob;
        std::unique_ptr<HardwareKnob> midFreqKnob;
        std::unique_ptr<HardwareKnob> midGainKnob;
        std::unique_ptr<HardwareKnob> hfKnob;
        std::unique_ptr<OversampleBadge> oversampleBadge;
        std::unique_ptr<HardwareKnob> mixKnob;
        std::unique_ptr<MetallicToggle> extScToggle;

        // Bottom-right aspect-locked corner resize grip
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Synced hardware state
        bool bypassed = false;
        bool interstageIn = true;
        bool extScOn = false;
        bool oversample4x = false;
        int sidechainChannel = -1;
        juce::String sidechainName;

        // 30 Hz lock-free telemetry & smoothed analog VU ballistics
        dsp::mrOss::Telemetry telemetry {};
        float meterGrDb = 0.0f;
        float meterHfDb = 0.0f;

        // Preset state
        std::vector<PresetEntry> presets;
        int activePresetIndex = -1;
        bool presetDirty = false;

        // Undo-safe A/B compare state
        std::array<std::map<std::string, float>, 2> abSlots;
        std::array<bool, 2> abBypassed { false, false };
        int activeAbSlot = 0;
        bool abInitialized = false;

        // Live floating drag readout tooltip state
        juce::String activeDragLabel;
        juce::String activeDragValue;
        juce::Point<float> activeDragAnchor;
        bool showingDragTip = false;
        bool dragFineMode = false;

        // Non-blocking oversampling toast state (~1.8 s at 30 Hz = 54 ticks)
        juce::String toastText;
        int toastTicksRemaining = 0;

        // Corner resize state
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrOssView)
    };
}
