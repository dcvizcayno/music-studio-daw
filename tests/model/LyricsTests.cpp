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

// ---------------------------------------------------------------- Lyrics sheet (ADR-0203, increment 3)

TEST_CASE ("L01: the sheet keeps punctuation, headings, blank lines and Unicode; line endings become LF", "[lyrics][sheet][L01]")
{
    const std::string text = "[Verse 1]\r\nHow\xe2\x80\x99" "d I \xe2\x80\x94 \"go\"?\r\n\r\n\r\n[Chorus]\n\xe6\x9c\x88\xe3\x81\xae\xe5\x85\x89 \xf0\x9f\x8e\xb8\tend\r";
    const std::string expected = "[Verse 1]\nHow\xe2\x80\x99" "d I \xe2\x80\x94 \"go\"?\n\n\n[Chorus]\n\xe6\x9c\x88\xe3\x81\xae\xe5\x85\x89 \xf0\x9f\x8e\xb8\tend\n";
    CHECK (lyrics::cleanSheet (text) == expected);
    CHECK (lyrics::cleanSheet (std::string ("a\x01" "b\x7f" "c", 5)) == "abc");
    CHECK (lyrics::cleanSheet ("bad \xff byte") == "bad \xef\xbf\xbd byte");
    const std::string longText (lyrics::maxSheetBytes + 50, 'x');
    CHECK (lyrics::cleanSheet (longText).size() == lyrics::maxSheetBytes);
}

TEST_CASE ("L02: a locked sheet refuses every edit until it is unlocked", "[lyrics][sheet][L02]")
{
    Project p;
    CHECK (lyrics::setSheetText (p, "First draft"));
    CHECK_FALSE (lyrics::setSheetText (p, "First draft"));   // unchanged
    CHECK (lyrics::setSheetLocked (p, true));
    for (const auto* attempt : { "typed", "", "First draft pasted", "First" })   // type, cut all, paste, delete
        CHECK_FALSE (lyrics::setSheetText (p, attempt));
    CHECK (p.lyricsSheet.text == "First draft");
    CHECK_FALSE (lyrics::setSheetLocked (p, true));
    CHECK (lyrics::setSheetLocked (p, false));
    CHECK (lyrics::setSheetText (p, "Second draft"));
    CHECK (p.lyricsSheet.text == "Second draft");
}

TEST_CASE ("L03: legacy songs preview the lane without storing a sheet", "[lyrics][sheet][L03]")
{
    Project p;
    (void) lyrics::placeLine (p, 0.0, 4.0, "Old timed line");
    CHECK (lyrics::legacySheetPreview (p) == "Old timed line\n");
    CHECK (p.lyricsSheet.text.empty());
    (void) lyrics::setSheetText (p, "New sheet");
    CHECK (lyrics::legacySheetPreview (p).empty());
    CHECK (p.lyrics.size() == 1);   // timed lines untouched
}

TEST_CASE ("L04: placement plans headings onto markers, leaves gaps and never sings a heading", "[lyrics][sheet][L04]")
{
    Project p;   // 4/4
    p.markers.push_back ({ p.newId(), 0.0, "Verse" });
    p.markers.push_back ({ p.newId(), 32.0, "Chorus" });
    p.markers.push_back ({ p.newId(), 64.0, "Verse" });
    p.markers.push_back ({ p.newId(), 96.0, "Chorus" });
    const std::string sheet = "[Verse]\nOne\nTwo\n\n[Chorus]\nThree\n[Verse]\nFour\n[Bridge]\nFive\n[Chorus]\nSix";
    const auto plan = lyrics::planPlacement (p, sheet, 0.0, 1);
    REQUIRE (plan.lines.size() == 6);
    CHECK (plan.lines[0].beat == 0.0);
    CHECK (plan.lines[1].beat == 4.0);
    CHECK (plan.lines[2].beat == 32.0);   // first Chorus marker
    CHECK (plan.lines[3].beat == 64.0);   // second Verse marker, in song order
    CHECK (plan.lines[4].beat == 68.0);   // [Bridge] has no marker: continues in order
    CHECK (plan.lines[5].beat == 96.0);   // second Chorus
    for (const auto& l : plan.lines)
        CHECK (l.text.find ('[') == std::string::npos);
    CHECK (plan.unmatchedHeadings == std::vector<std::string> { "Bridge" });
    CHECK (plan.matchedHeadings.size() == 4);

    // Without markers a blank line leaves one free bar.
    Project q;
    const auto gap = lyrics::planPlacement (q, "A\n\nB", 0.0, 2);
    REQUIRE (gap.lines.size() == 2);
    CHECK (gap.lines[1].beat == 12.0);   // 2 bars + 1 free bar
}

TEST_CASE ("L05: applying twice never duplicates; displaced lines are counted before applying", "[lyrics][sheet][L05]")
{
    Project p;
    (void) lyrics::placeLine (p, 2.0, 4.0, "Existing");
    auto plan = lyrics::planPlacement (p, "One\nTwo", 0.0, 1);
    CHECK (plan.displacedLines == 1);
    CHECK (lyrics::applyPlacement (p, plan) == 2);
    REQUIRE (p.lyrics.size() == 2);
    CHECK (p.lyrics[0].text == "One");
    CHECK (p.lyrics[1].text == "Two");

    const auto again = lyrics::planPlacement (p, "One\nTwo", 0.0, 1);
    CHECK (again.displacedLines == 0);
    CHECK (again.unchangedLines == 2);
    (void) lyrics::applyPlacement (p, again);
    CHECK (p.lyrics.size() == 2);

    std::string overlong (lyrics::maxLineBytes + 10, 'y');
    const auto cut = lyrics::planPlacement (p, overlong, 0.0, 1);
    CHECK (cut.overlongLines == std::vector<int> { 1 });
    CHECK (cut.lines.front().text.size() <= lyrics::maxLineBytes);
}
