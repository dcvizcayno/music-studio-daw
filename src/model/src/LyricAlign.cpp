#include "ms/model/LyricAlign.h"
#include "ms/model/Lyrics.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>

namespace ms::model::lyricalign
{
    namespace
    {
        bool isVowel (char c) { c = static_cast<char> (std::tolower (static_cast<unsigned char> (c))); return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y'; }

        // Decodes one UTF-8 code point at i (advances i); bad bytes count as one.
        char32_t next (std::string_view s, size_t& i)
        {
            const auto c = static_cast<unsigned char> (s[i]);
            int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
            if (i + static_cast<size_t> (len) > s.size()) len = 1;
            char32_t cp = len == 1 ? c : len == 2 ? (c & 0x1f) : len == 3 ? (c & 0x0f) : (c & 0x07);
            for (int k = 1; k < len; ++k)
                cp = (cp << 6) | (static_cast<unsigned char> (s[i + static_cast<size_t> (k)]) & 0x3f);
            i += static_cast<size_t> (len);
            return cp;
        }

        bool isCjk (char32_t cp) noexcept
        {
            return (cp >= 0x3040 && cp <= 0x30ff) || (cp >= 0x3400 && cp <= 0x4dbf) || (cp >= 0x4e00 && cp <= 0x9fff)
                || (cp >= 0xac00 && cp <= 0xd7af) || (cp >= 0xf900 && cp <= 0xfaff);
        }

        // Splits a plain ASCII-letter word into syllable parts by vowel groups, then merges to
        // the lyrics::syllables count (silent e and friends). Punctuation stays on the ends.
        std::vector<std::string> splitWord (const std::string& word)
        {
            size_t a = 0, b = word.size();
            while (a < b && ! std::isalpha (static_cast<unsigned char> (word[a]))) ++a;
            while (b > a && ! std::isalpha (static_cast<unsigned char> (word[b - 1])) && word[b - 1] != '\'') --b;
            const auto core = word.substr (a, b - a);
            const bool plain = ! core.empty() && std::all_of (core.begin(), core.end(), [] (char c)
                { return std::isalpha (static_cast<unsigned char> (c)) || c == '\''; });
            if (! plain)
                return { word };
            const auto wanted = std::max (1, lyrics::syllables (core));
            // Vowel-group starts.
            std::vector<size_t> groups;
            for (size_t i = 0; i < core.size(); ++i)
                if (isVowel (core[i]) && ! (core[i] == 'y' && i == 0) && (i == 0 || ! isVowel (core[i - 1]) || (core[i - 1] == 'y' && i - 1 == 0)))
                    groups.push_back (i);
            std::vector<size_t> cuts;
            for (size_t gI = 1; gI < groups.size(); ++gI)
            {
                // End of the previous vowel group.
                size_t e = groups[gI - 1];
                while (e < core.size() && isVowel (core[e])) ++e;
                const auto consonants = groups[gI] - e;
                cuts.push_back (consonants <= 1 ? e : e + 1);   // "ba-by", "hap-py"
            }
            while (static_cast<int> (cuts.size()) + 1 > wanted && ! cuts.empty())
                cuts.pop_back();   // merge from the end ("ti-me" -> "time")
            std::vector<std::string> parts;
            size_t from = 0;
            for (const auto c : cuts)
            {
                parts.push_back (core.substr (from, c - from));
                from = c;
            }
            parts.push_back (core.substr (from));
            parts.front() = word.substr (0, a) + parts.front();
            parts.back() += word.substr (b);
            return parts;
        }

        void addWord (std::vector<Token>& out, const std::string& word, int line)
        {
            if (word.empty())
                return;
            if (word == "_")
            {
                out.push_back ({ "", false, true, line });
                return;
            }
            // Manual hyphens win: "hap-py" -> "hap" "py" (a trailing or leading hyphen is kept as text).
            std::vector<std::string> pieces;
            if (word.find ('-') != std::string::npos && word.front() != '-' && word.back() != '-')
            {
                size_t s = 0;
                for (size_t i = 0; i <= word.size(); ++i)
                    if (i == word.size() || word[i] == '-')
                    {
                        if (i > s) pieces.push_back (word.substr (s, i - s));
                        s = i + 1;
                    }
            }
            else
            {
                // CJK characters are syllables of their own; the rest by the English splitter.
                std::string run;
                size_t i = 0;
                while (i < word.size())
                {
                    const auto start = i;
                    const auto cp = next (word, i);
                    if (isCjk (cp))
                    {
                        if (! run.empty()) { for (auto& p : splitWord (run)) pieces.push_back (p); run.clear(); }
                        pieces.push_back (word.substr (start, i - start));
                    }
                    else
                        run += word.substr (start, i - start);
                }
                if (! run.empty())
                {
                    // Punctuation after a CJK run sticks to the previous syllable.
                    const bool punctOnly = std::none_of (run.begin(), run.end(), [] (char c) { return std::isalnum (static_cast<unsigned char> (c)) || (static_cast<unsigned char> (c) & 0x80); });
                    if (punctOnly && ! pieces.empty()) pieces.back() += run;
                    else for (auto& p : splitWord (run)) pieces.push_back (p);
                }
            }
            for (size_t k = 0; k < pieces.size(); ++k)
            {
                Token t;
                t.text = pieces[k];
                t.line = line;
                // Hyphen between parts of a Latin word; CJK syllables need none.
                size_t j = 0;
                const bool cjk = ! t.text.empty() && isCjk (next (t.text, j));
                t.hyphen = k + 1 < pieces.size() && ! cjk;
                out.push_back (std::move (t));
            }
        }
    }

