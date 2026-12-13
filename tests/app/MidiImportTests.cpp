#include "MidiImport.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ms;
using Catch::Matchers::WithinAbs;

namespace
{
    juce::MemoryBlock makeMidiFile()
    {
        constexpr int ppq = 480;
        juce::MidiMessageSequence tempo;
        tempo.addEvent (juce::MidiMessage::tempoMetaEvent (600000), 0);   // 100 BPM
        tempo.addEvent (juce::MidiMessage::tempoMetaEvent (800000), 8 * ppq);   // 75 BPM from beat 8

        juce::MidiMessageSequence piano;
        piano.addEvent (juce::MidiMessage::textMetaEvent (3, "Piano"), 0);
        piano.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), 0);
        piano.addEvent (juce::MidiMessage::noteOff (1, 64), ppq);            // one beat
        piano.addEvent (juce::MidiMessage::noteOn (1, 67, (juce::uint8) 90), 2 * ppq);
        piano.addEvent (juce::MidiMessage::noteOff (1, 67), 3 * ppq);
        piano.updateMatchedPairs();

        juce::MidiMessageSequence drums;
        drums.addEvent (juce::MidiMessage::noteOn (10, 36, (juce::uint8) 110), 0);         // kick
        drums.addEvent (juce::MidiMessage::noteOff (10, 36), ppq / 4);
        drums.addEvent (juce::MidiMessage::noteOn (10, 38, (juce::uint8) 100), ppq);       // snare
        drums.addEvent (juce::MidiMessage::noteOff (10, 38), ppq + ppq / 4);
        drums.addEvent (juce::MidiMessage::noteOn (10, 56, (juce::uint8) 100), 2 * ppq);   // cowbell: no sound
        drums.addEvent (juce::MidiMessage::noteOff (10, 56), 2 * ppq + ppq / 4);

        juce::MidiFile file;
        file.setTicksPerQuarterNote (ppq);
        file.addTrack (tempo);
        file.addTrack (piano);
        file.addTrack (drums);
        juce::MemoryOutputStream out;
        REQUIRE (file.writeTo (out, 1));
        return out.getMemoryBlock();
    }
}

TEST_CASE ("A MIDI file imports as tracks, instruments and patterns", "[midi][import]")
{
    const auto bytes = makeMidiFile();

    model::Project song;   // empty arrangement: the file's tempo is adopted
    song.bpm = 120.0;
    app::MidiImportResult info;
    const auto r = app::importMidiData (bytes.getData(), bytes.getSize(), "Song", song, 4.0, info);
    INFO (r.message());
    REQUIRE (r.ok());
    CHECK (info.tracks == 2);
    CHECK (info.notes == 4);
    CHECK (info.skippedDrumNotes == 1);
    CHECK (info.tempoAdopted);
    CHECK_THAT (song.bpm, WithinAbs (100.0, 1e-6));
    REQUIRE (song.tempoPoints.size() == 1);   // the later change lands where the import starts plus 8 beats
    CHECK_THAT (song.tempoPoints[0].beat, WithinAbs (12.0, 1e-9));
    CHECK_THAT (song.tempoPoints[0].bpm, WithinAbs (75.0, 1e-6));

    REQUIRE (song.tracks.size() == 2);
    const auto& piano = song.tracks[0];
    CHECK (piano.name == "Piano");
    REQUIRE (piano.clips.size() == 1);
    CHECK_THAT (piano.clips[0].startBeat, WithinAbs (4.0, 1e-9));   // bar 2
    const auto* pattern = song.findPattern (piano.clips[0].patternId);
    REQUIRE (pattern != nullptr);
    REQUIRE (pattern->notes.size() == 1);
    const auto& notes = pattern->notes.begin()->second;
    REQUIRE (notes.size() == 2);
    CHECK (notes[0].key == 64);
    CHECK_THAT (notes[0].lengthBeats, WithinAbs (1.0, 1e-9));
    CHECK_THAT (notes[1].startBeat, WithinAbs (2.0, 1e-9));
    const auto* keys = song.findInstrument (pattern->notes.begin()->first);
    CHECK (keys->kind == model::InstrumentKind::synth);
    CHECK (keys->preset == "keys");

    // Drums map onto built-in voices.
    const auto& drums = song.tracks[1];
    CHECK (drums.name == "Drums");   // an unnamed channel 10 part
    const auto* drumPattern = song.findPattern (drums.clips.at (0).patternId);
    REQUIRE (drumPattern->notes.size() == 2);
    for (const auto& [id, lane] : drumPattern->notes)
        CHECK (model::isDrum (song.findInstrument (id)->kind));

    // A second import into a song with clips keeps the song's tempo, and reuses the drum voices.
    song.bpm = 90.0;
    const auto drumsBefore = std::count_if (song.instruments.begin(), song.instruments.end(), [] (const auto& i) { return model::isDrum (i.kind); });
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "Song", song, 0.0, info).ok());
    CHECK_FALSE (info.tempoAdopted);
    CHECK (song.bpm == 90.0);
    CHECK (song.tempoPoints.size() == 1);   // the song's tempo map is kept
    CHECK (std::count_if (song.instruments.begin(), song.instruments.end(), [] (const auto& i) { return model::isDrum (i.kind); }) == drumsBefore);
}

