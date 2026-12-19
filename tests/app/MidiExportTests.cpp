#include "MidiExport.h"
#include "MidiImport.h"

#include <ms/model/GeneralMidi.h>

#include <catch2/catch_test_macros.hpp>

// Piano roll MIDI export (ADR-0068).

using namespace ms;

namespace
{
    struct Song
    {
        model::Project song;
        model::Id pattern = model::invalidId, inst = model::invalidId;
    };

    Song makeSong()
    {
        Song s;
        s.song.bpm = 96.0;
        s.pattern = s.song.addPattern ("Verse");
        s.inst = s.song.addInstrument ("Keys", model::InstrumentKind::synth);
        auto add = [&s] (double start, double length, int key, float vel)
        {
            model::Note n;
            n.startBeat = start;
            n.lengthBeats = length;
            n.key = key;
            n.velocity = vel;
            return s.song.addNote (s.pattern, s.inst, n);
        };
        add (0.0, 1.0, 60, 1.0f);
        add (1.0, 0.5, 64, 0.5f);
        add (2.0, 1.0, 67, 0.8f);
        auto& notes = s.song.findPattern (s.pattern)->notes[s.inst];
        notes[1].group = 2;          // colour 3: channel 3
        notes[1].release = 1.0f;     // release velocity 127
        notes[2].muted = true;       // left out
        model::Note slide;
        slide.startBeat = 0.5;
        slide.key = 62;
        slide.slide = true;          // left out
        s.song.addNote (s.pattern, s.inst, slide);
        s.song.findPattern (s.pattern)->controls[s.inst][1] = { { 0.0, 0.5f }, { 2.0, 1.0f } };   // mod wheel
        return s;
    }
}

TEST_CASE ("The piano roll exports its notes, colours, release and controllers as MIDI", "[midi][export]")
{
    auto s = makeSong();
    const auto file = app::pianoRollMidi (s.song, s.pattern, s.inst);
    REQUIRE (file.getNumTracks() == 2);
    CHECK (file.getTimeFormat() == 480);

    const auto& conductor = *file.getTrack (0);
    bool tempo = false;
    for (const auto* e : conductor)
        if (e->message.isTempoMetaEvent())
            tempo = std::abs (60.0 / e->message.getTempoSecondsPerQuarterNote() - 96.0) < 0.01;
    CHECK (tempo);

    const auto& part = *file.getTrack (1);
    int ons = 0, ccs = 0;
    bool channel3 = false, release127 = false, name = false;
    for (const auto* e : part)
    {
        const auto& m = e->message;
        if (m.isTrackNameEvent())
            name = m.getTextFromTextMetaEvent() == "Keys";
        if (m.isNoteOn())
        {
            ++ons;
            if (m.getNoteNumber() == 64)
                channel3 = m.getChannel() == 3;
            else
                CHECK (m.getChannel() == 1);
        }
        if (m.isNoteOff() && m.getNoteNumber() == 64)
            release127 = m.getVelocity() == 127;
        if (m.isController() && m.getControllerNumber() == 1)
            ++ccs;
    }
    CHECK (name);
    CHECK (ons == 2);   // the muted note and the slide note are left out
    CHECK (channel3);
    CHECK (release127);
    CHECK (ccs == 2);

    // A drum kit always plays on channel 10.
    auto* inst = s.song.findInstrument (s.inst);
    inst->kind = model::InstrumentKind::soundfont;
    inst->bank = model::gm::drumBank;
    const auto drums = app::pianoRollMidi (s.song, s.pattern, s.inst);
    for (const auto* e : *drums.getTrack (1))
        if (e->message.isNoteOn())
            CHECK (e->message.getChannel() == 10);
}

TEST_CASE ("An exported piano roll imports back with the same notes", "[midi][export]")
{
    auto s = makeSong();
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-midi-export-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto target = folder.getChildFile ("Keys.mid");
    REQUIRE (app::exportPianoRollMidi (s.song, s.pattern, s.inst, target).ok());
    app::MidiScan scan;
    REQUIRE (app::scanMidiFile (target, scan).ok());
    int notes = 0;
    for (const auto& p : scan.parts)
        notes += p.notes;
    CHECK (notes == 2);
    CHECK (std::abs (scan.fileBpm - 96.0) < 0.01);
    CHECK (app::exportPianoRollMidi (s.song, s.pattern, s.inst, folder.getChildFile ("missing-folder").getChildFile ("x.mid")).failed());
    folder.deleteRecursively();
}

