#pragma once

#include "ViewUtils.h"

#include <ms/model/Grooves.h>

namespace ms::app
{
    /** The groove library (ADR-0096), opened from the rack's Grooves button: 28 grooves by family on
        the left; the picked one's steps, A, B, fill or the A A B fill phrase, straight or swung,
        humanise, and whether to use the user's own samples on the right. "Put in pattern" writes it
        into the selected pattern as one undo step. */
    class GrooveView final : public juce::Component,
                             private juce::Timer
    {
    public:
        explicit GrooveView (Studio&);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        /** Opens it in a call-out next to `anchor`. */
        static void open (Studio&, juce::Component& anchor);

        /** Picks a groove by id and a variation (screenshots and tests). */
        void show (const std::string& grooveId, model::grooves::Variation);
        /** Writes the picked groove into the selected pattern; returns the status line. */
        juce::String putInPattern();
        /** Plays the picked groove twice with the current options, through the song's instruments
            and mixer, without changing the song (ADR-0099). Returns the status line. */
        juce::String listen();
        /** The audition as audio (tests). */
        [[nodiscard]] juce::AudioBuffer<float> renderAudition (double sampleRate);
        ~GrooveView() override;

    private:
        struct ListRow
        {
            juce::String family;   ///< a heading when not empty
            int groove = -1;
        };

        [[nodiscard]] const model::grooves::Groove& picked() const;
        [[nodiscard]] model::grooves::Options options() const;
        [[nodiscard]] juce::Rectangle<int> listArea() const;
        [[nodiscard]] juce::String soundsLine() const;
        void refresh();
        void timerCallback() override;

        Studio& studio;
        std::vector<ListRow> listRows;
        int pickedIndex = 0;
        int firstRow = 0;
        bool auditioning = false;
        juce::Rectangle<int> gridArea, infoArea, soundsArea;
        ui::Segmented variation { { { "A", {}, "The main groove" }, { "B", {}, "A variation for a second part" },
                                    { "Fill", {}, "A fill to end a phrase" }, { "A A B Fill", {}, "A four-bar phrase: A twice, B, then the fill" } } };
        ui::Segmented feel { { { "Straight", {}, "Leaves the song's swing as it is" },
                               { "Swung", {}, "Turns on the song's swing (4/4 grooves; 12/8 grooves already swing)" } } };
        juce::Slider humanise;
        ui::PillToggle useSamples { "Use my samples", ui::colour::accent };
        juce::TextButton putButton { "Put in pattern" }, listenButton { "Listen" };

        static constexpr int listWidth = 210, rowHeight = 24, width = 860, height = 500;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GrooveView)
    };
}
