#include <ms/model/Harmony.h>
#include <ms/model/Routing.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <set>

namespace ms::model::harmony
{
    namespace
    {
        constexpr int pc (int v) noexcept { return ((v % 12) + 12) % 12; }

        constexpr std::array<int, 7> majorSteps { 0, 2, 4, 5, 7, 9, 11 };
        constexpr std::array<int, 7> minorSteps { 0, 2, 3, 5, 7, 8, 10 };
        constexpr std::array<int, 7> dorianSteps { 0, 2, 3, 5, 7, 9, 10 };
        constexpr std::array<int, 7> phrygianSteps { 0, 1, 3, 5, 7, 8, 10 };
        constexpr std::array<int, 7> lydianSteps { 0, 2, 4, 6, 7, 9, 11 };
        constexpr std::array<int, 7> mixolydianSteps { 0, 2, 4, 5, 7, 9, 10 };

        constexpr const char* letters = "CDEFGAB";
        constexpr std::array<int, 7> naturalPc { 0, 2, 4, 5, 7, 9, 11 };

        constexpr double minLength = 1.0 / 16.0;

        Borrow borrowOf (const ChordSymbol& c) noexcept
        {
            return c.borrow >= 0 && c.borrow < borrowCount ? static_cast<Borrow> (c.borrow) : Borrow::none;
        }

        Quality qualityOf (const ChordSymbol& c) noexcept
        {
            return c.quality >= 0 && c.quality < qualityCount ? static_cast<Quality> (c.quality) : Quality::scale;
        }

        int degreeOf (const ChordSymbol& c) noexcept { return ((c.degree % 7) + 7) % 7; }
        int notesOf (const ChordSymbol& c) noexcept { return std::clamp (c.notes, 3, 7); }
        bool isSecondary (const ChordSymbol& c) noexcept { return c.secondaryOf >= 1 && c.secondaryOf <= 6; }

        /** Letter index (0 = C) of the key's tonic as the key writes it. */
        int tonicLetter (scale::SongKey key)
        {
            const auto text = scale::songKeyText (key);
            const auto* at = text.empty() ? nullptr : std::strchr (letters, std::toupper (static_cast<unsigned char> (text[0])));
            return at != nullptr ? static_cast<int> (at - letters) : 0;
        }

