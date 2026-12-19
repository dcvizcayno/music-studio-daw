#include "MidiImport.h"
#include "MidiExport.h"
#include "ProjectFile.h"
#include "Studio.h"
#include "ui/LookAndFeel.h"
#include "views/MidiImportDialog.h"
#include "views/MidiMergeDialog.h"

#include <ms/model/MidiMerge.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <vector>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    struct GuiScope
    {
        juce::ScopedJuceInitialiser_GUI gui;
        ms::ui::StudioLookAndFeel laf;
        GuiScope()  { juce::LookAndFeel::setDefaultLookAndFeel (&laf); }
        ~GuiScope() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    };

    juce::File writeFixture01 (const juce::File& dir)
    {
        constexpr int ppq = 480;
        juce::MidiFile file;
        file.setTicksPerQuarterNote (ppq);

        juce::MidiMessageSequence tempo;
        tempo.addEvent (juce::MidiMessage::textMetaEvent (3, "Conductor"), 0);
        tempo.addEvent (juce::MidiMessage::tempoMetaEvent (500000), 0);
        tempo.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4), 0);
        file.addTrack (tempo);

        juce::MidiMessageSequence guitar, piano, drums;
        guitar.addEvent (juce::MidiMessage::textMetaEvent (3, "Acoustic Guitar (steel)"), 0);
        guitar.addEvent (juce::MidiMessage::programChange (1, 25), 0);
        piano.addEvent (juce::MidiMessage::textMetaEvent (3, "Electric Piano 1"), 0);
        piano.addEvent (juce::MidiMessage::programChange (2, 4), 0);
        drums.addEvent (juce::MidiMessage::textMetaEvent (3, "Drums"), 0);

        const int gKeys[] { 40, 47, 52, 56, 59, 64 };
        for (int b = 0; b < 58; ++b)
        {
            for (int i = 0; i < 12; ++i)
            {
                guitar.addEvent (juce::MidiMessage::noteOn (1, gKeys[i % 6], static_cast<juce::uint8> (70 + i)), b * 1920 + i * 160);
                guitar.addEvent (juce::MidiMessage::noteOff (1, gKeys[i % 6], (juce::uint8) 48), b * 1920 + (i + 1) * 160);
            }
            if (b % 3 == 0)
            {
                guitar.addEvent (juce::MidiMessage::noteOn (1, 35, (juce::uint8) 92), b * 1920);
                guitar.addEvent (juce::MidiMessage::noteOff (1, 35, (juce::uint8) 48), b * 1920 + 240);
            }
        }
        const int pKeys[] { 72, 76, 79, 83, 86 };
        for (int i = 0; i < 20; ++i)
        {
            piano.addEvent (juce::MidiMessage::noteOn (2, pKeys[i % 5], (juce::uint8) 83), 216 * ppq + i * 384);
            piano.addEvent (juce::MidiMessage::noteOff (2, pKeys[i % 5], (juce::uint8) 48), 216 * ppq + (i + 1) * 384);
        }
        const int dKeys[] { 36, 42, 38, 42, 46 };
        for (int i = 0; i < 10; ++i)
        {
            drums.addEvent (juce::MidiMessage::noteOn (10, dKeys[i % 5], (juce::uint8) 108), 228 * ppq + i * 192);
            drums.addEvent (juce::MidiMessage::noteOff (10, dKeys[i % 5], (juce::uint8) 48), 228 * ppq + i * 192 + 96);
        }
        guitar.sort(); guitar.updateMatchedPairs();
        piano.sort();  piano.updateMatchedPairs();
        drums.sort();  drums.updateMatchedPairs();
        file.addTrack (guitar);
        file.addTrack (piano);
        file.addTrack (drums);

        const auto out = dir.getChildFile ("01-Three-Parts.mid");
        juce::FileOutputStream os (out);
        REQUIRE (os.openedOk());
        REQUIRE (file.writeTo (os, 1));
        os.flush();
        return out;
    }

    juce::File writeFixture02 (const juce::File& dir)
    {
        constexpr int ppq = 480;
        juce::MidiFile file;
        file.setTicksPerQuarterNote (ppq);
        juce::MidiMessageSequence lead;
        lead.addEvent (juce::MidiMessage::textMetaEvent (3, "Leading rest"), 0);
        lead.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 960);
        lead.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 0), 1200);
        lead.addEvent (juce::MidiMessage::noteOn (2, 67, (juce::uint8) 90), 2880);
        lead.addEvent (juce::MidiMessage::noteOff (2, 67, (juce::uint8) 48), 3360);
        lead.sort();
        file.addTrack (lead);

        const auto out = dir.getChildFile ("02-Leading-Rest.midi");
        juce::FileOutputStream os (out);
        REQUIRE (os.openedOk());
        REQUIRE (file.writeTo (os, 0));
        os.flush();
        return out;
    }
}

