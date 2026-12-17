#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrLovendor.h>

#include <array>
#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native v5.1 editor for Mr Lovendor (ADR-0197).
        Reuses PluginChrome (960x508 base chassis, 50%-200% continuous aspect-locked resizing,
        double-click reset to 100%, duplicate scale inheritance, saved default scale, A/B compare,
        directional copy, active-bank restore, searchable factory/user presets, host Active/Bypass
        switch, Controls - 8 drawer).
        Three aligned cards inside contentArea (y=79, h=378, 12 px gutters):
          - DI Color (x=12, w=274, warm band6 role): independent DI Power switch (On / Bypassed),
            compensated Level (149, 216, r=43) and DI-only Mix (149, 371, r=32) with inline entry.
          - Bass Harmonics (x=298, w=365, Look accent role): clickable ND switch (red active with
            filled dot / white bypassed with open ring on dark tokenized backing, icon, state text,
            Space/Enter and accessible state), equally weighted Frequency (392, 216, r=41) and
            Boost (569, 216, r=41), read-only Bell Lift display (313, 321, 164x116) illustrating
            the nominal Q=0.85 small-signal bell (+1.0 dB + Boost), and ND Output (569, 371, r=32).
          - Master Output (x=675, w=273, cyan band4 role): Help button ("mr-lovendor" guide),
            warm analog post-master Output VU (-20..+3 VU, 0 VU = -18 dBFS peak sine, ~300 ms
            ballistics, flat dark High Contrast & Host Bypassed states, stationary numeric
            Reduced Motion mode), separate stereo L/R sample peaks, click/keyboard resettable CLIP
            button (0.999 threshold), and Master Volume (812, 371, r=32) with 0 dB reference. */
    class MrLovendorView final : public juce::Component,
                                 private Studio::Listener,
                                 private juce::Timer
    {
    public:
        MrLovendorView (Studio&, model::Id effectId);
        ~MrLovendorView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = PluginChrome::minScale;
        static constexpr float maxScale = PluginChrome::maxScale;
        static constexpr float defaultScale = PluginChrome::defaultScale;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

        /** Pure small-signal nominal Q=0.85 bell magnitude in dB for the read-only Bell Lift plot. */
        [[nodiscard]] static double nominalBellLiftDb (double freqHz, double centerHz, double totalLiftDb) noexcept;
        /** Nominal center lift in dB: 1.0 + clamp(boostDb, 0, 10), up to +11.0 dB. */
        [[nodiscard]] static double nominalCenterLiftDb (double boostDb) noexcept;
        /** Linear VU needle angle in radians from vertical (-0.82..+0.82 for -20..+3 VU). */
        [[nodiscard]] static float vuAngleRadians (float vuDb) noexcept;

        /** Called when the user drags the corner grip, picks a zoom level, or presses keyboard zoom. */
        std::function<void (float scale)> onScaleRequested;

        [[nodiscard]] float currentScale() const noexcept
        {
            return clampScale (std::min (static_cast<float> (getWidth()) / static_cast<float> (baseWidth),
                                         static_cast<float> (getHeight()) / static_cast<float> (baseHeight)));
        }

        /** Deterministic telemetry preview for screenshots and headless UI tests; cleared on clearPreviewTelemetry(). */
        void setPreviewTelemetry (float vuDb, float peakLeftDb, float peakRightDb, bool clipped);
        void clearPreviewTelemetry();

        /** Standalone Help guide component for screenshots and tests; null if guide is missing. */
        [[nodiscard]] static std::unique_ptr<juce::Component> createHelpContent (int width, int height);
        void showHelp();

        /** Direct numeric entry commit for the 6 continuous parameters (diLevel=1, diMix=2, ndFrequency=4,
            ndBoost=5, ndOutput=6, masterVolume=7). Returns false and preserves value on invalid input. */
        bool commitValueText (int paramIndex, const juce::String& text);
        void openReadoutEditor (int paramIndex);

        // Chrome & state inspection helpers for UI regression tests
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        void selectBank (int bankIndex);
        void copyActiveBankToOther();
        void restoreActiveBankToPreset();
        [[nodiscard]] bool isDiActive() const noexcept { return diPowerOn; }
        [[nodiscard]] bool isNdActive() const noexcept { return ndPowerOn; }
        [[nodiscard]] bool isHostBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool isClipLatched() const noexcept;
        [[nodiscard]] juce::Button& ndToggleButton() noexcept;
        [[nodiscard]] juce::Button& diPowerButton() noexcept;
        [[nodiscard]] juce::Button& clipResetButton() noexcept;
        [[nodiscard]] juce::Button& helpButton() noexcept;

        // Geometry inspection helpers for layout & non-overlap verification tests
        [[nodiscard]] juce::Rectangle<int> bellLiftBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> vuMeterBounds() const noexcept;
        [[nodiscard]] juce::Rectangle<int> knobBoundsForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::Rectangle<int> readoutBoundsForParam (int paramIndex) const noexcept;
        [[nodiscard]] juce::String formattedReadoutForParam (int paramIndex) const;
        [[nodiscard]] juce::String bellLiftStatusText() const;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void visibilityChanged() override;
        void parentHierarchyChanged() override;

    private:
        struct KnobLookAndFeel;
        struct DiPowerSwitch;
        struct NdToggleButton;
        struct HelpButton;
        struct ValueReadout;
        struct BellLiftDisplay;
        struct OutputVuMeter;
        struct ClipButton;

        struct BodyGeom
        {
            juce::Rectangle<int> content;
            float ox = 12.0f;
            float oy = 79.0f;
            float sx = 1.0f;
            float sy = 1.0f;
            float s  = 1.0f;

            [[nodiscard]] float px (float logicalX) const noexcept { return ox + (logicalX - 12.0f) * sx; }
            [[nodiscard]] float py (float logicalY) const noexcept { return oy + (logicalY - 79.0f) * sy; }
            [[nodiscard]] juce::Rectangle<float> rectF (float x, float y, float w, float h) const noexcept
            {
                return { px (x), py (y), w * sx, h * sy };
            }
            [[nodiscard]] juce::Rectangle<int> rect (float x, float y, float w, float h) const noexcept
            {
                return rectF (x, y, w, h).toNearestInt();
            }
        };

        [[nodiscard]] BodyGeom computeBodyGeom() const noexcept;
        [[nodiscard]] juce::Colour diRoleColour() const noexcept;
        [[nodiscard]] juce::Colour ndRoleColour() const noexcept;
        [[nodiscard]] juce::Colour masterRoleColour() const noexcept;
        [[nodiscard]] juce::Colour semanticColourForParam (int paramIndex) const noexcept;
        [[nodiscard]] bool isParamEffectivelyActive (int paramIndex) const noexcept;
        [[nodiscard]] ui::Knob* knobForParam (int paramIndex) noexcept;
        [[nodiscard]] const ui::Knob* knobForParam (int paramIndex) const noexcept;
        [[nodiscard]] ValueReadout* readoutForParam (int paramIndex) noexcept;
        [[nodiscard]] const ValueReadout* readoutForParam (int paramIndex) const noexcept;

        void projectChanged() override;
        void timerCallback() override;
        void updateTimerState();
        void refresh();
        void refreshReadouts();
        void syncKnobLookColours();
        void resetClipLatch();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId, int paramIndex, float ringRadius);
        [[nodiscard]] float readParam (const char* id, float fallback) const;

        Studio& studio;
        model::Id effectId;

        bool bypassed = false;
        bool diPowerOn = false;
        bool ndPowerOn = true;

        dsp::mrLovendor::Telemetry liveTel;
        dsp::mrLovendor::Telemetry previewTel;
        bool previewActive = false;
        float shownVuDb = -20.0f;

        std::unique_ptr<KnobLookAndFeel> knobLnf;
        std::unique_ptr<PluginChrome> chrome;

        // DI section
        std::unique_ptr<DiPowerSwitch> diPowerSwitch;
        ui::Knob diLevelKnob { 0.0, 100.0, 0.0, ui::colour::band6 };
        ui::Knob diMixKnob   { 0.0, 100.0, 50.0, ui::colour::band6 };

        // ND section
        std::unique_ptr<NdToggleButton> ndToggle;
        ui::Knob ndFreqKnob   { 60.0, 180.0, 100.0, ui::colour::accent };
        ui::Knob ndBoostKnob  { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob ndOutputKnob { -10.0, 10.0, 0.0, ui::colour::accent };
        std::unique_ptr<BellLiftDisplay> bellLiftDisplay;

        // Master section
        std::unique_ptr<HelpButton> helpBtn;
        std::unique_ptr<OutputVuMeter> vuMeter;
        std::unique_ptr<ClipButton> clipBtn;
        ui::Knob masterKnob { -24.0, 12.0, 0.0, ui::colour::band4 };

        // Click-to-edit tabular readouts indexed by param index (1, 2, 4, 5, 6, 7 used)
        std::array<std::unique_ptr<ValueReadout>, 8> readouts;

        juce::Rectangle<int> cachedMasterCard;
        juce::Rectangle<int> peakLeftRect;
        juce::Rectangle<int> peakRightRect;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrLovendorView)
    };
}
