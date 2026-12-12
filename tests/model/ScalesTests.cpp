#include <ms/model/Scales.h>
#include <ms/model/SongInfo.h>

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace ms::model;
using namespace ms::model::scale;

namespace
{
    std::set<int> pitchClasses (SongKey k)
    {
        std::set<int> out;
        for (int n = 60; n < 72; ++n)
            if (inKey (n, k))
                out.insert (n % 12);
        return out;
    }

    SongKey key (const char* text)
    {
        const auto k = parseSongKey (text);
        REQUIRE (k.has_value());
        return *k;
    }

    enum { C = 0, Db = 1, D = 2, Eb = 3, E = 4, F = 5, Gb = 6, G = 7, Ab = 8, A = 9, Bb = 10, B = 11 };
}

TEST_CASE ("Every song key parses and writes back the way the song info lists it", "[scales]")
{
    for (const auto& text : songKeys())
    {
        const auto k = parseSongKey (text);
        REQUIRE (k.has_value());
        CHECK (songKeyText (*k) == text);
    }
    CHECK (key ("c#") == SongKey { Db, Mode::major });
    CHECK (key ("Gb") == SongKey { Gb, Mode::major });
    CHECK (key ("A minor") == SongKey { A, Mode::minor });
    CHECK (key ("Am") == SongKey { A, Mode::minor });
    CHECK (key ("D min") == SongKey { D, Mode::minor });
    CHECK (key ("F maj") == SongKey { F, Mode::major });
    CHECK (key ("B\xE2\x99\xAD") == SongKey { Bb, Mode::major });    // B flat sign
    CHECK (key ("F\xE2\x99\xAFm") == SongKey { Gb, Mode::minor });   // F sharp sign, minor
    CHECK (key ("Cb") == SongKey { B, Mode::major });
    CHECK_FALSE (parseSongKey ("").has_value());
    CHECK_FALSE (parseSongKey ("H").has_value());
    CHECK_FALSE (parseSongKey ("Cx").has_value());
    CHECK (songKeyName (key ("Ebm")) == "Eb minor");
    CHECK (songKeyName (key ("F#")) == "F# major");
}

TEST_CASE ("Major and natural minor scales follow their step patterns", "[scales]")
{
    // Whole, whole, half, whole, whole, whole, half.
    CHECK (pitchClasses (key ("C")) == std::set<int> { C, D, E, F, G, A, B });
    CHECK (pitchClasses (key ("G")) == std::set<int> { G, A, B, C, D, E, Gb });
    CHECK (pitchClasses (key ("F")) == std::set<int> { F, G, A, Bb, C, D, E });
    CHECK (pitchClasses (key ("Eb")) == std::set<int> { Eb, F, G, Ab, Bb, C, D });
    CHECK (pitchClasses (key ("B")) == std::set<int> { B, Db, Eb, E, Gb, Ab, Bb });
    // Whole, half, whole, whole, half, whole, whole.
    CHECK (pitchClasses (key ("Am")) == std::set<int> { A, B, C, D, E, F, G });
    CHECK (pitchClasses (key ("Cm")) == std::set<int> { C, D, Eb, F, G, Ab, Bb });
    CHECK (pitchClasses (key ("Em")) == std::set<int> { E, Gb, G, A, B, C, D });
    CHECK (pitchClasses (key ("Ebm")) == std::set<int> { Eb, F, Gb, Ab, Bb, B, Db });
    CHECK (pitchClasses (key ("G#m")) == std::set<int> { Ab, Bb, B, Db, Eb, E, Gb });

    // Every relative minor shares its major's notes, and every key has seven.
    for (int t = 0; t < 12; ++t)
    {
        const SongKey major { t, Mode::major }, relative { (t + 9) % 12, Mode::minor };
        CHECK (pitchClasses (major).size() == 7);
        CHECK (pitchClasses (major) == pitchClasses (relative));
        // F# major and Ebm (not D#m) are the one pair the song info spells with six sharps and six flats.
        if (t == Gb)
            CHECK (keySignatureFifths (major) == -keySignatureFifths (relative));
        else
            CHECK (keySignatureFifths (major) == keySignatureFifths (relative));
    }
    CHECK (keySignatureFifths (key ("D")) == 2);
    CHECK (keySignatureFifths (key ("Bbm")) == -5);
    CHECK (pitchClassName (Bb, key ("F")) == "Bb");
    CHECK (pitchClassName (Gb, key ("D")) == "F#");
}

TEST_CASE ("Notes snap to the nearest note in the key", "[scales]")
{
    const auto c = key ("C");
    CHECK (snapToKey (60, c) == 60);
    CHECK (snapToKey (61, c) == 60);          // C# down to C
    CHECK (snapToKey (61, c, true) == 62);    // or up to D
    CHECK (snapToKey (66, c) == 65);
    CHECK (snapToKey (-5, c) == 0);
    CHECK (snapToKey (200, c) == 127);        // G9 is in C
    CHECK (degreeOf (64, c) == 2);
    CHECK (degreeOf (63, c) == -1);
    CHECK (isTonic (48, c));

    const auto cm = key ("Cm");
    CHECK (snapToKey (64, cm) == 63);         // E down to Eb
    CHECK (snapToKey (64, cm, true) == 65);

    for (const auto& text : songKeys())
        for (int n = 0; n < 128; ++n)
        {
            const auto k = key (text.c_str());
            const auto s = snapToKey (n, k);
            CHECK (inKey (s, k));
            CHECK (std::abs (s - n) <= (n < 3 || n > 124 ? 2 : 1));
        }
}

