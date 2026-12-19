#include <ms/model/Tablature.h>

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace ms::model;

namespace
{
    Note note (Id id, double start, int key, double len = 1.0)
    {
        Note n;
        n.id = id;
        n.startBeat = start;
        n.lengthBeats = len;
        n.key = key;
        return n;
    }

    void checkSound (const fretboard::Tuning& t, int capo, const std::vector<tab::Cell>& cells)
    {
        for (const auto& c : cells)
            if (! c.unplayable)
                CHECK (fretboard::midiAt (t, c.string, c.fret, capo) == c.key);   // resolves to its original pitch
    }

    void checkDistinctStrings (const std::vector<tab::Cell>& cells)
    {
        for (size_t i = 0; i < cells.size(); ++i)
            for (size_t j = i + 1; j < cells.size(); ++j)
                if (cells[i].string >= 0 && cells[i].string == cells[j].string)
                {
                    const bool overlap = cells[j].startBeat < cells[i].startBeat + cells[i].lengthBeats - 1.0e-6
                                      && cells[i].startBeat < cells[j].startBeat + cells[j].lengthBeats - 1.0e-6;
                    CHECK_FALSE (overlap);
                }
    }
}

TEST_CASE ("T01: auto placement is deterministic and every cell sounds its pitch, across tunings and capo", "[tab][T01]")
{
    // An open E major chord, then a melody.
    std::vector<Note> notes { note (1, 0, 40), note (2, 0, 47), note (3, 0, 52), note (4, 0, 56), note (5, 0, 59), note (6, 0, 64),
                              note (7, 1, 67, 0.5), note (8, 1.5, 69, 0.5), note (9, 2, 71, 0.5), note (10, 2.5, 72, 0.5) };
    for (const auto* id : { "standard", "drop-d", "dadgad", "open-g", "eb-standard", "7-string", "bass-4", "bass-5", "ukulele" })
    {
        const auto& t = fretboard::tuningById (id);
        for (const int capo : { 0, 2 })
        {
            INFO (id << " capo " << capo);
            const auto a = tab::layout (t, capo, notes);
            const auto b = tab::layout (t, capo, notes);
            REQUIRE (a.size() == notes.size());   // nothing deleted
            for (size_t i = 0; i < a.size(); ++i)
            {
                CHECK (a[i].string == b[i].string);
                CHECK (a[i].fret == b[i].fret);
                CHECK (a[i].string < t.stringCount());
            }
            checkSound (t, capo, a);
            checkDistinctStrings (a);
        }
    }
    // Standard tuning: the open E chord fingers as the familiar grip 0-2-2-1-0-0.
    const auto& std6 = fretboard::tuningById ("standard");
    const auto cells = tab::layout (std6, 0, notes);
    const std::vector<std::pair<int, int>> expected { { 0, 0 }, { 1, 2 }, { 2, 2 }, { 3, 1 }, { 4, 0 }, { 5, 0 } };
    for (size_t i = 0; i < expected.size(); ++i)
    {
        CHECK (cells[i].string == expected[i].first);
        CHECK (cells[i].fret == expected[i].second);
    }
    // Capo 2 changes frets, never pitch.
    const auto capo2 = tab::layout (std6, 2, { note (1, 0, 42) });
    CHECK (capo2[0].fret == 0);
    CHECK (capo2[0].string == 0);
}

TEST_CASE ("T01: too many notes, out-of-range notes and sustained notes are flagged, never dropped", "[tab][T01]")
{
    const auto& uke = fretboard::tuningById ("ukulele");
    // Five simultaneous notes on a four-string ukulele, and one below its range.
    std::vector<Note> notes { note (1, 0, 60), note (2, 0, 64), note (3, 0, 67), note (4, 0, 69), note (5, 0, 72), note (6, 1, 40) };
    const auto cells = tab::layout (uke, 0, notes);
    REQUIRE (cells.size() == 6);
    int unplayable = 0;
    for (const auto& c : cells)
        unplayable += c.unplayable ? 1 : 0;
    CHECK (unplayable == 2);
    CHECK (cells.back().unplayable);
    CHECK (cells.back().key == 40);   // not transposed
    // Re-entrant ukulele: G4 can be the open top-position string 0 (67).
    const auto g = tab::layout (uke, 0, { note (1, 0, 67) });
    CHECK (g[0].string == 0);
    CHECK (g[0].fret == 0);

    // A held bass note keeps its string busy: the next note cannot reuse it.
    const auto& std6 = fretboard::tuningById ("standard");
    const auto held = tab::layout (std6, 0, { note (1, 0, 45, 4.0), note (2, 1, 45, 1.0) });
    CHECK (held[0].string != held[1].string);
    checkSound (std6, 0, held);
}

