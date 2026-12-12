#include <ms/model/Harmony.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cmath>

/** Chord ideas (ADR-0073): suggestions for the next chord, a progression library and Roman
    numeral reading. Everything here is music theory written as rules; no song database. */
namespace ms::model::harmony
{
    namespace
    {
        constexpr int pc (int v) noexcept { return ((v % 12) + 12) % 12; }

        bool isSecondary (const ChordSymbol& c) noexcept { return c.secondaryOf >= 1 && c.secondaryOf <= 6; }

        /** Semitones from the tonic to the chord's root. */
        int rootStep (const ChordSymbol& c, scale::SongKey key) { return pc (rootOf (c, key) - key.tonic); }

        /** The same chord for the purpose of "do not suggest what is already there": same
            pitch classes, whatever the voicing, inversion or bass. */
        bool sameSound (const ChordSymbol& a, const ChordSymbol& b, scale::SongKey key)
        {
            auto x = pitchClasses (a, key);
            auto y = pitchClasses (b, key);
            std::sort (x.begin(), x.end());
            std::sort (y.begin(), y.end());
            return x == y;
        }

        int sharedNotes (const ChordSymbol& a, const ChordSymbol& b, scale::SongKey key)
        {
            const auto x = pitchClasses (a, key);
            const auto y = pitchClasses (b, key);
            int n = 0;
            for (const auto v : x)
                if (std::find (y.begin(), y.end(), v) != y.end())
                    ++n;
            return n;
        }

        /** A running score that remembers which rule added the most, for the reason. */
        struct Score
        {
            double total = 0.0;
            double best = -1.0e9;
            std::string reason;

            void add (double points, std::string why)
            {
                total += points;
                if (points > best && ! why.empty())
                {
                    best = points;
                    reason = std::move (why);
                }
            }
        };

        /** The degree's chord for a key mode as a numeral ("vi" in major, "VI" in minor). */
        std::string keyNumeral (int degree, scale::SongKey key)
        {
            return numeral (diatonic (degree), key).base;
        }

