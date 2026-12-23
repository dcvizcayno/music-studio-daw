#pragma once

#include "../ui/LiveSpectrum.h"
#include "ViewUtils.h"

#include <array>

namespace ms::app
{
    /** The master's loudness while the song plays (ADR-0211): integrated, short-term, momentary
        and loudness range, with the distance to the chosen target and the highest short-term and
        momentary values. Reads the player's EBU R 128 meter; never touches the audio. */
    class LiveLoudnessCard final : public juce::Component,
                                   public juce::SettableTooltipClient,
                                   private juce::Timer
    {
    public:
        explicit LiveLoudnessCard (Studio&);

        /** Height with a title and notes, and the figures-only height for a short dock. */
        static constexpr int fullHeight = 100, compactHeight = 50;

        void setTarget (float lufs);
        /** Reads the meter now. The timer does this ten times a second while the card is on screen. */
        void refresh();

        enum Figure { integrated, shortTerm, momentary, range, numFigures };
        struct Shown
        {
            juce::String value { "--" }, note;
            bool operator== (const Shown&) const = default;
        };
        [[nodiscard]] const Shown& shown (Figure f) const noexcept { return figures[static_cast<size_t> (f)]; }
        /** All four readings in words, for screen readers. */
        [[nodiscard]] juce::String spokenText() const;

        void paint (juce::Graphics&) override;
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    private:
        void timerCallback() override { refresh(); }
        void updateTimer();

        Studio& studio;
        float target = -14.0f;
        std::array<Shown, numFigures> figures;
        juce::String state;
        bool onTarget = false;
        ui::ShowingWatcher watcher { *this, [this] { updateTimer(); } };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LiveLoudnessCard)
    };
}