        /** A pitch class spelled on a letter: "Bb", "F#", "Cb", "E##" (at most two accidentals,
            otherwise the plain sharp spelling). */
        std::string spellOn (int pitchClass, int letter)
        {
            letter = ((letter % 7) + 7) % 7;
            auto diff = pc (pitchClass - naturalPc[static_cast<size_t> (letter)]);
            if (diff > 6)
                diff -= 12;
            std::string out (1, letters[letter]);
            if (diff >= -2 && diff <= 2)
            {
                for (int i = 0; i < diff; ++i) out += '#';
                for (int i = 0; i > diff; --i) out += 'b';
                return out;
            }
            static constexpr const char* sharps[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            return sharps[pc (pitchClass)];
        }

        /** The letter the chord's root is written on. */
        int rootLetter (const ChordSymbol& c, scale::SongKey key)
        {
            const auto t = tonicLetter (key);
            if (isSecondary (c))
                return t + c.secondaryOf + 4;   // a fifth above the target's letter
            return t + degreeOf (c);
        }

        /** The thirds stacked from `degree` of a scale: 3rd, 5th, 7th, 9th, 11th, 13th. */
        std::array<int, 6> stackedThirds (const std::array<int, 7>& s, int degree)
        {
            std::array<int, 6> out {};
            const auto base = s[static_cast<size_t> (degree)];
            const int steps[] { 2, 4, 6, 1, 3, 5 };
            for (size_t i = 0; i < 6; ++i)
            {
                auto v = pc (s[static_cast<size_t> ((degree + steps[i]) % 7)] - base);
                if (i >= 3) v += 12;
                out[i] = v;
            }
            return out;
        }

        std::array<int, 6> qualityThirds (Quality q)
        {
            switch (q)
            {
                case Quality::minor:          return { 3, 7, 10, 14, 17, 21 };
                case Quality::dominant:       return { 4, 7, 10, 14, 17, 21 };
                case Quality::diminished:     return { 3, 6, 9, 14, 17, 20 };
                case Quality::halfDiminished: return { 3, 6, 10, 14, 17, 20 };
                case Quality::augmented:      return { 4, 8, 10, 14, 17, 21 };
                case Quality::minorMajor:     return { 3, 7, 11, 14, 17, 21 };
                case Quality::major:
                case Quality::scale:          break;
            }
            return { 4, 7, 11, 14, 17, 21 };
        }

        /** Third, fifth and seventh of the stacked chord before the shape changes them. */
        std::array<int, 6> baseThirds (const ChordSymbol& c, scale::SongKey key)
        {
            if (isSecondary (c))
                return qualityThirds (Quality::dominant);
            const auto q = qualityOf (c);
            if (q != Quality::scale)
                return qualityThirds (q);
            if (c.shift != 0)
                return qualityThirds (Quality::major);
            return stackedThirds (scaleOf (key, borrowOf (c)), degreeOf (c));
        }

        struct Parts
        {
            int third = -1, fifth = -1, seventh = -1;   // -1 = not in the chord
            int ninth = -1, eleventh = -1, thirteenth = -1;
            bool sus2 = false, sus4 = false, add6 = false, add9 = false, add11 = false;
        };

        Parts partsOf (const ChordSymbol& c, scale::SongKey key)
        {
            const auto t = baseThirds (c, key);
            const auto n = notesOf (c);
            Parts p;
            p.third = t[0];
            p.fifth = t[1];
            if (n >= 4) p.seventh = t[2];
            if (n >= 5) p.ninth = t[3];
            if (n >= 6) p.eleventh = t[4];
            if (n >= 7) p.thirteenth = t[5];
            const auto s = c.shape;
            if (s & sus2) { p.third = 2; p.sus2 = true; }
            if (s & sus4) { p.third = 5; p.sus4 = true; p.sus2 = false; }
            if ((s & sus2) && (s & sus4)) { p.third = 5; p.sus2 = true; }   // sus2 and sus4 together keep both
            if (s & no3) p.third = -1;
            if (s & flat5) p.fifth = 6;
            if (s & sharp5) p.fifth = 8;
            if (s & no5) p.fifth = -1;
            if (s & flat9) p.ninth = 13;
            if (s & sharp9) p.ninth = 15;
            if (s & sharp11) p.eleventh = 18;
            if (s & flat13) p.thirteenth = 20;
            p.add6 = (s & add6) != 0;
            p.add9 = (s & add9) != 0 && p.ninth < 0;
            p.add11 = (s & add11) != 0 && p.eleventh < 0;
            return p;
        }

        std::string figureFor (int notes, int inversion)
        {
            if (notes <= 3)
            {
                if (inversion == 1) return "6";
                if (inversion == 2) return "64";
                return {};
            }
            if (notes == 4)
            {
                if (inversion == 1) return "65";
                if (inversion == 2) return "43";
                if (inversion == 3) return "42";
                return "7";
            }
            static constexpr const char* tops[] { "9", "11", "13" };
            return tops[std::clamp (notes - 5, 0, 2)];
        }

        int cost (const std::vector<int>& c, const std::vector<int>& previous)
        {
            int total = 0;
            for (size_t i = 0; i < c.size(); ++i)
                total += std::abs (c[i] - previous[std::min (i, previous.size() - 1)]);
            const auto mid = std::accumulate (c.begin(), c.end(), 0) / static_cast<int> (c.size());
            const auto centre = std::accumulate (previous.begin(), previous.end(), 0) / static_cast<int> (previous.size());
            return total + std::abs (mid - centre);
        }

        void sortLane (Project& p)
        {
            std::stable_sort (p.chords.begin(), p.chords.end(), [] (const ChordSymbol& a, const ChordSymbol& b) { return a.beat < b.beat; });
        }

        /** Clears [from, to) on the lane, trimming or splitting chords around it. */
        void clearSpan (Project& p, double from, double to, Id keep)
        {
            std::vector<ChordSymbol> out;
            out.reserve (p.chords.size() + 1);
            for (const auto& c : p.chords)
            {
                const auto end = c.beat + c.lengthBeats;
                if (c.id == keep || end <= from + 1.0e-9 || c.beat >= to - 1.0e-9)
                {
                    out.push_back (c);
                    continue;
                }
                if (c.beat < from - 1.0e-9)
                {
                    auto left = c;
                    left.lengthBeats = from - c.beat;
                    if (left.lengthBeats >= minLength) out.push_back (left);
                }
                if (end > to + 1.0e-9)
                {
                    auto right = c;
                    right.id = c.beat < from - 1.0e-9 ? p.newId() : c.id;
                    right.beat = to;
                    right.lengthBeats = end - to;
                    if (right.lengthBeats >= minLength) out.push_back (right);
                }
            }
            p.chords = std::move (out);
        }

        PartStyle styleOf (int v) noexcept { return v == 1 ? PartStyle::bassRoots : PartStyle::block; }

        Note makeNote (Id id, double beat, double length, int key, float velocity)
        {
            Note n;
            n.id = id;
            n.startBeat = beat;
            n.lengthBeats = length;
            n.key = std::clamp (key, 0, 127);
            n.velocity = velocity;
            return n;
        }

        /** Replaces the Unicode music signs with their ASCII spellings. */
        std::string asciiChord (std::string_view in)
        {
            std::string s (in);
            const std::pair<const char*, const char*> swaps[] {
                { "\xE2\x99\xAD", "b" }, { "\xE2\x99\xAF", "#" }, { "\xC2\xB0", "dim" }, { "\xC3\xB8", "m7b5" }, { "\xCE\x94", "maj" }, { "\xE2\x88\x86", "maj" } };
            for (const auto& [from, to] : swaps)
                for (auto at = s.find (from); at != std::string::npos; at = s.find (from, at))
                {
                    s.replace (at, std::strlen (from), to);
                    at += std::strlen (to);
                }
            s.erase (std::remove_if (s.begin(), s.end(), [] (char ch) { return ch == ' ' || ch == '(' || ch == ')' || ch == ','; }), s.end());
            return s;
        }

        bool consume (std::string& s, const char* word)
        {
            const auto n = std::strlen (word);
            if (s.compare (0, n, word) == 0)
            {
                s.erase (0, n);
                return true;
            }
            return false;
        }

        /** A chord read from text, before it is placed in a key. */
        struct Typed
        {
            int root = 0;
            Quality quality = Quality::major;
            int notes = 3;
            std::uint16_t shape = 0;
            int bass = -1;
        };

        std::optional<int> readNoteName (std::string& s)
        {
            if (s.empty()) return std::nullopt;
            const auto* at = std::strchr (letters, std::toupper (static_cast<unsigned char> (s[0])));
            if (at == nullptr || s[0] == '\0') return std::nullopt;
            int v = naturalPc[static_cast<size_t> (at - letters)];
            s.erase (0, 1);
            while (! s.empty() && (s[0] == '#' || s[0] == 'b'))
            {
                // "b" after a note letter is a flat; "bb" a double flat. A lone "b5" is an alteration,
                // but that never follows the root directly.
                v += s[0] == '#' ? 1 : -1;
                s.erase (0, 1);
            }
            return pc (v);
        }

        std::optional<Typed> readTyped (std::string_view text)
        {
            auto s = asciiChord (text);
            Typed t;
            const auto root = readNoteName (s);
            if (! root) return std::nullopt;
            t.root = *root;

            // Slash bass
            if (const auto slash = s.find ('/'); slash != std::string::npos)
            {
                auto bassText = s.substr (slash + 1);
                s.erase (slash);
                const auto b = readNoteName (bassText);
                if (! b || ! bassText.empty()) return std::nullopt;
                t.bass = *b;
            }

            // Quality
            bool minor = false, sevenMajor = false, power = false;
            if (consume (s, "maj") || consume (s, "Maj") || consume (s, "M")) sevenMajor = true;
            else if (consume (s, "min") || consume (s, "mi") || consume (s, "-")) minor = true;
            else if (consume (s, "m")) { minor = true; if (consume (s, "maj") || consume (s, "M")) sevenMajor = true; }
            else if (consume (s, "dim")) t.quality = Quality::diminished;
            else if (consume (s, "o")) t.quality = Quality::diminished;
            else if (consume (s, "aug") || consume (s, "+")) t.quality = Quality::augmented;
            if (minor) t.quality = sevenMajor ? Quality::minorMajor : Quality::minor;

            // Extension number
            int top = 0;
            if (consume (s, "13")) top = 7;
            else if (consume (s, "11")) top = 6;
            else if (consume (s, "9")) top = 5;
            else if (consume (s, "7")) top = 4;
            else if (consume (s, "69")) { t.shape |= add6 | add9; }
            else if (consume (s, "6")) t.shape |= add6;
            else if (consume (s, "5")) power = true;
            if (top > 0)
            {
                t.notes = top;
                if (t.quality == Quality::major && ! sevenMajor) t.quality = Quality::dominant;
            }
            if (power)
                t.shape |= no3;

            // Shape words, in any order
            while (! s.empty())
            {
                if (consume (s, "sus2")) t.shape |= sus2;
                else if (consume (s, "sus4") || consume (s, "sus")) t.shape |= sus4;
                else if (consume (s, "add9") || consume (s, "add2")) t.shape |= add9;
                else if (consume (s, "add11") || consume (s, "add4")) t.shape |= add11;
                else if (consume (s, "add6")) t.shape |= add6;
                else if (consume (s, "no3")) t.shape |= no3;
                else if (consume (s, "no5")) t.shape |= no5;
                else if (consume (s, "b5") || consume (s, "-5")) t.shape |= flat5;
                else if (consume (s, "#5")) t.shape |= sharp5;
                else if (consume (s, "b9")) t.shape |= flat9;
                else if (consume (s, "#9")) t.shape |= sharp9;
                else if (consume (s, "#11")) t.shape |= sharp11;
                else if (consume (s, "b13")) t.shape |= flat13;
                else if (consume (s, "m7b5")) { t.quality = Quality::halfDiminished; t.notes = std::max (t.notes, 4); }
                else return std::nullopt;
            }
            // m7b5 written the usual way: minor seventh plus b5 is half-diminished.
            if (t.quality == Quality::minor && (t.shape & flat5) && t.notes >= 4)
            {
                t.quality = Quality::halfDiminished;
                t.shape = static_cast<std::uint16_t> (t.shape & ~flat5);
            }
            return t;
        }

        std::vector<int> sortedIntervals (const ChordSymbol& c, scale::SongKey key)
        {
            auto v = intervals (c, key);
            std::sort (v.begin(), v.end());
            return v;
        }
    }

