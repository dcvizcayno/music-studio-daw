#pragma once

#include "ViewUtils.h"

#include <ms/model/Patterns.h>

#include <optional>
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
        /** The one destination path for new sounds (ADR-0204): + Instrument, browser sounds and
            plugin drops. `pattern` is captured when the gesture starts. With `checkRole`, a clear
            role mismatch asks first (Add to <suggestion> / Add here anyway / Cancel); nothing is
            added until the user answers. The new instrument shows only in its destination. */
        void addInstrumentTo (const juce::String& spec, model::Id pattern, bool checkRole = true);
        [[nodiscard]] bool hasDestinationPrompt() const noexcept { return pendingAdd.has_value(); }
        [[nodiscard]] juce::String destinationPromptText() const;
        [[nodiscard]] juce::StringArray destinationPromptChoices() const;
        /** Answers the prompt: a suggestion index, then "Add here anyway", then "Cancel". */
        void answerDestinationPrompt (int choice);

        /** The instrument rows shown for the selected pattern, in rack order (patterns::visibleInstruments). */
        [[nodiscard]] std::vector<model::Id> visibleRows() const;
        /** The pattern list's + and Clone (ADR-0204). */
        void addEmptyPattern();
        void cloneSelectedPattern();
        void setPatternRole (model::Id pattern, const std::string& familyId);
        void showPatternRowMenu (model::Id pattern);
        void showAddInstrumentMenu (juce::Component* target);
        /** The pattern box's menu (ADR-0087): rename, open in the piano roll. */
        void showPatternMenu();
        /** Selects the arrangement track that plays the selected pattern, if any (ADR-0087). */
        void selectPlayingTrack();

        void mouseDown (const juce::MouseEvent&) override;

        std::function<void (model::Id instrument)> onOpenPianoRoll;
        std::function<void (model::Id instrument)> onOpenPlayableInstrument;
        std::function<void (model::Id instrument)> onOpenPluckedEditor;
        std::function<void (model::Id instrument)> onOpenMrInstrumentEditor;
        std::function<void (model::Id instrument)> onOpenDrummer;   ///< Mr Drummer's window (ADR-0226)

        [[nodiscard]] int playingStep() const noexcept { return currentStep; }

        /** The instruments rack edits act on (ADR-0065): the Shift-click selection when the
            selected instrument is part of it, otherwise the selected instrument alone. */
        [[nodiscard]] std::vector<model::Id> chosenInstruments() const;

    private:
        class Row;
        class Rows;
        class PatternList;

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
        std::unique_ptr<PatternList> patternList;
        ui::IconButton addPatternButton { "New empty pattern", ui::icons::plus() };
        ui::IconButton clonePatternButton { "Clone pattern: an independent copy that shares the instruments", ui::icons::split() };
        struct PendingAdd
        {
            juce::String spec;
            model::Id pattern = model::invalidId;
            model::patterns::DestinationCheck check;
            std::string soundName;
        };
        std::optional<PendingAdd> pendingAdd;
        std::unique_ptr<juce::AlertWindow> prompt;
        void finishAdd (const juce::String& spec, model::Id pattern);

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternView)
    };
}