TEST_CASE ("C01/C02 Studio MIDI Merge: 1-step Undo, Redo, Keep-originals and .mssong round-trip", "[midi][studio][merge][c01][c02]")
{
    GuiScope gui;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-studio-midi-merge-" + juce::Uuid().toString());
    REQUIRE (dir.createDirectory());
    const auto f01 = writeFixture01 (dir);

    app::Studio studio;
    model::Project fresh;
    studio.newSongFrom (fresh);

    // Import Fixture 01 in Separate tracks mode
    app::MidiImportOptions opts;
    opts.generalMidi = true;
    REQUIRE (studio.importMidi (f01, 0.0, opts).ok());
    const auto tracksBeforeMerge = studio.project().tracks.size();
    REQUIRE (tracksBeforeMerge == 3);

    std::vector<model::Id> splitClips;
    for (const auto& t : studio.project().tracks)
        for (const auto& c : t.clips)
            splitClips.push_back (c.id);
    REQUIRE (splitClips.size() == 3);

    // Merge with defaults (Keep instruments, new track, mute contributing originals)
    model::ClipMergeRequest req;
    req.clipIds = splitClips;
    req.outputMode = model::MidiOutputMode::oneClipKeepInstruments;
    req.sourcePolicy = model::SourceClipPolicy::muteContributors;
    req.outputName = "Merged 01";

    model::ClipMergeResult merged;
    REQUIRE (studio.mergeMidiClips (req, &merged).ok());
    CHECK (merged.notes == 746);
    CHECK (merged.mutedClipIds.size() == 3);
    CHECK (studio.project().tracks.size() == tracksBeforeMerge + 1);
    for (const auto cid : splitClips)
        CHECK (studio.project().findClip (cid)->muted);

    // Save & reload .mssong round-trip
    const auto songFile = dir.getChildFile ("merged01.mssong");
    REQUIRE (app::saveProject (studio.project(), songFile).ok());
    model::Project reloaded;
    REQUIRE (app::loadProject (songFile, reloaded).ok());
    REQUIRE (reloaded.tracks.size() == tracksBeforeMerge + 1);
    const auto* reloadedPat = reloaded.findPattern (merged.patternIds.front());
    REQUIRE (reloadedPat != nullptr);
    int reloadedNotes = 0;
    for (const auto& [iid, nvec] : reloadedPat->notes)
        reloadedNotes += static_cast<int> (nvec.size());
    CHECK (reloadedNotes == 746);
    for (size_t i = 0; i < 3; ++i)
    {
        REQUIRE (reloaded.tracks[i].clips.size() == 1);
        CHECK (reloaded.tracks[i].clips[0].muted);
    }
    REQUIRE (reloaded.tracks[3].clips.size() == 1);
    CHECK_FALSE (reloaded.tracks[3].clips[0].muted);

    // One Undo completely restores unmuted originals and removes merged track/clip/pattern
    REQUIRE (studio.undo());
    CHECK (studio.project().tracks.size() == tracksBeforeMerge);
    for (const auto cid : splitClips)
        CHECK_FALSE (studio.project().findClip (cid)->muted);

    // One Redo brings back merged clip & mutes originals again
    REQUIRE (studio.redo());
    CHECK (studio.project().tracks.size() == tracksBeforeMerge + 1);
    for (const auto cid : splitClips)
        CHECK (studio.project().findClip (cid)->muted);

    // Undo and verify Keep originals playing leaves all 3 originals unmuted
    REQUIRE (studio.undo());
    req.sourcePolicy = model::SourceClipPolicy::keepPlaying;
    model::ClipMergeResult mergedKeep;
    REQUIRE (studio.mergeMidiClips (req, &mergedKeep).ok());
    CHECK (mergedKeep.mutedClipIds.empty());
    for (const auto cid : splitClips)
        CHECK_FALSE (studio.project().findClip (cid)->muted);

    dir.deleteRecursively();
}