        Score scoreCandidate (const ChordSymbol& cand, scale::SongKey key, const SuggestContext& ctx)
        {
            Score s;
            const auto f = functionOf (cand, key);
            const auto step = rootStep (cand, key);
            const bool colour = ! inKey (cand, key) || isSecondary (cand) || cand.borrow != 0;
            const bool minorKey = scale::hasMinorThird (key.mode);

            if (ctx.before == nullptr)
            {
                // The song's first chord.
                if (step == 0 && f == Function::home)
                    s.add (4.0, "Starts at home: the listener knows where the song lives");
                else if (f == Function::home)
                    s.add (2.5, minorKey ? "Starts on the relative major: brighter than the key"
                                         : "Starts on a home-family chord: a darker way in");
                else if (f == Function::away)
                    s.add (2.0, "Starts away from home, so the first " + keyNumeral (0, key) + " feels like arriving");
                else
                    s.add (0.5, "Starts with tension: the song opens on a question");
                if (colour)
                    s.add (-1.5, "");
                return s;
            }

            const auto& prev = *ctx.before;
            const auto pf = functionOf (prev, key);
            const auto prevStep = rootStep (prev, key);
            const auto motion = pc (rootOf (cand, key) - rootOf (prev, key));

            // Flow of functions.
            static constexpr double flow[3][3] {
                //  to home  away  tension
                { 1.0, 2.5, 1.0 },   // from home
                { 1.5, 1.0, 2.5 },   // from away
                { 3.0, 0.5, 0.5 }    // from tension
            };
            static const char* const flowWhy[3][3] {
                { "Stays in the home family with a new colour", "Home to away: the song starts to move", "Home straight to tension: a quick question" },
                { "Away back home without tension: a soft landing", "Moves within the away family, holding off the tension", "Away to tension: building towards home" },
                { "Tension resolves home", "Steps back from the tension: a rock move that delays the resolve", "Tension stacked on tension" }
            };
            const auto fi = static_cast<int> (pf);
            const auto ti = static_cast<int> (f);
            if (f == Function::home && pf == Function::tension && step != 0)
                s.add (1.5, "Tension eases into a home-family chord instead of home itself");
            else
                s.add (flow[fi][ti], flowWhy[fi][ti]);

            // Root motion.
            switch (motion)
            {
                case 5:  s.add (2.5, "The root falls a fifth, the strongest pull in harmony"); break;
                case 7:  s.add (1.0, "The root rises a fifth: open and bright"); break;
                case 2:  s.add (1.5, "The root steps up: a lift"); break;
                case 10: s.add (1.0, "The root steps down"); break;
                case 8:
                case 9:  s.add (1.5, "The root falls a third, so the chords share two notes"); break;
                case 3:
                case 4:  s.add (0.8, "The root rises a third, a gentle change"); break;
                default: break;
            }

            // Shared notes make a move smooth.
            s.add (0.4 * std::min (2, sharedNotes (prev, cand, key)), "");

            // Resolutions.
            if (isSecondary (prev) && ! isSecondary (cand) && cand.borrow == 0
                && step == pc (scaleOf (key, Borrow::none)[static_cast<size_t> (prev.secondaryOf)]))
                s.add (5.0, "Resolves the secondary dominant to the chord it points at");
            if (! isSecondary (prev) && prevStep == 7 && pf == Function::tension)
            {
                if (step == 0 && f == Function::home)
                    s.add (3.2, "Authentic cadence: " + keyNumeral (4, key) + " to " + keyNumeral (0, key) + ", the full stop");
                else if (! minorKey && step == 9 && cand.borrow == 0)
                    s.add (1.5, "Deceptive move: V to vi, the surprise that keeps the song going");
                else if (minorKey && step == 8 && cand.borrow == 0)
                    s.add (1.5, "Deceptive move: V to VI, the surprise that keeps the song going");
            }
            if (prevStep == 5 && step == 0 && f == Function::home && prev.secondaryOf < 0)
                s.add (1.8, "Plagal move: " + numeral (prev, key).base + " to " + keyNumeral (0, key) + ", the gentle amen");
            // Colour moves songwriters reach for.
            if (! minorKey && prevStep == 5 && prev.borrow == 0 && step == 5 && cand.borrow != 0)
                s.add (4.0, "IV to iv: the bittersweet minor four");
            if (! minorKey && prevStep == 8 && step == 10)
                s.add (2.5, "bVI to bVII: the heroic climb back to I");
            if (! minorKey && prevStep == 10 && step == 0 && f == Function::home)
                s.add (1.0, "bVII to I: the backdoor home, rock and gospel's favourite");

            // Loops: going back to the chord before last is common in pop.
            if (ctx.twoBefore != nullptr && sameSound (*ctx.twoBefore, cand, key))
                s.add (0.3, "Back and forth: a two-chord loop");

            // Cadences at the end of a section.
            if (ctx.endsSection)
            {
                if (step == 0 && f == Function::home)
                    s.add (3.0, "Ends the section at home, a full cadence");
                else if (step == 7 && f == Function::tension)
                    s.add (2.0, "Half cadence: ends the section open, wanting more");
            }

            // Chords from outside the key are colour, ranked on their own.
            if (colour)
                s.add (-1.0, "");

            // The user's own songs.
            if (ctx.counts != nullptr)
            {
                const auto it = ctx.counts->find (chordKey (prev, key) + ">" + chordKey (cand, key));
                if (it != ctx.counts->end() && it->second > 0)
                    s.add (1.5 * std::log2 (1.0 + it->second), "");   // shown as a count, the reason stays theory
            }
            return s;
        }

