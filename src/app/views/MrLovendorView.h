#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrLovendor.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native v5 editor for Mr Lovendor (ADR-0197).
        Reuses PluginChrome (960x508 base chassis, 50%-200% continuous aspect-locked resizing,
        double-click reset to 100%, duplicate scale inheritance, saved default scale, A/B compare,
        searchable factory/user presets, Active/Bypass switch, Controls - 8 drawer).
        Three parallel cards inside contentArea:
          - DI Color: prominent compensated Level knob, Mix knob, explicit On/Bypassed Power toggle.
          - ND Low-End: clickable ND toggle button (red active / white bypassed label on dark
            tokenized backing with icon, state text, keyboard and accessible pressed state),
            equally prominent Frequency (60-180 Hz log) and Boost (0-10 dB) knobs, and labeled
            ND Output (-10..+10 dB) branch trim.
          - Master Output: Help button ("mr-lovendor" guide), real post-master Output VU meter
            (-18 dBFS = 0 VU, ~300 ms ballistics, reduced-motion stationary mode), separate stereo
            L/R numeric sample peaks, resettable CLIP warning button, and Master Volume (-24..+12 dB). */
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

        // Chrome & state inspection helpers for UI regression tests
        void setControlsDrawerOpen (bool open);
        [[nodiscard]] bool isControlsDrawerOpen() const noexcept;
        [[nodiscard]] int controlsDrawerParamCount() const noexcept;
        [[nodiscard]] juce::String currentPresetLabel() const;
        [[nodiscard]] bool isDiActive() const noexcept { return diPowerOn; }
        [[nodiscard]] bool isNdActive() const noexcept { return ndPowerOn; }
        [[nodiscard]] bool isHostBypassed() const noexcept { return bypassed; }
        [[nodiscard]] bool isClipLatched() const noexcept;
        [[nodiscard]] juce::Button& ndToggleButton() noexcept;
        [[nodiscard]] juce::Button& diPowerButton() noexcept { return diPowerSwitch; }
        [[nodiscard]] juce::Button& clipResetButton() noexcept;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void visibilityChanged() override;
        void parentHierarchyChanged() override;

    private:
        struct NdToggleButton;
        struct ClipButton;
        struct OutputVuMeter;

        void projectChanged() override;
        void timerCallback() override;
        void updateTimerState();
        void refresh();
        void resetClipLatch();

        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] const model::Effect* effect() const;
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);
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

        std::unique_ptr<PluginChrome> chrome;

        // DI section
        ui::PillSwitch diPowerSwitch { "On", "Bypassed", ui::colour::accent };
        ui::Knob diLevelKnob { 0.0, 100.0, 0.0, ui::colour::accent };
        ui::Knob diMixKnob   { 0.0, 100.0, 50.0, ui::colour::accent };

        // ND section
        std::unique_ptr<NdToggleButton> ndToggle;
        ui::Knob ndFreqKnob   { 60.0, 180.0, 100.0, ui::colour::accent };
        ui::Knob ndBoostKnob  { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob ndOutputKnob { -10.0, 10.0, 0.0, ui::colour::accent };

        // Master section
        juce::TextButton helpBtn { "Help" };
        std::unique_ptr<OutputVuMeter> vuMeter;
        std::unique_ptr<ClipButton> clipBtn;
        ui::Knob masterKnob { -24.0, 12.0, 0.0, ui::colour::accent };

        // Cached layout rectangles for paint()
        struct LayoutRects
        {
            juce::Rectangle<float> diCard, ndCard, masterCard;
            juce::Rectangle<int> diTitle, diSubtitle;
            juce::Rectangle<int> diLevelLabel, diLevelReadout, diLevelCaption;
            juce::Rectangle<int> diMixLabel, diMixReadout;

            juce::Rectangle<int> ndSubtitle;
            juce::Rectangle<int> ndFreqLabel, ndFreqReadout;
            juce::Rectangle<int> ndBoostLabel, ndBoostReadout, ndBoostCaption;
            juce::Rectangle<int> ndOutputLabel, ndOutputReadout, ndOutputCaption;

            juce::Rectangle<int> masterTitle;
            juce::Rectangle<int> peakLeftRect, peakRightRect;
            juce::Rectangle<int> masterVolLabel, masterVolReadout, masterVolCaption;
        } rects;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrLovendorView)
    };
}
