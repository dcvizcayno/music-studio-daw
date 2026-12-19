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

// ============================================================================================================
// v5.1 Piano Roll MIDI Import & Shared Merge Plan Tests (Fixtures 01..10, A01..G02)
// ============================================================================================================
namespace
{
    // Exact C++ mirror of Mr-Music-Studio-MIDI-Fixtures.mjs so CI verifies all 10 synthetic fixtures deterministically.
    struct SyntheticMidiFixtures
    {
        static constexpr int ppq = 480;

        static void pushU16 (std::vector<std::uint8_t>& out, int n)
        {
            out.push_back (static_cast<std::uint8_t> ((n >> 8) & 0xff));
            out.push_back (static_cast<std::uint8_t> (n & 0xff));
        }

        static void pushU32 (std::vector<std::uint8_t>& out, std::uint32_t n)
        {
            pushU16 (out, static_cast<int> ((n >> 16) & 0xffff));
            pushU16 (out, static_cast<int> (n & 0xffff));
        }

        static void pushVlq (std::vector<std::uint8_t>& out, int n)
        {
            std::vector<std::uint8_t> bytes { static_cast<std::uint8_t> (n & 0x7f) };
            while ((n >>= 7) > 0)
                bytes.insert (bytes.begin(), static_cast<std::uint8_t> (0x80 | (n & 0x7f)));
            out.insert (out.end(), bytes.begin(), bytes.end());
        }

        struct Ev
        {
            int tick = 0;
            std::vector<std::uint8_t> bytes;
        };

        using TrackEvs = std::vector<Ev>;

        static TrackEvs makePart (const std::string& label)
        {
            std::vector<std::uint8_t> b { 0xff, 0x03 };
            pushVlq (b, static_cast<int> (label.size()));
            for (char c : label) b.push_back (static_cast<std::uint8_t> (c));
            return { { 0, std::move (b) } };
        }

        static void addNote (TrackEvs& tr, int ch1, int key, int tick, int dur, int vel, bool zeroOff = false)
        {
            tr.push_back ({ tick, { static_cast<std::uint8_t> (0x90 + ch1 - 1),
                                    static_cast<std::uint8_t> (key),
                                    static_cast<std::uint8_t> (vel) } });
            tr.push_back ({ tick + dur, { static_cast<std::uint8_t> ((zeroOff ? 0x90 : 0x80) + ch1 - 1),
                                          static_cast<std::uint8_t> (key),
                                          static_cast<std::uint8_t> (zeroOff ? 0 : 48) } });
        }

        static std::vector<std::uint8_t> buildSmf (const std::vector<TrackEvs>& tracks, int type = 1, int division = ppq)
        {
            std::vector<std::uint8_t> out { 'M', 'T', 'h', 'd' };
            pushU32 (out, 6);
            pushU16 (out, type);
            pushU16 (out, static_cast<int> (tracks.size()));
            pushU16 (out, division);
            for (const auto& evs : tracks)
            {
                auto sorted = evs;
                std::stable_sort (sorted.begin(), sorted.end(), [] (const Ev& a, const Ev& b) { return a.tick < b.tick; });
                std::vector<std::uint8_t> data;
                int prev = 0;
                for (const auto& e : sorted)
                {
                    pushVlq (data, e.tick - prev);
                    data.insert (data.end(), e.bytes.begin(), e.bytes.end());
                    prev = e.tick;
                }
                data.insert (data.end(), { 0x00, 0xff, 0x2f, 0x00 });
                out.insert (out.end(), { 'M', 'T', 'r', 'k' });
                pushU32 (out, static_cast<std::uint32_t> (data.size()));
                out.insert (out.end(), data.begin(), data.end());
            }
            return out;
        }

