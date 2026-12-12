#include <ms/model/Harmony.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>

using namespace ms::model;
using namespace ms::model::harmony;

namespace
{
    scale::SongKey key (const char* text)
    {
        const auto k = scale::parseSongKey (text);
        REQUIRE (k.has_value());
        return *k;
    }

    std::string numeralText (const ChordSymbol& c, scale::SongKey k)
    {
        const auto n = numeral (c, k);
        return n.base + n.figure + n.target;
    }

    std::string read (const char* text, const char* inKey = "C")
    {
        const auto c = parseNumeral (text, key (inKey));
        REQUIRE (c.has_value());
        return chordName (*c, key (inKey));
    }

    std::vector<std::string> names (const std::vector<Suggestion>& list, scale::SongKey k)
    {
        std::vector<std::string> out;
        for (const auto& s : list)
            out.push_back (numeralText (s.chord, k));
        return out;
    }

    std::vector<int> sorted (std::vector<int> v)
    {
        std::sort (v.begin(), v.end());
        return v;
    }
}

TEST_CASE ("Roman numerals are read in the key", "[harmony][ideas]")
{
    CHECK (read ("I") == "C");
    CHECK (read ("vi") == "Am");
    CHECK (read ("IV") == "F");
    CHECK (read ("bVII") == "Bb");
    CHECK (read ("bVI") == "Ab");
    CHECK (read ("iv") == "Fm");
    CHECK (read ("V7") == "G7");
    CHECK (read ("ii7") == "Dm7");
    CHECK (read ("Imaj7") == "Cmaj7");
    CHECK (read ("I7") == "C7");
    CHECK (read ("vii\xC2\xB0") == "Bdim");
    CHECK (read ("viio") == "Bdim");
    CHECK (read ("ii\xC3\xB8" "7") == "Dm7b5");
    CHECK (read ("V7/vi") == "E7");
    CHECK (read ("V/V") == "D");
    CHECK (read ("IVsus2") == "Fsus2");
    CHECK (read ("Iadd9") == "Cadd9");
    CHECK (read ("III", "Am") == "C");
    CHECK (read ("VII", "Am") == "G");
    CHECK (read ("V", "Am") == "E");
    CHECK (read ("I", "Eb") == "Eb");
    CHECK (read ("IV", "Eb") == "Ab");

    // The secondary chord keeps what it is.
    const auto sec = parseNumeral ("V7/vi", key ("C"));
    REQUIRE (sec);
    CHECK (sec->secondaryOf == 5);
    CHECK (sec->notes == 4);

    for (const auto* bad : { "", "X", "Iv", "VIII", "bbVII", "V/I", "IV/vi", "I7x", "hello" })
        CHECK_FALSE (parseNumeral (bad, key ("C")).has_value());
}

TEST_CASE ("Every chord's numeral reads back as the same chord", "[harmony][ideas]")
{
    for (const auto* k : { "C", "G", "F", "Bb", "E", "Am", "Dm", "F#m", "C#" })
    {
        const auto songKey = key (k);
        std::vector<ChordSymbol> chords;
        for (int d = 0; d < 7; ++d)
        {
            chords.push_back (diatonic (d));
            chords.push_back (diatonic (d, 4));
            chords.push_back (borrowed (d, Borrow::parallel));
        }
        for (int t = 1; t <= 5; ++t)
        {
            ChordSymbol c;
            c.secondaryOf = t;
            chords.push_back (c);
        }
        for (const auto& c : chords)
        {
            const auto text = numeralText (c, songKey);
            INFO (k << " " << text);
            const auto back = parseNumeral (text, songKey);
            REQUIRE (back.has_value());
            CHECK (sorted (pitchClasses (*back, songKey)) == sorted (pitchClasses (c, songKey)));
        }
    }
}

TEST_CASE ("Chords get the common pop function", "[harmony][ideas]")
{
    const auto c = key ("C");
    CHECK (functionOf (diatonic (0), c) == Function::home);
    CHECK (functionOf (diatonic (1), c) == Function::away);
    CHECK (functionOf (diatonic (2), c) == Function::home);
    CHECK (functionOf (diatonic (3), c) == Function::away);
    CHECK (functionOf (diatonic (4), c) == Function::tension);
    CHECK (functionOf (diatonic (5), c) == Function::home);
    CHECK (functionOf (diatonic (6), c) == Function::tension);
    CHECK (functionOf (borrowed (5, Borrow::parallel), c) == Function::away);      // bVI
    CHECK (functionOf (borrowed (6, Borrow::parallel), c) == Function::tension);   // bVII
    ChordSymbol sec;
    sec.secondaryOf = 5;
    CHECK (functionOf (sec, c) == Function::tension);

    const auto am = key ("Am");
    CHECK (functionOf (diatonic (0), am) == Function::home);
    CHECK (functionOf (diatonic (3), am) == Function::away);
    CHECK (functionOf (diatonic (5), am) == Function::away);   // VI
    CHECK (functionOf (diatonic (6), am) == Function::tension);
}

