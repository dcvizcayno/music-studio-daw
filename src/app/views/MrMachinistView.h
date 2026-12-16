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
#include <string>
#include <vector>

namespace ms::app
{
    /** Custom scalable native editor for Mr Machinist (ADR-0190): a wide, shallow tube-tape console
        in a 900x390 base chassis scalable 50%..200% by an aspect-locked bottom-right handle.
        Pure vector drawing from design tokens only (no bitmaps, no literal colours):
          - Host strip: previous / searchable preset picker / next / Save / Reset / Size / Help / OVERLOAD.
          - Console: title, INPUT (compensated) and DRIVE on the left, the illuminated VU meter with the
            IPS selector and the host-linked I/O switch in the centre, OUTPUT to its right, and the
            W/F, NOISE and BIAS calibration column on the far right.
          - 50%..74%: a compact responsive arrangement (meter and switches left, six dials in a grid)
            with absolute minimum sizes so no label overlaps or clips.
        The host owns bypass and the window scale; presets only ever change the seven sound parameters. */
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
        static constexpr float compactBelow = 0.75f;   ///< below this scale the compact arrangement is used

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
        /** Compact below 75%; a small tolerance absorbs the integer rounding of a window sized to exactly 75%. */
        [[nodiscard]] static bool scaleIsCompact (float s) noexcept { return s < compactBelow - 0.004f; }
        [[nodiscard]] bool isCompact() const noexcept { return scaleIsCompact (currentScale()); }

        /** Forces the meter and the OVERLOAD badge (screenshots and tests); stays until cleared. */
        void setPreviewTelemetry (float vuDb, bool overload, float driveActivity);
        void clearPreviewTelemetry();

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
        struct Pill;
        struct VuMeter;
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
        void layoutFull (float s);
        void layoutCompact();
        void reloadPresets();
        void applyPresetByIndex (int idx);
        void applyInitClean();
        void stepPreset (int delta);
        void promptSaveUserPreset();
        void saveUserPreset (const juce::String& name);
        void updatePresetLabel (const std::map<std::string, float>& live);
        void showScaleMenu (juce::Component& anchor);
        void showHelp();
        void clearOverload();
        void syncControls();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void setParam (int index, float value, bool checkpoint);
        void setChoice (int index, float value);
        void beginGesture (int index, bool begin);
        [[nodiscard]] float param (int index) const noexcept;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool draggingScale = false;
        float liveDragScale = 1.0f;
        float vuShown = -20.0f, activityShown = 0.0f;
        dsp::mrMachinist::Telemetry lastTel;
        bool lastLive = false;
        bool previewActive = false;
        dsp::mrMachinist::Telemetry previewTel;
        std::array<float, 7> values {};

        std::vector<PresetEntry> presetEntries;
        bool presetsLoaded = false;
        int activePresetIndex = -1;
        juce::String lastLoadedPresetName;

        // Host strip
        juce::TextButton prevPresetButton { "<" };
        juce::TextButton presetButton { "Init / Clean" };
        juce::TextButton nextPresetButton { ">" };
        juce::TextButton savePresetButton { "Save" };
        juce::TextButton resetPresetButton { "Reset" };
        juce::TextButton sizeButton { "100%" };
        juce::TextButton helpButton { "Help" };
        std::unique_ptr<Pill> overloadPill;

        // Console
        std::unique_ptr<VuMeter> vu;
        std::unique_ptr<Pill> ips75Pill, ips15Pill, ioPill;
        std::unique_ptr<Dial> inputDial, driveDial, outputDial, wowDial, noiseDial, biasDial;
        std::unique_ptr<ResizeHandle> resizeHandle;

        // Geometry computed by the last layout (in view coordinates) for painting the static artwork.
        struct Art
        {
            juce::Rectangle<float> face, titleBox, calibrationLabel;
            juce::Rectangle<float> ioCaption;
            bool compact = false;
            float s = 1.0f;
        } art;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrMachinistView)
    };
}
