#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrMuComp.h>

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
    /** Custom scalable native editor for Mr MUComp (ADR-0185): zero-latency Vari-Mu tube
        dynamics compressor with embedded ADAA.
        Pure JUCE vector graphics (zero bitmaps) in a 720x360 (2:1) aspect-locked chassis
        scalable from 50% (360x180) to 200% (1440x720):
          - Top DAW header strip: Sidechain Source selector, Undo-safe A/B Compare + Copy,
            Presets selector (Prev < / Next > / Presets browser + dirty * indicator), and
            ACTIVE / BYPASSED pill.
          - Vintage brushed gunmetal-slate faceplate: warm-backlit analog GR VU meter (0..-20 dB,
            30 Hz ballistics), metallic I/O & EXT SC bat-handle toggles, fluted bakelite INPUT,
            THRESHOLD (0..10 numbered dial), SC FILTER, DC, OUTPUT & MIX knobs, 6-position
            chicken-head TIME CONSTANT selector, branding silkscreen, and bottom-right corner
            resize handle. */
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
        struct ResizeHandle;
        struct BakeliteKnob;
        struct HardwareToggle;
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
        void refresh();
        void reloadPresets();
        void rebuildPresetMenu();
        void applyPresetByIndex (int idx);
        void promptSaveUserPreset();
        void saveUserPreset (const juce::String& name);
        void deleteSelectedUserPreset();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (BakeliteKnob&, const char* paramId);
        void selectSlot (int targetSlot);
        void copyActiveSlotToOther();
        void stepPreset (int delta);
        void showScaleMenu (juce::Point<int> screenPoint);
        void updatePresetIndicator (const std::map<std::string, float>& liveParams);

        void paintFaceplate (juce::Graphics&, float ox, float oy, float s) const;
        void paintRackBolt (juce::Graphics&, float cx, float cy, float r) const;
        void paintVuMeter (juce::Graphics&, juce::Rectangle<float> bezel, float s) const;
        void paintDialScales (juce::Graphics&, float ox, float oy, float s) const;
        void paintStatusLeds (juce::Graphics&, float ox, float oy, float s) const;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool extScOn = false;
        int sidechainChannel = -1;
        float reductionDb = 0.0f;
        bool draggingScale = false;
        float liveDragScale = 1.0f;

        // Per-editor A/B compare slots (Undo-safe via studio.checkpoint())
        std::array<std::map<std::string, float>, 2> abSlots {};
        int activeSlot = 0;
        bool abInitialized = false;
        bool switchingSlot = false;

        // Cached preset catalog for dropdown, Prev/Next stepping, Save/Del & dirty * indicator
        std::vector<PresetEntry> presetEntries;
        int activePresetIndex = -1;
        int lastLoadedPresetIndex = -1;
        juce::String activePresetName;
        juce::String lastLoadedPresetName;
        bool presetDirty = false;

        // Top DAW wrapper header controls
        juce::TextButton prevPresetButton { "<" };
        juce::ComboBox presetBox;
        juce::TextButton nextPresetButton { ">" };
        juce::TextButton savePresetButton { "Save" };
        juce::TextButton deletePresetButton { "Del" };
        juce::TextButton presetsButton { "Presets..." };
        juce::ComboBox keyBox;
        ui::PillToggle slotAButton { "A", ui::colour::accent };
        ui::PillToggle slotBButton { "B", ui::colour::accent };
        juce::TextButton abCopyButton { "A -> B" };
        ui::PillToggle powerButton { "ACTIVE", ui::colour::success };

        // Vintage hardware faceplate controls (pure vector)
        std::unique_ptr<HardwareToggle> ioToggle;
        std::unique_ptr<BakeliteKnob> inputKnob;
        std::unique_ptr<BakeliteKnob> thresholdKnob;
        std::unique_ptr<BakeliteKnob> timeConstKnob;
        std::unique_ptr<BakeliteKnob> scFilterKnob;
        std::unique_ptr<BakeliteKnob> dcBiasKnob;
        std::unique_ptr<BakeliteKnob> outputKnob;
        std::unique_ptr<HardwareToggle> extScToggle;
        std::unique_ptr<BakeliteKnob> mixKnob;
        std::unique_ptr<ResizeHandle> resizeHandle;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrMuCompView)
    };
}
