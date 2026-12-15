#include "TakesView.h"
#include "VocalAlignDialog.h"

#include <ms/model/Takes.h>

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int headerBarHeight = size::panelHeaderHeight + 4;
        constexpr int namesWidth = 156;
        constexpr int rulerHeight = 20;
        constexpr int phraseStripHeight = 22;
        constexpr int assistantFooterHeight = 76;

        juce::String barText (double beat, double beatsPerBar)
        {
            const auto bar = beat / std::max (1.0, beatsPerBar) + 1.0;
            return std::abs (bar - std::round (bar)) < 1.0e-6 ? juce::String (static_cast<int> (std::round (bar)))
                                                                : juce::String (bar, 2);
        }
    }

    TakesView::TakesView (Studio& s) : studio (s)
    {
        fillSnapMenu (snapBox);
        snapBox.setSelectedId (menuFromSnap (snap), juce::dontSendNotification);
        snapBox.onChange = [this] { snap = snapFromMenu (snapBox.getSelectedId()); };
        snapBox.setTooltip ("Swipes and phrase/punch handles snap to this grid");
        addAndMakeVisible (snapBox);

        groupBox.setTooltip ("Recorded ranges on this track that have takes");
        groupBox.onChange = [this]
        {
            const auto* t = track();
            const auto index = groupBox.getSelectedItemIndex();
            if (t != nullptr && index >= 0 && index < static_cast<int> (t->takeGroups.size()))
                groupId = t->takeGroups[static_cast<size_t> (index)].id;
            analyzedGroupId = model::invalidId;
            phrases.clear();
            suggestions.clear();
            refresh();
        };
        addAndMakeVisible (groupBox);

        altCompBox.setTooltip ("Compare or switch to a saved alternate comp version");
        altCompBox.onChange = [this]
        {
            const auto* t = track();
            const auto* grp = group();
            const int idx = altCompBox.getSelectedItemIndex();
            if (t == nullptr || grp == nullptr || idx <= 0)
                return;
            const size_t altIdx = static_cast<size_t> (idx - 1);
            if (altIdx < grp->alternateComps.size())
            {
                const auto verId = grp->alternateComps[altIdx].id;
                const auto name = juce::String::fromUTF8 (grp->alternateComps[altIdx].name.c_str());
                const auto before = studio.project();
                if (model::activateAlternateComp (studio.project(), t->id, grp->id, verId))
                {
                    studio.checkpointFrom (before);
                    studio.setMessage ("Switched comp to '" + name + "' (previous comp saved)");
                }
            }
        };
        addAndMakeVisible (altCompBox);

        analyzeButton.setTooltip ("Run Comp Assistant analysis on immutable audio snapshots (changes nothing until you accept)");
        analyzeButton.onClick = [this] { analyzeCurrentGroup(); };
        addAndMakeVisible (analyzeButton);

        vocalAlignButton.setTooltip ("Align one or more vocal double tracks to this lead vocal over the active Takes range (P3-D01)");
        vocalAlignButton.onClick = [this]
        {
            const auto* t = track();
            const auto* grp = group();
            const model::Id leadId = t != nullptr ? t->id : studio.selectedTrack();
            double fB = grp != nullptr ? grp->fromBeat : 0.0;
            double tB = grp != nullptr ? grp->toBeat : 0.0;
            VocalAlignDialog::open (studio, leadId, fB, tB);
        };
        addAndMakeVisible (vocalAlignButton);

        trackLabel.setFont (font (type::label, Weight::medium));
        trackLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (trackLabel);

        flattenButton.setLabel ("Flatten");
        flattenButton.onClick = [this] { showGroupMenu(); };
        addAndMakeVisible (flattenButton);

        // ---- Comp Assistant (P3-D02) footer row ----
        compSummaryLabel.setFont (font (type::caption));
        compSummaryLabel.setColour (juce::Label::textColourId, colour::text);
        addAndMakeVisible (compSummaryLabel);

        auditionABButton.setTooltip ("Audition current comp vs suggested take over this phrase with join context");
        auditionABButton.onClick = [this] { auditionPhraseAB (false); };
        addAndMakeVisible (auditionABButton);

        lockPhraseButton.setTooltip ("Lock or unlock this phrase range across Comp Assistant and Punch Assistant");
        lockPhraseButton.onClick = [this] { toggleSelectedPhraseLock(); };
        addAndMakeVisible (lockPhraseButton);

        excludeTakeButton.setTooltip ("Exclude or include the suggested take in Comp Assistant");
        excludeTakeButton.onClick = [this]
        {
            auto* t = track();
            auto* grp = group();
            if (t == nullptr || grp == nullptr || selectedPhraseIndex < 0 || selectedPhraseIndex >= static_cast<int> (suggestions.size()))
                return;
            const auto tid = static_cast<model::Id> (suggestions[static_cast<size_t> (selectedPhraseIndex)].suggestedTakeId);
            if (tid == model::invalidId)
                return;
            const auto before = studio.project();
            const bool nowExcluded = ! model::isTakeExcluded (*grp, tid);
            if (model::setTakeExcluded (studio.project(), t->id, grp->id, tid, nowExcluded))
            {
                studio.checkpointFrom (before);
                refreshSuggestionsForPhrases();
                studio.setMessage (nowExcluded ? "Excluded take from Comp Assistant" : "Included take in Comp Assistant");
            }
        };
        addAndMakeVisible (excludeTakeButton);

        usePhraseButton.setColour (juce::TextButton::buttonColourId, colour::accent);
        usePhraseButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        usePhraseButton.setTooltip ("Apply the suggested take to this phrase (saves previous comp as an alternate, 1-step Undo)");
        usePhraseButton.onClick = [this] { applySelectedPhrase(); };
        addAndMakeVisible (usePhraseButton);

        punchPhraseButton.setTooltip ("Stage this phrase (or its clipped word span) in Punch Assistant — never starts recording automatically");
        punchPhraseButton.onClick = [this] { stagePunchFromSelection(); };
        addAndMakeVisible (punchPhraseButton);

        // ---- Punch Assistant (P3-F02) footer row ----
        punchStatusLabel.setFont (font (type::caption));
        punchStatusLabel.setColour (juce::Label::textColourId, colour::textDim);
        addAndMakeVisible (punchStatusLabel);

        punchInputBox.setTooltip ("Confirm physical input for this track before pressing Record punch");
        punchInputBox.onChange = [this]
        {
            auto* t = track();
            if (t == nullptr)
                return;
            const int id = punchInputBox.getSelectedId();
            if (id <= 0)
                return;
            if (id == 1)
                studio.setTrackInput (t->id, { 0, 0 });
            else if (id >= 100 && id < 200)
                studio.setTrackInput (t->id, { id - 100, 1 });
            else if (id >= 200)
                studio.setTrackInput (t->id, { id - 200, 2 });
            updateAssistantUi();
        };
        addAndMakeVisible (punchInputBox);

        for (int bars = 0; bars <= 4; ++bars)
            punchPreRollBox.addItem (bars == 0 ? "Pre-roll: Off" : "Pre-roll: " + juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars + 1);
        punchPreRollBox.setTooltip ("Pre-roll before punch-in (clamped at project start)");
        punchPreRollBox.onChange = [this]
        {
            const int id = punchPreRollBox.getSelectedId();
            if (id >= 1)
                studio.setPunchRolls (id - 1, studio.postRollBars());
            updateAssistantUi();
            repaint();
        };
        addAndMakeVisible (punchPreRollBox);

        {
            const model::CountIn counts[] { model::CountIn::off, model::CountIn::oneBeat, model::CountIn::twoBeats,
                                            model::CountIn::oneBar, model::CountIn::twoBars, model::CountIn::fourBars };
            for (const auto c : counts)
                punchCountInBox.addItem ("Count-in: " + juce::String (model::countInName (c)), static_cast<int> (c) + 1);
        }
        punchCountInBox.onChange = [this]
        {
            const int id = punchCountInBox.getSelectedId();
            if (id >= 1)
                studio.setCountIn (static_cast<model::CountIn> (id - 1));
        };
        addAndMakeVisible (punchCountInBox);

        punchRecordButton.setColour (juce::TextButton::buttonColourId, colour::record);
        punchRecordButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        punchRecordButton.setTooltip ("Explicitly start recording the staged punch range (compensates latency once, preserves old comp)");
        punchRecordButton.onClick = [this]
        {
            const auto res = studio.startConfirmedPunchRecord();
            if (res.failed())
                studio.setMessage (juce::String::fromUTF8 (res.message().c_str()));
            updateAssistantUi();
        };
        addAndMakeVisible (punchRecordButton);

        punchCompareButton.setTooltip ("Audition previous comp vs newly recorded punch take across joins");
        punchCompareButton.onClick = [this] { auditionPhraseAB (true); };
        addAndMakeVisible (punchCompareButton);

        punchRetryButton.setTooltip ("Keep the same punch range and old comp intact for another Record pass");
        punchRetryButton.onClick = [this] { studio.retryPunchTake(); updateAssistantUi(); };
        addAndMakeVisible (punchRetryButton);

        punchKeepButton.setColour (juce::TextButton::buttonColourId, colour::success);
        punchKeepButton.setColour (juce::TextButton::textColourOffId, colour::onAccent);
        punchKeepButton.setTooltip ("Commit the recorded punch take into the approved span (only Keep updates the comp)");
        punchKeepButton.onClick = [this] { studio.keepPunchTake(); refresh(); };
        addAndMakeVisible (punchKeepButton);

        punchCancelButton.setTooltip ("Cancel punch review without changing the existing comp");
        punchCancelButton.onClick = [this] { studio.cancelPunchSession (false); updateAssistantUi(); repaint(); };
        addAndMakeVisible (punchCancelButton);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    void TakesView::timerCallback()
    {
        const auto beat = studio.playhead();
        if (isShowing() && group() != nullptr && std::abs (beat - lastPlayhead) > 1.0e-4)
        {
            lastPlayhead = beat;
            repaint();
        }
    }

    TakesView::~TakesView()
    {
        studio.removeListener (this);
    }

    model::Track* TakesView::track() const
    {
        return studio.project().findTrack (studio.selectedTrack());
    }

    model::TakeGroup* TakesView::group() const
    {
        auto* t = track();
        if (t == nullptr)
            return nullptr;
        for (auto& g : t->takeGroups)
            if (g.id == groupId)
                return &g;
        return nullptr;
    }

    void TakesView::refresh()
    {
        auto* t = track();
        if (t != nullptr && group() == nullptr)
            groupId = t->takeGroups.empty() ? model::invalidId : t->takeGroups.back().id;

        const auto bpb = studio.project().beatsPerBar();
        groupBox.clear (juce::dontSendNotification);
        if (t != nullptr)
            for (size_t i = 0; i < t->takeGroups.size(); ++i)
            {
                const auto& g = t->takeGroups[i];
                groupBox.addItem ("Bars " + barText (g.fromBeat, bpb) + " to " + barText (std::max (g.fromBeat, g.toBeat - bpb), bpb)
                                      + "  (" + juce::String (static_cast<int> (g.takes.size())) + " takes)",
                                  static_cast<int> (i) + 1);
                if (g.id == groupId)
                    groupBox.setSelectedItemIndex (static_cast<int> (i), juce::dontSendNotification);
            }

        const auto* grp = group();
        const bool hasGroup = (grp != nullptr);
        groupBox.setVisible (t != nullptr && ! t->takeGroups.empty());
        flattenButton.setEnabled (hasGroup);
        analyzeButton.setEnabled (hasGroup && grp->takes.size() >= 1);

        // Alternate comp selector
        altCompBox.clear (juce::dontSendNotification);
        altCompBox.addItem ("Active comp", 1);
        if (grp != nullptr)
            for (size_t i = 0; i < grp->alternateComps.size(); ++i)
                altCompBox.addItem ("Switch: " + juce::String::fromUTF8 (grp->alternateComps[i].name.c_str()), static_cast<int> (i) + 2);
        altCompBox.setSelectedId (1, juce::dontSendNotification);
        altCompBox.setVisible (hasGroup && ! grp->alternateComps.empty());

        // Populate input confirmation selector for Punch Assistant
        punchInputBox.clear (juce::dontSendNotification);
        punchInputBox.addItem ("No input", 1);
        const auto inNames = studio.inputNames();
        const int inCount = std::max (2, static_cast<int> (inNames.size()));
        for (int i = 0; i < inCount; ++i)
        {
            const auto n = i < static_cast<int> (inNames.size())
                               ? juce::String::fromUTF8 (inNames[static_cast<size_t> (i)].c_str())
                               : "In " + juce::String (i + 1);
            punchInputBox.addItem (n + " (Mono)", 100 + i);
        }
        for (int i = 0; i + 1 < inCount; i += 2)
            punchInputBox.addItem ("In " + juce::String (i + 1) + "+" + juce::String (i + 2) + " (Stereo)", 200 + i);

        if (t != nullptr)
        {
            if (t->input.none())
                punchInputBox.setSelectedId (1, juce::dontSendNotification);
            else if (t->input.channels == 1)
                punchInputBox.setSelectedId (100 + t->input.first, juce::dontSendNotification);
            else
                punchInputBox.setSelectedId (200 + (t->input.first / 2) * 2, juce::dontSendNotification);
        }

        // Discard stale snapshot/suggestions whenever group or take count changed.
        if (grp == nullptr || grp->id != analyzedGroupId || grp->takes.size() != analyzedTakeCount)
        {
            analyzedGroupId = model::invalidId;
            analyzedTakeCount = 0;
            takeSnapshots.clear();
            phrases.clear();
            suggestions.clear();
            selectedPhraseIndex = 0;
            if (grp != nullptr && grp->toBeat > grp->fromBeat)
            {
                const double step = (grp->toBeat - grp->fromBeat) >= 8.0 ? 4.0 : std::min (2.0, grp->toBeat - grp->fromBeat);
                int idx = 1;
                for (double b = grp->fromBeat; b < grp->toBeat - 1.0e-3; b += step)
                    phrases.push_back ({ b, std::min (grp->toBeat, b + step), "Phrase " + std::to_string (idx++) });
            }
        }
        else if (! takeSnapshots.empty())
        {
            refreshSuggestionsForPhrases();
        }

        trackLabel.setText (t != nullptr ? "in " + juce::String::fromUTF8 (t->name.c_str()) : juce::String ("No track selected"),
                            juce::dontSendNotification);
        emptyText = t == nullptr ? "Select a track to see its takes."
                                 : "No takes on " + juce::String::fromUTF8 (t->name.c_str())
                                       + " yet. Set the loop range, turn on Loop (or Punch) and record: every pass becomes a take here.";

        updateAssistantUi();
        resized();
        repaint();
    }

    void TakesView::analyzeCurrentGroup()
    {
        auto* grp = group();
        if (grp == nullptr || grp->takes.empty())
            return;

        const auto& song = studio.project();
        const double bpm = std::max (20.0, song.tempoAt (grp->fromBeat));
        double sr = 48000.0;
        const double totalSec = song.secondsBetween (grp->fromBeat, grp->toBeat);
        if (totalSec <= 0.0)
            return;

        // Build immutable mono snapshots aligned to the common group timeline (zero audio-thread work).
        takeSnapshots.clear();
        for (const auto& take : grp->takes)
        {
            dsp::CompTakeSnapshot takeSnap;
            takeSnap.takeId = take.id;
            takeSnap.name = take.name;
            takeSnap.excluded = model::isTakeExcluded (*grp, take.id);

            for (const auto& clip : take.clips)
            {
                if (clip.kind != model::ClipKind::audio)
                    continue;
                if (const auto asset = studio.player().loadAudio (clip.audioFile))
                {
                    if (asset->sampleRate > 0.0)
                        sr = asset->sampleRate;
                    break;
                }
            }
            const auto totalFrames = static_cast<size_t> (std::max<std::int64_t> (1, static_cast<std::int64_t> (std::llround (totalSec * sr))));
            takeSnap.mono.assign (totalFrames, 0.0f);

            for (const auto& clip : take.clips)
            {
                if (clip.kind != model::ClipKind::audio)
                    continue;
                const auto asset = studio.player().loadAudio (clip.audioFile);
                if (asset == nullptr || asset->buffer.getNumSamples() <= 0 || asset->sampleRate <= 0.0)
                    continue;
                const double clipStartSec = song.secondsBetween (grp->fromBeat, clip.startBeat);
                const double clipLenSec = song.secondsBetween (clip.startBeat, clip.endBeat());
                const auto dstStart = static_cast<std::int64_t> (std::llround (clipStartSec * sr));
                const auto srcStart = static_cast<std::int64_t> (std::llround (clip.audioOffsetSeconds * asset->sampleRate));
                const auto copyFrames = static_cast<std::int64_t> (std::llround (clipLenSec * sr));
                const int srcCh = asset->buffer.getNumChannels();
                for (std::int64_t i = 0; i < copyFrames; ++i)
                {
                    const auto di = dstStart + i;
                    const auto si = srcStart + static_cast<std::int64_t> (std::llround (static_cast<double> (i) * asset->sampleRate / sr));
                    if (di < 0 || di >= static_cast<std::int64_t> (totalFrames) || si < 0 || si >= asset->buffer.getNumSamples())
                        continue;
                    float v = asset->buffer.getSample (0, static_cast<int> (si));
                    if (srcCh >= 2)
                        v = 0.5f * (v + asset->buffer.getSample (1, static_cast<int> (si)));
                    takeSnap.mono[static_cast<size_t> (di)] = v;
                }
            }
            takeSnapshots.push_back (std::move (takeSnap));
        }

        analyzedGroupId = grp->id;
        analyzedTakeCount = grp->takes.size();
        snapshotSampleRate = sr;
        snapshotBpm = bpm;

        phrases = dsp::detectCompPhrases (takeSnapshots, grp->fromBeat, grp->toBeat, sr, bpm);
        selectedPhraseIndex = std::clamp (selectedPhraseIndex, 0, std::max (0, static_cast<int> (phrases.size()) - 1));
        refreshSuggestionsForPhrases();

        // Shared evidence: if any phrase has all takes clipping, highlight it without mutating the song!
        int retakeCount = 0;
        for (const auto& s : suggestions)
            if (s.needsRetake)
                ++retakeCount;
        studio.setMessage ("Comp Assistant analyzed " + juce::String (static_cast<int> (phrases.size())) + " phrases across "
                           + juce::String (static_cast<int> (grp->takes.size())) + " takes"
                           + (retakeCount > 0 ? " (" + juce::String (retakeCount) + " phrase(s) recommended for punch)" : juce::String())
                           + " — nothing changed yet");
        updateAssistantUi();
        repaint();
    }

    void TakesView::refreshSuggestionsForPhrases()
    {
        const auto* grp = group();
        suggestions.clear();
        if (grp == nullptr || takeSnapshots.empty())
            return;

        for (auto& takeSnap : takeSnapshots)
            takeSnap.excluded = model::isTakeExcluded (*grp, static_cast<model::Id> (takeSnap.takeId));

        for (const auto& ph : phrases)
        {
            const auto currentId = model::activeCompTakeAt (*grp, ph.fromBeat, ph.toBeat);
            const bool locked = model::isRangeLocked (*grp, ph.fromBeat, ph.toBeat);
            suggestions.push_back (dsp::analyzeCompPhrase (ph, takeSnapshots, currentId, locked,
                                                           grp->fromBeat, grp->toBeat,
                                                           snapshotSampleRate, snapshotBpm));
        }
        updateAssistantUi();
        repaint();
    }

    void TakesView::updateAssistantUi()
    {
        const auto* t = track();
        const auto* grp = group();
        const bool hasGroup = (t != nullptr && grp != nullptr);

        for (auto* c : std::initializer_list<juce::Component*> {
                 &compSummaryLabel, &auditionABButton, &lockPhraseButton, &excludeTakeButton, &usePhraseButton, &punchPhraseButton,
                 &punchStatusLabel, &punchInputBox, &punchPreRollBox, &punchCountInBox,
                 &punchRecordButton, &punchCompareButton, &punchRetryButton, &punchKeepButton, &punchCancelButton })
            c->setVisible (hasGroup);

        if (! hasGroup)
            return;

        const auto bpb = studio.project().beatsPerBar();
        const bool hasPhrase = selectedPhraseIndex >= 0 && selectedPhraseIndex < static_cast<int> (phrases.size());
        const bool hasSuggestion = selectedPhraseIndex >= 0 && selectedPhraseIndex < static_cast<int> (suggestions.size());

        auto takeNameOf = [grp] (model::Id id) -> juce::String
        {
            if (const auto* tk = grp->findTake (id))
                return juce::String::fromUTF8 (tk->name.c_str());
            return "None";
        };

        if (hasSuggestion)
        {
            const auto& sug = suggestions[static_cast<size_t> (selectedPhraseIndex)];
            juce::String summary = juce::String::fromUTF8 (sug.phrase.label.c_str())
                                   + " (Bars " + barText (sug.phrase.fromBeat, bpb) + "-" + barText (sug.phrase.toBeat, bpb) + "): "
                                   + takeNameOf (static_cast<model::Id> (sug.suggestedTakeId));
            for (const auto& r : sug.reasons)
                summary << juce::String::fromUTF8 (" · ") << juce::String::fromUTF8 (r.c_str());
            compSummaryLabel.setText (summary, juce::dontSendNotification);
            compSummaryLabel.setColour (juce::Label::textColourId, sug.needsRetake ? colour::warning : colour::text);
            lockPhraseButton.setButtonText (sug.locked ? "Unlock" : "Lock");
            usePhraseButton.setEnabled (! sug.locked && sug.suggestedTakeId != model::invalidId && sug.suggestedTakeId != sug.currentTakeId);
            auditionABButton.setEnabled (true);
            excludeTakeButton.setEnabled (sug.suggestedTakeId != model::invalidId);
            punchPhraseButton.setEnabled (true);
        }
        else if (hasPhrase)
        {
            const auto& ph = phrases[static_cast<size_t> (selectedPhraseIndex)];
            const bool locked = model::isRangeLocked (*grp, ph.fromBeat, ph.toBeat);
            compSummaryLabel.setText (juce::String::fromUTF8 (ph.label.c_str())
                                          + " (Bars " + barText (ph.fromBeat, bpb) + "-" + barText (ph.toBeat, bpb)
                                          + "): click Analyze takes for suggestions, or drag boundaries/swipe manually.",
                                      juce::dontSendNotification);
            compSummaryLabel.setColour (juce::Label::textColourId, colour::textDim);
            lockPhraseButton.setButtonText (locked ? "Unlock" : "Lock");
            usePhraseButton.setEnabled (false);
            auditionABButton.setEnabled (false);
            excludeTakeButton.setEnabled (false);
            punchPhraseButton.setEnabled (true);
        }
        else
        {
            compSummaryLabel.setText ("Click Analyze takes to score phrases across takes.", juce::dontSendNotification);
            lockPhraseButton.setButtonText ("Lock");
            usePhraseButton.setEnabled (false);
            auditionABButton.setEnabled (false);
            excludeTakeButton.setEnabled (false);
            punchPhraseButton.setEnabled (false);
        }

        // Punch Assistant row (shared locks, pre-roll & count-in)
        punchPreRollBox.setSelectedId (studio.preRollBars() + 1, juce::dontSendNotification);
        punchCountInBox.setSelectedId (static_cast<int> (studio.countIn()) + 1, juce::dontSendNotification);

        const auto& ps = studio.punchSession();
        const bool punchActiveHere = ps.active && ps.trackId == t->id && ps.groupId == grp->id;
        const bool hasCandidate = punchActiveHere && ps.candidateTakeId != model::invalidId;

        if (punchActiveHere)
        {
            const auto check = model::validatePunchRange (studio.project(), *grp, ps.fromBeat, ps.toBeat, studio.preRollBars());
            juce::String status = "Punch Bars " + barText (ps.fromBeat, bpb) + "-" + barText (ps.toBeat, bpb)
                                  + juce::String::fromUTF8 (" · ");
            if (hasCandidate)
                status << "Recorded " << takeNameOf (ps.candidateTakeId) << " (old comp preserved — Compare, Retry, Keep or Cancel)";
            else
                status << juce::String::fromUTF8 (check.reason.c_str());
            punchStatusLabel.setText (status, juce::dontSendNotification);
            punchStatusLabel.setColour (juce::Label::textColourId, check.overlapsLocked ? colour::danger : colour::text);
            punchRecordButton.setEnabled (check.valid && ! studio.isRecording() && ! t->input.none());
        }
        else
        {
            punchStatusLabel.setText ("Punch Assistant: select a phrase and click Punch this phrase (never records automatically).",
                                      juce::dontSendNotification);
            punchStatusLabel.setColour (juce::Label::textColourId, colour::textDim);
            punchRecordButton.setEnabled (false);
        }

        punchCompareButton.setEnabled (hasCandidate);
        punchRetryButton.setEnabled (hasCandidate);
        punchKeepButton.setEnabled (hasCandidate);
        punchCancelButton.setEnabled (punchActiveHere);
    }

    void TakesView::renderAuditionSlice (double fromBeat, double toBeat, model::Id overrideTakeId)
    {
        const auto* grp = group();
        if (grp == nullptr || toBeat <= fromBeat)
            return;
        const auto& song = studio.project();
        const double padBeats = 1.0;
        const double sliceStart = std::max (grp->fromBeat, fromBeat - padBeats);
        const double sliceEnd = std::min (grp->toBeat, toBeat + padBeats);
        const double totalSec = song.secondsBetween (sliceStart, sliceEnd);
        if (totalSec <= 0.01)
            return;

        const double sr = 48000.0;
        const int frames = static_cast<int> (std::llround (totalSec * sr));
        juce::AudioBuffer<float> buf (2, std::max (1, frames));
        buf.clear();

        // Build temporary comp segments with optional override inside [fromBeat, toBeat).
        std::vector<model::CompSegment> segs = grp->comp;
        if (overrideTakeId != model::invalidId)
        {
            std::vector<model::CompSegment> next;
            for (const auto& s : segs)
            {
                if (s.toBeat <= fromBeat || s.fromBeat >= toBeat)
                    next.push_back (s);
                else
                {
                    if (s.fromBeat < fromBeat) next.push_back ({ s.fromBeat, fromBeat, s.takeId });
                    if (s.toBeat > toBeat)     next.push_back ({ toBeat, s.toBeat, s.takeId });
                }
            }
            next.push_back ({ fromBeat, toBeat, overrideTakeId });
            segs = std::move (next);
        }

        const int fadeFrames = static_cast<int> (std::llround (0.005 * sr));
        for (const auto& seg : segs)
        {
            const double a = std::max (sliceStart, seg.fromBeat);
            const double b = std::min (sliceEnd, seg.toBeat);
            if (b <= a)
                continue;
            const auto* tk = grp->findTake (seg.takeId);
            if (tk == nullptr)
                continue;
            for (const auto& clip : tk->clips)
            {
                if (clip.kind != model::ClipKind::audio)
                    continue;
                const auto asset = studio.player().loadAudio (clip.audioFile);
                if (asset == nullptr || asset->sampleRate <= 0.0)
                    continue;
                const double ca = std::max (a, clip.startBeat);
                const double cb = std::min (b, clip.endBeat());
                if (cb <= ca)
                    continue;
                const int dst0 = static_cast<int> (std::llround (song.secondsBetween (sliceStart, ca) * sr));
                const int count = static_cast<int> (std::llround (song.secondsBetween (ca, cb) * sr));
                const double srcOffSec = clip.audioOffsetSeconds + song.secondsBetween (clip.startBeat, ca);
                for (int i = 0; i < count; ++i)
                {
                    const int di = dst0 + i;
                    const int si = static_cast<int> (std::llround ((srcOffSec + static_cast<double> (i) / sr) * asset->sampleRate));
                    if (di < 0 || di >= frames || si < 0 || si >= asset->buffer.getNumSamples())
                        continue;
                    float env = 1.0f;
                    if (i < fadeFrames) env = std::min (env, static_cast<float> (i) / static_cast<float> (std::max (1, fadeFrames)));
                    if (count - 1 - i < fadeFrames) env = std::min (env, static_cast<float> (count - 1 - i) / static_cast<float> (std::max (1, fadeFrames)));
                    const float l = asset->buffer.getSample (0, si) * env;
                    const float r = (asset->buffer.getNumChannels() >= 2 ? asset->buffer.getSample (1, si) : asset->buffer.getSample (0, si)) * env;
                    buf.addSample (0, di, l);
                    buf.addSample (1, di, r);
                }
            }
        }
        studio.previewBuffer (buf, sr, 0.0, 0.0f);
    }

    void TakesView::auditionPhraseAB (bool forceComparePunch)
    {
        const auto* grp = group();
        if (grp == nullptr)
            return;

        auditionPlayingAlternate = ! auditionPlayingAlternate;
        if (forceComparePunch)
        {
            const auto& ps = studio.punchSession();
            if (! ps.active || ps.candidateTakeId == model::invalidId)
                return;
            renderAuditionSlice (ps.fromBeat, ps.toBeat, auditionPlayingAlternate ? ps.candidateTakeId : model::invalidId);
            studio.setMessage (auditionPlayingAlternate ? "Auditioning new punch take (with joins)" : "Auditioning previous comp (with joins)");
            return;
        }
        if (selectedPhraseIndex < 0 || selectedPhraseIndex >= static_cast<int> (suggestions.size()))
            return;
        const auto& sug = suggestions[static_cast<size_t> (selectedPhraseIndex)];
        const auto altId = static_cast<model::Id> (sug.suggestedTakeId);
        renderAuditionSlice (sug.phrase.fromBeat, sug.phrase.toBeat, auditionPlayingAlternate ? altId : model::invalidId);
        studio.setMessage (auditionPlayingAlternate ? "Auditioning B: suggested take (with joins)" : "Auditioning A: current comp (with joins)");
    }

    void TakesView::toggleSelectedPhraseLock()
    {
        auto* t = track();
        auto* grp = group();
        if (t == nullptr || grp == nullptr || selectedPhraseIndex < 0 || selectedPhraseIndex >= static_cast<int> (phrases.size()))
            return;
        const auto& ph = phrases[static_cast<size_t> (selectedPhraseIndex)];
        const auto before = studio.project();
        if (model::toggleCompLock (studio.project(), t->id, grp->id, ph.fromBeat, ph.toBeat))
        {
            studio.checkpointFrom (before);
            const bool nowLocked = model::isRangeLocked (*grp, ph.fromBeat, ph.toBeat);
            studio.setMessage (nowLocked ? "Locked phrase (protected from Comp Assistant and Punch Assistant)"
                                         : "Unlocked phrase");
            refreshSuggestionsForPhrases();
        }
    }

    void TakesView::applySelectedPhrase()
    {
        auto* t = track();
        auto* grp = group();
        if (t == nullptr || grp == nullptr || selectedPhraseIndex < 0 || selectedPhraseIndex >= static_cast<int> (suggestions.size()))
            return;
        const auto& sug = suggestions[static_cast<size_t> (selectedPhraseIndex)];
        const auto tid = static_cast<model::Id> (sug.suggestedTakeId);
        if (tid == model::invalidId)
            return;
        const auto before = studio.project();
        if (model::applyCompChoice (studio.project(), t->id, grp->id, sug.phrase.fromBeat, sug.phrase.toBeat, tid, true, "Before Comp Assistant"))
        {
            studio.checkpointFrom (before);
            studio.setMessage ("Applied suggested take to " + juce::String::fromUTF8 (sug.phrase.label.c_str())
                               + " (previous comp saved as alternate)");
            refreshSuggestionsForPhrases();
        }
    }

    void TakesView::stagePunchFromSelection()
    {
        auto* t = track();
        auto* grp = group();
        if (t == nullptr || grp == nullptr || selectedPhraseIndex < 0 || selectedPhraseIndex >= static_cast<int> (phrases.size()))
            return;
        double from = phrases[static_cast<size_t> (selectedPhraseIndex)].fromBeat;
        double to = phrases[static_cast<size_t> (selectedPhraseIndex)].toBeat;
        if (selectedPhraseIndex < static_cast<int> (suggestions.size()))
        {
            const auto& sug = suggestions[static_cast<size_t> (selectedPhraseIndex)];
            if (sug.needsRetake && sug.suggestedPunchToBeat > sug.suggestedPunchFromBeat)
            {
                from = sug.suggestedPunchFromBeat;
                to = sug.suggestedPunchToBeat;
            }
        }
        // Selecting/staging a punch suggestion NEVER starts recording!
        studio.preparePunchSession (t->id, grp->id, from, to);
        studio.setMessage ("Punch range staged — adjust handles if needed, confirm input, and press Record punch");
        updateAssistantUi();
        repaint();
    }

    juce::Rectangle<int> TakesView::phraseStripArea() const
    {
        return juce::Rectangle<int> (namesWidth, headerBarHeight + rulerHeight,
                                      std::max (1, getWidth() - namesWidth - space::sm), phraseStripHeight);
    }

    juce::Rectangle<int> TakesView::namesArea() const
    {
        const int footer = group() != nullptr ? assistantFooterHeight : 0;
        return getLocalBounds().withTrimmedTop (headerBarHeight + rulerHeight + phraseStripHeight)
                               .withTrimmedBottom (footer)
                               .removeFromLeft (namesWidth);
    }

    juce::Rectangle<int> TakesView::lanesArea() const
    {
        const int footer = group() != nullptr ? assistantFooterHeight : 0;
        return getLocalBounds().withTrimmedTop (headerBarHeight + rulerHeight + phraseStripHeight)
                               .withTrimmedBottom (footer)
                               .withTrimmedLeft (namesWidth)
                               .withTrimmedRight (space::sm);
    }

    double TakesView::xToBeat (float x) const
    {
        const auto* g = group();
        const auto area = lanesArea();
        if (g == nullptr || area.getWidth() <= 0)
            return 0.0;
        const auto t = (x - static_cast<float> (area.getX())) / static_cast<float> (area.getWidth());
        return g->fromBeat + juce::jlimit (0.0, 1.0, static_cast<double> (t)) * (g->toBeat - g->fromBeat);
    }

    float TakesView::beatToX (double beat) const
    {
        const auto* g = group();
        const auto area = lanesArea();
        if (g == nullptr || g->toBeat <= g->fromBeat)
            return static_cast<float> (area.getX());
        return static_cast<float> (area.getX()) + static_cast<float> ((beat - g->fromBeat) / (g->toBeat - g->fromBeat)) * static_cast<float> (area.getWidth());
    }

    int TakesView::laneAt (int y) const
    {
        const auto* g = group();
        const auto area = lanesArea();
        if (g == nullptr || y < area.getY() || y > area.getBottom())
            return -2;
        const auto row = (y - area.getY()) / laneHeight;
        if (row == 0)
            return -1;
        return row - 1 < static_cast<int> (g->takes.size()) ? row - 1 : -2;
    }

    juce::Colour TakesView::takeColour (size_t index) const
    {
        return app::takeColour (index);
    }

    void TakesView::paint (juce::Graphics& g)
    {
        drawPanelHeader (g, getLocalBounds().removeFromTop (headerBarHeight), {});
        const auto* grp = group();
        if (grp == nullptr)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::body));
            g.drawFittedText (emptyText, getLocalBounds().withTrimmedTop (headerBarHeight).reduced (space::xl), juce::Justification::centred, 3);
            return;
        }

        auto& song = studio.project();
        const auto bpb = song.beatsPerBar();
        const auto lanes = lanesArea();
        const auto names = namesArea();
        const auto pstrip = phraseStripArea();

        // Ruler: bar numbers and beat ticks across the range.
        const auto ruler = juce::Rectangle<int> (lanes.getX(), headerBarHeight, lanes.getWidth(), rulerHeight);
        g.setFont (font (type::caption));
        for (auto beat = std::ceil (grp->fromBeat); beat < grp->toBeat; beat += 1.0)
        {
            const auto x = beatToX (beat);
            const bool bar = std::fmod (beat, bpb) < 1.0e-6;
            g.setColour (bar ? colour::gridBar : colour::gridBeat);
            g.fillRect (x, static_cast<float> (lanes.getY()), 1.0f, static_cast<float> (lanes.getHeight()));
            if (bar)
            {
                g.setColour (colour::textFaint);
                g.drawText (barText (beat, bpb), juce::Rectangle<float> (x + 3.0f, static_cast<float> (ruler.getY()), 40.0f, static_cast<float> (rulerHeight)),
                            juce::Justification::centredLeft);
            }
        }

        // Editable phrase strip (P3-D02): click phrase to select, drag boundaries without stretching audio.
        g.setColour (colour::panel);
        g.fillRect (0, pstrip.getY(), getWidth(), pstrip.getHeight());
        g.setColour (colour::textFaint);
        g.setFont (font (type::caption - 1.0f, Weight::semibold));
        g.drawText ("PHRASES", space::md, pstrip.getY(), namesWidth - space::md, pstrip.getHeight(), juce::Justification::centredLeft);
        for (size_t i = 0; i < phrases.size(); ++i)
        {
            const auto& ph = phrases[i];
            const float x0 = beatToX (ph.fromBeat), x1 = beatToX (ph.toBeat);
            const auto box = juce::Rectangle<float> (x0 + 1.0f, static_cast<float> (pstrip.getY()) + 2.0f,
                                                     std::max (4.0f, x1 - x0 - 2.0f), static_cast<float> (pstrip.getHeight()) - 4.0f);
            const bool selected = (static_cast<int> (i) == selectedPhraseIndex);
            const bool locked = model::isRangeLocked (*grp, ph.fromBeat, ph.toBeat);
            const bool needsPunch = i < suggestions.size() && suggestions[i].needsRetake;
            g.setColour (selected ? colour::accent.withAlpha (0.28f)
                                  : (needsPunch ? colour::warning.withAlpha (0.18f) : colour::raised));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (locked ? colour::warning : (selected ? colour::accent : colour::line));
            g.drawRoundedRectangle (box, 3.0f, selected || locked ? 1.25f : 1.0f);
            g.setColour (colour::text);
            g.setFont (font (type::caption - 1.0f, selected ? Weight::semibold : Weight::regular));
            juce::String tag = juce::String::fromUTF8 (ph.label.c_str());
            if (locked) tag << " [LOCK]";
            else if (needsPunch) tag << " [!]";
            g.drawFittedText (tag, box.reduced (4.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1);
        }

        // Lane rows: the comp, then one per take.
        auto rowRect = [&] (int row) { return juce::Rectangle<int> (0, lanes.getY() + row * laneHeight, getWidth(), laneHeight); };
        for (int row = 0; row <= static_cast<int> (grp->takes.size()); ++row)
        {
            const auto r = rowRect (row);
            if (r.getY() >= lanes.getBottom())
                break;
            g.setColour (row == 0 ? colour::raised : colour::panel);
            g.fillRect (r.getIntersection (juce::Rectangle<int> (0, lanes.getY(), getWidth(), lanes.getHeight())));
            g.setColour (colour::hairline);
            g.fillRect (r.getX(), std::min (lanes.getBottom(), r.getBottom()) - 1, r.getWidth(), 1);
        }

        auto takeIndexOf = [grp] (model::Id id) -> int
        {
            for (size_t i = 0; i < grp->takes.size(); ++i)
                if (grp->takes[i].id == id)
                    return static_cast<int> (i);
            return -1;
        };

        // Comp lane: which take plays where + shared locked ranges.
        {
            const auto r = rowRect (0);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::semibold));
            g.drawText ("Comp", names.getX() + space::md, r.getY(), namesWidth - space::md, laneHeight, juce::Justification::centredLeft);
            for (const auto& seg : grp->comp)
            {
                const auto index = takeIndexOf (seg.takeId);
                if (index < 0)
                    continue;
                const auto x0 = beatToX (seg.fromBeat), x1 = beatToX (seg.toBeat);
                const auto box = juce::Rectangle<float> (x0, static_cast<float> (r.getY()) + 6.0f, x1 - x0, static_cast<float> (laneHeight) - 12.0f).reduced (0.5f, 0.0f);
                g.setColour (takeColour (static_cast<size_t> (index)).withAlpha (0.85f));
                g.fillRoundedRectangle (box, 3.0f);
                if (box.getWidth() > 28.0f)
                {
                    g.setColour (colour::onAccent);
                    g.setFont (font (type::caption, Weight::semibold));
                    g.drawText (juce::String (index + 1), box.reduced (6.0f, 0.0f), juce::Justification::centredLeft, false);
                }
            }
            for (const auto& lk : grp->lockedRanges)
            {
                const float x0 = beatToX (lk.fromBeat), x1 = beatToX (lk.toBeat);
                const auto box = juce::Rectangle<float> (x0, static_cast<float> (r.getY()) + 3.0f,
                                                         std::max (4.0f, x1 - x0), static_cast<float> (laneHeight) - 6.0f);
                g.setColour (colour::warning);
                g.drawRoundedRectangle (box, 3.0f, 1.5f);
            }
        }

        // Take lanes: the take's clips, bright where the comp plays them, dimmed if excluded.
        for (size_t i = 0; i < grp->takes.size(); ++i)
        {
            const auto& take = grp->takes[i];
            const auto r = rowRect (static_cast<int> (i) + 1);
            if (r.getY() >= lanes.getBottom())
                break;
            const bool excluded = model::isTakeExcluded (*grp, take.id);
            const auto c = excluded ? colour::textFaint : takeColour (i);

            g.setColour (c);
            g.fillRect (names.getX() + space::sm, r.getY() + 12, 3, laneHeight - 24);
            g.setColour (excluded ? colour::textFaint : colour::text);
            g.setFont (font (type::label, Weight::medium));
            auto label = juce::String::fromUTF8 (take.name.c_str());
            if (excluded)
                label << " (excl)";
            g.drawText (label, names.getX() + space::lg, r.getY(), namesWidth - space::lg - space::sm, laneHeight,
                        juce::Justification::centredLeft, true);

            for (const auto& clip : take.clips)
            {
                const auto x0 = beatToX (clip.startBeat), x1 = beatToX (clip.endBeat());
                const auto box = juce::Rectangle<float> (x0, static_cast<float> (r.getY()) + 4.0f, x1 - x0, static_cast<float> (laneHeight) - 8.0f);
                g.setColour (c.withAlpha (excluded ? 0.08f : 0.14f));
                g.fillRoundedRectangle (box, 3.0f);
                if (clip.kind == model::ClipKind::audio)
                {
                    if (const auto asset = studio.player().loadAudio (clip.audioFile))
                        drawWaveform (g, *asset, clip, song.tempoAt (clip.startBeat), box.reduced (0.0f, 2.0f), c.withAlpha (excluded ? 0.30f : 0.55f));
                }
                else if (const auto* pattern = song.findPattern (clip.patternId))
                {
                    for (const auto& [inst, list] : pattern->notes)
                        for (const auto& n : list)
                        {
                            const auto start = clip.startBeat + n.startBeat - clip.patternOffsetBeats;
                            if (start < clip.startBeat || start >= clip.endBeat())
                                continue;
                            const auto y = box.getBottom() - 3.0f - (static_cast<float> (n.key % 36) / 36.0f) * (box.getHeight() - 6.0f);
                            g.setColour (c.withAlpha (0.7f));
                            g.fillRect (beatToX (start), y, std::max (2.0f, beatToX (start + n.lengthBeats) - beatToX (start)), 2.0f);
                        }
                }
            }

            for (const auto& seg : grp->comp)
                if (seg.takeId == take.id)
                {
                    const auto x0 = beatToX (seg.fromBeat), x1 = beatToX (seg.toBeat);
                    const auto box = juce::Rectangle<float> (x0, static_cast<float> (r.getY()) + 4.0f, x1 - x0, static_cast<float> (laneHeight) - 8.0f);
                    g.setColour (c.withAlpha (0.22f));
                    g.fillRoundedRectangle (box, 3.0f);
                    g.setColour (c);
                    g.drawRoundedRectangle (box.reduced (0.75f), 3.0f, 1.5f);
                }
        }

        // Punch Assistant range & draggable handles overlay (P3-F02).
        const auto& ps = studio.punchSession();
        if (ps.active && ps.groupId == grp->id && ps.toBeat > ps.fromBeat)
        {
            const float px0 = beatToX (ps.fromBeat), px1 = beatToX (ps.toBeat);
            const auto pRect = juce::Rectangle<float> (px0, static_cast<float> (lanes.getY()),
                                                       std::max (4.0f, px1 - px0), static_cast<float> (lanes.getHeight()));
            g.setColour (colour::record.withAlpha (0.12f));
            g.fillRect (pRect);
            g.setColour (colour::record);
            g.fillRect (px0 - 1.5f, static_cast<float> (lanes.getY()), 3.0f, static_cast<float> (lanes.getHeight()));
            g.fillRect (px1 - 1.5f, static_cast<float> (lanes.getY()), 3.0f, static_cast<float> (lanes.getHeight()));
        }

        // Swipe in progress.
        if (dragMode == DragMode::swipe && dragLane >= 0)
        {
            const auto r = rowRect (dragLane + 1);
            const auto x0 = beatToX (std::min (dragFrom, dragTo)), x1 = beatToX (std::max (dragFrom, dragTo));
            g.setColour (colour::accent.withAlpha (0.25f));
            g.fillRect (juce::Rectangle<float> (x0, static_cast<float> (r.getY()), x1 - x0, static_cast<float> (laneHeight)));
            g.setColour (colour::accent);
            g.drawRect (juce::Rectangle<float> (x0, static_cast<float> (r.getY()), x1 - x0, static_cast<float> (laneHeight)), 1.5f);
        }

        // Playhead inside the range.
        const auto beat = studio.playhead();
        if (beat >= grp->fromBeat && beat <= grp->toBeat)
        {
            g.setColour (colour::playhead);
            g.fillRect (beatToX (beat), static_cast<float> (headerBarHeight), 1.5f, static_cast<float> (lanes.getBottom() - headerBarHeight));
        }

        // Footer separator & background
        const auto footerRect = getLocalBounds().removeFromBottom (assistantFooterHeight);
        g.setColour (colour::raised);
        g.fillRect (footerRect);
        g.setColour (colour::line);
        g.fillRect (footerRect.getX(), footerRect.getY(), footerRect.getWidth(), 1);
    }

    void TakesView::resized()
    {
        auto bar = getLocalBounds().removeFromTop (headerBarHeight).reduced (space::sm, 4);
        bar.removeFromLeft (dockTabsWidthFor (getWidth()) + 28);
        trackLabel.setBounds (bar.removeFromLeft (140));
        bar.removeFromLeft (space::xs);
        groupBox.setBounds (bar.removeFromLeft (190));
        bar.removeFromLeft (space::xs);
        analyzeButton.setBounds (bar.removeFromLeft (104));
        bar.removeFromLeft (space::xs);
        altCompBox.setBounds (bar.removeFromLeft (150));

        snapBox.setBounds (bar.removeFromRight (114));
        bar.removeFromRight (space::xs);
        flattenButton.setBounds (bar.removeFromRight (92));
        bar.removeFromRight (space::xs);
        vocalAlignButton.setBounds (bar.removeFromRight (96));

        // Integrated Comp Assistant + Punch Assistant footer
        auto footer = getLocalBounds().removeFromBottom (assistantFooterHeight).reduced (space::sm, 6);
        auto row1 = footer.removeFromTop (28);
        punchPhraseButton.setBounds (row1.removeFromRight (122));
        row1.removeFromRight (space::xs);
        usePhraseButton.setBounds (row1.removeFromRight (88));
        row1.removeFromRight (space::xs);
        excludeTakeButton.setBounds (row1.removeFromRight (74));
        row1.removeFromRight (space::xs);
        lockPhraseButton.setBounds (row1.removeFromRight (66));
        row1.removeFromRight (space::xs);
        auditionABButton.setBounds (row1.removeFromRight (92));
        row1.removeFromRight (space::sm);
        compSummaryLabel.setBounds (row1);

        footer.removeFromTop (6);
        auto row2 = footer.removeFromTop (28);
        punchCancelButton.setBounds (row2.removeFromRight (64));
        row2.removeFromRight (space::xs);
        punchKeepButton.setBounds (row2.removeFromRight (58));
        row2.removeFromRight (space::xs);
        punchRetryButton.setBounds (row2.removeFromRight (58));
        row2.removeFromRight (space::xs);
        punchCompareButton.setBounds (row2.removeFromRight (74));
        row2.removeFromRight (space::xs);
        punchRecordButton.setBounds (row2.removeFromRight (100));
        row2.removeFromRight (space::xs);
        punchCountInBox.setBounds (row2.removeFromRight (120));
        row2.removeFromRight (space::xs);
        punchPreRollBox.setBounds (row2.removeFromRight (112));
        row2.removeFromRight (space::xs);
        punchInputBox.setBounds (row2.removeFromRight (130));
        row2.removeFromRight (space::sm);
        punchStatusLabel.setBounds (row2);
    }

    void TakesView::applyComp (double from, double to, size_t takeIndex)
    {
        auto* grp = group();
        auto* t = track();
        if (grp == nullptr || t == nullptr || takeIndex >= grp->takes.size())
            return;
        const auto takeId = grp->takes[takeIndex].id;
        const auto name = juce::String::fromUTF8 (grp->takes[takeIndex].name.c_str());
        const auto before = studio.project();
        if (model::setComp (studio.project(), t->id, groupId, from, to, takeId))
        {
            studio.checkpointFrom (before);
            const auto bpb = studio.project().beatsPerBar();
            studio.setMessage (name + " plays from bar " + barText (from, bpb) + " to bar " + barText (to, bpb));
        }
    }

    void TakesView::mouseDown (const juce::MouseEvent& e)
    {
        dragMode = DragMode::none;
        dragLane = -2;
        dragBoundaryIndex = -1;

        const auto* grp = group();
        if (grp == nullptr)
            return;

        // 1. Check punch range handles first when Punch Assistant is active.
        const auto& ps = studio.punchSession();
        if (ps.active && ps.groupId == grp->id && lanesArea().contains (e.getPosition()))
        {
            const float px0 = beatToX (ps.fromBeat), px1 = beatToX (ps.toBeat);
            if (std::abs (static_cast<float> (e.x) - px0) <= 6.0f)
            {
                dragMode = DragMode::punchStart;
                return;
            }
            if (std::abs (static_cast<float> (e.x) - px1) <= 6.0f)
            {
                dragMode = DragMode::punchEnd;
                return;
            }
        }

        // 2. Check phrase strip click / editable boundary drag (without stretching audio).
        if (phraseStripArea().contains (e.getPosition()) && ! phrases.empty())
        {
            for (size_t i = 0; i + 1 < phrases.size(); ++i)
            {
                const float bx = beatToX (phrases[i].toBeat);
                if (std::abs (static_cast<float> (e.x) - bx) <= 6.0f)
                {
                    dragMode = DragMode::phraseBoundary;
                    dragBoundaryIndex = static_cast<int> (i);
                    return;
                }
            }
            const double beat = xToBeat (static_cast<float> (e.x));
            for (size_t i = 0; i < phrases.size(); ++i)
            {
                if (beat >= phrases[i].fromBeat && beat <= phrases[i].toBeat)
                {
                    selectedPhraseIndex = static_cast<int> (i);
                    updateAssistantUi();
                    repaint();
                    return;
                }
            }
        }

        // 3. Existing manual swipe comping & take menu.
        dragLane = laneAt (e.y);
        if (dragLane < 0)
            return;
        if (e.x < namesWidth || e.mods.isPopupMenu())
        {
            if (e.mods.isPopupMenu())
                showTakeMenu (static_cast<size_t> (dragLane));
            dragLane = -2;
            return;
        }
        const auto bpb = studio.project().beatsPerBar();
        const auto beat = xToBeat (static_cast<float> (e.x));
        dragFrom = snap == Snap::off ? beat : snapDown (beat, snap, bpb);
        dragTo = snap == Snap::off ? beat : dragFrom + snapBeats (snap, bpb);
        dragMode = DragMode::swipe;
        repaint();
    }

    void TakesView::mouseDrag (const juce::MouseEvent& e)
    {
        const auto* grp = group();
        if (grp == nullptr || dragMode == DragMode::none)
            return;
        const auto bpb = studio.project().beatsPerBar();
        const double rawBeat = xToBeat (static_cast<float> (e.x));
        const double snapped = snap == Snap::off ? rawBeat : snapDown (rawBeat, snap, bpb);

        if (dragMode == DragMode::phraseBoundary && dragBoundaryIndex >= 0 && dragBoundaryIndex + 1 < static_cast<int> (phrases.size()))
        {
            auto& left = phrases[static_cast<size_t> (dragBoundaryIndex)];
            auto& right = phrases[static_cast<size_t> (dragBoundaryIndex + 1)];
            const double clamped = std::clamp (snapped, left.fromBeat + 0.25, right.toBeat - 0.25);
            left.toBeat = clamped;
            right.fromBeat = clamped;
            repaint();
            return;
        }
        if (dragMode == DragMode::punchStart || dragMode == DragMode::punchEnd)
        {
            const auto& ps = studio.punchSession();
            if (ps.active && ps.groupId == grp->id)
            {
                double from = ps.fromBeat, to = ps.toBeat;
                if (dragMode == DragMode::punchStart)
                    from = std::clamp (snapped, grp->fromBeat, to - 0.25);
                else
                    to = std::clamp (snapped, from + 0.25, grp->toBeat);
                studio.preparePunchSession (ps.trackId, ps.groupId, from, to);
                updateAssistantUi();
                repaint();
            }
            return;
        }
        if (dragMode == DragMode::swipe && dragLane >= 0)
        {
            const auto anchor = xToBeat (static_cast<float> (e.getMouseDownX()));
            const auto step = snapBeats (snap, bpb);
            if (step <= 0.0)
            {
                dragFrom = anchor;
                dragTo = rawBeat;
            }
            else
            {
                dragFrom = std::floor (std::min (anchor, rawBeat) / step) * step;
                dragTo = std::ceil (std::max (anchor, rawBeat) / step - 1.0e-9) * step;
                if (dragTo <= dragFrom)
                    dragTo = dragFrom + step;
            }
            repaint();
        }
    }

    void TakesView::mouseUp (const juce::MouseEvent&)
    {
        if (dragMode == DragMode::phraseBoundary)
        {
            dragMode = DragMode::none;
            dragBoundaryIndex = -1;
            refreshSuggestionsForPhrases();
            return;
        }
        if (dragMode == DragMode::swipe && dragLane >= 0)
        {
            const auto from = std::min (dragFrom, dragTo), to = std::max (dragFrom, dragTo);
            const auto lane = static_cast<size_t> (dragLane);
            dragMode = DragMode::none;
            dragLane = -2;
            if (to - from > 1.0e-3)
                applyComp (from, to, lane);
            return;
        }
        dragMode = DragMode::none;
        dragLane = -2;
        repaint();
    }

    void TakesView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        const auto lane = laneAt (e.y);
        if (lane >= 0 && e.x < namesWidth)
            if (const auto* grp = group())
                applyComp (grp->fromBeat, grp->toBeat, static_cast<size_t> (lane));
    }

    void TakesView::showTakeMenu (size_t takeIndex)
    {
        const auto* grp = group();
        const bool excluded = (grp != nullptr && takeIndex < grp->takes.size())
                              && model::isTakeExcluded (*grp, grp->takes[takeIndex].id);
        juce::PopupMenu m;
        m.addItem (1, "Use this take everywhere");
        m.addItem (3, excluded ? "Include take in Comp Assistant" : "Exclude take from Comp Assistant");
        m.addSeparator();
        m.addItem (2, "Delete take");
        m.showMenuAsync (juce::PopupMenu::Options(), [this, takeIndex, excluded] (int r)
        {
            auto* g = group();
            auto* t = track();
            if (g == nullptr || t == nullptr || takeIndex >= g->takes.size())
                return;
            if (r == 1)
                applyComp (g->fromBeat, g->toBeat, takeIndex);
            else if (r == 3)
            {
                const auto before = studio.project();
                if (model::setTakeExcluded (studio.project(), t->id, groupId, g->takes[takeIndex].id, ! excluded))
                {
                    studio.checkpointFrom (before);
                    refreshSuggestionsForPhrases();
                    studio.setMessage (excluded ? "Included take in Comp Assistant" : "Excluded take from Comp Assistant");
                }
            }
            else if (r == 2)
            {
                const auto before = studio.project();
                const auto name = juce::String::fromUTF8 (g->takes[takeIndex].name.c_str());
                if (model::deleteTake (studio.project(), t->id, groupId, g->takes[takeIndex].id))
                {
                    studio.checkpointFrom (before);
                    studio.setMessage ("Deleted " + name + " (Ctrl+Z brings it back)");
                }
            }
        });
    }

    void TakesView::showGroupMenu()
    {
        juce::PopupMenu m;
        m.addItem (1, "Flatten: keep the comp as clips, remove the takes");
        const auto* current = group();
        const auto unused = current != nullptr ? model::unusedTakes (*current).size() : size_t { 0 };
        m.addItem (3, unused == 0 ? juce::String ("Delete unused takes (every take plays somewhere)")
                                  : "Delete unused takes (" + juce::String (unused) + ")", unused > 0);
        m.addItem (2, "Delete all takes here");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&flattenButton), [this] (int r)
        {
            auto* grp = group();
            auto* t = track();
            if (grp == nullptr || t == nullptr)
                return;
            const auto before = studio.project();
            bool done = false;
            if (r == 1)
                done = model::flattenTakes (studio.project(), t->id, groupId);
            else if (r == 3)
                done = model::deleteUnusedTakes (studio.project(), t->id, groupId) > 0;
            else if (r == 2)
            {
                std::vector<model::Id> ids;
                for (const auto& take : grp->takes)
                    ids.push_back (take.id);
                const auto gid = groupId;
                for (const auto id : ids)
                    done = model::deleteTake (studio.project(), t->id, gid, id) || done;
            }
            if (done)
            {
                studio.checkpointFrom (before);
                studio.setMessage (r == 1 ? "Flattened the takes into clips"
                                   : r == 3 ? "Deleted the unused takes (Ctrl+Z brings it back)"
                                            : "Deleted the takes (Ctrl+Z brings it back)");
            }
        });
    }
}