TEST_CASE ("Bad MIDI data is refused", "[midi][import]")
{
    model::Project song;
    app::MidiImportResult info;
    const char junk[] = "this is not a midi file";
    CHECK_FALSE (app::importMidiData (junk, sizeof (junk), "x", song, 0.0, info).ok());
    CHECK_FALSE (app::importMidiData (nullptr, 0, "x", song, 0.0, info).ok());
    CHECK (song.tracks.empty());
    CHECK_FALSE (app::importMidiFile (juce::File ("/no/such/file.mid"), song, 0.0, info).ok());
}

TEST_CASE ("Imported MIDI keeps its controllers", "[midi][import][controls]")
{
    constexpr int ppq = 480;
    juce::MidiMessageSequence part;
    part.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 0);           // pedal down
    part.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
    part.addEvent (juce::MidiMessage::controllerEvent (1, 1, 90), ppq);           // mod wheel
    part.addEvent (juce::MidiMessage::pitchWheel (1, 12288), ppq * 2);            // bend up
    part.addEvent (juce::MidiMessage::noteOff (1, 60), ppq * 3);
    part.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), ppq * 3);
    part.updateMatchedPairs();
    juce::MidiFile file;
    file.setTicksPerQuarterNote (ppq);
    file.addTrack (part);
    juce::MemoryOutputStream out;
    REQUIRE (file.writeTo (out, 1));

    model::Project song;
    app::MidiImportResult info;
    REQUIRE (app::importMidiData (out.getData(), out.getDataSize(), "Lead", song, 0.0, info).ok());
    CHECK (info.notes == 1);
    CHECK (info.controlPoints == 4);
    const auto& track = song.tracks.back();
    const auto* pattern = song.findPattern (track.clips.at (0).patternId);
    REQUIRE (pattern != nullptr);
    const auto& lanes = pattern->controls.begin()->second;
    REQUIRE (lanes.at (64).size() == 2);
    CHECK (lanes.at (64)[0].value == 1.0f);
    CHECK (lanes.at (64)[1].beat == 3.0);
    CHECK_THAT (lanes.at (model::pitchBendLane)[0].value, WithinAbs (12288.0 / 16383.0, 1e-6));
}

TEST_CASE ("With General MIDI sounds, imported parts keep their programs and drums keep every note", "[midi][import][gm]")
{
    constexpr int ppq = 480;
    juce::MidiMessageSequence sax;
    sax.addEvent (juce::MidiMessage::programChange (2, 65), 0);   // Alto Sax
    sax.addEvent (juce::MidiMessage::noteOn (2, 70, (juce::uint8) 100), 0);
    sax.addEvent (juce::MidiMessage::noteOff (2, 70), ppq);
    sax.addEvent (juce::MidiMessage::programChange (2, 0), 2 * ppq);   // after the first note: ignored
    sax.addEvent (juce::MidiMessage::noteOn (2, 72, (juce::uint8) 100), 2 * ppq);
    sax.addEvent (juce::MidiMessage::noteOff (2, 72), 3 * ppq);

    juce::MidiMessageSequence drums;
    drums.addEvent (juce::MidiMessage::programChange (10, 25), 0);   // TR-808 kit
    for (const int key : { 36, 38, 56, 49 })   // cowbell and crash have no built-in voice but a kit plays them
    {
        drums.addEvent (juce::MidiMessage::noteOn (10, key, (juce::uint8) 100), 0);
        drums.addEvent (juce::MidiMessage::noteOff (10, key), ppq / 4);
    }

    juce::MidiFile file;
    file.setTicksPerQuarterNote (ppq);
    file.addTrack (sax);
    file.addTrack (drums);
    juce::MemoryOutputStream out;
    REQUIRE (file.writeTo (out, 1));
    const auto bytes = out.getMemoryBlock();

    model::Project song;
    app::MidiImportResult info;
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "Tune", song, 0.0, info, true).ok());
    CHECK (info.tracks == 2);
    CHECK (info.notes == 6);
    CHECK (info.skippedDrumNotes == 0);

    REQUIRE (song.instruments.size() == 2);
    const auto& lead = song.instruments[0];
    CHECK (lead.kind == model::InstrumentKind::soundfont);
    CHECK (lead.bank == 0);
    CHECK (lead.program == 65);
    CHECK (lead.name == "Alto Sax");
    const auto& kit = song.instruments[1];
    CHECK (kit.kind == model::InstrumentKind::soundfont);
    CHECK (kit.bank == 128);
    CHECK (kit.program == 25);

    // Drum keys are kept as they are, so the kit plays the right drum.
    std::vector<int> keys;
    for (const auto& pattern : song.patterns)
        if (const auto it = pattern.notes.find (kit.id); it != pattern.notes.end())
            for (const auto& n : it->second)
                keys.push_back (n.key);
    std::sort (keys.begin(), keys.end());
    CHECK (keys == std::vector<int> { 36, 38, 49, 56 });
}