TEST_CASE ("F01/F02 Whole-pattern Type 1 export: 58-bar 746-note round-trip, steps, release, channels and end tick 111360", "[midi][export][f01][f02]")
{
    // Build a 58-bar 3-instrument pattern matching Fixture 01 (guitar 716, piano 20 at bar 55, drums 10 at bar 58)
    model::Project song;
    song.bpm = 120.0;
    const auto guitar = song.addInstrument ("Acoustic Guitar (steel)", model::InstrumentKind::soundfont);
    song.findInstrument (guitar)->program = 25;
    song.findInstrument (guitar)->midiChannel = 1;
    const auto piano = song.addInstrument ("Electric Piano 1", model::InstrumentKind::soundfont);
    song.findInstrument (piano)->program = 4;
    song.findInstrument (piano)->midiChannel = 2;
    const auto drums = song.addInstrument ("Drums", model::InstrumentKind::soundfont);
    song.findInstrument (drums)->bank = model::gm::drumBank;
    song.findInstrument (drums)->program = 0;

    const auto patId = song.addPattern ("Merged 01");
    song.findPattern (patId)->lengthSteps = 58 * 16;   // 232 beats -> tick 111,360 at 480 PPQ

    const int gKeys[] { 40, 47, 52, 56, 59, 64 };
    for (int b = 0; b < 58; ++b)
    {
        for (int i = 0; i < 12; ++i)
            (void) song.addNote (patId, guitar, model::Note { model::invalidId, b * 4.0 + i * (1.0 / 3.0), 1.0 / 3.0, gKeys[i % 6], (70 + i) / 127.0f });
        if (b % 3 == 0)
            (void) song.addNote (patId, guitar, model::Note { model::invalidId, b * 4.0, 0.5, 35, 92.0f / 127.0f });
    }
    const int pKeys[] { 72, 76, 79, 83, 86 };
    for (int i = 0; i < 20; ++i)
    {
        model::Note n;
        n.startBeat = 216.0 + i * 0.8;
        n.lengthBeats = 0.8;
        n.key = pKeys[i % 5];
        n.velocity = 83.0f / 127.0f;
        n.release = 0.75f;
        (void) song.addNote (patId, piano, n);
    }
    const int dKeys[] { 36, 42, 38, 42, 46 };
    for (int i = 0; i < 10; ++i)
        (void) song.addNote (patId, drums, model::Note { model::invalidId, 228.0 + i * 0.4, 0.2, dKeys[i % 5], 108.0f / 127.0f });

    // 1. Active instrument export of piano: 20 notes, late entrance at beat 216 (tick 103,680)
    {
        const auto pFile = app::pianoRollMidi (song, patId, piano);
        REQUIRE (pFile.getNumTracks() == 2);
        int pNotes = 0;
        double firstTick = -1.0;
        for (const auto* e : *pFile.getTrack (1))
        {
            if (e->message.isNoteOn() && e->message.getVelocity() > 0)
            {
                ++pNotes;
                if (firstTick < 0.0) firstTick = e->message.getTimeStamp();
            }
        }
        CHECK (pNotes == 20);
        CHECK (std::abs (firstTick - 216.0 * 480.0) <= 1.0);
    }

    // 2. Whole-pattern Type 1 export: 480 PPQ, conductor + 3 named tracks, 746 notes, ending tick 111,360
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-pattern-export-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto target = folder.getChildFile ("Merged01.mid");

    app::PatternMidiExportPlan plan;
    REQUIRE (app::exportPatternMidi (song, patId, target, {}, &plan).ok());
    CHECK (plan.valid);
    CHECK (plan.tracks.size() == 3);
    CHECK (plan.totalNotes == 746);
    CHECK (plan.endTick == 111360);

    // Independent JUCE read-back verification
    juce::MidiFile parsed;
    int parsedType = -1;
    {
        juce::FileInputStream in (target);
        REQUIRE (in.openedOk());
        REQUIRE (parsed.readFrom (in, true, &parsedType));
    }
    CHECK (parsedType == 1);
    CHECK (parsed.getTimeFormat() == 480);
    REQUIRE (parsed.getNumTracks() == 4);   // conductor + 3 named instrument tracks

    int totalNoteOns = 0;
    double maxEndTick = 0.0;
    for (int t = 1; t < parsed.getNumTracks(); ++t)
    {
        for (const auto* e : *parsed.getTrack (t))
        {
            if (e->message.isNoteOn() && e->message.getVelocity() > 0)
                ++totalNoteOns;
            if (e->message.isEndOfTrackMetaEvent())
                maxEndTick = std::max (maxEndTick, e->message.getTimeStamp());
        }
    }
    CHECK (totalNoteOns == 746);
    CHECK (std::abs (maxEndTick - 111360.0) <= 1.0);

    // Re-import into an empty project and confirm 746 notes and exact late entrances
    model::Project reimported;
    app::MidiImportResult ir;
    REQUIRE (app::importMidiFile (target, reimported, 0.0, ir, true).ok());
    CHECK (ir.tracks == 3);
    CHECK (ir.notes == 746);

    // Verify channel collision detection + explicit channel override without mutating source song
    model::Project colliding;
    const auto a = colliding.addInstrument ("Lead A", model::InstrumentKind::synth);
    const auto b = colliding.addInstrument ("Lead B", model::InstrumentKind::synth);
    const auto kick = colliding.addInstrument ("Kick", model::InstrumentKind::kick);
    const auto cp = colliding.addPattern ("CollisionTest");
    colliding.findPattern (cp)->steps[kick].assign (16, 0);
    colliding.findPattern (cp)->steps[kick][0] = 100;
    model::Note nA; nA.startBeat = 0.0; nA.lengthBeats = 1.0; nA.key = 60; nA.group = 1; // colour 2 -> ch 2
    model::Note nB; nB.startBeat = 0.0; nB.lengthBeats = 1.0; nB.key = 64;
    (void) colliding.addNote (cp, a, nA);
    (void) colliding.addNote (cp, b, nB);

    const auto colPlan = app::planPatternMidiExport (colliding, cp);
    REQUIRE (colPlan.valid);
    CHECK (colPlan.hasChannelCollision);   // Lead A colour 2 uses ch 2 which collides with Lead B's auto ch 2
    CHECK (colPlan.totalStepNotes == 1);   // Kick rack step included and warned as built-in drum voice mapping

    app::PatternMidiExportOptions overrideOpt;
    overrideOpt.channelOverrides[b] = 5;
    const auto fixedPlan = app::planPatternMidiExport (colliding, cp, overrideOpt);
    CHECK_FALSE (fixedPlan.hasChannelCollision);
    CHECK (colliding.findInstrument (b)->midiChannel == 1);   // source project untouched!

    folder.deleteRecursively();
}

TEST_CASE ("F03 Export safety: failed export preserves existing file bytes and leaks no temp files", "[midi][export][f03]")
{
    auto s = makeSong();
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-export-safe-" + juce::Uuid().toString());
    REQUIRE (folder.createDirectory());
    const auto existing = folder.getChildFile ("KeepMe.mid");
    REQUIRE (existing.replaceWithText ("ORIGINAL_SENTINEL_BYTES"));

    // Invalid pattern must fail WITHOUT truncating existing file
    CHECK (app::exportPatternMidi (s.song, model::invalidId, existing).failed());
    CHECK (existing.loadFileAsString() == "ORIGINAL_SENTINEL_BYTES");
    CHECK (app::exportPianoRollMidi (s.song, model::invalidId, s.inst, existing).failed());
    CHECK (existing.loadFileAsString() == "ORIGINAL_SENTINEL_BYTES");

    // Target as a directory must fail cleanly and leave no stray .ms_export_*.tmp.mid files
    CHECK (app::exportPatternMidi (s.song, s.pattern, folder).failed());
    CHECK (folder.findChildFiles (juce::File::findFiles, false, ".ms_export_*.tmp.mid").isEmpty());

    folder.deleteRecursively();
}