        std::vector<ChordSymbol> candidates (scale::SongKey key, int notes)
        {
            std::vector<ChordSymbol> out;
            for (int d = 0; d < 7; ++d)
                out.push_back (diatonic (d, notes));
            const auto add = [&] (ChordSymbol c)
            {
                for (const auto& o : out)
                    if (sameSound (o, c, key))
                        return;
                out.push_back (c);
            };
            for (int d = 0; d < 7; ++d)
                add (borrowed (d, Borrow::parallel, notes));
            for (int t = 1; t <= 5; ++t)
            {
                ChordSymbol c;
                c.secondaryOf = t;
                c.notes = notes >= 4 ? 4 : 3;
                add (c);
            }
            return out;
        }

        int romanValue (std::string_view r)
        {
            static constexpr const char* names[] { "i", "ii", "iii", "iv", "v", "vi", "vii" };
            std::string lower;
            for (const auto ch : r)
                lower += static_cast<char> (std::tolower (static_cast<unsigned char> (ch)));
            for (int i = 0; i < 7; ++i)
                if (lower == names[i])
                    return i;
            return -1;
        }

        bool startsWith (std::string_view s, std::string_view p) { return s.substr (0, p.size()) == p; }
    }

    Function functionOf (const ChordSymbol& c, scale::SongKey key)
    {
        if (isSecondary (c))
            return Function::tension;
        switch (rootStep (c, key))
        {
            case 0: case 3: case 4: return Function::home;
            case 9: return scale::hasMinorThird (key.mode) ? Function::away : Function::home;
            case 1: case 2: case 5: case 8: return Function::away;
            default: return Function::tension;   // 6, 7, 10, 11
        }
    }

    std::string functionName (Function f)
    {
        switch (f)
        {
            case Function::home: return "Home";
            case Function::away: return "Away";
            case Function::tension: return "Tension";
        }
        return {};
    }

    std::string chordKey (const ChordSymbol& c, scale::SongKey key)
    {
        const auto n = numeral (c, key);
        return n.base + n.target;
    }

    void countPairs (const Project& p, PairCounts& counts)
    {
        const auto bar = p.beatsPerBar();
        for (size_t i = 1; i < p.chords.size(); ++i)
        {
            const auto& a = p.chords[i - 1];
            const auto& b = p.chords[i];
            if (b.beat - (a.beat + a.lengthBeats) >= bar - 1.0e-9)
                continue;
            // A move across a key change (a pivot) has no single key to name it in: skip it.
            const auto key = keyAt (p, b.beat);
            if (! (keyAt (p, a.beat) == key))
                continue;
            const auto from = chordKey (a, key);
            const auto to = chordKey (b, key);
            if (from != to)
                ++counts[from + ">" + to];
        }
    }

    std::string strengthName (Strength s)
    {
        switch (s)
        {
            case Strength::strong: return "Strong";
            case Strength::common: return "Common";
            case Strength::colour: return "Colour";
        }
        return {};
    }

    std::vector<Suggestion> suggestNext (scale::SongKey key, const SuggestContext& ctx, std::size_t count)
    {
        std::vector<Suggestion> inside, outside;
        const auto notes = std::clamp (ctx.notes, 3, 7);
        for (const auto& cand : candidates (key, notes))
        {
            if (ctx.before != nullptr && sameSound (*ctx.before, cand, key))
                continue;
            const auto sc = scoreCandidate (cand, key, ctx);
            Suggestion s;
            s.chord = cand;
            s.score = sc.total;
            s.reason = sc.reason;
            if (ctx.counts != nullptr && ctx.before != nullptr)
            {
                const auto it = ctx.counts->find (chordKey (*ctx.before, key) + ">" + chordKey (cand, key));
                s.yourCount = it != ctx.counts->end() ? it->second : 0;
            }
            const bool colour = ! inKey (cand, key) || isSecondary (cand) || cand.borrow != 0;
            s.strength = colour ? Strength::colour : (s.score >= 4.5 ? Strength::strong : Strength::common);
            (colour ? outside : inside).push_back (std::move (s));
        }
        const auto byScore = [] (const Suggestion& a, const Suggestion& b)
        {
            if (a.score != b.score) return a.score > b.score;
            return a.chord.degree < b.chord.degree;   // ties: stable and deterministic
        };
        std::stable_sort (inside.begin(), inside.end(), byScore);
        std::stable_sort (outside.begin(), outside.end(), byScore);

        const auto colourSlots = count >= 4 ? std::min<std::size_t> (2, outside.size()) : 0;
        std::vector<Suggestion> out;
        for (size_t i = 0; i < inside.size() && out.size() + colourSlots < count; ++i)
            out.push_back (inside[i]);
        for (size_t i = 0; i < outside.size() && out.size() < count; ++i)
            out.push_back (outside[i]);
        return out;
    }

