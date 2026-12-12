#include "MidiExport.h"
#include "MidiImport.h"

#include <ms/model/GeneralMidi.h>

#include <catch2/catch_test_macros.hpp>

// Piano roll MIDI export (ADR-0067).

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