TEST_CASE ("E03 Studio Piano Roll Import: Blend, Replace, Copy shared pattern, 1-step Undo and stale-file rejection", "[midi][studio][pianoroll][e03]")
{
    GuiScope gui;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-studio-pr-midi-" + juce::Uuid().toString());
    REQUIRE (dir.createDirectory());
    const auto f02 = writeFixture02 (dir);

    app::Studio studio;
    model::Project song;
    const auto inst = song.addInstrument ("Lead", model::InstrumentKind::synth);
    const auto pat = song.addPattern ("SharedPat");
    (void) song.addNote (pat, inst, model::Note { model::invalidId, 0.0, 0.5, 48, 0.8f });
    song.findPattern (pat)->steps[inst].assign (16, 0);
    song.findPattern (pat)->steps[inst][0] = 100;
    song.findPattern (pat)->controls[inst][1] = { { 0.0, 0.4f } };
    const auto tr = song.addTrack ("MIDI 1", model::TrackKind::midi);
    const auto c1 = song.addPatternClip (tr, pat, 0.0);
    const auto c2 = song.addPatternClip (tr, pat, 8.0);
    studio.newSongFrom (song);
    studio.selectClip (c1);
    studio.selectPattern (pat);
    studio.selectInstrument (inst);

    const auto tracksBefore = studio.project().tracks.size();

    // 1. Blend into existing instrument (retains existing note, step, control; adds 2 notes; 0 new tracks)
    {
        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::pianoRoll;
        req.patternEditMode = model::PatternEditMode::blend;
        req.targetPatternId = pat;
        req.targetInstrumentId = inst;
        req.targetClipId = c1;
        req.anchorBeat = 0.0;
        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportFile (f02, studio.project(), req, plan).ok());
        REQUIRE (plan.valid);
        CHECK (plan.patternReferenceCount == 2);

        app::MidiImportResult res;
        REQUIRE (studio.importMidiPlan (f02, plan, req, &res).ok());
        CHECK (studio.project().tracks.size() == tracksBefore);
        CHECK (studio.project().findPattern (pat)->notes.at (inst).size() == 3);
        CHECK (studio.project().findPattern (pat)->steps.at (inst)[0] == 100);
        CHECK (studio.project().findPattern (pat)->controls.at (inst).at (1).size() == 1);

        REQUIRE (studio.undo());
        CHECK (studio.project().findPattern (pat)->notes.at (inst).size() == 1);
    }

    // 2. Replace instrument contents with Make independent copy on c1 leaves c2 untouched
    {
        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::pianoRoll;
        req.patternEditMode = model::PatternEditMode::replaceInstrument;
        req.makeIndependentCopy = true;
        req.confirmReplaceInstrument = true;
        req.targetPatternId = pat;
        req.targetInstrumentId = inst;
        req.targetClipId = c1;
        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportFile (f02, studio.project(), req, plan).ok());
        REQUIRE (plan.valid);
        CHECK (plan.existingNotesToReplace == 1);
        CHECK (plan.existingStepsToReplace == 1);
        CHECK (plan.existingControlsToReplace == 1);

        app::MidiImportResult res;
        REQUIRE (studio.importMidiPlan (f02, plan, req, &res).ok());
        CHECK (studio.project().tracks.size() == tracksBefore);
        const auto newPatId = studio.project().findClip (c1)->patternId;
        CHECK (newPatId != pat);
        CHECK (studio.project().findClip (c2)->patternId == pat);
        CHECK (studio.project().findPattern (pat)->notes.at (inst).size() == 1);       // original shared pattern untouched
        CHECK (studio.project().findPattern (newPatId)->notes.at (inst).size() == 2);  // replaced with imported notes only
        CHECK (studio.project().findPattern (newPatId)->steps.count (inst) == 0);

        REQUIRE (studio.undo());
        CHECK (studio.project().findClip (c1)->patternId == pat);
    }

    // 3. Stale-file guard rejects commit when file changes on disk after preview
    {
        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::pianoRoll;
        req.targetPatternId = pat;
        req.targetInstrumentId = inst;
        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportFile (f02, studio.project(), req, plan).ok());
        REQUIRE (plan.valid);

        REQUIRE (f02.appendText ("corrupted"));
        const auto staleRes = studio.importMidiPlan (f02, plan, req);
        CHECK (staleRes.failed());
        CHECK (studio.project().findPattern (pat)->notes.at (inst).size() == 1);
    }

    dir.deleteRecursively();
}