    std::array<int, 7> scaleOf (scale::SongKey key, Borrow b)
    {
        switch (b)
        {
            case Borrow::parallel:   return scale::hasMinorThird (key.mode) ? majorSteps : minorSteps;
            case Borrow::dorian:     return dorianSteps;
            case Borrow::phrygian:   return phrygianSteps;
            case Borrow::lydian:     return lydianSteps;
            case Borrow::mixolydian: return mixolydianSteps;
            case Borrow::none:       break;
        }
        return scale::intervals (key.mode);
    }

    std::string borrowName (scale::SongKey key, Borrow b)
    {
        const auto tonic = spellOn (key.tonic, tonicLetter (key));
        switch (b)
        {
            case Borrow::parallel:   return tonic + (scale::hasMinorThird (key.mode) ? " major" : " minor");
            case Borrow::dorian:     return "Dorian";
            case Borrow::phrygian:   return "Phrygian";
            case Borrow::lydian:     return "Lydian";
            case Borrow::mixolydian: return "Mixolydian";
            case Borrow::none:       break;
        }
        return scale::songKeyName (key);
    }

    int rootOf (const ChordSymbol& c, scale::SongKey key)
    {
        if (isSecondary (c))
        {
            const auto& own = scaleOf (key, Borrow::none);
            return pc (key.tonic + own[static_cast<size_t> (c.secondaryOf)] + 7);
        }
        const auto s = scaleOf (key, borrowOf (c));
        return pc (key.tonic + s[static_cast<size_t> (degreeOf (c))] + std::clamp (c.shift, -1, 1));
    }

    std::vector<int> intervals (const ChordSymbol& c, scale::SongKey key)
    {
        const auto p = partsOf (c, key);
        std::vector<int> out { 0 };
        for (const auto v : { p.third, p.fifth, p.seventh, p.ninth, p.eleventh, p.thirteenth })
            if (v >= 0) out.push_back (v);
        if (p.sus2 && p.sus4) out.push_back (2);
        if (p.add6) out.push_back (9);
        if (p.add9) out.push_back (14);
        if (p.add11) out.push_back (17);
        std::sort (out.begin(), out.end());
        out.erase (std::unique (out.begin(), out.end()), out.end());
        return out;
    }

    std::vector<int> pitchClasses (const ChordSymbol& c, scale::SongKey key)
    {
        const auto root = rootOf (c, key);
        std::vector<int> out;
        for (const auto i : intervals (c, key))
        {
            const auto v = pc (root + i);
            if (std::find (out.begin(), out.end(), v) == out.end())
                out.push_back (v);
        }
        return out;
    }

