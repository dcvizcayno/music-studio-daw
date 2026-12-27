#pragma once

#include "LaunchView.h"
#include "ViewUtils.h"

namespace ms::app
{
    /** The live looper: 8 or 16 pads that record from the audio input or hold audio files,
        and play in time with the song. Click an empty pad to record a loop, click a full pad
        to start or stop it, Shift+click to overdub. With the view focused, keys 1 to 9 and 0
        press pads 1 to 10 (Q to Y the rest), Shift+number overdubs, Esc stops everything and
        Ctrl+Z / Ctrl+Y undo and redo the last pad's layer. Drop audio onto a pad to load it.
        What the pads play is written to tracks when the transport stops (ADR-0037). */
    class LooperView final : public juce::Component,
                             public juce::DragAndDropTarget,
                             public juce::FileDragAndDropTarget,
                             private Studio::Listener,
                             private juce::Timer
    {
    public:
        explicit LooperView (Studio&);
        ~LooperView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragMove (const SourceDetails&) override;
        void itemDragExit (const SourceDetails&) override;
        void itemDropped (const SourceDetails&) override;
        bool isInterestedInFileDrag (const juce::StringArray&) override;
        void fileDragMove (const juce::StringArray&, int x, int y) override;
        void fileDragExit (const juce::StringArray&) override;
        void filesDropped (const juce::StringArray&, int x, int y) override;

        /** The pad under a point, or -1. */
        [[nodiscard]] int padAt (juce::Point<int>) const;
        [[nodiscard]] juce::Rectangle<int> padBounds (int pad) const;

        /** Pads shown: the song's bank size (8 or 16). */
        [[nodiscard]] int visiblePads() const;
        [[nodiscard]] int columns() const { return visiblePads() == 8 ? 4 : 8; }
        /** The pad a key presses, or -1 (with the shifted digits for overdub). */
        [[nodiscard]] static int padForKey (const juce::KeyPress&);
        /** Shows the clip launcher (ADR-0086) over the pads, or the pads again. */
        void showClips (bool);
        [[nodiscard]] bool clipsShown() const { return launcher.isVisible(); }

    private:
        void projectChanged() override { refresh(); }
        void transportChanged() override { repaint(); }
        void refresh();
        void timerCallback() override;
        void showPadMenu (int pad);
        void showOptionsMenu();
        void loadFile (int pad, const juce::File&);
        void paintPad (juce::Graphics&, int pad);

        Studio& studio;
        juce::ComboBox lengthBox, quantizeBox;
        juce::Label lengthLabel, quantizeLabel;
        ui::IconButton stopAllButton { "Stop all pads: stop every pad at the next launch point and cancel a recording (Esc)", ui::icons::stop() };
        ui::IconButton bankButton { "Show 8 or 16 pads (hidden pads keep their loops)", ui::icons::pads() };
        ui::IconButton hearButton { "Hear Input: the audio input plays to the master, so you hear what you loop", ui::icons::wave() };
        ui::IconButton optionsButton { "Looper options", ui::icons::gear() };
        ui::IconButton clipsButton { "Clip launcher: launch arrangement clips per track and scene", ui::icons::sections() };
        LaunchView launcher;
        float meterLevel = 0.0f;
        int lastPad = -1;   // the pad last pressed: Ctrl+Z / Ctrl+Y work on its layers
        int hoverPad = -1, dropPad = -1;
        bool blink = false;
        int blinkCounter = 0;
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooperView)
    };
}
