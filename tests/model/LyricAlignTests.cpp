#include <ms/model/LyricAlign.h>
#include <ms/model/Tablature.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms::model;

namespace
{
    std::vector<std::string> texts (const std::vector<lyricalign::Token>& t)
    {
        std::vector<std::string> out;
        for (const auto& x : t)
            out.push_back (x.extend ? "_" : x.text + (x.hyphen ? "-" : ""));
        return out;
    }
}

TEST_CASE ("A01: tokenizing keeps punctuation, apostrophes, manual hyphens and Unicode; skips headings", "[lyricalign][A01]")
{
    CHECK (texts (lyricalign::tokenize ("[Verse]\nHow'd I let you go,\n\nhap-py ba-by\n")) ==
           std::vector<std::string> { "How'd", "I", "let", "you", "go,", "hap-", "py", "ba-", "by" });
    CHECK (texts (lyricalign::tokenize ("little river time")) == std::vector<std::string> { "lit-", "tle", "ri-", "ver", "time" });
    CHECK (texts (lyricalign::tokenize ("Oh _ yeah")) == std::vector<std::string> { "Oh", "_", "yeah" });
    // CJK: one syllable per character, no hyphens; other scripts stay whole words.
    CHECK (texts (lyricalign::tokenize ("\xe6\x9c\x88\xe3\x81\xae\xe5\x85\x89 caf\xc3\xa9")) ==
           std::vector<std::string> { "\xe6\x9c\x88", "\xe3\x81\xae", "\xe5\x85\x89", "caf\xc3\xa9" });
    // fromLine skips earlier lines.
    CHECK (texts (lyricalign::tokenize ("one\ntwo", 1)) == std::vector<std::string> { "two" });
}

TEST_CASE ("A02: plan pairs syllables with melody onsets; chords take the top note; muted notes are skipped", "[lyricalign][A02]")
{
    Project p;
    const auto inst = p.addInstrument ("Lead", InstrumentKind::synth);
    const auto pat = p.addPattern ("Verse");
    auto& notes = p.findPattern (pat)->notes[inst];
    auto add = [&] (double beat, int key, bool muted = false) { Note n; n.id = p.newId(); n.startBeat = beat; n.key = key; n.muted = muted; notes.push_back (n); return n.id; };
    const auto a = add (0, 60);
    add (1, 64); const auto top = add (1, 67);   // chord: G4 takes the syllable
    add (2, 62, true);                             // muted: skipped
    const auto c = add (3, 65);
    const auto d = add (4, 64);
    p.lyricsSheet.text = "[Verse]\nhap-py day\n";
    const auto plan = lyricalign::plan (p, inst, pat);
    REQUIRE (plan.alignment.syllables.size() == 3);
    CHECK (plan.alignment.syllables[0].note == a);
    CHECK (plan.alignment.syllables[0].hyphen);
    CHECK (plan.alignment.syllables[1].note == top);
    CHECK (plan.alignment.syllables[2].note == c);
    CHECK (plan.surplusNotes == 1);
    CHECK (plan.unassignedSyllables == 0);
    CHECK (plan.chordOnsets == 1);
    CHECK_FALSE (plan.replacesExisting);
    (void) d;

    // Preview changes nothing until applied; apply replaces, never duplicates.
    CHECK (p.lyricAlignments.empty());
    lyricalign::apply (p, plan);
    lyricalign::apply (p, lyricalign::plan (p, inst, pat));
    CHECK (p.lyricAlignments.size() == 1);
    CHECK (p.lyricsSheet.text == "[Verse]\nhap-py day\n");   // canonical lyrics unchanged
    auto shown = lyricalign::underlay (p, inst, pat);
    CHECK (shown.at (top).text == "py");
    CHECK_FALSE (shown.at (top).stale);

    // More syllables than notes: the rest are reported, not squeezed.
    p.lyricsSheet.text = "one two three four five six";
    CHECK (lyricalign::plan (p, inst, pat).unassignedSyllables == 2);
    // The approved alignment is now stale (sheet changed): still shown, marked for review.
    shown = lyricalign::underlay (p, inst, pat);
    CHECK (shown.at (a).stale);
    CHECK (lyricalign::staleCount (p, p.lyricAlignments[0]) == 3);
}

TEST_CASE ("A03: clip occurrences keep their own words; deleted notes are stale, never re-attached by index", "[lyricalign][A03]")
{
    Project p;
    const auto inst = p.addInstrument ("Lead", InstrumentKind::synth);
    const auto pat = p.addPattern ("Verse");
    auto& notes = p.findPattern (pat)->notes[inst];
    for (int i = 0; i < 2; ++i) { Note n; n.id = p.newId(); n.startBeat = i; n.key = 60 + i; notes.push_back (n); }
    p.lyricsSheet.text = "first verse\nsecond verse\n";
    const Id clip1 = 1001, clip2 = 1002;
    lyricalign::apply (p, lyricalign::plan (p, inst, pat, clip1, 0));
    lyricalign::apply (p, lyricalign::plan (p, inst, pat, clip2, 1));
    CHECK (lyricalign::underlay (p, inst, pat, clip1).at (notes[0].id).text == "first");
    CHECK (lyricalign::underlay (p, inst, pat, clip2).at (notes[0].id).text == "se");   // V-CV rule: "se-cond"; a manual hyphen corrects it
    CHECK (p.lyricAlignments.size() == 2);

    // Delete the first note: its syllable is stale; the second note keeps its own.
    const auto gone = notes[0].id;
    notes.erase (notes.begin());
    CHECK (lyricalign::staleCount (p, p.lyricAlignments[0]) == 1);
    CHECK (lyricalign::underlay (p, inst, pat, clip1).count (notes[0].id) == 1);
    CHECK (lyricalign::underlay (p, inst, pat, clip1).at (notes[0].id).text == "verse");
    (void) gone;
}