    bool endsSection (const Project& p, double beat, double lengthBeats)
    {
        const auto end = beat + lengthBeats;
        for (const auto& m : p.markers)
            if (std::abs (m.beat - end) < 1.0 / 32.0)
                return true;
        return false;
    }

    std::optional<ChordSymbol> parseNumeral (std::string_view text, scale::SongKey key)
    {
        while (! text.empty() && std::isspace (static_cast<unsigned char> (text.front()))) text.remove_prefix (1);
        while (! text.empty() && std::isspace (static_cast<unsigned char> (text.back()))) text.remove_suffix (1);
        if (text.empty())
            return std::nullopt;

        // A secondary chord: "V7/vi", "V/V".
        if (const auto slash = text.find ('/'); slash != std::string_view::npos)
        {
            const auto target = parseNumeral (text.substr (slash + 1), key);
            if (! target || target->borrow != 0 || target->shift != 0 || isSecondary (*target)
                || target->degree < 1 || target->degree > 6)
                return std::nullopt;
            const auto head = text.substr (0, slash);
            if (head != "V" && head != "V7")
                return std::nullopt;
            ChordSymbol c;
            c.secondaryOf = target->degree;
            c.notes = head == "V7" ? 4 : 3;
            return c;
        }

        int accidental = 0;
        for (;;)
        {
            if (startsWith (text, "b")) { --accidental; text.remove_prefix (1); }
            else if (startsWith (text, "#")) { ++accidental; text.remove_prefix (1); }
            else if (startsWith (text, "\xE2\x99\xAD")) { --accidental; text.remove_prefix (3); }   // ♭
            else if (startsWith (text, "\xE2\x99\xAF")) { ++accidental; text.remove_prefix (3); }   // ♯
            else break;
        }
        size_t n = 0;
        while (n < text.size() && (text[n] == 'I' || text[n] == 'V' || text[n] == 'i' || text[n] == 'v'))
            ++n;
        if (n == 0 || std::abs (accidental) > 1)
            return std::nullopt;
        const auto roman = text.substr (0, n);
        const auto degree = romanValue (roman);
        if (degree < 0)
            return std::nullopt;
        const bool upper = std::isupper (static_cast<unsigned char> (roman.front())) != 0;
        for (const auto ch : roman)
            if ((std::isupper (static_cast<unsigned char> (ch)) != 0) != upper)
                return std::nullopt;   // "Iv" is not a numeral
        text.remove_prefix (n);

        enum class Mark { none, dim, halfDim, aug } mark = Mark::none;
        if (startsWith (text, "\xC2\xB0")) { mark = Mark::dim; text.remove_prefix (2); }          // °
        else if (startsWith (text, "o")) { mark = Mark::dim; text.remove_prefix (1); }
        else if (startsWith (text, "\xC3\xB8")) { mark = Mark::halfDim; text.remove_prefix (2); } // ø
        else if (startsWith (text, "+")) { mark = Mark::aug; text.remove_prefix (1); }

        std::string suffix;
        if (mark == Mark::dim)
            suffix = startsWith (text, "7") ? "dim7" : "dim";
        else if (mark == Mark::halfDim)
            suffix = "m7b5";
        else if (mark == Mark::aug)
            suffix = "aug";
        else if (startsWith (text, "maj7"))
            suffix = upper ? "maj7" : "mmaj7";
        else if (startsWith (text, "7"))
            suffix = upper ? "7" : "m7";
        else if (startsWith (text, "9"))
            suffix = upper ? "9" : "m9";
        else
            suffix = upper ? "" : "m";
        if (startsWith (text, "maj7")) text.remove_prefix (4);
        else if (startsWith (text, "7") || startsWith (text, "9")) text.remove_prefix (1);
        // Shape marks after the quality.
        for (const auto* extra : { "sus2", "sus4", "add9", "6" })
            if (startsWith (text, extra))
            {
                suffix += extra;
                text.remove_prefix (std::strlen (extra));
            }
        if (! text.empty())
            return std::nullopt;

        const auto own = scaleOf (key, Borrow::none);
        const auto root = pc (key.tonic + own[static_cast<size_t> (degree)] + accidental);
        auto c = parseChord (scale::pitchClassName (root, key) + suffix, key);
        if (! c)
            return std::nullopt;
        return c;
    }