TEST_CASE ("Scale steps walk the key's notes", "[scales]")
{
    const auto c = key ("C");
    CHECK (stepInKey (60, c, 1) == 62);
    CHECK (stepInKey (64, c, 1) == 65);
    CHECK (stepInKey (60, c, 7) == 72);
    CHECK (stepInKey (60, c, -1) == 59);
    CHECK (stepInKey (61, c, 1) == 62);       // C# goes up to D first
    CHECK (stepInKey (61, c, -1) == 60);
    CHECK (stepInKey (127, c, 1) == 127);     // stays in range
    CHECK (stepInKey (0, c, -1) == 0);
}

TEST_CASE ("Moving notes to a new key keeps the melody's shape", "[scales]")
{
    const auto c = key ("C"), d = key ("D"), g = key ("G"), cm = key ("Cm"), am = key ("Am"), fs = key ("F#");
    // Same mode: transpose to the nearer tonic.
    CHECK (moveToKey (60, c, d) == 62);
    CHECK (moveToKey (64, c, d) == 66);
    CHECK (moveToKey (60, c, g) == 55);       // down a fourth, not up a fifth
    CHECK (moveToKey (60, c, fs) == 66);      // a tritone: up
    // Major to minor: each degree to the same degree.
    CHECK (moveToKey (64, c, cm) == 63);      // E to Eb
    CHECK (moveToKey (69, c, cm) == 68);      // A to Ab
    CHECK (moveToKey (71, c, cm) == 70);      // B to Bb
    CHECK (moveToKey (67, c, cm) == 67);      // G stays
    CHECK (moveToKey (60, c, am) == 57);      // tonic to tonic
    CHECK (moveToKey (64, c, am) == 60);      // third to third
    CHECK (moveToKey (63, cm, c) == 64);      // and back
    CHECK (moveToKey (61, c, d) == 63);       // outside the key: moves with the tonic
    CHECK (moveToKey (127, c, d) == 117);     // kept in range by an octave

    // Every note of every key lands in the new key.
    for (const auto& from : songKeys())
        for (const auto& to : songKeys())
            for (int n = 0; n < 128; ++n)
                if (inKey (n, key (from.c_str())))
                    CHECK (inKey (moveToKey (n, key (from.c_str()), key (to.c_str())), key (to.c_str())));
}

TEST_CASE ("Each key's chords are stacked thirds of its own scale", "[scales]")
{
    const auto c = key ("C");
    CHECK (chordOnDegree (0, c, 60) == std::vector<int> { 60, 64, 67 });
    CHECK (chordOnDegree (1, c, 62) == std::vector<int> { 62, 65, 69 });
    CHECK (chordOnDegree (4, c, 60, 4) == std::vector<int> { 55, 59, 62, 65 });   // G7 below middle C
    CHECK (chordOnDegree (6, c, 71) == std::vector<int> { 71, 74, 77 });

    const char* triads[] { "C", "Dm", "Em", "F", "G", "Am", "Bdim" };
    const char* sevenths[] { "Cmaj7", "Dm7", "Em7", "Fmaj7", "G7", "Am7", "Bm7b5" };
    const char* numerals[] { "I", "ii", "iii", "IV", "V", "vi", "vii\xC2\xB0" };
    for (int i = 0; i < 7; ++i)
    {
        CHECK (chordNameOnDegree (i, c) == triads[i]);
        CHECK (chordNameOnDegree (i, c, 4) == sevenths[i]);
        CHECK (romanNumeral (i, c) == numerals[i]);
    }

    const auto am = key ("Am");
    const char* minorTriads[] { "Am", "Bdim", "C", "Dm", "Em", "F", "G" };
    const char* minorNumerals[] { "i", "ii\xC2\xB0", "III", "iv", "v", "VI", "VII" };
    for (int i = 0; i < 7; ++i)
    {
        CHECK (chordNameOnDegree (i, am) == minorTriads[i]);
        CHECK (romanNumeral (i, am) == minorNumerals[i]);
    }
    CHECK (chordNameOnDegree (0, key ("Bb")) == "Bb");
    CHECK (chordNameOnDegree (2, key ("Eb")) == "Gm");
    CHECK (chordNameOnDegree (6, key ("D")) == "C#dim");

    // Every chord of every key is in the key and stays in range.
    for (const auto& text : songKeys())
        for (int deg = 0; deg < 7; ++deg)
            for (const int near : { 0, 60, 127 })
                for (const int notes : { 3, 4 })
                {
                    const auto k = key (text.c_str());
                    const auto chord = chordOnDegree (deg, k, near, notes);
                    REQUIRE (chord.size() == static_cast<size_t> (notes));
                    for (const auto n : chord)
                    {
                        CHECK (n >= 0);
                        CHECK (n <= 127);
                        CHECK (inKey (n, k));
                    }
                }
}

