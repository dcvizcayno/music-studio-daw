#include <ms/model/Project.h>
#include <ms/model/SongInfo.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

namespace
{
    SongInfo complete()
    {
        SongInfo i;
        i[SongField::title] = "Door Half-Open";
        i[SongField::author] = "Danyel OZ";
        i[SongField::released] = "Single";
        i[SongField::key] = "Dm";
        i[SongField::dateRecorded] = "2026-11-26";
        (void) fillEmptyPeople (i, "Danielito C. Vizcayno");
        return i;
    }
}

TEST_CASE ("Every song info field is required", "[songinfo]")
{
    SongInfo empty;
    CHECK (empty.empty());
    // Stage name, album title, genre, URL, trackNumber and discNumber are optional (6 optional fields).
    CHECK (songInfoProblems (empty).size() == songFieldCount - 6);

    auto info = complete();
    CHECK (isSongInfoComplete (info));
    CHECK_FALSE (info.empty());

    for (const auto& spec : songFields())
    {
        if (spec.kind == SongFieldKind::optional)
            continue;   // covered by the release tag cases below
        auto missing = info;
        missing[spec.field] = "   ";   // blank counts as missing
        const auto problems = songInfoProblems (missing);
        REQUIRE (problems.size() == 1);
        CHECK (problems.front() == spec.field);
        CHECK_FALSE (songFieldProblem (spec.field, "").empty());
    }
}

TEST_CASE ("Release, key and date take only valid values", "[songinfo]")
{
    CHECK (songFieldProblem (SongField::released, "EP").empty());
    CHECK_FALSE (songFieldProblem (SongField::released, "Mixtape").empty());

    CHECK (songKeys().size() == 120);   // 12 tonics in 10 scales (ADR-0074)
    for (const auto* k : { "C", "D", "Dm", "F#m", "Bb", "Ebm", "D Dorian", "A harmonic minor", "E Phrygian dominant" })
        CHECK (songFieldProblem (SongField::key, k).empty());
    for (const auto* k : { "H", "dm", "C major", "X#" })
        CHECK_FALSE (songFieldProblem (SongField::key, k).empty());

    CHECK (isIsoDate ("2026-12-10"));
    CHECK (isIsoDate ("2024-02-29"));      // leap year
    CHECK_FALSE (isIsoDate ("2026-02-29"));
    CHECK_FALSE (isIsoDate ("1900-02-29"));  // century, not a leap year
    CHECK (isIsoDate ("2000-02-29"));
    CHECK_FALSE (isIsoDate ("2026-13-01"));
    CHECK_FALSE (isIsoDate ("2026-04-31"));
    CHECK_FALSE (isIsoDate ("11/26/2026"));
    CHECK_FALSE (isIsoDate ("2026-1-5"));
}

TEST_CASE ("Song text is cleaned and capped without splitting characters", "[songinfo]")
{
    CHECK (cleanSongText ("  Door \t Half-Open \n") == "Door Half-Open");
    CHECK (cleanSongText (std::string ("A\x01" "B")) == "AB");
    std::string longName;
    for (int i = 0; i < 150; ++i)
        longName += "\xc3\xa9";   // é, two bytes each: 300 bytes
    const auto cut = cleanSongText (longName);
    CHECK (cut.size() == maxSongFieldBytes);
    CHECK ((static_cast<unsigned char> (cut.back()) & 0xc0) == 0x80);   // ends on a full character
    const auto odd = cleanSongText ("x" + longName);   // 301 bytes: the cut would split a character
    CHECK (odd.size() == maxSongFieldBytes - 1);
}

TEST_CASE ("Sanitising drops bad choices and keeps names", "[songinfo]")
{
    auto info = complete();
    info[SongField::key] = "Q";
    info[SongField::released] = "single";   // choices are exact
    info[SongField::dateRecorded] = "2026-02-30";
    info[SongField::vocal] = "  Danyel  OZ ";
    const auto s = sanitised (info);
    CHECK (s[SongField::key].empty());
    CHECK (s[SongField::released].empty());
    CHECK (s[SongField::dateRecorded].empty());
    CHECK (s[SongField::vocal] == "Danyel OZ");
    CHECK (s[SongField::title] == "Door Half-Open");
}

