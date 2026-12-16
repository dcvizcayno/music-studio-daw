#pragma once

#include "ViewUtils.h"

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrBoss.h>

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
    /** Custom scalable native editor for Mr Boss (ADR-0191), "Mock-up 1 - Studio Standard" of the v2 design
        framework: a 960x508 vector chassis scalable 50%..200% by an aspect-locked bottom-right handle.
        Pure vector drawing from design tokens only (no bitmaps, no literal colours, accent and text fall
        back to `text` whenever their contrast would drop below 3:1 / 4.5:1 in the active look):
          - Header (y 0..79): brand glyph, title, preset navigator, A / B compare, Active / Bypass power,
            compact Size menu and Help.
          - Upper panel (y 79..301): live MID-TARGETED RESPONSE curve (left) and TRANSFER + HARMONICS scope (right),
            animated from the lock-free audio telemetry and static when idle or when reduced motion is on.
          - Lower strip (y 311..443): Type, Drive, Mix and Out dials.
          - Footer (y 460..494): six TYPE pills, 4x / 1x OS toggle, All controls rack, family label.
        Below 75% an absolute-size compact header replaces the scaled one so no label overlaps or clips. */
    class MrBossView final : public juce::Component,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        MrBossView (Studio&, model::Id effectId);
        ~MrBossView() override;

        static constexpr int baseWidth = 960;
        static constexpr int baseHeight = 508;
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
        [[nodiscard]] static bool scaleIsCompact (float s) noexcept { return s < compactBelow - 0.004f; }
        [[nodiscard]] bool isCompact() const noexcept { return scaleIsCompact (currentScale()); }

        /** Forces the live readouts (screenshots and tests): input level, output level and drive activity, all 0..1. */
        void setPreviewTelemetry (float inputLevel, float outputLevel, float driveActivity);
        void clearPreviewTelemetry();
        /** Static, non-animated plots (the default follows the MS_REDUCED_MOTION environment variable). */
        void setReducedMotion (bool reduced);

        /** The Help guide page as a standalone component (for screenshots); null if the guide is missing. */
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void lookAndFeelChanged() override;

    private:
        struct ResizeHandle;
        struct Dial;
        struct Btn;
        struct Rack;
        struct PresetEntry
        {
            juce::String name, group;
            std::map<std::string, float> params;
            bool readOnly = true;
        };

        void projectChanged() override;
        void libraryChanged() override;
        void timerCallback() override;
        void refresh();
        void syncControls();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setChoice (int index, float value);
        void beginGesture (int index, bool begin);
        [[nodiscard]] float param (int index) const noexcept;

        void reloadPresets();
        void applyPresetByIndex (int idx);
        void applyInit();
        void stepPreset (int delta);
        void showPresetMenu();
        void promptSaveUserPreset();
        void saveUserPreset (const juce::String& name);
        void updatePresetLabel (const std::map<std::string, float>& live);

        void captureActiveSlot();
        void switchAbSlot (int slot);
        void copyAbSlot();

        void togglePower();
        void showScaleMenu (juce::Component& anchor);
        void showHelp();
        void showAllControls();

        void layoutAll();
        void paintBody (juce::Graphics&, float scale);
        void paintHeader (juce::Graphics&);
        void paintResponsePlot (juce::Graphics&, juce::Rectangle<float>);
        void paintTransferPlot (juce::Graphics&, juce::Rectangle<float>);
        [[nodiscard]] bool animating() const noexcept;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;     ///< host bypass or the Active parameter at 0
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        bool reducedMotion = false;
        std::array<float, 6> values {};

        // Live telemetry shown by the plots (smoothed at 30 Hz).
        float inLevel = 0.0f, outLevel = 0.0f, activity = 0.0f, phase = 0.8f;
        bool liveAudio = false;
        bool previewActive = false;
        dsp::mrBoss::Telemetry lastTel;

        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1;
        juce::String lastLoadedPresetName;
        juce::String presetLabel { "Init - Default" };

        // A / B compare banks (sound parameters only; Active is global).
        std::array<std::map<std::string, float>, 2> abSlots;
        int activeAbSlot = 0;
        bool abInitialized = false;

        std::unique_ptr<Btn> prevBtn, presetBtn, nextBtn, slotABtn, slotBBtn, copyBtn, powerBtn, sizeBtn, helpBtn;
        std::unique_ptr<Btn> osBtn, controlsBtn;
        std::array<std::unique_ptr<Btn>, 6> typeBtns;
        std::unique_ptr<Dial> typeDial, driveDial, mixDial, outDial;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Geometry from the last layout: design-to-device mapping of the body.
        struct Map
        {
            float s = 1.0f, ox = 0.0f, oy = 0.0f, yTop = 0.0f;
            bool compact = false;
            int headerH = 0;
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const
            {
                return { juce::roundToInt (ox + x * s), juce::roundToInt (oy + (y - yTop) * s),
                         std::max (1, juce::roundToInt (w * s)), std::max (1, juce::roundToInt (h * s)) };
            }
        } map;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrBossView)
    };
}