TEST_CASE ("Suggestions follow the rules and explain themselves", "[harmony][ideas]")
{
    const auto c = key ("C");

    SECTION ("After V, I comes first, as an authentic cadence")
    {
        const auto v = diatonic (4);
        SuggestContext ctx;
        ctx.before = &v;
        const auto list = suggestNext (c, ctx);
        REQUIRE (list.size() == 6);
        CHECK (numeralText (list.front().chord, c) == "I");
        CHECK (list.front().strength == Strength::strong);
        CHECK (list.front().reason.find ("cadence") != std::string::npos);
        // The chord already there is never suggested; the last two are colour.
        for (const auto& s : list)
            CHECK (numeralText (s.chord, c) != "V");
        CHECK (list[4].strength == Strength::colour);
        CHECK (list[5].strength == Strength::colour);
        // vi (deceptive) is in the list too.
        const auto all = names (list, c);
        CHECK (std::find (all.begin(), all.end(), "vi") != all.end());
    }

    SECTION ("A secondary dominant resolves to its target")
    {
        ChordSymbol sec;
        sec.secondaryOf = 5;   // V/vi
        SuggestContext ctx;
        ctx.before = &sec;
        const auto list = suggestNext (c, ctx);
        REQUIRE_FALSE (list.empty());
        CHECK (numeralText (list.front().chord, c) == "vi");
        CHECK (list.front().reason.find ("secondary dominant") != std::string::npos);
    }

    SECTION ("From I the strongest move is to IV (a fifth down, home to away)")
    {
        const auto one = diatonic (0);
        SuggestContext ctx;
        ctx.before = &one;
        const auto list = suggestNext (c, ctx);
        CHECK (numeralText (list.front().chord, c) == "IV");
    }

    SECTION ("At the end of a section, home wins")
    {
        const auto four = diatonic (3);
        SuggestContext ctx;
        ctx.before = &four;
        ctx.endsSection = false;
        const auto open = suggestNext (c, ctx);
        ctx.endsSection = true;
        const auto closing = suggestNext (c, ctx);
        CHECK (numeralText (closing.front().chord, c) == "I");
        CHECK (closing.front().score > [&] { for (const auto& s : open) if (numeralText (s.chord, c) == "I") return s.score; return 0.0; }());
    }

    SECTION ("The first chord of a song starts at home")
    {
        const auto list = suggestNext (c, {});
        CHECK (numeralText (list.front().chord, c) == "I");
    }

    SECTION ("IV to iv is offered as colour")
    {
        const auto four = diatonic (3);
        SuggestContext ctx;
        ctx.before = &four;
        const auto list = suggestNext (c, ctx);
        const auto all = names (list, c);
        CHECK (std::find (all.begin(), all.end(), "iv") != all.end());
    }

    SECTION ("Sevenths when asked")
    {
        const auto v = diatonic (4, 4);
        SuggestContext ctx;
        ctx.before = &v;
        ctx.notes = 4;
        const auto list = suggestNext (c, ctx);
        CHECK (numeralText (list.front().chord, c) == "Imaj7");
    }

    SECTION ("Moves from the user's own songs rank higher and are counted")
    {
        const auto one = diatonic (0);
        SuggestContext ctx;
        ctx.before = &one;
        const auto plain = suggestNext (c, ctx);
        PairCounts counts { { "I>iii", 12 } };
        ctx.counts = &counts;
        const auto mine = suggestNext (c, ctx);
        const auto rank = [&] (const std::vector<Suggestion>& l)
        {
            for (size_t i = 0; i < l.size(); ++i)
                if (numeralText (l[i].chord, c) == "iii") return static_cast<int> (i);
            return 99;
        };
        CHECK (rank (mine) < rank (plain));
        CHECK (mine[static_cast<size_t> (rank (mine))].yourCount == 12);
        CHECK_FALSE (mine.front().reason.empty());   // the reason stays the theory one
    }

    SECTION ("Minor keys work too")
    {
        const auto am = key ("Am");
        const auto v = borrowed (4, Borrow::parallel);   // E major in A minor
        SuggestContext ctx;
        ctx.before = &v;
        const auto list = suggestNext (am, ctx);
        CHECK (numeralText (list.front().chord, am) == "i");
    }

    SECTION ("Deterministic")
    {
        const auto two = diatonic (1);
        SuggestContext ctx;
        ctx.before = &two;
        CHECK (names (suggestNext (c, ctx), c) == names (suggestNext (c, ctx), c));
    }
}