    std::vector<int> voice (const ChordSymbol& c, scale::SongKey key, int nearKey, const std::vector<int>* previous)
    {
        const auto root = rootOf (c, key);
        nearKey = std::clamp (nearKey, 12, 115);
        // Root at or below nearKey, within an octave.
        auto rootKey = nearKey - pc (nearKey - root);
        std::vector<int> chord;
        for (const auto i : intervals (c, key))
            chord.push_back (rootKey + i);

        const auto fit = [] (std::vector<int> v)
        {
            while (! v.empty() && v.front() < 0) for (auto& k : v) k += 12;
            while (! v.empty() && v.back() > 127) for (auto& k : v) k -= 12;
            std::sort (v.begin(), v.end());
            return v;
        };

        const auto invert = [] (std::vector<int> v, int times)
        {
            for (int i = 0; i < times && ! v.empty(); ++i)
            {
                std::sort (v.begin(), v.end());
                v.front() += 12;
            }
            std::sort (v.begin(), v.end());
            return v;
        };

        const auto spreadKind = c.voicing >= 0 && c.voicing < spreadCount ? static_cast<Spread> (c.voicing) : Spread::close;
        const auto spread = [spreadKind] (std::vector<int> v)
        {
            std::sort (v.begin(), v.end());
            if (v.size() >= 3 && spreadKind == Spread::open)
            {
                v[1] += 12;
                if (v.size() >= 5)
                    v[3] += 12;
            }
            else if (v.size() >= 3 && spreadKind == Spread::drop2)
                v[v.size() - 2] -= 12;
            std::sort (v.begin(), v.end());
            return v;
        };

        if (c.inversion >= 1)
            chord = spread (invert (chord, std::min (c.inversion, static_cast<int> (chord.size()) - 1)));
        else if (c.inversion < 0 && previous != nullptr && ! previous->empty())
        {
            std::vector<int> prev = *previous;
            std::sort (prev.begin(), prev.end());
            // A slash bass in the previous chord is not a voice to lead from.
            std::vector<int> best = chord;
            int bestCost = 1 << 30;
            for (int inv = 0; inv < static_cast<int> (chord.size()); ++inv)
                for (int shift = -24; shift <= 24; shift += 12)
                {
                    auto candidate = spread (invert (chord, inv));
                    for (auto& k : candidate) k += shift;
                    if (candidate.front() < 0 || candidate.back() > 127)
                        continue;
                    const auto cst = cost (candidate, prev);
                    if (cst < bestCost)
                    {
                        bestCost = cst;
                        best = candidate;
                    }
                }
            chord = best;
        }
        else
            chord = spread (chord);
        chord = fit (chord);

        if (c.bass >= 0 && c.bass < 12 && ! chord.empty())
        {
            // The slash bass goes below the chord, within an octave of its lowest note.
            auto b = chord.front() - pc (chord.front() - c.bass);
            if (b == chord.front()) b -= 12;
            if (b >= 0)
                chord.insert (chord.begin(), b);
        }
        return chord;
    }

    std::string chordName (const ChordSymbol& c, scale::SongKey key)
    {
        const auto root = rootOf (c, key);
        const auto letter = rootLetter (c, key);
        auto name = spellOn (root, letter);
        const auto p = partsOf (c, key);
        const auto n = notesOf (c);
        const bool has7 = p.seventh >= 0;
        static constexpr const char* tops[] { "7", "9", "11", "13" };
        const std::string top = has7 ? tops[std::clamp (n - 4, 0, 3)] : "";
        const bool sus = p.sus2 || p.sus4;
        // With a suspension the chord is named as if its third were major.
        const auto third = sus ? 4 : p.third;
        const bool minor3 = third == 3;
        std::string q;
        bool fifthNamed = false;

        if (minor3 && p.fifth == 6 && has7 && p.seventh == 9)
        {
            q = n > 4 ? "dim" + top : "dim7";
            fifthNamed = true;
        }
        else if (minor3 && p.fifth == 6 && has7 && p.seventh == 10)
        {
            q = "m" + top + "b5";
            fifthNamed = true;
        }
        else if (minor3 && p.fifth == 6 && ! has7)
        {
            q = "dim";
            fifthNamed = true;
        }
        else if (third == 4 && p.fifth == 8 && ! has7)
        {
            q = "aug";
            fifthNamed = true;
        }
        else
        {
            if (minor3) q = "m";
            if (has7)
            {
                if (p.seventh == 11)
                    q += minor3 ? "(maj" + top + ")" : "maj" + top;
                else
                    q += top;
            }
        }
        if (p.add6 && ! has7)
            q += p.add9 ? "6/9" : "6";
        else if (p.add6)
            q += "add13";
        if (! fifthNamed)
        {
            if (p.fifth == 6) q += "b5";
            else if (p.fifth == 8) q += has7 || minor3 ? "#5" : "aug";
        }
        if (p.ninth == 13) q += "b9";
        if (p.ninth == 15) q += "#9";
        if (p.eleventh == 18) q += "#11";
        if (p.thirteenth == 20) q += "b13";
        if (p.sus2 && p.sus4) q += "sus2sus4";
        else if (p.sus2) q += "sus2";
        else if (p.sus4) q += "sus4";
        if (p.add9 && ! (p.add6 && ! has7)) q += "add9";
        if (p.add11) q += "add11";
        if (p.third < 0 && ! sus)
        {
            if (! has7 && p.fifth == 7 && ! p.add6 && ! p.add9 && ! p.add11 && q.empty())
                q = "5";
            else
                q += "(no3)";
        }
        if (p.fifth < 0) q += "(no5)";
        name += q;

        if (c.bass >= 0 && c.bass < 12 && c.bass != root)
        {
            // A chord tone is spelled from the root's letter by its place in the chord; another note by the key.
            int bassLetter = -1;
            const auto rel = pc (c.bass - root);
            const auto is = [rel] (int v) { return v >= 0 && pc (v) == rel; };
            if (is (p.third))                         bassLetter = letter + (p.third == 2 ? 1 : p.third == 5 ? 3 : 2);
            else if (is (p.fifth))                    bassLetter = letter + 4;
            else if (is (p.seventh))                  bassLetter = letter + 6;
            else if (is (p.ninth) || (p.add9 && rel == 2))    bassLetter = letter + 1;
            else if (is (p.eleventh) || (p.add11 && rel == 5)) bassLetter = letter + 3;
            else if (is (p.thirteenth) || (p.add6 && rel == 9)) bassLetter = letter + 5;
            if (bassLetter < 0)
            {
                const auto degree = scale::degreeOf (60 + c.bass, key);
                bassLetter = degree >= 0 ? tonicLetter (key) + degree : -1;
            }
            name += "/" + (bassLetter >= 0 ? spellOn (c.bass, bassLetter) : scale::pitchClassName (c.bass, key));
        }
        return name;
    }