TEST_CASE ("H01 MidiImportDialog & MidiMergeDialog render cleanly across light/dark looks with valid live preview", "[midi][ui][h01]")
{
    GuiScope gui;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-dialog-ui-" + juce::Uuid().toString());
    REQUIRE (dir.createDirectory());
    const auto f01 = writeFixture01 (dir);

    app::Studio studio;
    model::Project song;
    const auto inst = song.addInstrument ("Keys", model::InstrumentKind::synth);
    const auto p1 = song.addPattern ("P1");
    const auto p2 = song.addPattern ("P2");
    (void) song.addNote (p1, inst, model::Note { model::invalidId, 0.0, 1.0, 60, 0.8f });
    (void) song.addNote (p2, inst, model::Note { model::invalidId, 0.0, 1.0, 64, 0.8f });
    const auto t1 = song.addTrack ("MIDI 1", model::TrackKind::midi);
    const auto t2 = song.addTrack ("MIDI 2", model::TrackKind::midi);
    const auto c1 = song.addPatternClip (t1, p1, 0.0);
    const auto c2 = song.addPatternClip (t2, p2, 4.0);
    studio.newSongFrom (song);

    app::MidiScan scan;
    REQUIRE (app::scanMidiFile (f01, scan).ok());
    juce::MemoryBlock bytes;
    REQUIRE (f01.loadFileAsData (bytes));

    for (const auto& lookId : { juce::String ("studio-night"), juce::String ("porcelain-studio") })
    {
        ms::ui::applyLook (lookId);
        gui.laf.applyTokens();

        // Arrangement MidiImportDialog
        app::MidiImportDialog::Context arrCtx;
        arrCtx.entry = app::MidiImportEntry::arrangement;
        arrCtx.anchorBeat = 0.0;
        app::MidiImportDialog importDlg (studio, f01, bytes, scan, arrCtx);
        CHECK (importDlg.getWidth() >= 640);
        CHECK (importDlg.getHeight() >= 360);
        CHECK (importDlg.currentPlan().valid);
        CHECK (importDlg.currentPlan().totalNotes == 746);
        juce::Image img1 (juce::Image::ARGB, importDlg.getWidth(), importDlg.getHeight(), true);
        juce::Graphics g1 (img1);
        importDlg.paintEntireComponent (g1, true);

        // Piano Roll MidiImportDialog
        app::MidiImportDialog::Context prCtx;
        prCtx.entry = app::MidiImportEntry::pianoRoll;
        prCtx.targetPattern = p1;
        prCtx.targetInstrument = inst;
        prCtx.targetClip = c1;
        app::MidiImportDialog prDlg (studio, f01, bytes, scan, prCtx);
        CHECK (prDlg.currentPlan().valid);
        CHECK (prDlg.currentPlan().totalNotes == 736);   // pitched target excludes 10 drum notes by default!
        CHECK (prDlg.currentPlan().excludedDrumNotes == 10);

        // MidiMergeDialog
        app::MidiMergeDialog mergeDlg (studio, { c1, c2 });
        CHECK (mergeDlg.currentPlan().valid);
        CHECK (mergeDlg.currentPlan().totalNotes == 2);
        juce::Image img2 (juce::Image::ARGB, mergeDlg.getWidth(), mergeDlg.getHeight(), true);
        juce::Graphics g2 (img2);
        mergeDlg.paintEntireComponent (g2, true);
    }

    dir.deleteRecursively();
}
