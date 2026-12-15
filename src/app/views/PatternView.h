#pragma once

#include "ViewUtils.h"

#include <ms/model/Patterns.h>

#include <set>

namespace ms::app
{
    /** Instrument rack with a step sequencer for the selected pattern.
        Drum lanes are programmed with steps; melodic lanes show a preview of their
        notes and open the piano roll on double-click. */
    class PatternView final : public juce::Component,
                              public juce::DragAndDropTarget,
                              public juce::FileDragAndDropTarget,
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
        bool isInterestedInFileDrag (const juce::StringArray&) override;
        void filesDropped (const juce::StringArray&, int x, int y) override;
        bool keyPressed (const juce::KeyPress&) override;

        /** Adds a built-in instrument ("kick", "synth:bass", ...) or a plugin file. */
        void fillLengthBox (int currentSteps);
        void showMeterMenu();
        void addInstrument (const juce::String& spec);
        void showAddInstrumentMenu (juce::Component* target);
        /** The pattern box's menu (ADR-0087): rename, open in the piano roll. */
        void showPatternMenu();
        /** Selects the arrangement track that plays the selected pattern, if any (ADR-0087). */
        void selectPlayingTrack();

        void mouseDown (const juce::MouseEvent&) override;

        std::function<void (model::Id instrument)> onOpenPianoRoll;
        std::function<void (model::Id instrument)> onOpenPlayableInstrument;
        std::function<void (model::Id instrument)> onOpenPluckedEditor;

        [[nodiscard]] int playingStep() const noexcept { return currentStep; }

        /** The instruments rack edits act on (ADR-0065): the Shift-click selection when the
            selected instrument is part of it, otherwise the selected instrument alone. */
        [[nodiscard]] std::vector<model::Id> chosenInstruments() const;

    private:
        class Row;
        class Rows;

        void projectChanged() override;
        void selectionChanged() override;
        void timerCallback() override;
        void refreshHeader();
        int computePlayingStep() const;
        bool isChosen (model::Id) const;
        void toggleChosen (model::Id);
        void selectOnly (model::Id);
        /** A sample dropped at `posInView`: it replaces the sample of the sampler row under it,
            or becomes a new sampler channel. */
        void dropSample (const juce::File&, juce::Point<int> posInView);
        model::Id instrumentAt (juce::Point<int> posInView) const;
        void runRackAction (keys::Action);
        void toggleSolo (model::Id);
        void chooseSample (model::Id);

        Studio& studio;
        juce::ComboBox patternBox, lengthBox;
        ui::IconButton newPatternButton { "New pattern", ui::icons::plus() };
        ui::IconButton addInstrumentButton { "Add instrument", ui::icons::plus() };
        ui::IconButton clearButton { "Clear pattern", ui::icons::minus() };
        ui::IconButton groovesButton { "Groove library: 28 drum grooves to put in this pattern", ui::icons::steps() };
        ui::IconButton patternMenuButton { "Pattern options: rename, open in the piano roll", ui::icons::details() };
        std::unique_ptr<Rows> rows;
        juce::Viewport viewport;
        int currentStep = -1;
        int groupSteps = 4, barSteps = 16;   ///< from the selected pattern's meter (ADR-0075)
        ui::IconButton meterButton { "Time signature", ui::icons::metronome() };
        bool updatingHeader = false;
        std::set<model::Id> multi;   // Shift-click selection

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternView)
    };
}