    Numeral numeral (const ChordSymbol& c, scale::SongKey key)
    {
        static constexpr const char* upper[] { "I", "II", "III", "IV", "V", "VI", "VII" };
        static constexpr const char* lower[] { "i", "ii", "iii", "iv", "v", "vi", "vii" };
        Numeral out;
        const auto p = partsOf (c, key);
        const auto n = notesOf (c);
        const bool sus = p.sus2 || p.sus4;
        const bool minor3 = ! sus && p.third == 3;
        const bool dim = minor3 && p.fifth == 6;
        const bool aug = ! minor3 && p.third == 4 && p.fifth == 8;
        const auto d = isSecondary (c) ? 4 : degreeOf (c);

        std::string accidental;
        if (! isSecondary (c))
        {
            const auto own = scaleOf (key, Borrow::none);
            auto diff = pc (rootOf (c, key) - (key.tonic + own[static_cast<size_t> (d)]));
            if (diff > 6) diff -= 12;
            if (diff < 0) accidental = std::string (static_cast<size_t> (-diff), 'b');
            if (diff > 0) accidental = std::string (static_cast<size_t> (diff), '#');
        }
        out.base = accidental + (minor3 ? lower[d] : upper[d]);
        if (dim)
            out.base += (p.seventh == 10) ? "\xC3\xB8" : "\xC2\xB0";   // ø half-diminished, ° diminished
        else if (aug)
            out.base += "+";

        // Figures: the inversion when one was chosen, or the slash bass's position.
        int inv = std::max (0, c.inversion);
        if (c.bass >= 0 && c.inversion < 1)
        {
            const auto root = rootOf (c, key);
            const auto rel = pc (c.bass - root);
            if (rel == pc (p.third)) inv = 1;
            else if (rel == pc (p.fifth)) inv = 2;
            else if (p.seventh >= 0 && rel == pc (p.seventh)) inv = 3;
        }
        out.figure = figureFor (n, std::min (inv, n <= 3 ? 2 : 3));
        if (n >= 4 && p.seventh == 11 && ! minor3 && out.figure == "7")
            out.figure = "maj7";

        std::string extra;
        if (p.sus2 && p.sus4) extra = "sus2sus4";
        else if (p.sus2) extra = "sus2";
        else if (p.sus4) extra = "sus4";
        const auto add = [&extra] (const char* t) { if (! extra.empty()) extra += " "; extra += t; };
        if (p.add6) add ("add6");
        if (p.add9) add ("add9");
        if (p.add11) add ("add11");
        if (c.shape & flat5 && ! dim) add ("b5");
        if (c.shape & sharp5 && ! aug) add ("#5");
        if (c.shape & flat9) add ("b9");
        if (c.shape & sharp9) add ("#9");
        if (c.shape & sharp11) add ("#11");
        if (c.shape & flat13) add ("b13");
        if (c.shape & no3 && ! sus) add ("no3");
        if (c.shape & no5) add ("no5");
        out.extra = extra;

        if (isSecondary (c))
        {
            const auto target = diatonic (c.secondaryOf, 3);
            out.target = "/" + numeral (target, key).base;
        }
        return out;
    }

    bool inKey (const ChordSymbol& c, scale::SongKey key)
    {
        for (const auto v : pitchClasses (c, key))
            if (! scale::inKey (60 + v, key))
                return false;
        return true;
    }

    std::uint32_t degreeColour (int degree) noexcept
    {
        // Our own degree palette (ADR-0070), deliberately not in spectrum order: warm gold for
        // home, then colours that alternate warm and cool so neighbouring degrees never look alike.
        static constexpr std::uint32_t colours[] {
            0xffe7b54bu,   // I    gold
            0xff6fb3e8u,   // ii   sky
            0xff93c47du,   // iii  sage
            0xffee8a6cu,   // IV   coral
            0xffa894f0u,   // V    lavender
            0xff4fc1b0u,   // vi   teal
            0xffe58ab4u    // vii  rose
        };
        return colours[((degree % 7) + 7) % 7];
    }

    std::uint32_t chordColour (const ChordSymbol& c) noexcept
    {
        return degreeColour (isSecondary (c) ? c.secondaryOf : c.degree);
    }

    ChordSymbol diatonic (int degree, int notes)
    {
        ChordSymbol c;
        c.degree = ((degree % 7) + 7) % 7;
        c.notes = std::clamp (notes, 3, 7);
        return c;
    }

    ChordSymbol borrowed (int degree, Borrow b, int notes)
    {
        auto c = diatonic (degree, notes);
        c.borrow = static_cast<int> (b);
        return c;
    }