TEST_CASE ("Pairs are counted from a song's chord lane", "[harmony][ideas]")
{
    Project p;
    p.info[SongField::key] = "G";
    appendChord (p, diatonic (0), 4.0);
    appendChord (p, diatonic (4), 4.0);
    appendChord (p, diatonic (0), 4.0);
    appendChord (p, diatonic (0), 4.0);   // the same chord again: not a move
    placeChord (p, diatonic (3), 40.0, 4.0);   // after a long gap: not a move
    PairCounts counts;
    countPairs (p, counts);
    CHECK (counts["I>V"] == 1);
    CHECK (counts["V>I"] == 1);
    CHECK (counts.count ("I>I") == 0);
    CHECK (counts.count ("I>IV") == 0);
    CHECK (chordKey (borrowed (6, Borrow::parallel), key ("C")) == "bVII");
    ChordSymbol sec;
    sec.secondaryOf = 5;
    sec.notes = 4;
    CHECK (chordKey (sec, key ("C")) == "V/vi");
}

TEST_CASE ("A marker at a chord's end closes a section", "[harmony][ideas]")
{
    Project p;
    p.markers.push_back ({ 1, 16.0, "Chorus" });
    CHECK (endsSection (p, 12.0, 4.0));
    CHECK_FALSE (endsSection (p, 8.0, 4.0));
}

TEST_CASE ("The progression library reads in every key", "[harmony][ideas]")
{
    for (const auto* k : { "C", "Eb", "F#", "Am", "C#m", "Bbm" })
    {
        const auto songKey = key (k);
        const auto list = builtinProgressions (songKey);
        INFO (k);
        CHECK (list.size() >= (songKey.mode == scale::Mode::major ? 30u : 12u));
        for (const auto& prog : list)
        {
            INFO (prog.name);
            CHECK_FALSE (prog.chords.empty());
            CHECK (prog.tags != 0);
            CHECK_FALSE (prog.feel.empty());
            // Every numeral in the library parsed (none dropped).
            const auto text = progressionText (prog, songKey);
            CHECK (static_cast<size_t> (std::count (text.begin(), text.end(), ' ')) + 1 == prog.chords.size());
        }
    }
    const auto c = key ("C");
    const auto list = builtinProgressions (c);
    CHECK (progressionText (list.front(), c) == "I V vi IV");

    // Fit: after V, a progression starting on I fits better than one starting on V.
    const auto v = diatonic (4);
    SuggestContext ctx;
    ctx.before = &v;
    const Progression startsOnI { "a", "b", tagVerse, { diatonic (0), diatonic (3) } };
    const Progression startsOnV { "a", "b", tagVerse, { diatonic (4), diatonic (0) } };
    CHECK (progressionFit (startsOnI, c, ctx) > progressionFit (startsOnV, c, ctx));
}

TEST_CASE ("Open and drop 2 voicings spread the close chord", "[harmony][ideas]")
{
    const auto c = key ("C");
    auto cmaj7 = diatonic (0, 4);
    cmaj7.inversion = 0;
    CHECK (voice (cmaj7, c, 60) == std::vector<int> { 60, 64, 67, 71 });
    cmaj7.voicing = static_cast<int> (Spread::open);
    CHECK (voice (cmaj7, c, 60) == std::vector<int> { 60, 67, 71, 76 });
    cmaj7.voicing = static_cast<int> (Spread::drop2);
    CHECK (voice (cmaj7, c, 60) == std::vector<int> { 55, 60, 64, 71 });

    auto triad = diatonic (0);
    triad.inversion = 1;
    triad.voicing = static_cast<int> (Spread::open);
    CHECK (voice (triad, c, 60) == std::vector<int> { 64, 72, 79 });

    // Smooth voicing still leads from the chord before with a spread.
    auto g = diatonic (4);
    g.voicing = static_cast<int> (Spread::open);
    const auto prev = voice (triad, c, 60);
    const auto led = voice (g, c, 60, &prev);
    REQUIRE (led.size() == 3);
    CHECK (led.back() - led.front() > 12);   // open: wider than an octave
    CHECK (sorted (std::vector<int> { led[0] % 12, led[1] % 12, led[2] % 12 }) == std::vector<int> { 2, 7, 11 });
}