    std::vector<Token> tokenize (std::string_view sheet, int fromLine)
    {
        std::vector<Token> out;
        int line = 0;
        size_t start = 0;
        while (start <= sheet.size())
        {
            auto end = sheet.find ('\n', start);
            if (end == std::string_view::npos) end = sheet.size();
            const auto text = std::string (sheet.substr (start, end - start));
            if (line >= fromLine && lyrics::headingName (text).empty())
            {
                std::string word;
                for (const auto c : text)
                {
                    if (c == ' ' || c == '\t' || c == '\r')
                    {
                        addWord (out, word, line);
                        word.clear();
                    }
                    else
                        word += c;
                }
                addWord (out, word, line);
            }
            ++line;
            if (end == sheet.size()) break;
            start = end + 1;
        }
        return out;
    }

    std::uint64_t hashSheet (std::string_view s) noexcept
    {
        std::uint64_t h = 1469598103934665603ull;
        for (const auto c : s)
        {
            h ^= static_cast<unsigned char> (c);
            h *= 1099511628211ull;
        }
        return h;
    }

    std::vector<Onset> onsets (const std::vector<Note>& notes, double fromBeat, double toBeat)
    {
        std::vector<const Note*> list;
        for (const auto& n : notes)
            if (! n.muted && ! n.slide && n.startBeat >= fromBeat - 1.0e-9 && n.startBeat < toBeat - 1.0e-9)
                list.push_back (&n);
        std::stable_sort (list.begin(), list.end(), [] (const Note* a, const Note* b)
        {
            if (std::abs (a->startBeat - b->startBeat) > 1.0e-6) return a->startBeat < b->startBeat;
            if (a->key != b->key) return a->key > b->key;   // highest first: the melody voice
            return a->id < b->id;
        });
        std::vector<Onset> out;
        for (size_t i = 0; i < list.size();)
        {
            size_t j = i + 1;
            while (j < list.size() && std::abs (list[j]->startBeat - list[i]->startBeat) <= 1.0e-6) ++j;
            out.push_back ({ list[i]->id, list[i]->startBeat, list[i]->key, j - i > 1 });
            i = j;
        }
        return out;
    }

    Plan plan (const Project& p, Id instrument, Id pattern, Id clip, int fromLine, double fromBeat, double toBeat)
    {
        Plan out;
        out.alignment.instrument = instrument;
        out.alignment.pattern = pattern;
        out.alignment.clip = clip;
        out.alignment.sheetHash = hashSheet (p.lyricsSheet.text);
        out.tokens = tokenize (p.lyricsSheet.text, fromLine);
        if (const auto* pat = p.findPattern (pattern))
            if (const auto it = pat->notes.find (instrument); it != pat->notes.end())
                out.onsets = onsets (it->second, fromBeat, toBeat);
        for (const auto& o : out.onsets)
            out.chordOnsets += o.chord ? 1 : 0;
        size_t t = 0;
        for (const auto& o : out.onsets)
        {
            if (t >= out.tokens.size())
            {
                ++out.surplusNotes;
                continue;
            }
            const auto& tok = out.tokens[t++];
            out.alignment.syllables.push_back ({ o.note, tok.text, tok.hyphen, tok.extend });
        }
        out.unassignedSyllables = static_cast<int> (out.tokens.size() - t);
        out.replacesExisting = std::any_of (p.lyricAlignments.begin(), p.lyricAlignments.end(), [&] (const LyricAlignment& a)
            { return a.instrument == instrument && a.pattern == pattern && a.clip == clip; });
        return out;
    }

