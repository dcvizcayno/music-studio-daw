#pragma once

#include "ViewUtils.h"

namespace ms::app
{
    /** Instrument rack with a step sequencer for the selected pattern.
        Drum lanes are programmed with steps; melodic lanes show a preview of their
        notes and open the piano roll on double-click. */
    class PatternView final : public juce::Component,
                              public juce::DragAndDropTarget,
                              private Studio::Listener,
                              private juce::Timer
    {
    public:
        explicit PatternView (Studio&);
        ~PatternView() override;

        void paint (juce::Graphics&) override;
        void resized() override;

        /** Runs one UI refresh immediately (headless screenshots). */
        void tick() { timerCallback(); }

        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDropped (const SourceDetails&) override;

        /** Adds a built-in instrument ("kick", "synth:bass", ...) or a plugin file. */
        void fillLengthBox (int currentSteps);
        void addInstrument (const juce::String& spec);
        void showAddInstrumentMenu (juce::Component* target);

        std::function<void (model::Id instrument)> onOpenPianoRoll;

        [[nodiscard]] int playingStep() const noexcept { return currentStep; }

    private:
        class Row;
        class Rows;

        void projectChanged() override;
        void selectionChanged() override;
        void timerCallback() override;
        void refreshHeader();
        int computePlayingStep() const;

        Studio& studio;
        juce::ComboBox patternBox, lengthBox;
        ui::IconButton newPatternButton { "New pattern", ui::icons::plus() };
        ui::IconButton addInstrumentButton { "Add instrument", ui::icons::plus() };
        ui::IconButton clearButton { "Clear pattern", ui::icons::minus() };
        std::unique_ptr<Rows> rows;
        juce::Viewport viewport;
        int currentStep = -1;
        bool updatingHeader = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternView)
    };
}
