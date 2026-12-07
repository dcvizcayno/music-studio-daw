#include <ms/model/GeneralMidi.h>
#include <ms/model/Project.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

TEST_CASE ("General MIDI names cover the standard map", "[gm]")
{
    CHECK (gm::programName (0) == "Acoustic Grand Piano");
    CHECK (gm::programName (40) == "Violin");
    CHECK (gm::programName (127) == "Gunshot");
    CHECK (gm::programName (128).empty());
    CHECK (gm::programName (-1).empty());

    CHECK (gm::familyName (gm::familyOf (33)) == "Bass");
    CHECK (gm::familyName (15) == "Sound Effects");

    CHECK (gm::drumName (36) == "Bass Drum 1");
    CHECK (gm::drumName (38) == "Acoustic Snare");
    CHECK (gm::drumName (42) == "Closed Hi-Hat");
    CHECK (gm::drumName (81) == "Open Triangle");
    CHECK (gm::drumName (34).empty());
    CHECK (gm::drumName (82).empty());

    CHECK (gm::kitName (25) == "TR-808 kit");
    CHECK (gm::kitName (3) == "Drum kit 4");
    CHECK (gm::soundName (gm::drumBank, 0) == "Standard kit");
    CHECK (gm::soundName (0, 73) == "Flute");
}

TEST_CASE ("General MIDI sounds can be found by name or common word", "[gm]")
{
    CHECK (gm::findProgram ("Alto Sax") == 65);
    CHECK (gm::findProgram ("alto sax") == 65);
    CHECK (gm::findProgram ("Pad 2 (warm)") == 89);
    CHECK (gm::findProgram ("piano") == 0);
    CHECK (gm::findProgram ("strings") == 48);
    CHECK (gm::findProgram ("Choir") == 52);
    CHECK (gm::findProgram ("Kalimba") == 108);
    CHECK (gm::findProgram ("Fretless") == 35);          // unique partial match
    CHECK_FALSE (gm::findProgram ("Synth Bass").has_value()); // ambiguous: 1 or 2
    CHECK_FALSE (gm::findProgram ("theremin").has_value());
    CHECK_FALSE (gm::findProgram ("").has_value());
}

TEST_CASE ("A General MIDI instrument is its own kind and not a drum voice", "[gm]")
{
    CHECK (instrumentKindFromString ("soundfont") == InstrumentKind::soundfont);
    CHECK (std::string (toString (InstrumentKind::soundfont)) == "soundfont");
    CHECK_FALSE (isDrum (InstrumentKind::soundfont));

    // Changing the sound changes the freeze signature, so a frozen track goes live again.
    Project p;
    const auto inst = p.addInstrument ("Piano", InstrumentKind::soundfont);
    const auto pattern = p.addPattern ("A");
    p.findPattern (pattern)->notes[inst].push_back ({ p.newId(), 0.0, 1.0, 60, 0.8f });
    const auto track = p.addTrack ("Piano");
    Clip c;
    c.id = p.newId();
    c.patternId = pattern;
    p.findTrack (track)->clips.push_back (c);
    const auto before = p.freezeSignature (*p.findTrack (track));
    p.findInstrument (inst)->program = 40;
    CHECK (p.freezeSignature (*p.findTrack (track)) != before);
}