    std::optional<ChordSymbol> parseChord (std::string_view text, scale::SongKey key)
    {
        const auto typed = readTyped (text);
        if (! typed)
            return std::nullopt;

        ChordSymbol want;
        want.quality = static_cast<int> (typed->quality);
        want.notes = typed->notes;
        want.shape = typed->shape;
        want.bass = typed->bass == typed->root ? -1 : typed->bass;

        // The intervals the typed chord has, placed on its own root (a chord on degree 0 of C major
        // with an explicit quality has exactly those intervals).
        ChordSymbol probe = want;
        const auto wanted = sortedIntervals (probe, scale::SongKey {});

        const auto tryScale = [&] (Borrow b) -> std::optional<ChordSymbol>
        {
            const auto s = scaleOf (key, b);
            for (int d = 0; d < 7; ++d)
            {
                if (pc (key.tonic + s[static_cast<size_t> (d)]) != typed->root)
                    continue;
                auto c = want;
                c.degree = d;
                c.borrow = static_cast<int> (b);
                c.quality = static_cast<int> (Quality::scale);
                if (sortedIntervals (c, key) == wanted)
                    return c;
                return std::nullopt;
            }
            return std::nullopt;
        };

        if (auto c = tryScale (Borrow::none)) return c;
        // The key's own degree with another quality (e.g. D major in C major): explicit quality.
        {
            const auto s = scaleOf (key, Borrow::none);
            for (int d = 0; d < 7; ++d)
                if (pc (key.tonic + s[static_cast<size_t> (d)]) == typed->root)
                {
                    // A dominant-shaped chord on a degree that is a fifth above another degree reads
                    // better as a secondary dominant (D7 in C is V7/V).
                    const bool dominantShape = typed->quality == Quality::dominant
                                            || (typed->quality == Quality::major && typed->notes == 3);
                    if (dominantShape)
                        for (int target = 1; target <= 6; ++target)
                            if (pc (key.tonic + s[static_cast<size_t> (target)] + 7) == typed->root)
                            {
                                auto c = want;
                                c.secondaryOf = target;
                                c.quality = static_cast<int> (Quality::scale);
                                c.degree = d;
                                if (sortedIntervals (c, key) == wanted)
                                    return c;
                            }
                    for (const auto b : { Borrow::parallel, Borrow::mixolydian, Borrow::dorian, Borrow::lydian, Borrow::phrygian })
                        if (auto c = tryScale (b)) return c;
                    auto c = want;
                    c.degree = d;
                    return c;
                }
        }
        for (const auto b : { Borrow::parallel, Borrow::mixolydian, Borrow::dorian, Borrow::lydian, Borrow::phrygian })
            if (auto c = tryScale (b)) return c;

        // Secondary dominant on a root outside the key (E7 in C is V7/vi).
        {
            const auto s = scaleOf (key, Borrow::none);
            for (int target = 1; target <= 6; ++target)
                if (pc (key.tonic + s[static_cast<size_t> (target)] + 7) == typed->root)
                {
                    auto c = want;
                    c.secondaryOf = target;
                    c.quality = static_cast<int> (Quality::scale);
                    if (sortedIntervals (c, key) == wanted)
                        return c;
                    break;
                }
        }
        // A borrowed root with its own quality (e.g. Ab7 in C: bVI with a dominant seventh).
        for (const auto b : { Borrow::parallel, Borrow::mixolydian, Borrow::dorian, Borrow::lydian, Borrow::phrygian })
        {
            const auto s = scaleOf (key, b);
            for (int d = 0; d < 7; ++d)
                if (pc (key.tonic + s[static_cast<size_t> (d)]) == typed->root)
                {
                    auto c = want;
                    c.degree = d;
                    c.borrow = static_cast<int> (b);
                    return c;
                }
        }
        // Anything else: a lowered degree (flats read better than sharps in most keys).
        const auto s = scaleOf (key, Borrow::none);
        for (int d = 0; d < 7; ++d)
            if (pc (key.tonic + s[static_cast<size_t> (d)] - 1) == typed->root)
            {
                auto c = want;
                c.degree = d;
                c.shift = -1;
                return c;
            }
        return std::nullopt;   // unreachable: every pitch class is in or next to a scale
    }

    // ----- The chord lane -----------------------------------------------------------------

    scale::SongKey laneKey (const Project& p)
    {
        return scale::songKeyOf (p).value_or (scale::SongKey {});
    }

    // ----- Key changes (ADR-0074) ----------------------------------------------------------

    namespace
    {
        constexpr double keyBeatTolerance = 1.0e-3;

        std::optional<scale::SongKey> changeKey (const KeyChange& k)
        {
            return scale::parseSongKey (k.key);
        }

        void sortKeyChanges (Project& p)
        {
            std::stable_sort (p.keyChanges.begin(), p.keyChanges.end(),
                              [] (const KeyChange& a, const KeyChange& b) { return a.beat < b.beat; });
        }

        /** Rewrites the chords in [from, to) so they sound the same after the key there moves
            from `oldKey` to `newKey`. */
        void respellRange (Project& p, double from, double to, scale::SongKey oldKey, scale::SongKey newKey)
        {
            if (oldKey == newKey)
                return;
            for (auto& c : p.chords)
                if (c.beat >= from - keyBeatTolerance && c.beat < to - keyBeatTolerance)
                    c = respell (c, oldKey, newKey);
        }
    }

    scale::SongKey keyAt (const Project& p, double beat)
    {
        auto key = laneKey (p);
        for (const auto& k : p.keyChanges)
        {
            if (k.beat > beat + keyBeatTolerance)
                break;
            if (const auto parsed = changeKey (k))
                key = *parsed;
        }
        return key;
    }

    const KeyChange* keyChangeAt (const Project& p, double beat)
    {
        for (const auto& k : p.keyChanges)
            if (std::abs (k.beat - beat) <= keyBeatTolerance)
                return &k;
        return nullptr;
    }

    double keyRangeEnd (const Project& p, double beat)
    {
        for (const auto& k : p.keyChanges)
            if (k.beat > beat + keyBeatTolerance)
                return k.beat;
        return std::numeric_limits<double>::infinity();
    }

    ChordSymbol respell (const ChordSymbol& c, scale::SongKey from, scale::SongKey to)
    {
        if (from == to)
            return c;
        const auto wanted = pitchClasses (c, from);
        if (auto parsed = parseChord (chordName (c, from), to))
        {
            parsed->id = c.id;
            parsed->beat = c.beat;
            parsed->lengthBeats = c.lengthBeats;
            parsed->inversion = c.inversion;
            parsed->voicing = c.voicing;
            parsed->bass = c.bass;
            if (pitchClasses (*parsed, to) == wanted && rootOf (*parsed, to) == rootOf (c, from))
                return *parsed;
        }
        // Fallback (never expected): the same chord structure on a shifted root in the new key.
        auto out = c;
        out.secondaryOf = -1;
        const auto root = rootOf (c, from);
        const auto s = scaleOf (to, static_cast<Borrow> (c.borrow));
        int best = 0, bestShift = 99;
        for (int d = 0; d < 7; ++d)
        {
            auto diff = pc (root - (to.tonic + s[static_cast<size_t> (d)]));
            if (diff > 6) diff -= 12;
            if (std::abs (diff) < std::abs (bestShift)) { best = d; bestShift = diff; }
        }
        out.degree = best;
        out.shift = bestShift;
        return out;
    }