    std::vector<Progression> builtinProgressions (scale::SongKey key)
    {
        struct Entry { const char* name; const char* feel; unsigned tags; const char* numerals; };
        // Our own library: common practice progressions, named by what they do.
        static const Entry major[] {
            { "Four-chord anthem", "Bright and certain; carries a big chorus", tagChorus, "I V vi IV" },
            { "Fifties ballad", "Sweet and nostalgic, rocks between home and its minor", tagVerse, "I vi IV V" },
            { "Minor-side lift", "Starts in the shadow and climbs to the light", tagChorus | tagVerse, "vi IV I V" },
            { "Open road", "Moves out early and comes back by the dominant", tagVerse | tagChorus, "I IV vi V" },
            { "Three-chord rock", "Plain and strong, the backbone of rock and country", tagVerse, "I IV V IV" },
            { "Jazz turnaround", "The ii V I that ends a phrase with a sigh", tagTurnaround, "ii7 V7 Imaj7" },
            { "Rhythm turnaround", "Circles back to the top of the form", tagTurnaround | tagVerse, "I vi ii V" },
            { "Rising to the relative", "Climbs and lands on the minor: emotional pre-chorus", tagPreChorus | tagChorus, "IV V iii vi" },
            { "Stepping up", "Each chord a step higher, building energy", tagVerse | tagPreChorus, "I iii IV V" },
            { "Pre-chorus push", "Holds off home to make the chorus land", tagPreChorus, "IV I V vi" },
            { "Mixolydian swagger", "The flat seven gives a loose rock strut", tagVerse | tagChorus, "I bVII IV I" },
            { "Bittersweet minor four", "Major four turns minor: a lump in the throat", tagBridge | tagTurnaround, "I IV iv I" },
            { "Heroic borrowed lift", "Borrowed chords climb back home like a film score", tagChorus, "I bVI bVII I" },
            { "Descending ache", "Starts on the minor and falls step by step", tagVerse, "vi V IV V" },
            { "Secondary pull", "A secondary dominant leans hard into the minor", tagVerse | tagChorus, "I V7/vi vi IV" },
            { "Gospel slide", "Home turns into a dominant and melts into the four", tagBridge, "I I7 IV iv" },
            { "Gentle start on ii", "Opens soft and away from home", tagVerse, "ii IV I V" },
            { "Simple resolve", "Away, tension, home: the shortest full story", tagTurnaround, "IV V I" },
            { "Baroque walk", "A long stepwise bass line, stately and warm", tagVerse, "I V vi iii IV I IV V" },
            { "Circle home", "Falling fifths all the way to the tonic", tagTurnaround | tagBridge, "vi ii V I" },
            { "Long circle", "Starts far from home and circles in by fifths", tagBridge, "iii vi ii V" },
            { "Rock borrow", "A borrowed flat three for grit", tagVerse | tagChorus, "I bIII IV I" },
            { "Suspended landing", "Ends on the minor and leaves the question open", tagPreChorus, "IV V vi vi" },
            { "Country two-step", "Home and away with a turn to the dominant", tagVerse, "I IV I V" },
            { "Bridge to somewhere new", "Leaves home through the minor chords", tagBridge, "vi iii IV I" },
            { "Lifted chorus", "Four to five to six: rises into the chorus", tagPreChorus | tagChorus, "IV V vi I" },
            { "Secondary to the five", "V of V brightens the turn back", tagTurnaround | tagBridge, "I V/V V I" },
            { "Soul seventh vamp", "Two seventh chords that float", tagVerse, "Imaj7 IVmaj7" },
            { "Dreamy fourth", "Floats between home and the four", tagVerse, "I IV" },
            { "Minor four ending", "A soft, sad close", tagTurnaround, "IV iv I" }
        };
        static const Entry minor[] {
            { "Epic minor", "Wide and cinematic, never quite resolves", tagChorus, "i VI III VII" },
            { "Minor rock rise", "Climbs from the minor through the borrowed sevens", tagVerse | tagChorus, "i VII VI VII" },
            { "Natural minor home", "Dark and steady, folk-like", tagVerse, "i iv v i" },
            { "Harmonic minor cadence", "The major five gives a strong pull home", tagTurnaround, "i iv V i" },
            { "Minor climb", "Climbs two steps back to the tonic", tagChorus, "i VI VII i" },
            { "Flamenco descent", "Falls step by step to a bright major five", tagVerse | tagBridge, "i VII VI V" },
            { "Minor turnaround", "The minor ii V i", tagTurnaround, "ii\xC3\xB8" "7 V7 i" },
            { "Moody walk", "The minor five softens the turn", tagVerse, "i v VI iv" },
            { "Rise to home", "Starts away and climbs home", tagPreChorus, "VI VII i i" },
            { "Relative glow", "Moves to the relative major and back down", tagChorus, "i III VII VI" },
            { "Minor circle", "Falls by fifths through the minor key", tagBridge, "i iv VII III" },
            { "Tension and release", "Builds to the major five", tagPreChorus | tagTurnaround, "i VI iv V" }
        };

        std::vector<Progression> out;
        const auto build = [&] (const Entry& e)
        {
            Progression p;
            p.name = e.name;
            p.feel = e.feel;
            p.tags = e.tags;
            std::string_view rest (e.numerals);
            while (! rest.empty())
            {
                const auto space = rest.find (' ');
                const auto word = rest.substr (0, space);
                if (auto c = parseNumeral (word, key))
                    p.chords.push_back (*c);
                if (space == std::string_view::npos)
                    break;
                rest.remove_prefix (space + 1);
            }
            out.push_back (std::move (p));
        };
        if (scale::hasMinorThird (key.mode))
            for (const auto& e : minor) build (e);
        else
            for (const auto& e : major) build (e);
        return out;
    }

    std::string progressionText (const Progression& p, scale::SongKey key)
    {
        std::string out;
        for (const auto& c : p.chords)
        {
            if (! out.empty())
                out += ' ';
            const auto n = numeral (c, key);
            out += n.base + n.figure + n.target;
        }
        return out;
    }

    double progressionFit (const Progression& p, scale::SongKey key, const SuggestContext& ctx)
    {
        if (p.chords.empty())
            return -1.0e9;
        if (ctx.before != nullptr && sameSound (*ctx.before, p.chords.front(), key))
            return -1.0;   // repeating the chord that is already there
        return scoreCandidate (p.chords.front(), key, ctx).total;
    }
}