TEST_CASE ("T02: string pins keep pitch, invalid pins are flagged and dropped only when asked", "[tab][T02]")
{
    const auto& std6 = fretboard::tuningById ("standard");
    auto n = note (1, 0, 55);   // G3: open string 3, or fret 5 on string 2
    REQUIRE (tab::pinString (n, std6, 0, 2));
    CHECK (n.key == 55);
    auto cells = tab::layout (std6, 0, { n });
    CHECK (cells[0].string == 2);
    CHECK (cells[0].fret == 5);
    CHECK (cells[0].pinned);
    CHECK_FALSE (tab::pinString (n, std6, 0, 5));   // high E cannot play G3
    CHECK (n.tabString == 2);                         // unchanged
    // Change tuning: pin on string 2 in Drop D still plays G3 at fret 5; capo 7 makes it impossible.
    std::vector<Note> list { n };
    CHECK (tab::dropInvalidPins (list, fretboard::tuningById ("drop-d"), 0) == 0);
    auto viaLayout = tab::layout (std6, 7, list);
    CHECK (viaLayout[0].pinInvalid);
    CHECK_FALSE (viaLayout[0].pinned);
    CHECK (tab::dropInvalidPins (list, std6, 7) == 1);
    CHECK (list[0].tabString == -1);
    // Fret entry makes the right pitch, and out-of-range frets are refused.
    CHECK (tab::keyForFret (std6, 0, 0) == 40);
    CHECK (tab::keyForFret (std6, 5, 12) == 76);
    CHECK (tab::keyForFret (std6, 5, 25) == -1);
}

TEST_CASE ("T04: technique text and validation of linked notes", "[tab][T04]")
{
    const auto& std6 = fretboard::tuningById ("standard");
    auto a = note (1, 0, 57, 0.5);   // A3 on string 2 fret 7 when pinned
    auto b = note (2, 0.5, 59, 0.5); // hammer-on to fret 9
    auto c = note (3, 1, 57, 0.5);   // pull-off back to 7
    for (auto* n : { &a, &b, &c })
        REQUIRE (tab::pinString (*n, std6, 0, 2));
    b.tab.flags = TabTechnique::hammerOn;
    c.tab.flags = TabTechnique::pullOff;
    a.tab.slide = 1;   // slide up into b
    auto cells = tab::layout (std6, 0, { a, b, c });
    CHECK (tab::validate (cells).empty());
    CHECK (tab::cellText (cells[0]) == "7/");
    CHECK (tab::cellText (cells[1]) == "h9");
    CHECK (tab::cellText (cells[2]) == "p7");

    // Wrong directions are reported, not "fixed".
    b.tab.flags = TabTechnique::pullOff;
    cells = tab::layout (std6, 0, { a, b, c });
    const auto issues = tab::validate (cells);
    REQUIRE (issues.size() == 1);
    CHECK (issues[0].note == 2);

    Note bend = note (4, 2, 64);
    bend.tab.bend = 1;
    bend.tab.flags = TabTechnique::vibrato;
    Note full = note (5, 3, 64);
    full.tab.bend = 2;
    full.tab.flags = TabTechnique::release;
    Note ghost = note (6, 4, 64); ghost.tab.flags = TabTechnique::ghost;
    Note dead = note (7, 5, 64); dead.tab.flags = TabTechnique::dead;
    Note lonely = note (8, 6, 64); lonely.tab.flags = TabTechnique::release;
    cells = tab::layout (std6, 0, { bend, full, ghost, dead });
    CHECK (tab::cellText (cells[0]) == "0b\xc2\xbd~");
    CHECK (tab::cellText (cells[1]) == "0br");
    CHECK (tab::cellText (cells[2]) == "(0)");
    CHECK (tab::cellText (cells[3]) == "x");
    CHECK (tab::validate (cells).empty());
    CHECK (tab::validate (tab::layout (std6, 0, { lonely })).size() == 1);

    const auto text = tab::asciiTab (std6, tab::layout (std6, 0, { a, b, c }), 2.0);
    CHECK (text.find ("7/") != std::string::npos);
    CHECK (text.find ("p7") != std::string::npos);
}

TEST_CASE ("T07: technique playback shaping leaves plain notes unchanged", "[tab][T07]")
{
    Note plain = note (1, 0, 60);
    CHECK (tab::shapedForPlayback (plain) == plain);
    Note ghost = plain; ghost.tab.flags = TabTechnique::ghost;
    CHECK (tab::shapedForPlayback (ghost).velocity < plain.velocity);
    CHECK (tab::shapedForPlayback (ghost).key == 60);
    Note dead = plain; dead.tab.flags = TabTechnique::dead;
    CHECK (tab::shapedForPlayback (dead).lengthBeats <= 0.0625);
    Note pm = plain; pm.tab.flags = TabTechnique::palmMute;
    CHECK (tab::shapedForPlayback (pm).lengthBeats <= 0.25);
    Note half = plain; half.tab.bend = 1;
    CHECK (tab::shapedForPlayback (half).finePitch == 1.0f);
    Note released = half; released.tab.flags = TabTechnique::release;
    CHECK (tab::shapedForPlayback (released).finePitch == 0.5f);
}