        static std::vector<std::uint8_t> fixture01()
        {
            auto tempo = makePart ("Conductor");
            tempo.push_back ({ 0, { 0xff, 0x51, 0x03, 7, 161, 32 } });
            tempo.push_back ({ 0, { 0xff, 0x58, 0x04, 4, 2, 24, 8 } });
            auto guitar = makePart ("Acoustic Guitar (steel)");
            auto piano  = makePart ("Electric Piano 1");
            auto drums  = makePart ("Drums");
            guitar.push_back ({ 0, { 192, 25 } });
            piano.push_back  ({ 0, { 193, 4 } });
            const int gKeys[] { 40, 47, 52, 56, 59, 64 };
            const int pKeys[] { 72, 76, 79, 83, 86 };
            const int dKeys[] { 36, 42, 38, 42, 46 };
            for (int b = 0; b < 58; ++b)
            {
                for (int i = 0; i < 12; ++i)
                    addNote (guitar, 1, gKeys[i % 6], b * 1920 + i * 160, 160, 70 + i);
                if (b % 3 == 0)
                    addNote (guitar, 1, 35, b * 1920, 240, 92);
            }
            for (int i = 0; i < 20; ++i)
                addNote (piano, 2, pKeys[i % 5], 216 * ppq + i * 384, 384, 83);
            for (int i = 0; i < 10; ++i)
                addNote (drums, 10, dKeys[i % 5], 228 * ppq + i * 192, 96, 108);
            return buildSmf ({ tempo, guitar, piano, drums });
        }

        static std::vector<std::uint8_t> fixture02()
        {
            auto lead = makePart ("Leading rest");
            addNote (lead, 1, 60, 960, 240, 100, true);
            addNote (lead, 2, 67, 2880, 480, 90, false);
            return buildSmf ({ lead }, 0);
        }

        static std::vector<std::uint8_t> fixture03()
        {
            auto tempo = makePart ("Conductor");
            tempo.push_back ({ 0, { 0xff, 0x51, 0x03, 7, 161, 32 } });
            auto first = makePart ("Keys"), second = makePart ("Keys");
            first.push_back ({ 0, { 192, 0 } });
            first.push_back ({ 0, { 176, 64, 127 } });
            first.push_back ({ 720, { 224, 0, 80 } });
            first.push_back ({ 1080, { 224, 0, 64 } });
            first.push_back ({ 1440, { 176, 64, 0 } });
            first.push_back ({ 1680, { 192, 4 } });
            second.push_back ({ 0, { 176, 64, 0 } });
            second.push_back ({ 720, { 224, 0, 48 } });
            second.push_back ({ 1080, { 224, 0, 64 } });
            addNote (first, 1, 60, 0, 480, 94);
            addNote (first, 1, 65, 1920, 240, 87);
            addNote (second, 1, 60, 240, 480, 70);
            return buildSmf ({ tempo, first, second });
        }

        static std::vector<std::uint8_t> fixture04()
        {
            auto lng = makePart ("Overflow");
            addNote (lng, 1, 60, 0, 480, 90);
            addNote (lng, 1, 62, 1024 * ppq, 480, 90);
            return buildSmf ({ lng }, 0);
        }

        static std::vector<std::uint8_t> fixtureMany (int count)
        {
            std::vector<TrackEvs> many;
            for (int i = 0; i < count; ++i)
            {
                auto tr = makePart ("Part " + std::to_string (i + 1));
                addNote (tr, 1, 36 + i, 0, 240, 80);
                many.push_back (std::move (tr));
            }
            return buildSmf (many);
        }

        static std::vector<std::uint8_t> fixture07Smpte()
        {
            auto lead = makePart ("Leading rest");
            addNote (lead, 1, 60, 960, 240, 100, true);
            return buildSmf ({ lead }, 0, 0xe728);
        }

        static std::vector<std::uint8_t> fixture08Truncated()
        {
            auto f = fixture02();
            f.resize (10);
            return f;
        }

        static std::vector<std::uint8_t> fixture09Type2()
        {
            auto a = makePart ("A"), b = makePart ("B");
            addNote (a, 1, 60, 0, 480, 90);
            addNote (b, 1, 64, 0, 480, 90);
            return buildSmf ({ a, b }, 2);
        }

        static std::vector<std::uint8_t> fixture10TempoMeter()
        {
            auto meter = makePart ("Meter and tempo");
            meter.push_back ({ 0, { 0xff, 0x58, 0x04, 3, 2, 24, 8 } });
            meter.push_back ({ 0, { 0xff, 0x51, 0x03, 7, 161, 32 } });         // 120 BPM
            meter.push_back ({ 6 * ppq, { 0xff, 0x51, 0x03, 9, 39, 192 } });   // 100 BPM
            auto metered = makePart ("Pulse");
            for (int i = 0; i < 12; ++i)
                addNote (metered, 1, 64, i * ppq, ppq, 75);
            return buildSmf ({ meter, metered });
        }
    };
}