    bool setKeyFrom (Project& p, double beat, scale::SongKey key, KeepMode keep)
    {
        if (! std::isfinite (beat))
            return false;
        key.tonic = pc (key.tonic);
        if (beat <= keyBeatTolerance)
        {
            const auto old = laneKey (p);
            const auto hadKey = scale::songKeyOf (p).has_value();
            if (old == key && hadKey)
                return false;
            if (keep == KeepMode::sound)
                respellRange (p, 0.0, keyRangeEnd (p, 0.0), old, key);
            p.info[SongField::key] = scale::songKeyText (key);
            // A first change that now repeats the song key does nothing: drop it.
            if (! p.keyChanges.empty())
                if (const auto first = changeKey (p.keyChanges.front()); first && *first == key)
                    p.keyChanges.erase (p.keyChanges.begin());
            return true;
        }

        const auto old = keyAt (p, beat);
        const auto end = keyRangeEnd (p, beat);
        const auto* existing = keyChangeAt (p, beat);
        const auto before = keyAt (p, beat - 2.0 * keyBeatTolerance);
        if (old == key)
            return false;
        if (existing == nullptr && p.keyChanges.size() >= Project::maxKeyChanges)
            return false;
        if (keep == KeepMode::sound)
            respellRange (p, beat, end, old, key);
        if (existing != nullptr)
        {
            const auto id = existing->id;
            if (before == key)
            {
                p.keyChanges.erase (std::remove_if (p.keyChanges.begin(), p.keyChanges.end(),
                                                    [id] (const KeyChange& k) { return k.id == id; }),
                                    p.keyChanges.end());
            }
            else
            {
                for (auto& k : p.keyChanges)
                    if (k.id == id) k.key = scale::songKeyText (key);
            }
        }
        else if (before != key)
        {
            p.keyChanges.push_back ({ p.newId(), beat, scale::songKeyText (key) });
            sortKeyChanges (p);
        }
        // The change after this one may now repeat this key: it is no longer a change.
        for (size_t i = 0; i + 1 < p.keyChanges.size(); ++i)
        {
            const auto a = changeKey (p.keyChanges[i]);
            const auto b = changeKey (p.keyChanges[i + 1]);
            if (a && b && *a == *b)
            {
                p.keyChanges.erase (p.keyChanges.begin() + static_cast<std::ptrdiff_t> (i + 1));
                break;
            }
        }
        return true;
    }

    bool removeKeyChange (Project& p, Id id, KeepMode keep)
    {
        const auto it = std::find_if (p.keyChanges.begin(), p.keyChanges.end(), [id] (const KeyChange& k) { return k.id == id; });
        if (it == p.keyChanges.end())
            return false;
        const auto beat = it->beat;
        const auto old = keyAt (p, beat);
        const auto end = keyRangeEnd (p, beat);
        p.keyChanges.erase (it);
        if (keep == KeepMode::sound)
            respellRange (p, beat, end, old, keyAt (p, beat));
        return true;
    }

    Id placeChord (Project& p, ChordSymbol c, double beat, double lengthBeats)
    {
        if (! std::isfinite (beat) || ! std::isfinite (lengthBeats))
            return invalidId;
        beat = std::clamp (beat, 0.0, 1.0e6);
        lengthBeats = std::clamp (lengthBeats, minLength, 1.0e4);
        clearSpan (p, beat, beat + lengthBeats, invalidId);
        if (p.chords.size() >= Project::maxChords)
            return invalidId;
        c.id = p.newId();
        c.beat = beat;
        c.lengthBeats = lengthBeats;
        p.chords.push_back (c);
        sortLane (p);
        return c.id;
    }

    Id appendChord (Project& p, ChordSymbol c, double lengthBeats)
    {
        return placeChord (p, c, laneEnd (p), lengthBeats);
    }

    ChordSymbol* findChord (Project& p, Id id)
    {
        for (auto& c : p.chords)
            if (c.id == id) return &c;
        return nullptr;
    }

    const ChordSymbol* findChord (const Project& p, Id id)
    {
        for (const auto& c : p.chords)
            if (c.id == id) return &c;
        return nullptr;
    }

    const ChordSymbol* chordAt (const Project& p, double beat)
    {
        for (const auto& c : p.chords)
            if (beat >= c.beat - 1.0e-9 && beat < c.beat + c.lengthBeats - 1.0e-9)
                return &c;
        return nullptr;
    }

    const ChordSymbol* chordBefore (const Project& p, double beat)
    {
        const ChordSymbol* best = nullptr;
        for (const auto& c : p.chords)
            if (c.beat + c.lengthBeats <= beat + 1.0e-9)
                best = &c;
        return best;
    }

    bool removeChord (Project& p, Id id)
    {
        const auto before = p.chords.size();
        p.chords.erase (std::remove_if (p.chords.begin(), p.chords.end(), [id] (const ChordSymbol& c) { return c.id == id; }), p.chords.end());
        return p.chords.size() != before;
    }

    bool setChordTime (Project& p, Id id, double beat, double lengthBeats)
    {
        auto* c = findChord (p, id);
        if (c == nullptr || ! std::isfinite (beat) || ! std::isfinite (lengthBeats))
            return false;
        beat = std::clamp (beat, 0.0, 1.0e6);
        lengthBeats = std::clamp (lengthBeats, minLength, 1.0e4);
        c->beat = beat;
        c->lengthBeats = lengthBeats;
        clearSpan (p, beat, beat + lengthBeats, id);
        sortLane (p);
        return true;
    }

