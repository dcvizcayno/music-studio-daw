#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** The master loudness panel (ADR-0041): momentary, short-term and integrated loudness,
        loudness range and true peak, the distance to a chosen target (-14, -16 or -23 LUFS) and a
        Reset. Opens as a call-out from the master strip's loudness readout. The target only
        changes what is shown, never the audio. */
    class LoudnessPanel final : public juce::Component, private juce::Timer
    {
    public:
        explicit LoudnessPanel (Studio&);

        static void open (Studio&, juce::Component& anchor, juce::Rectangle<int> areaInAnchor);

        /** Targets offered, in LUFS, with what each is for. */
        struct Target { float lufs; const char* label; const char* purpose; };
        static const std::array<Target, 3>& targets();

        /** "on target", "2.1 LU above target" ... for an integrated reading. */
        [[nodiscard]] static juce::String distanceText (float integrated, float target);
        /** True peak at or above this (dBTP) is flagged. */
        static constexpr float truePeakLimit = -1.0f;

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        void timerCallback() override { repaint(); }

        Studio& studio;
        ui::Segmented targetChoice;
        juce::TextButton resetButton { "Reset" };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoudnessPanel)
    };
}
