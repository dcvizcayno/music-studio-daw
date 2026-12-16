#pragma once

#include "ViewUtils.h"
#include "../ui/PluginChrome.h"

#include <ms/dsp/MrPoorManTec.h>

#include <functional>
#include <memory>

namespace ms::app
{
    /** Custom scalable native editor for D2 Mr PoorMan Tec (ADR-0146).
        Matches the approved 640x310 logical vintage rack faceplate across all docs/DESIGN.md looks:
          - Strictly 8 rotaries (LF Boost, LF Atten, LF Freq, HF Boost, HF Atten, HF Freq, TP Drive, Output)
            and 1 large red BYPASS button synchronized with host bypass (red lit = BYPASSED, dim raised = ACTIVE)
          - NO screens, NO spectrum displays, NO meters, NO oversampling controls
          - Host header Presets button + ACTIVE/BYPASSED pill, and 50%-200% aspect-locked resize handle. */
    class MrPoorManTecView final : public juce::Component,
                                   private Studio::Listener
    {
    public:
        MrPoorManTecView (Studio&, model::Id effectId);
        ~MrPoorManTecView() override;

        static constexpr int baseWidth = PluginChrome::standardWidth;
        static constexpr int baseHeight = PluginChrome::standardHeight;
        static constexpr float minScale = 0.5f;
        static constexpr float maxScale = 2.0f;
        static constexpr float defaultScale = 1.0f;

        [[nodiscard]] static float clampScale (float s) noexcept { return PluginChrome::clampScale (s); }
        [[nodiscard]] static float loadDefaultScale();
        static void saveDefaultScale (float scale);
        static void resetDefaultScale();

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
        struct RedBypassButton;

        void projectChanged() override;
        void refresh();
        [[nodiscard]] model::Effect* effect();
        [[nodiscard]] int channel() const;
        void edit (const std::function<void (model::Effect&)>&, bool checkpoint);
        void wireKnob (ui::Knob&, const char* paramId);

        Studio& studio;
        model::Id effectId;
        std::unique_ptr<PluginChrome> chrome;

        bool bypassed = false;

        ui::Knob lfBoostKnob { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob lfAttenKnob { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob lfFreqKnob  { 0.0, 5.0,  3.0, ui::colour::accent };

        ui::Knob tpDriveKnob { 0.0, 12.0, 0.0, ui::colour::accent };
        ui::Knob outputKnob  { -24.0, 12.0, 0.0, ui::colour::accent };

        ui::Knob hfBoostKnob { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob hfAttenKnob { 0.0, 10.0, 0.0, ui::colour::accent };
        ui::Knob hfFreqKnob  { 0.0, 6.0,  4.0, ui::colour::accent };

        std::unique_ptr<RedBypassButton> redBypassButton;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MrPoorManTecView)
    };
}