TEST_CASE ("Fixture 01 acceptance (A01/A02/B01/C01): 58-bar 746-note Keep instruments, 736-note One instrument, and merge parity", "[midi][import][fixture01]")
{
    const auto f01 = SyntheticMidiFixtures::fixture01();

    // 1. Keep instruments at bar 5 (beat 16) on an eligible target track
    {
        model::Project song;
        const auto targetTrack = song.addTrack ("MIDI 1", model::TrackKind::midi);
        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::arrangement;
        req.anchorBeat = 16.0;
        req.outputMode = model::MidiOutputMode::oneClipKeepInstruments;
        req.targetTrackId = targetTrack;
        req.generalMidi = true;

        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportData (f01.data(), f01.size(), "01-Three-Parts", song, req, plan).ok());
        REQUIRE (plan.valid);
        CHECK (plan.totalNotes == 746);
        CHECK (plan.usesTargetTrack);
        CHECK (plan.trackCount == 0);
        CHECK_THAT (plan.startBeat, WithinAbs (16.0, 1e-9));
        CHECK_THAT (plan.endBeat, WithinAbs (248.0, 1e-9));
        CHECK (plan.requiredSteps == 58 * 16);

        app::MidiImportResult res;
        REQUIRE (app::applyMidiImportPlan (song, plan, req, res).ok());
        CHECK (song.tracks.size() == 1);   // no extra track created
        CHECK (res.notes == 746);
        REQUIRE (res.createdClipIds.size() == 1);
        const auto* clip = song.findClip (res.createdClipIds.front());
        REQUIRE (clip != nullptr);
        CHECK_THAT (clip->startBeat, WithinAbs (16.0, 1e-9));
        CHECK_THAT (clip->endBeat(), WithinAbs (248.0, 1e-9));

        const auto* pat = song.findPattern (res.createdPatternIds.front());
        REQUIRE (pat != nullptr);
        CHECK (pat->lengthSteps == 58 * 16);
        CHECK (pat->notes.size() == 3);

        // Verify exact local & absolute entrance bars: guitar=0 (abs 16), piano=216 (bar 55 / abs 232), drums=228 (bar 58 / abs 244)
        double guitarStart = -1.0, pianoStart = -1.0, drumsStart = -1.0;
        for (const auto& [instId, nvec] : pat->notes)
        {
            if (nvec.size() == 716) guitarStart = nvec.front().startBeat;
            if (nvec.size() == 20)  pianoStart  = nvec.front().startBeat;
            if (nvec.size() == 10)  drumsStart  = nvec.front().startBeat;
        }
        CHECK_THAT (guitarStart, WithinAbs (0.0, 1e-9));
        CHECK_THAT (pianoStart,  WithinAbs (216.0, 1e-9));
        CHECK_THAT (drumsStart,  WithinAbs (228.0, 1e-9));
    }

    // 2. B01: One pitched instrument excludes 10 drum notes -> 736 notes; explicit include -> 746 notes
    {
        model::Project song;
        const auto keys = song.addInstrument ("Grand Piano", model::InstrumentKind::synth);
        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::arrangement;
        req.outputMode = model::MidiOutputMode::oneClipOneInstrument;
        req.targetInstrumentId = keys;
        req.includeDrumsInPitched = false;
        req.generalMidi = true;

        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportData (f01.data(), f01.size(), "01-Three-Parts", song, req, plan).ok());
        REQUIRE (plan.valid);
        CHECK (plan.totalNotes == 736);
        CHECK (plan.excludedDrumNotes == 10);

        app::MidiImportResult res;
        REQUIRE (app::applyMidiImportPlan (song, plan, req, res).ok());
        CHECK (res.notes == 736);
        CHECK (res.excludedDrumNotes == 10);
        const auto* pat = song.findPattern (res.createdPatternIds.front());
        REQUIRE (pat != nullptr);
        CHECK (pat->notes.at (keys).size() == 736);
        CHECK (pat->controls.count (keys) == 0);   // program changes stripped so destination sound stays selected

        // Explicit drum inclusion yields 746 notes
        model::Project songAll;
        const auto keysAll = songAll.addInstrument ("Grand Piano", model::InstrumentKind::synth);
        req.targetInstrumentId = keysAll;
        req.includeDrumsInPitched = true;
        app::MidiImportPlan planAll;
        REQUIRE (app::planMidiImportData (f01.data(), f01.size(), "01-Three-Parts", songAll, req, planAll).ok());
        CHECK (planAll.totalNotes == 746);
        CHECK (planAll.excludedDrumNotes == 0);
    }

    // 3. C01: Separate tracks import followed by ClipMerge matches Keep instruments timing (746 notes, 58 bars)
    {
        model::Project song;
        app::MidiImportResult splitRes;
        REQUIRE (app::importMidiData (f01.data(), f01.size(), "01-Three-Parts", song, 0.0, splitRes, true).ok());
        REQUIRE (song.tracks.size() == 3);
        std::vector<model::Id> splitClips;
        for (const auto& t : song.tracks)
            for (const auto& c : t.clips)
                splitClips.push_back (c.id);
        REQUIRE (splitClips.size() == 3);

        model::ClipMergeRequest mreq;
        mreq.clipIds = splitClips;
        mreq.outputMode = model::MidiOutputMode::oneClipKeepInstruments;
        const auto mplan = model::planClipMerge (song, mreq);
        REQUIRE (mplan.valid);
        CHECK (mplan.totalNotes == 746);
        CHECK_THAT (mplan.originBeat, WithinAbs (0.0, 1e-9));
        CHECK_THAT (mplan.lengthBeats, WithinAbs (232.0, 1e-9));

        const auto mres = model::applyClipMerge (song, mplan, mreq);
        REQUIRE (mres.ok);
        CHECK (mres.notes == 746);
        CHECK (mres.mutedClipIds.size() == 3);
        const auto* mp = song.findPattern (mres.patternIds.front());
        REQUIRE (mp != nullptr);
        double pianoStart = -1.0, drumsStart = -1.0;
        for (const auto& [instId, nvec] : mp->notes)
        {
            if (nvec.size() == 20) pianoStart = nvec.front().startBeat;
            if (nvec.size() == 10) drumsStart = nvec.front().startBeat;
        }
        CHECK_THAT (pianoStart, WithinAbs (216.0, 1e-9));
        CHECK_THAT (drumsStart, WithinAbs (228.0, 1e-9));
    }
}