TEST_CASE ("Program changes after the first note become the pattern's program lane", "[midi][import][program]")
{
    constexpr int ppq = 480;
    juce::MidiMessageSequence part;
    part.addEvent (juce::MidiMessage::programChange (1, 0), 0);                     // piano: the instrument's sound
    part.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
    part.addEvent (juce::MidiMessage::noteOff (1, 60), ppq);
    part.addEvent (juce::MidiMessage::programChange (1, 48), ppq * 2);              // strings from beat 2
    part.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), ppq * 2);
    part.addEvent (juce::MidiMessage::noteOff (1, 64), ppq * 3);
    part.updateMatchedPairs();
    juce::MidiFile file;
    file.setTicksPerQuarterNote (ppq);
    file.addTrack (part);
    juce::MemoryOutputStream out;
    REQUIRE (file.writeTo (out, 1));

    model::Project song;
    app::MidiImportResult info;
    REQUIRE (app::importMidiData (out.getData(), out.getDataSize(), "Song", song, 0.0, info, true).ok());
    REQUIRE (song.instruments.size() == 1);
    const auto& inst = song.instruments[0];
    CHECK (inst.program == 0);
    CHECK (inst.followProgramChanges);
    REQUIRE (song.patterns.size() == 1);
    const auto& lanes = song.patterns[0].controls.at (inst.id);
    REQUIRE (lanes.count (model::programLane) == 1);
    const auto& lane = lanes.at (model::programLane);
    REQUIRE_FALSE (lane.empty());
    CHECK_THAT (lane.back().beat, WithinAbs (2.0, 1e-9));
    CHECK (std::lround (lane.back().value * 127.0f) == 48);
}

namespace
{
    /** One part, "Synth Choir", with notes in bars 1, 20, 40 and 60 (silence between). */
    juce::MemoryBlock makeLongPart()
    {
        constexpr int ppq = 480;
        juce::MidiMessageSequence part;
        part.addEvent (juce::MidiMessage::textMetaEvent (3, "Synth Choir"), 0);
        part.addEvent (juce::MidiMessage::programChange (1, 54), 0);   // Synth Voice
        for (const int bar : { 0, 19, 39, 59 })
        {
            part.addEvent (juce::MidiMessage::noteOn (1, 57, (juce::uint8) 100), bar * 4 * ppq);
            part.addEvent (juce::MidiMessage::noteOff (1, 57), bar * 4 * ppq + 2 * ppq);
        }
        part.updateMatchedPairs();
        juce::MidiFile file;
        file.setTicksPerQuarterNote (ppq);
        file.addTrack (part);
        juce::MemoryOutputStream out;
        REQUIRE (file.writeTo (out, 1));
        return out.getMemoryBlock();
    }
}

TEST_CASE ("A long MIDI part imports as one pattern unless splitting is asked for", "[midi][import][adr61]")
{
    const auto bytes = makeLongPart();

    model::Project song;
    app::MidiImportResult info;
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "File", song, 0.0, info, true).ok());
    CHECK (info.tracks == 1);
    CHECK (info.patterns == 1);
    REQUIRE (song.tracks.size() == 1);
    REQUIRE (song.tracks[0].clips.size() == 1);
    const auto* pattern = song.findPattern (song.tracks[0].clips[0].patternId);
    REQUIRE (pattern != nullptr);
    CHECK (pattern->name == "Synth Choir");
    CHECK (pattern->lengthSteps == 60 * 16);   // bars 1 to 60
    CHECK (pattern->notes.begin()->second.size() == 4);

    // Splitting into 16-bar patterns is still there when asked for (the old behaviour).
    model::Project split;
    app::MidiImportOptions options;
    options.generalMidi = true;
    options.splitBars = 16;
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "File", split, 0.0, info, options).ok());
    CHECK (info.patterns == 4);
    CHECK (split.tracks.at (0).clips.size() == 4);
}