    Id splitChord (Project& p, Id id, double beat)
    {
        auto* c = findChord (p, id);
        if (c == nullptr || beat <= c->beat + minLength * 0.5 || beat >= c->beat + c->lengthBeats - minLength * 0.5)
            return invalidId;
        if (p.chords.size() >= Project::maxChords)
            return invalidId;
        auto right = *c;
        right.id = p.newId();
        right.beat = beat;
        right.lengthBeats = c->beat + c->lengthBeats - beat;
        c->lengthBeats = beat - c->beat;
        p.chords.push_back (right);
        sortLane (p);
        return right.id;
    }

    double laneEnd (const Project& p)
    {
        double end = 0.0;
        for (const auto& c : p.chords)
            end = std::max (end, c.beat + c.lengthBeats);
        return end;
    }

    // ----- Parts ------------------------------------------------------------------------------

    std::vector<Note> partNotes (const Project& p, PartStyle style, const std::function<Id()>& newId)
    {
        std::vector<Note> out;
        std::vector<int> previous;
        double lastEnd = -1.0;
        for (const auto& c : p.chords)
        {
            const auto key = keyAt (p, c.beat);
            if (style == PartStyle::bassRoots)
            {
                const auto bassPc = c.bass >= 0 ? c.bass : rootOf (c, key);
                const auto k = 36 + pc (bassPc - 0);   // C2..B2
                out.push_back (makeNote (newId(), c.beat, c.lengthBeats, k > 43 ? k - 12 : k, 0.85f));
                continue;
            }
            // A gap of more than a bar starts the voice leading afresh.
            const auto lead = ! previous.empty() && c.beat - lastEnd < p.beatsPerBar() + 1.0e-9;
            auto chordOnly = c;
            chordOnly.bass = -1;
            auto keys = voice (chordOnly, key, 60, lead ? &previous : nullptr);
            previous = keys;
            if (c.bass >= 0 && ! keys.empty())
            {
                auto b = keys.front() - pc (keys.front() - c.bass);
                if (b == keys.front()) b -= 12;
                if (b >= 0) keys.insert (keys.begin(), b);
            }
            for (const auto k : keys)
                out.push_back (makeNote (newId(), c.beat, c.lengthBeats, k, 0.75f));
            lastEnd = c.beat + c.lengthBeats;
        }
        return out;
    }

    std::uint64_t notesSignature (const std::vector<Note>& notes)
    {
        // Sum of per-note hashes, so the order of the list does not matter.
        std::uint64_t sum = 0x9e3779b97f4a7c15ull ^ notes.size();
        for (const auto& n : notes)
        {
            std::uint64_t h = 1469598103934665603ull;
            const auto mix = [&h] (std::int64_t v)
            {
                for (int i = 0; i < 8; ++i)
                {
                    h ^= static_cast<std::uint64_t> ((v >> (i * 8)) & 0xff);
                    h *= 1099511628211ull;
                }
            };
            mix (std::llround (n.startBeat * 960.0));
            mix (std::llround (n.lengthBeats * 960.0));
            mix (n.key);
            mix (std::lround (n.velocity * 127.0f));
            mix (n.muted ? 1 : 0);
            sum += h;
        }
        return sum;
    }

    namespace
    {
        void fillPattern (Project& p, ChordPart& part)
        {
            auto* pattern = p.findPattern (part.pattern);
            if (pattern == nullptr)
                return;
            auto notes = partNotes (p, styleOf (part.style), [&p] { return p.newId(); });
            part.signature = notesSignature (notes);
            const auto bar = p.beatsPerBar();
            const auto end = std::max (bar, std::ceil (laneEnd (p) / bar - 1.0e-9) * bar);
            const auto oldLength = pattern->lengthBeats();
            pattern->lengthSteps = std::clamp (static_cast<int> (std::lround (end / beatsPerStep)), 1, maxPatternSteps);
            pattern->notes[part.instrument] = std::move (notes);
            // Clips that showed the whole pattern keep showing it.
            for (auto& t : p.tracks)
                for (auto& clip : t.clips)
                    if (clip.kind == ClipKind::pattern && clip.patternId == part.pattern
                        && std::abs (clip.patternOffsetBeats) < 1.0e-9 && std::abs (clip.lengthBeats - oldLength) < 1.0e-6)
                        clip.lengthBeats = pattern->lengthBeats();
        }
    }

    Id writePart (Project& p, Id instrument, PartStyle style)
    {
        if (p.findInstrument (instrument) == nullptr || p.chords.empty())
            return invalidId;
        for (auto& part : p.chordParts)
            if (part.instrument == instrument && part.style == static_cast<int> (style) && p.findPattern (part.pattern) != nullptr)
            {
                fillPattern (p, part);
                return part.pattern;
            }
        const auto track = routing::addInstrumentTrack (p, instrument, 0.0);
        if (track == invalidId)
            return invalidId;
        Id patternId = invalidId;
        for (const auto& clip : p.findTrack (track)->clips)
            patternId = clip.patternId;
        if (auto* pattern = p.findPattern (patternId))
            pattern->name = p.findInstrument (instrument)->name + (style == PartStyle::bassRoots ? " (chord bass)" : " (chords)");
        ChordPart part;
        part.pattern = patternId;
        part.instrument = instrument;
        part.style = static_cast<int> (style);
        p.chordParts.push_back (part);
        fillPattern (p, p.chordParts.back());
        return patternId;
    }

    PartUpdate updateParts (Project& p, bool force)
    {
        PartUpdate result;
        p.chordParts.erase (std::remove_if (p.chordParts.begin(), p.chordParts.end(),
                                            [&p] (const ChordPart& part)
                                            { return p.findPattern (part.pattern) == nullptr || p.findInstrument (part.instrument) == nullptr; }),
                            p.chordParts.end());
        for (auto& part : p.chordParts)
        {
            const auto* pattern = p.findPattern (part.pattern);
            const auto it = pattern->notes.find (part.instrument);
            const auto current = it != pattern->notes.end() ? notesSignature (it->second) : notesSignature ({});
            if (current != part.signature && ! force)
            {
                result.editedByHand.push_back (part.pattern);
                continue;
            }
            fillPattern (p, part);
            ++result.rewritten;
        }
        return result;
    }
}
