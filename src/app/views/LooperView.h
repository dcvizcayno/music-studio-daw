#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** The live looper: 16 pads that record from the audio input or hold audio files, and
        play in time with the song. Click an empty pad to record a loop, click a full pad to
        start or stop it, Shift+click to overdub. Keys 1 to 8 and Q to I press the pads
        while the view has focus. Drop audio from the browser onto a pad to load it. */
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

        static constexpr int columns = 8;

    private:
        void projectChanged() override { refresh(); }
        void transportChanged() override { repaint(); }
        void refresh();
        void timerCallback() override;
        void showPadMenu (int pad);
        void loadFile (int pad, const juce::File&);
        void paintPad (juce::Graphics&, int pad);

        Studio& studio;
        juce::ComboBox lengthBox, quantizeBox;
        juce::Label lengthLabel, quantizeLabel;
        ui::IconButton stopAllButton { "Stop every pad at the next launch point and cancel a recording", ui::icons::stop() };
        int hoverPad = -1, dropPad = -1;
        bool blink = false;
        int blinkCounter = 0;
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooperView)
    };
}