TEST_CASE ("Each MIDI part can play a chosen sound", "[midi][import][adr61]")
{
    const auto bytes = makeMidiFile();   // piano part and drum part
    app::MidiScan scan;
    REQUIRE (app::scanMidiData (bytes.getData(), bytes.getSize(), "Song", scan).ok());
    REQUIRE (scan.parts.size() == 2);
    CHECK (scan.parts[0].trackName == "Piano");
    CHECK (scan.parts[0].notes == 2);
    CHECK_FALSE (scan.parts[0].drums());
    CHECK (scan.parts[1].trackName == "Drums");
    CHECK (scan.parts[1].drums());
    CHECK (scan.parts[1].notes == 3);

    model::Project song;
    const auto pad = song.addInstrument ("My pad", model::InstrumentKind::synth);
    song.findInstrument (pad)->preset = "pad";
    app::MidiImportOptions options;
    options.sounds = { "rack:" + std::to_string (pad), "gm:128:25" };
    app::MidiImportResult info;
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "Song", song, 0.0, info, options).ok());
    CHECK (info.skippedDrumNotes == 0);   // a kit plays every drum note
    CHECK (song.instruments.size() == 2);  // the pad was reused; one kit was added
    const auto* piano = song.findPattern (song.tracks.at (0).clips.at (0).patternId);
    CHECK (piano->notes.count (pad) == 1);
    const auto& kit = song.instruments.back();
    CHECK (kit.kind == model::InstrumentKind::soundfont);
    CHECK (kit.bank == 128);
    CHECK (kit.program == 25);

    // Built-in synth and plugin choices make new instruments named after the part.
    model::Project other;
    options.sounds = { "synth:lead", "plugin:/no/such/Synth.vst3" };
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "Song", other, 0.0, info, options).ok());
    REQUIRE (other.instruments.size() == 2);
    CHECK (other.instruments[0].preset == "lead");
    CHECK (other.instruments[0].name == "Piano");
    CHECK (other.instruments[1].kind == model::InstrumentKind::plugin);
    CHECK (other.instruments[1].pluginPath == "/no/such/Synth.vst3");
}

TEST_CASE ("A one-part MIDI file dropped on a MIDI track goes on that track", "[midi][import][adr61]")
{
    const auto bytes = makeLongPart();
    model::Project song;
    const auto target = song.addTrack ("MIDI 2", model::TrackKind::midi);
    const auto audio = song.addTrack ("Vocals");
    song.addAudioClip (audio, "/tmp/vocal.wav", 0.0, 8.0);

    app::MidiImportOptions options;
    options.targetTrack = target;
    app::MidiImportResult info;
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "File", song, 4.0, info, options).ok());
    CHECK (song.tracks.size() == 2);
    CHECK (song.findTrack (target)->name == "Synth Choir");   // a default name takes the part's
    CHECK (song.findTrack (target)->clips.size() == 1);

    // A track with audio does not take MIDI: a new track instead.
    options.targetTrack = audio;
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "File", song, 4.0, info, options).ok());
    CHECK (song.tracks.size() == 3);
    CHECK (song.findTrack (audio)->name == "Vocals");
}

TEST_CASE ("The MIDI import can take or keep the tempo whatever the song holds (ADR-0089)", "[midi][import][tempo]")
{
    const auto bytes = makeMidiFile();
    app::MidiImportResult info;

    // Keep the song's tempo even in an empty arrangement.
    model::Project empty;
    empty.bpm = 120.0;
    app::MidiImportOptions keep;
    keep.tempo = app::MidiImportOptions::Tempo::keepSong;
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "Song", empty, 0.0, info, keep).ok());
    CHECK_FALSE (info.tempoAdopted);
    CHECK (empty.bpm == 120.0);
    CHECK (empty.tempoPoints.empty());

    // Take the file's tempo into a song that already has clips.
    app::MidiImportOptions take;
    take.tempo = app::MidiImportOptions::Tempo::useFile;
    REQUIRE (app::importMidiData (bytes.getData(), bytes.getSize(), "Song", empty, 0.0, info, take).ok());
    CHECK (info.tempoAdopted);
    CHECK_THAT (empty.bpm, WithinAbs (100.0, 1e-6));
    REQUIRE (empty.tempoPoints.size() == 1);
    CHECK_THAT (empty.tempoPoints[0].bpm, WithinAbs (75.0, 1e-6));
}