TEST_CASE ("Moving the song to a new key moves pitched notes and leaves drums alone", "[scales]")
{
    Project p;
    const auto keys = p.addInstrument ("Keys", InstrumentKind::synth);
    const auto kick = p.addInstrument ("Kick", InstrumentKind::kick);
    const auto kit = p.addInstrument ("Kit", InstrumentKind::soundfont);
    p.findInstrument (kit)->bank = 128;
    const auto pat = p.addPattern ("A");
    (void) p.addNote (pat, keys, Note { invalidId, 0.0, 1.0, 64, 0.8f });   // E
    (void) p.addNote (pat, keys, Note { invalidId, 1.0, 1.0, 60, 0.8f });   // C
    (void) p.addNote (pat, kick, Note { invalidId, 0.0, 1.0, 36, 0.8f });
    (void) p.addNote (pat, kit, Note { invalidId, 0.0, 1.0, 38, 0.8f });
    p.info[SongField::key] = "C";

    REQUIRE (songKeyOf (p) == key ("C"));
    CHECK (isPitched (p, keys));
    CHECK_FALSE (isPitched (p, kick));
    CHECK_FALSE (isPitched (p, kit));

    CHECK (moveSongToKey (p, key ("C"), key ("Cm")) == 1);   // only E moves, to Eb
    const auto* pattern = p.findPattern (pat);
    CHECK (pattern->notes.at (keys)[0].key == 63);
    CHECK (pattern->notes.at (keys)[1].key == 60);
    CHECK (pattern->notes.at (kick)[0].key == 36);
    CHECK (pattern->notes.at (kit)[0].key == 38);
    CHECK (p.info[SongField::key] == "Cm");
    CHECK (songKeyOf (p) == key ("Cm"));

    p.info[SongField::key] = "";
    CHECK_FALSE (songKeyOf (p).has_value());
}

TEST_CASE ("Ten scales: names, signatures and parsing", "[scales]")
{
    CHECK (intervals (Mode::dorian) == std::array<int, 7> { 0, 2, 3, 5, 7, 9, 10 });
    CHECK (intervals (Mode::harmonicMinor) == std::array<int, 7> { 0, 2, 3, 5, 7, 8, 11 });
    CHECK (intervals (Mode::phrygianDominant) == std::array<int, 7> { 0, 1, 4, 5, 7, 8, 10 });
    CHECK (hasMinorThird (Mode::dorian));
    CHECK_FALSE (hasMinorThird (Mode::mixolydian));
    CHECK_FALSE (hasMinorThird (Mode::phrygianDominant));

    CHECK (songKeyText ({ 2, Mode::dorian }) == "D Dorian");
    CHECK (songKeyText ({ 9, Mode::harmonicMinor }) == "A harmonic minor");
    CHECK (songKeyText ({ 10, Mode::mixolydian }) == "Bb Mixolydian");
    CHECK (songKeyName ({ 2, Mode::dorian }) == "D Dorian");
    CHECK (keySignatureFifths ({ 2, Mode::dorian }) == 0);
    CHECK (keySignatureFifths ({ 7, Mode::mixolydian }) == 0);
    CHECK (keySignatureFifths ({ 5, Mode::lydian }) == 0);
    CHECK (keySignatureFifths ({ 4, Mode::phrygianDominant }) == 0);   // from A minor
    CHECK (keySignatureFifths ({ 9, Mode::harmonicMinor }) == 0);
    CHECK (keySignatureFifths ({ 10, Mode::mixolydian }) == -3);      // Eb major's

    // Every listed key reads back as itself.
    for (const auto& text : songKeys())
    {
        const auto k = parseSongKey (text);
        REQUIRE (k.has_value());
        CHECK (songKeyText (*k) == text);
    }
    CHECK (parseSongKey ("d dorian") == SongKey { 2, Mode::dorian });
    CHECK (parseSongKey ("A Aeolian") == SongKey { 9, Mode::minor });
    CHECK (parseSongKey ("C Ionian") == SongKey { 0, Mode::major });
    CHECK_FALSE (parseSongKey ("C Hungarian").has_value());

    // Chords of the new scales.
    CHECK (chordNameOnDegree (2, { 9, Mode::harmonicMinor }) == "Caug");
    CHECK (romanNumeral (2, { 9, Mode::harmonicMinor }) == "III+");
    CHECK (chordNameOnDegree (0, { 9, Mode::harmonicMinor }, 4) == "AmMaj7");
    CHECK (romanNumeral (6, { 9, Mode::harmonicMinor }, 4) == "vii\xC2\xB0" "7");
    CHECK (chordNameOnDegree (3, { 2, Mode::dorian }) == "G");
}
