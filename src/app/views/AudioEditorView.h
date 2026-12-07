#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** The audio clip editor: the selected audio clip's sound as a large waveform.
        Drag to select a range, then cut, copy, paste, delete, silence, crop, fade,
        normalize, reverse, change gain or flip polarity. Every edit writes a new file next
        to the song (the original recording is kept), so Undo restores it exactly. */
    class AudioEditorView final : public juce::Component,
                                  private Studio::Listener,
                                  private juce::Timer
    {
    public:
        explicit AudioEditorView (Studio&);
        ~AudioEditorView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;

        /** Selects a range in seconds from the clip's start (for screenshots and tests). */
        void setSelection (double fromSeconds, double toSeconds);

    private:
        void projectChanged() override { refresh(); }
        void selectionChanged() override { refresh(); }
        void timerCallback() override;
        void refresh();

        [[nodiscard]] model::Clip* clip() const;
        /** Seconds the clip plays (its window on the file). */
        [[nodiscard]] double clipSeconds() const;
        [[nodiscard]] juce::Rectangle<int> waveArea() const;
        [[nodiscard]] juce::Rectangle<int> toolbarArea() const;
        [[nodiscard]] double xToSeconds (float x) const;
        [[nodiscard]] float secondsToX (double seconds) const;
        [[nodiscard]] bool hasRange() const noexcept;

        void run (AudioEdit op, float amount = 0.0f);
        void cut();
        void copy();
        void paste();
        void showNormalizeMenu();
        void showGainMenu();
        void zoomToFit();
        void updateButtons();

        Studio& studio;
        model::Id clipId = model::invalidId;
        double viewStart = 0.0, viewLength = 1.0;   // seconds from the clip's start
        double selFrom = 0.0, selTo = 0.0;          // a cursor when equal
        double anchor = 0.0;
        bool dragging = false;
        double lastPlayhead = -1.0;
        FadeCurve curve = FadeCurve::smooth;

        juce::Label clipLabel;
        juce::TextButton cutButton { "Cut" }, copyButton { "Copy" }, pasteButton { "Paste" }, deleteButton { "Delete" },
                         silenceButton { "Silence" }, cropButton { "Crop" },
                         fadeInButton { "Fade in" }, fadeOutButton { "Fade out" },
                         normalizeButton { "Normalize" }, reverseButton { "Reverse" }, invertButton { "Invert" },
                         gainButton { "Gain" }, fitButton { "Fit" };
        juce::ComboBox curveBox;
        juce::String emptyText;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEditorView)
    };
}