TEST_CASE ("Fill empty credits only touches empty person fields", "[songinfo]")
{
    SongInfo info;
    info[SongField::title] = "T";
    info[SongField::vocal] = "Guest Singer";
    CHECK (fillEmptyPeople (info, "") == 0);
    const auto filled = fillEmptyPeople (info, "Me");
    CHECK (filled == 11);   // 12 people, one already named
    CHECK (info[SongField::vocal] == "Guest Singer");
    CHECK (info[SongField::recordingEngineer] == "Me");
    CHECK (info[SongField::author].empty());   // the artist name is not a credit
    CHECK (info[SongField::title] == "T");
}

TEST_CASE ("Credits list every filled role and skip nobody", "[songinfo]")
{
    auto info = complete();
    info[SongField::electricGuitar] = "None";
    CHECK (isNobody ("none"));
    CHECK (isNobody (" N/A "));
    CHECK_FALSE (isNobody ("Nonesuch"));
    const auto credits = songCredits (info);
    CHECK (credits.find ("Released: Single") == 0);
    CHECK (credits.find ("Songwriter / composer: Danielito C. Vizcayno") != std::string::npos);
    CHECK (credits.find ("Key: Dm") != std::string::npos);
    CHECK (credits.find ("Date recorded: 2026-11-26") != std::string::npos);
    CHECK (credits.find ("Electric guitar") == std::string::npos);
    CHECK (credits.find ("Song title") == std::string::npos);   // the title has its own tag
    CHECK (songCredits (SongInfo {}).empty());
}

TEST_CASE ("Song info is part of the project and its undo snapshots", "[songinfo]")
{
    Project p;
    CHECK (p.info.empty());
    p.info = complete();
    const auto copy = p;
    CHECK (copy.info == p.info);
}

// ADR-0202 --------------------------------------------------------------------------------------

TEST_CASE ("New fields are appended after the original seventeen", "[songinfo][S01]")
{
    CHECK (static_cast<int> (SongField::dateRecorded) == 16);
    CHECK (static_cast<int> (SongField::stageName) == 17);
    CHECK (static_cast<int> (SongField::albumTitle) == 18);
    CHECK (static_cast<int> (SongField::genre) == 19);
    CHECK (static_cast<int> (SongField::url) == 20);
    CHECK (static_cast<int> (SongField::trackNumber) == 21);
    CHECK (static_cast<int> (SongField::discNumber) == 22);
    CHECK (std::string (songFieldSpec (SongField::stageName).jsonKey) == "stageName");
    CHECK (std::string (songFieldSpec (SongField::albumTitle).jsonKey) == "albumTitle");
    CHECK (std::string (songFieldSpec (SongField::trackNumber).jsonKey) == "trackNumber");
    CHECK (std::string (songFieldSpec (SongField::discNumber).jsonKey) == "discNumber");
    CHECK (songFieldSpec (SongField::lyrics).kind == SongFieldKind::person);   // the lyricist credit is unchanged
}

TEST_CASE ("Stage name is optional and never filled as a credit", "[songinfo][S03]")
{
    auto info = complete();
    CHECK (info[SongField::stageName].empty());
    CHECK (isSongInfoComplete (info));
    SongInfo fresh;
    (void) fillEmptyPeople (fresh, "Somebody");
    CHECK (fresh[SongField::stageName].empty());
    CHECK (fresh[SongField::albumTitle].empty());
    info[SongField::stageName] = "Danyel OZ";
    info[SongField::albumTitle] = "Never Again";
    const auto credits = songCredits (info);
    CHECK (credits.find ("Stage name") == std::string::npos);
    CHECK (credits.find ("Album title") == std::string::npos);
}

TEST_CASE ("Album title is required only for Album and EP", "[songinfo][S03]")
{
    auto info = complete();
    info[SongField::released] = "Single";
    CHECK (isSongInfoComplete (info));
    for (const char* r : { "Album", "EP" })
    {
        info[SongField::released] = r;
        info[SongField::albumTitle] = "   ";
        const auto problems = songInfoProblems (info);
        REQUIRE (problems.size() == 1);
        CHECK (problems.front() == SongField::albumTitle);
        info[SongField::albumTitle] = "Never Again";
        CHECK (isSongInfoComplete (info));
    }
}

