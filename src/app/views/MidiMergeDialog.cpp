#include "MidiMergeDialog.h"

#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int dialogWidth = 580;
        constexpr int dialogHeight = 470;
        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
    }

    void MidiMergeDialog::show (Studio& studio, std::vector<model::Id> clipIds,
                                std::function<void (const model::ClipMergeResult&, bool openPianoRoll)> onMerged)
    {
        auto* dialog = new MidiMergeDialog (studio, std::move (clipIds), std::move (onMerged));
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned (dialog);
        options.dialogTitle = "Merge MIDI Clips";
        options.dialogBackgroundColour = colour::panel;
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.escapeKeyTriggersCloseButton = true;
        launchDialogOnActiveMonitor (options);
    }

    MidiMergeDialog::MidiMergeDialog (Studio& s, std::vector<model::Id> ids,
                                      std::function<void (const model::ClipMergeResult&, bool)> cb)
        : studio (s), clipIds (std::move (ids)), onMerged (std::move (cb))
    {
        const auto& song = studio.project();

        nameLabel.setFont (font (type::label, Weight::medium));
        nameLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (nameLabel);

        nameEditor.setText ("Merged MIDI", false);
        nameEditor.setTitle ("Merged clip name");
        nameEditor.onTextChange = [this] { refreshPreview(); };
        addAndMakeVisible (nameEditor);

        modeLabel.setFont (font (type::label, Weight::medium));
        modeLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (modeLabel);

        modeBox.addItem ("Keep instruments (default)", 1);
        modeBox.addItem ("One instrument", 2);
        modeBox.setSelectedId (1, juce::dontSendNotification);
        modeBox.setTitle ("Merge instrument mode");
        modeBox.onChange = [this] { refreshPreview(); resized(); };
        addAndMakeVisible (modeBox);

        for (const auto& inst : song.instruments)
        {
            if (model::isDrum (inst.kind))
                continue;
            rackInstrumentIds.push_back (inst.id);
            targetInstBox.addItem (u (inst.name), static_cast<int> (rackInstrumentIds.size()));
        }
        if (targetInstBox.getNumItems() > 0)
            targetInstBox.setSelectedId (1, juce::dontSendNotification);
        targetInstBox.setTitle ("Destination instrument");
        targetInstBox.onChange = [this] { refreshPreview(); };
        addChildComponent (targetInstBox);

        includeDrumsToggle.setToggleState (false, juce::dontSendNotification);
        includeDrumsToggle.onClick = [this] { refreshPreview(); };
        addChildComponent (includeDrumsToggle);

        trackLabel.setFont (font (type::label, Weight::medium));
        trackLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (trackLabel);

        trackBox.addItem ("New MIDI track (default)", 1);
        for (const auto& t : song.tracks)
        {
            if (model::isMidiClipTrackEligible (song, &t))
            {
                eligibleTrackIds.push_back (t.id);
                trackBox.addItem ("Existing track: " + u (t.name), 100 + static_cast<int> (eligibleTrackIds.size()));
            }
        }
        trackBox.setSelectedId (1, juce::dontSendNotification);
        trackBox.setTitle ("Destination track");
        trackBox.onChange = [this] { refreshPreview(); };
        addAndMakeVisible (trackBox);

        sourceLabel.setFont (font (type::label, Weight::medium));
        sourceLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (sourceLabel);

        sourcePolicyBox.addItem ("Mute contributing originals (default)", 1);
        sourcePolicyBox.addItem ("Keep originals playing (double playback warning)", 2);
        sourcePolicyBox.setSelectedId (1, juce::dontSendNotification);
        sourcePolicyBox.setTitle ("Source clip disposition");
        sourcePolicyBox.onChange = [this] { refreshPreview(); };
        addAndMakeVisible (sourcePolicyBox);

        conflictBox.addItem ("Conflicts: Keep first source's lane", 1);
        conflictBox.addItem ("Conflicts: Keep second source's lane", 2);
        conflictBox.addItem ("Conflicts: Notes only (skip conflicting lanes)", 3);
        conflictBox.setSelectedId (1, juce::dontSendNotification);
        conflictBox.setTitle ("Controller conflict resolution");
        conflictBox.onChange = [this] { refreshPreview(); };
        addChildComponent (conflictBox);

        overflowBox.addItem ("Over 4,096 steps: Do not merge (Cancel)", 1);
        overflowBox.addItem ("Over 4,096 steps: Split into sequential clips", 2);
        overflowBox.setSelectedId (1, juce::dontSendNotification);
        overflowBox.setTitle ("Overflow handling");
        overflowBox.onChange = [this] { refreshPreview(); };
        addChildComponent (overflowBox);

        summaryView.setMultiLine (true, true);
        summaryView.setReadOnly (true);
        summaryView.setScrollbarsShown (true);
        summaryView.setCaretVisible (false);
        summaryView.setFont (font (type::label));
        summaryView.setColour (juce::TextEditor::backgroundColourId, colour::panel);
        summaryView.setColour (juce::TextEditor::textColourId, colour::text);
        summaryView.setColour (juce::TextEditor::outlineColourId, colour::hairline);
        summaryView.setTitle ("Merge preview summary");
        addAndMakeVisible (summaryView);

        mergeAndOpenButton.setLabel ("Merge & Open Piano Roll");
        mergeAndOpenButton.onClick = [this] { (void) confirm (true); };
        addAndMakeVisible (mergeAndOpenButton);

        mergeButton.setLabel ("Merge");
        mergeButton.onClick = [this] { (void) confirm (false); };
        addAndMakeVisible (mergeButton);

        cancelButton.setLabel ("Cancel");
        cancelButton.onClick = [this] { close(); };
        addAndMakeVisible (cancelButton);

        setSize (dialogWidth, dialogHeight);
        setWantsKeyboardFocus (true);
        refreshPreview();
    }

    model::ClipMergeRequest MidiMergeDialog::currentRequest() const
    {
        model::ClipMergeRequest req;
        req.clipIds = clipIds;
        req.outputName = nameEditor.getText().trim().toStdString();
        req.outputMode = modeBox.getSelectedId() == 2
                             ? model::MidiOutputMode::oneClipOneInstrument
                             : model::MidiOutputMode::oneClipKeepInstruments;
        if (req.outputMode == model::MidiOutputMode::oneClipOneInstrument)
        {
            const int idx = targetInstBox.getSelectedId() - 1;
            if (idx >= 0 && idx < static_cast<int> (rackInstrumentIds.size()))
                req.targetInstrumentId = rackInstrumentIds[static_cast<size_t> (idx)];
            req.includeDrumsInPitched = includeDrumsToggle.getToggleState();
        }
        const int tid = trackBox.getSelectedId();
        if (tid > 100 && (tid - 101) < static_cast<int> (eligibleTrackIds.size()))
            req.targetTrackId = eligibleTrackIds[static_cast<size_t> (tid - 101)];
        req.sourcePolicy = sourcePolicyBox.getSelectedId() == 2
                               ? model::SourceClipPolicy::keepPlaying
                               : model::SourceClipPolicy::muteContributors;
        const int cid = conflictBox.getSelectedId();
        req.conflictPolicy = cid == 2 ? model::ConflictResolution::keepSourceIndex
                           : cid == 3 ? model::ConflictResolution::notesOnly
                                      : model::ConflictResolution::keepFirst;
        req.preferredConflictSource = cid == 2 ? 1 : 0;
        req.overflowPolicy = overflowBox.getSelectedId() == 2
                                 ? model::OverflowPolicy::splitSequential
                                 : model::OverflowPolicy::reject;
        return req;
    }

    void MidiMergeDialog::refreshPreview()
    {
        const auto req = currentRequest();
        previewPlan = model::planClipMerge (studio.project(), req);

        const bool oneInst = (req.outputMode == model::MidiOutputMode::oneClipOneInstrument);
        targetInstBox.setVisible (oneInst);
        includeDrumsToggle.setVisible (oneInst);
        conflictBox.setVisible (! previewPlan.conflicts.empty());
        overflowBox.setVisible (previewPlan.exceedsPatternLimit);

        const double bpb = std::max (0.25, studio.project().beatsPerBar());
        const int startBar = static_cast<int> (std::floor (previewPlan.originBeat / bpb + 1.0e-9)) + 1;
        const int endBar = std::max (startBar, static_cast<int> (std::ceil (previewPlan.endBeat / bpb - 1.0e-9)));

        juce::String text;
        if (! previewPlan.blockers.empty())
        {
            text << "Cannot merge:\n";
            for (const auto& b : previewPlan.blockers)
                text << "• " << u (b) << "\n";
        }
        else
        {
            text << "Sources: " << static_cast<int> (previewPlan.contributingClipIds.size()) << " active MIDI clips";
            if (! previewPlan.excludedMutedClipIds.empty())
                text << " (" << static_cast<int> (previewPlan.excludedMutedClipIds.size()) << " muted clip excluded)";
            text << "\nOutput: " << u (previewPlan.resolvedOutputName) << " on " << u (previewPlan.targetTrackName)
                 << " · bars " << startBar << "–" << endBar
                 << " (" << juce::String (previewPlan.lengthBeats, 2) << " beats, " << previewPlan.chunkCount
                 << (previewPlan.chunkCount == 1 ? " clip)" : " sequential clips)")
                 << "\nEvents: " << previewPlan.totalNotes << " notes, " << previewPlan.totalControlPoints << " control points";
            if (previewPlan.convertedStepCount > 0)
                text << ", " << previewPlan.convertedStepCount << " steps converted";
            if (! previewPlan.exclusions.empty())
            {
                text << "\nExclusions:";
                for (const auto& ex : previewPlan.exclusions)
                    text << "\n• " << u (ex.reason) << ": " << ex.count;
            }
            if (! previewPlan.warnings.empty())
            {
                text << "\nWarnings:";
                for (const auto& w : previewPlan.warnings)
                    text << "\n• " << u (w);
            }
        }
        summaryView.setText (text, false);
        mergeButton.setEnabled (previewPlan.valid);
        mergeAndOpenButton.setEnabled (previewPlan.valid);
        resized();
    }

    core::Result MidiMergeDialog::confirm (bool openInPianoRoll)
    {
        refreshPreview();
        if (! previewPlan.valid)
            return core::Result::failure (previewPlan.blockers.empty() ? "Merge is not valid." : previewPlan.blockers.front());

        model::ClipMergeResult res;
        const auto r = studio.mergeMidiClips (currentRequest(), &res);
        if (r.failed())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Merge failed", u (r.message()));
            return r;
        }
        if (onMerged)
            onMerged (res, openInPianoRoll);
        close();
        return r;
    }

    bool MidiMergeDialog::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::returnKey && ! nameEditor.hasKeyboardFocus (true) && mergeButton.isEnabled())
        {
            (void) confirm (false);
            return true;
        }
        if (key == juce::KeyPress::escapeKey)
        {
            close();
            return true;
        }
        return false;
    }

    void MidiMergeDialog::close()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);
    }

    void MidiMergeDialog::resized()
    {
        auto b = getLocalBounds().reduced (space::lg);
        b.removeFromTop (38);   // title header

        auto placeRow = [&] (juce::Label& lbl, juce::Component& ctrl)
        {
            auto row = b.removeFromTop (size::controlHeight);
            lbl.setBounds (row.removeFromLeft (130));
            row.removeFromLeft (space::sm);
            ctrl.setBounds (row);
            b.removeFromTop (space::sm);
        };

        placeRow (nameLabel, nameEditor);
        placeRow (modeLabel, modeBox);

        if (targetInstBox.isVisible())
        {
            auto row = b.removeFromTop (size::controlHeight);
            row.removeFromLeft (130 + space::sm);
            targetInstBox.setBounds (row.removeFromLeft (230));
            row.removeFromLeft (space::sm);
            includeDrumsToggle.setBounds (row);
            b.removeFromTop (space::sm);
        }

        placeRow (trackLabel, trackBox);
        placeRow (sourceLabel, sourcePolicyBox);

        if (conflictBox.isVisible())
        {
            auto row = b.removeFromTop (size::controlHeight);
            row.removeFromLeft (130 + space::sm);
            conflictBox.setBounds (row);
            b.removeFromTop (space::sm);
        }
        if (overflowBox.isVisible())
        {
            auto row = b.removeFromTop (size::controlHeight);
            row.removeFromLeft (130 + space::sm);
            overflowBox.setBounds (row);
            b.removeFromTop (space::sm);
        }

        auto footer = b.removeFromBottom (size::controlHeight);
        b.removeFromBottom (space::md);
        summaryView.setBounds (b);

        mergeButton.setBounds (footer.removeFromRight (96));
        footer.removeFromRight (space::sm);
        mergeAndOpenButton.setBounds (footer.removeFromRight (186));
        footer.removeFromRight (space::sm);
        cancelButton.setBounds (footer.removeFromRight (86));
    }

    void MidiMergeDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        auto hdr = getLocalBounds().reduced (space::lg).removeFromTop (32);
        g.setColour (colour::text);
        g.setFont (currentLook().editorialHeadings ? displayFont (type::display) : font (type::title, Weight::semibold));
        g.drawText ("Merge MIDI Clips", hdr, juce::Justification::centredLeft);
    }
}
