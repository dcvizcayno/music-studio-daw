#pragma once

#include "ViewUtils.h"

#include <ms/model/Harmony.h>

namespace ms::app
{
    /** The Key panel (ADR-0074): a circle of fifths (major keys outside, their relative minors
        inside), the ten scales with a line on how each sounds, and what happens to the chords
        after the change (keep the shape or keep the sound). Opens as a call-out from the Chords
        tab, the chord lane header and the chord lane menu. At beat 0 it sets the song key;
        later it adds or changes a key change there. One undo step. */
    class KeyPanel final : public juce::Component
    {
    public:
        KeyPanel (Studio&, double beat);

        static void open (Studio&, juce::Component& anchor, juce::Rectangle<int> areaInAnchor, double beat);

        /** Fifths order of the outer ring: C G D A E B F# Db Ab Eb Bb F. */
        [[nodiscard]] static int tonicAtSegment (int segment) noexcept { return (segment * 7) % 12; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }

        /** Applies the chosen key (also used by tests and the screenshot run). */
        void apply();
        void choose (model::scale::SongKey k) { chosen = k; refreshButtons(); repaint(); }

    private:
        /** -1 none, 0..11 outer (major) segment, 12..23 inner (minor) segment. */
        [[nodiscard]] int segmentAt (juce::Point<float>) const;
        [[nodiscard]] int scaleRowAt (juce::Point<int>) const;
        void refreshButtons();
        void close();

        /** The beat the change applies from: 0 when "Whole song" is chosen. */
        [[nodiscard]] double where() const noexcept { return scopeSwitch.getSelected() == 0 ? 0.0 : beat; }
        void scopeChanged();

        Studio& studio;
        double beat;
        model::scale::SongKey current, chosen;
        int hover = -1;
        juce::Rectangle<float> wheelArea;
        juce::Rectangle<int> scaleArea, previewArea, titleArea;
        ui::Segmented keepSwitch, scopeSwitch;
        juce::TextButton removeButton { "Remove change" }, cancelButton { "Cancel" }, applyButton { "Apply" };

        static constexpr int scaleRowHeight = 30;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeyPanel)
    };
}
