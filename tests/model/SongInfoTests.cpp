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
    CHECK (songInfoProblems (empty).size() == songFieldCount);

    auto info = complete();
    CHECK (isSongInfoComplete (info));
    CHECK_FALSE (info.empty());

    for (const auto& spec : songFields())
    {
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