TEST_CASE ("Album tag strings match exact Album Title and Single fallback rules", "[songinfo][S04]")
{
    SongInfo info;
    info[SongField::title] = "How\xe2\x80\x99" "d I Let You Go So Easy?";

    // Single without Album title falls back to "Song title - Single".
    info[SongField::released] = "Single";
    CHECK (albumTag (info) == "How\xe2\x80\x99" "d I Let You Go So Easy? - Single");

    // Once Album title is provided, it is written verbatim and consistently across every track.
    info[SongField::albumTitle] = "Never Again";
    CHECK (albumTag (info) == "Never Again");
    info[SongField::released] = "EP";
    CHECK (albumTag (info) == "Never Again");
    info[SongField::released] = "Album";
    CHECK (albumTag (info) == "Never Again");

    // Whitespace is trimmed cleanly.
    info[SongField::albumTitle] = "  Never   Again ";
    CHECK (albumTag (info) == "Never Again");
}

TEST_CASE ("Stage name takes precedence over legal Author as displayArtist", "[songinfo][S03]")
{
    SongInfo info;
    info[SongField::author] = "Danielito C. Vizcayno";
    CHECK (displayArtist (info) == "Danielito C. Vizcayno");
    info[SongField::stageName] = "Danyel OZ";
    CHECK (displayArtist (info) == "Danyel OZ");
}

TEST_CASE ("Track & Disc numbers validate N and N/M and format Album ID", "[songinfo][trackdisc]")
{
    CHECK (isTrackOrDiscNumber ("1"));
    CHECK (isTrackOrDiscNumber ("1/12"));
    CHECK (isTrackOrDiscNumber ("1/1"));
    CHECK (isTrackOrDiscNumber ("12/12"));
    CHECK_FALSE (isTrackOrDiscNumber ("0/12"));
    CHECK_FALSE (isTrackOrDiscNumber ("13/12"));
    CHECK_FALSE (isTrackOrDiscNumber ("1/"));
    CHECK_FALSE (isTrackOrDiscNumber ("/12"));
    CHECK_FALSE (isTrackOrDiscNumber ("abc"));
    CHECK (parseTrackOrDiscNumber ("1/12") == std::pair<int, int> { 1, 12 });
    CHECK (parseTrackOrDiscNumber ("1/1") == std::pair<int, int> { 1, 1 });
    CHECK (parseTrackOrDiscNumber ("7") == std::pair<int, int> { 7, 0 });

    auto info = complete();
    info[SongField::trackNumber] = "1/12";
    info[SongField::discNumber] = "1/1";
    CHECK (isSongInfoComplete (info));
    CHECK (trackDiscAlbumId (info) == "1/12 1/1");

    info[SongField::trackNumber] = "15/12";
    CHECK_FALSE (songFieldProblem (SongField::trackNumber, "15/12").empty());
    CHECK_FALSE (isSongInfoComplete (info));
    CHECK (sanitised (info)[SongField::trackNumber].empty());
}

TEST_CASE ("Incomplete legacy info gives no album tag and names what is missing", "[songinfo][S07]")
{
    SongInfo info;
    CHECK (albumTag (info).empty());
    CHECK (albumTagMissing (info) == "Released");
    info[SongField::released] = "Album";
    CHECK (albumTagMissing (info) == "Album title");
    info[SongField::title] = "Song";
    CHECK (albumTag (info).empty());
    CHECK (albumTagMissing (info) == "Album title");
    info[SongField::released] = "Single";
    CHECK (albumTag (info) == "Song - Single");
    CHECK (albumTagMissing (info).empty());
    info[SongField::released] = "Bootleg";   // not a release type: no tag rather than a guess
    CHECK (albumTag (info).empty());
}

TEST_CASE ("Unicode stage name and album survive sanitising", "[songinfo][S05]")
{
    SongInfo info;
    info[SongField::stageName] = "Jos\xc3\xa9 Pe\xc3\xb1" "a";
    info[SongField::albumTitle] = "Ni\xc3\xb1o \xe2\x80\x94 Live";
    const auto clean = sanitised (info);
    CHECK (clean[SongField::stageName] == "Jos\xc3\xa9 Pe\xc3\xb1" "a");
    CHECK (clean[SongField::albumTitle] == "Ni\xc3\xb1o \xe2\x80\x94 Live");
}
