#include <ms/model/Lyrics.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ms::model;

TEST_CASE ("Lyric lines are placed, trimmed and kept sorted (ADR-0076)", "[lyrics]")
{
    Project p;
    const auto a = lyrics::placeLine (p, 4.0, 4.0, "Second line");
    const auto b = lyrics::placeLine (p, 0.0, 4.0, "First\tline\n");
    REQUIRE (p.lyrics.size() == 2);
    CHECK (p.lyrics[0].id == b);
    CHECK (p.lyrics[0].text == "First line");
    // A line over the end of the first trims it.
    const auto c = lyrics::placeLine (p, 2.0, 2.0, "Over");
    REQUIRE (p.lyrics.size() == 3);
    CHECK (p.lyrics[0].lengthBeats == 2.0);
    CHECK (lyrics::lineAt (p, 3.0)->id == c);
    CHECK (lyrics::freeBeatFrom (p, 0.0) == 8.0);
    CHECK (lyrics::freeBeatFrom (p, 9.0) == 9.0);
    CHECK (lyrics::setLineText (p, a, "  Changed  "));
    CHECK (lyrics::findLine (p, a)->text == "Changed");
    CHECK_FALSE (lyrics::setLineText (p, a, "Changed"));
    CHECK (lyrics::setLineTime (p, a, 0.0, 8.0));   // covers everything else
    REQUIRE (p.lyrics.size() == 1);
    CHECK (lyrics::removeLine (p, a));
    CHECK (p.lyrics.empty());
    CHECK (lyrics::placeLine (p, std::nan (""), 4.0, "x") == invalidId);
}

TEST_CASE ("Long lines are cut on a character boundary", "[lyrics]")
{
    std::string s;
    while (s.size() < lyrics::maxLineBytes + 10)
        s += "\xc3\xa9";   // é, two bytes
    s = "a" + s;           // odd offset so a naive cut would split a character
    const auto c = lyrics::cleanLine (s);
    CHECK (c.size() <= lyrics::maxLineBytes);
    CHECK ((static_cast<unsigned char> (c.back()) & 0xc0) == 0x80);   // ends on a full é
    CHECK ((static_cast<unsigned char> (c[c.size() - 2]) & 0xe0) == 0xc0);
}

TEST_CASE ("Syllable counts guide line lengths", "[lyrics]")
{
    CHECK (lyrics::syllables ("") == 0);
    CHECK (lyrics::syllables ("love") == 1);
    CHECK (lyrics::syllables ("little") == 2);
    CHECK (lyrics::syllables ("hello") == 2);
    CHECK (lyrics::syllables ("beautiful") == 3);
    CHECK (lyrics::syllables ("I left the door half open") == 7);
    CHECK (lyrics::syllables ("loved") == 1);
    CHECK (lyrics::syllables ("wanted") == 2);
    CHECK (lyrics::syllables ("rhythm") == 1);
    CHECK (lyrics::syllables ("don't you know") == 3);
}

TEST_CASE ("Pasted lyrics take bars, blank lines leave a gap, text comes back with sections", "[lyrics]")
{
    Project p;
    const auto n = lyrics::placeText (p, "One\nTwo\n\n\nThree\r\n", 0.0, 1);
    CHECK (n == 3);
    REQUIRE (p.lyrics.size() == 3);
    CHECK (p.lyrics[0].beat == 0.0);
    CHECK (p.lyrics[1].beat == 4.0);
    CHECK (p.lyrics[2].beat == 12.0);   // one free bar for the blank lines
    CHECK (p.lyrics[2].text == "Three");

    p.markers.clear();
    (void) p.addMarker (0.0, "Verse");
    (void) p.addMarker (12.0, "Chorus");
    CHECK (lyrics::lyricsText (p) == "[Verse]\nOne\nTwo\n\n[Chorus]\nThree\n");
}