    void apply (Project& p, const Plan& plan)
    {
        const auto& a = plan.alignment;
        auto& list = p.lyricAlignments;
        list.erase (std::remove_if (list.begin(), list.end(), [&] (const LyricAlignment& x)
            { return x.instrument == a.instrument && x.pattern == a.pattern && x.clip == a.clip; }), list.end());
        list.push_back (a);
    }

    std::map<Id, Shown> underlay (const Project& p, Id instrument, Id pattern, Id clip)
    {
        std::map<Id, Shown> out;
        const auto hash = hashSheet (p.lyricsSheet.text);
        auto fill = [&] (const LyricAlignment& a)
        {
            for (const auto& s : a.syllables)
                out[s.note] = { s.text, s.hyphen, s.extend, a.sheetHash != hash };
        };
        for (const auto& a : p.lyricAlignments)   // all occurrences first ...
            if (a.instrument == instrument && a.pattern == pattern && a.clip == invalidId)
                fill (a);
        if (clip != invalidId)
            for (const auto& a : p.lyricAlignments)   // ... then the clip's own wins
                if (a.instrument == instrument && a.pattern == pattern && a.clip == clip)
                    fill (a);
        return out;
    }

    int staleCount (const Project& p, const LyricAlignment& a)
    {
        if (a.sheetHash != hashSheet (p.lyricsSheet.text))
            return static_cast<int> (a.syllables.size());
        const auto* pat = p.findPattern (a.pattern);
        int stale = 0;
        for (const auto& s : a.syllables)
        {
            bool found = false;
            if (pat != nullptr)
                if (const auto it = pat->notes.find (a.instrument); it != pat->notes.end())
                    found = std::any_of (it->second.begin(), it->second.end(), [&s] (const Note& n) { return n.id == s.note; });
            stale += found ? 0 : 1;
        }
        return stale;
    }

    void remapClone (Project& p, Id from, Id to)
    {
        const auto* src = p.findPattern (from);
        const auto* dst = p.findPattern (to);
        if (src == nullptr || dst == nullptr)
            return;
        std::vector<LyricAlignment> added;
        for (const auto& a : p.lyricAlignments)
        {
            if (a.pattern != from)
                continue;
            const auto s = src->notes.find (a.instrument);
            const auto d = dst->notes.find (a.instrument);
            if (s == src->notes.end() || d == dst->notes.end() || s->second.size() != d->second.size())
                continue;
            std::map<Id, Id> map;
            for (size_t i = 0; i < s->second.size(); ++i)   // a clone keeps the order of notes
                map[s->second[i].id] = d->second[i].id;
            LyricAlignment copy = a;
            copy.pattern = to;
            copy.clip = invalidId;
            for (auto& syl : copy.syllables)
                if (const auto it = map.find (syl.note); it != map.end())
                    syl.note = it->second;
            added.push_back (std::move (copy));
        }
        for (auto& a : added)
            p.lyricAlignments.push_back (std::move (a));
    }

    std::vector<Placed> placedInPattern (const Project& p, Id pattern)
    {
        std::vector<Placed> out;
        const auto* pat = p.findPattern (pattern);
        if (pat == nullptr)
            return out;
        for (const auto& a : p.lyricAlignments)
        {
            if (a.pattern != pattern || a.clip != invalidId)
                continue;
            const auto it = pat->notes.find (a.instrument);
            if (it == pat->notes.end())
                continue;
            for (const auto& [id, shown] : underlay (p, a.instrument, pattern))
                for (const auto& n : it->second)
                    if (n.id == id)
                    {
                        out.push_back ({ n.startBeat, shown });
                        break;
                    }
        }
        std::stable_sort (out.begin(), out.end(), [] (const Placed& x, const Placed& y) { return x.beat < y.beat; });
        return out;
    }
}