TEST_CASE ("Fixtures 02..10 acceptance (A03/A04/B02/E02/E03/G01/G02): validation, PartKey identity, alignment, conflicts and overflow", "[midi][import][fixtures]")
{
    // E02: Fixture 02 Type 0 with leading rest and Note On vel 0 close
    {
        const auto f02 = SyntheticMidiFixtures::fixture02();
        model::Project song;
        const auto inst = song.addInstrument ("Lead", model::InstrumentKind::synth);
        const auto pat = song.addPattern ("Main");

        // Normal drop at beat 8 -> onsets 10 and 14, first length 0.5, no Arrangement track created
        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::pianoRoll;
        req.anchorBeat = 8.0;
        req.alignFirstNote = false;
        req.targetPatternId = pat;
        req.targetInstrumentId = inst;

        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportData (f02.data(), f02.size(), "02-Leading-Rest", song, req, plan).ok());
        REQUIRE (plan.valid);
        CHECK (plan.trackCount == 0);
        CHECK (plan.totalNotes == 2);

        app::MidiImportResult res;
        REQUIRE (app::applyMidiImportPlan (song, plan, req, res).ok());
        CHECK (song.tracks.empty());   // Piano Roll NEVER creates Arrangement tracks
        const auto& notes = song.findPattern (pat)->notes.at (inst);
        REQUIRE (notes.size() == 2);
        CHECK_THAT (notes[0].startBeat, WithinAbs (10.0, 1e-9));
        CHECK_THAT (notes[0].lengthBeats, WithinAbs (0.5, 1e-9));
        CHECK_THAT (notes[1].startBeat, WithinAbs (14.0, 1e-9));

        // Aligned drop at beat 8 -> onsets 8 and 12 (common offset = 2.0)
        model::Project songAligned;
        const auto instA = songAligned.addInstrument ("Lead", model::InstrumentKind::synth);
        const auto patA = songAligned.addPattern ("Main");
        req.targetPatternId = patA;
        req.targetInstrumentId = instA;
        req.alignFirstNote = true;
        app::MidiImportPlan planA;
        REQUIRE (app::planMidiImportData (f02.data(), f02.size(), "02-Leading-Rest", songAligned, req, planA).ok());
        REQUIRE (app::applyMidiImportPlan (songAligned, planA, req, res).ok());
        const auto& notesA = songAligned.findPattern (patA)->notes.at (instA);
        REQUIRE (notesA.size() == 2);
        CHECK_THAT (notesA[0].startBeat, WithinAbs (8.0, 1e-9));
        CHECK_THAT (notesA[1].startBeat, WithinAbs (12.0, 1e-9));

        // Channel 2 alone aligned -> starts at beat 8
        model::Project songCh2;
        const auto inst2 = songCh2.addInstrument ("Lead", model::InstrumentKind::synth);
        const auto pat2 = songCh2.addPattern ("Main");
        req.targetPatternId = pat2;
        req.targetInstrumentId = inst2;
        req.usePartFilter = true;
        req.selectedParts = { planA.scan.parts[1].key };
        app::MidiImportPlan planCh2;
        REQUIRE (app::planMidiImportData (f02.data(), f02.size(), "02-Leading-Rest", songCh2, req, planCh2).ok());
        REQUIRE (app::applyMidiImportPlan (songCh2, planCh2, req, res).ok());
        const auto& notes2 = songCh2.findPattern (pat2)->notes.at (inst2);
        REQUIRE (notes2.size() == 1);
        CHECK (notes2[0].key == 67);
        CHECK_THAT (notes2[0].startBeat, WithinAbs (8.0, 1e-9));
    }

    // A03 + B02: Fixture 03 identically named Keys tracks on channel 1 keep distinct PartKeys & warn on overlap/control conflicts
    {
        const auto f03 = SyntheticMidiFixtures::fixture03();
        app::MidiScan scan;
        REQUIRE (app::scanMidiData (f03.data(), f03.size(), "03-Same-Name", scan).ok());
        REQUIRE (scan.parts.size() == 2);
        CHECK (scan.parts[0].key != scan.parts[1].key);
        CHECK (scan.parts[0].notes == 2);
        CHECK (scan.parts[1].notes == 1);

        model::Project song;
        const auto keys = song.addInstrument ("Keys", model::InstrumentKind::synth);
        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::arrangement;
        req.outputMode = model::MidiOutputMode::oneClipOneInstrument;
        req.targetInstrumentId = keys;
        req.conflictPolicy = model::ConflictResolution::keepSourceIndex;
        req.preferredConflictSource = 1;

        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportData (f03.data(), f03.size(), "03-Same-Name", song, req, plan).ok());
        REQUIRE (plan.valid);
        CHECK (plan.totalNotes == 3);
        CHECK_FALSE (plan.keyOverlaps.empty());
        CHECK (plan.conflicts.size() >= 2);   // CC64 and pitch bend disagree

        app::MidiImportResult res;
        REQUIRE (app::applyMidiImportPlan (song, plan, req, res).ok());
        const auto* pat = song.findPattern (res.createdPatternIds.front());
        REQUIRE (pat != nullptr);
        CHECK (pat->notes.at (keys).size() == 3);   // all 3 notes survive (never silently deduplicated)
        // With preferredConflictSource = 1 (second Keys track), CC64 at beat 0 is 0.0f
        CHECK_THAT (pat->controls.at (keys).at (64).front().value, WithinAbs (0.0, 1e-5));
    }

    // G01: Fixture 04 over 4096 steps rejected by default, split into 2 sequential patterns in Piano Roll without adding tracks
    {
        const auto f04 = SyntheticMidiFixtures::fixture04();
        model::Project song;
        const auto inst = song.addInstrument ("Keys", model::InstrumentKind::synth);
        const auto pat = song.addPattern ("Main");

        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::pianoRoll;
        req.targetPatternId = pat;
        req.targetInstrumentId = inst;
        req.overflowPolicy = model::OverflowPolicy::reject;
        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportData (f04.data(), f04.size(), "04-Overflow", song, req, plan).ok());
        CHECK_FALSE (plan.valid);
        CHECK (plan.exceedsPatternLimit);

        req.overflowPolicy = model::OverflowPolicy::splitSequential;
        REQUIRE (app::planMidiImportData (f04.data(), f04.size(), "04-Overflow", song, req, plan).ok());
        REQUIRE (plan.valid);
        CHECK (plan.chunkCount == 2);
        app::MidiImportResult res;
        REQUIRE (app::applyMidiImportPlan (song, plan, req, res).ok());
        CHECK (song.tracks.empty());   // no Arrangement track created from Piano Roll!
        CHECK (res.createdPatternIds.size() == 2);
        CHECK (res.notes == 2);
    }

    // G02: Fixtures 05 (32 parts OK), 06 (33 parts refused clearly), 07 (SMPTE refused), 08 (truncated refused), 09 (Type 2 refused)
    {
        app::MidiScan scan;
        const auto f05 = SyntheticMidiFixtures::fixtureMany (32);
        REQUIRE (app::scanMidiData (f05.data(), f05.size(), "05-32", scan).ok());
        CHECK (scan.parts.size() == 32);

        const auto f06 = SyntheticMidiFixtures::fixtureMany (33);
        const auto r06 = app::scanMidiData (f06.data(), f06.size(), "06-33", scan);
        CHECK (r06.failed());
        CHECK (r06.message().find ("32") != std::string::npos);

        const auto f07 = SyntheticMidiFixtures::fixture07Smpte();
        const auto r07 = app::scanMidiData (f07.data(), f07.size(), "07-SMPTE", scan);
        CHECK (r07.failed());
        CHECK (r07.message().find ("SMPTE") != std::string::npos);

        const auto f08 = SyntheticMidiFixtures::fixture08Truncated();
        CHECK (app::scanMidiData (f08.data(), f08.size(), "08-Trunc", scan).failed());

        const auto f09 = SyntheticMidiFixtures::fixture09Type2();
        const auto r09 = app::scanMidiData (f09.data(), f09.size(), "09-Type2", scan);
        CHECK (r09.failed());
        CHECK (r09.message().find ("Type 2") != std::string::npos);
    }

    // A04: Fixture 10 tempo at beat 8 without rewriting song meter
    {
        const auto f10 = SyntheticMidiFixtures::fixture10TempoMeter();
        model::Project song;
        song.bpm = 69.0;
        song.timeSigNumerator = 4;
        song.timeSigDenominator = 4;
        song.setTempoPoint (4.0, 88.0);
        const auto tr = song.addTrack ("Existing", model::TrackKind::midi);
        const auto p = song.addPattern ("Existing");
        (void) song.addPatternClip (tr, p, 0.0);

        app::MidiImportPlanRequest req;
        req.entry = app::MidiImportEntry::arrangement;
        req.anchorBeat = 8.0;
        req.tempo = app::MidiImportOptions::Tempo::useFile;

        app::MidiImportPlan plan;
        REQUIRE (app::planMidiImportData (f10.data(), f10.size(), "10-Tempo", song, req, plan).ok());
        REQUIRE (plan.valid);
        CHECK (plan.tempoWillAdopt);
        CHECK (plan.willReplaceTempoPoints);

        app::MidiImportResult res;
        REQUIRE (app::applyMidiImportPlan (song, plan, req, res).ok());
        CHECK_THAT (song.bpm, WithinAbs (120.0, 1e-4));
        REQUIRE (song.tempoPoints.size() == 1);
        CHECK_THAT (song.tempoPoints[0].beat, WithinAbs (14.0, 1e-9));
        CHECK_THAT (song.tempoPoints[0].bpm, WithinAbs (100.0, 1e-4));
        CHECK (song.timeSigNumerator == 4);   // no automatic meter rewrite
        CHECK (song.timeSigDenominator == 4);
    }
}
