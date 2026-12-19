#include <ms/model/Lyrics.h>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ms::model::lyrics
{
    namespace
    {
        void sortLane (Project& p)
        {
            std::stable_sort (p.lyrics.begin(), p.lyrics.end(), [] (const LyricLine& a, const LyricLine& b) { return a.beat < b.beat; });
        }

        /** Trims or removes lines overlapping [from, to), except `keep`. A line that holds the
            whole span keeps its left part. */
        void clearSpan (Project& p, double from, double to, Id keep)
        {
            std::vector<LyricLine> out;
            for (auto l : p.lyrics)
            {
                const auto end = l.beat + l.lengthBeats;
                if (l.id == keep || end <= from + 1.0e-9 || l.beat >= to - 1.0e-9)
                {
                    out.push_back (l);
                    continue;
                }
                if (l.beat < from - 1.0e-9)
                {
                    l.lengthBeats = from - l.beat;
                    if (l.lengthBeats >= minLength - 1.0e-9) out.push_back (l);
                }
                else if (end > to + 1.0e-9 && end - to >= minLength - 1.0e-9)
                {
                    l.lengthBeats = end - to;
                    l.beat = to;
                    out.push_back (l);
                }
            }
            p.lyrics = std::move (out);
        }

        bool isVowel (char c) noexcept
        {
            switch (std::tolower (static_cast<unsigned char> (c)))
            {
                case 'a': case 'e': case 'i': case 'o': case 'u': case 'y': return true;
                default: return false;
            }
        }

        int wordSyllables (std::string w)
        {
            std::string letters;
            for (const auto c : w)
                if (std::isalpha (static_cast<unsigned char> (c)))
                    letters += static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
            if (letters.empty())
                return 0;
            int count = 0;
            bool prevVowel = false;
            for (size_t i = 0; i < letters.size(); ++i)
            {
                const bool v = isVowel (letters[i]) && ! (letters[i] == 'y' && i == 0);
                if (v && ! prevVowel) ++count;
                prevVowel = v;
            }
            const auto n = letters.size();
            // Silent final e ("love", "time"), but "-le" after a consonant is its own syllable ("little").
            if (n > 2 && letters[n - 1] == 'e' && ! isVowel (letters[n - 2]))
            {
                const bool le = letters[n - 2] == 'l' && n > 3 && ! isVowel (letters[n - 3]);
                if (! le && count > 1) --count;
            }
            // "-es" and "-ed" endings are usually silent ("hopes", "loved"), except after t/d or s-like sounds.
            if (n > 3 && letters[n - 1] == 'd' && letters[n - 2] == 'e' && letters[n - 3] != 't' && letters[n - 3] != 'd' && count > 1)
                --count;
            return std::max (1, count);
        }
    }

    std::string cleanLine (std::string_view raw)
    {
        std::string s;
        s.reserve (raw.size());
        for (const auto c : raw)
            s += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
        const auto first = s.find_first_not_of (' ');
        if (first == std::string::npos)
            return {};
        s = s.substr (first, s.find_last_not_of (' ') - first + 1);
        if (s.size() > maxLineBytes)
        {
            auto cut = maxLineBytes;
            while (cut > 0 && (static_cast<unsigned char> (s[cut]) & 0xc0) == 0x80)
                --cut;   // never split a UTF-8 character
            s.resize (cut);
        }
        return s;
    }

    Id placeLine (Project& p, double beat, double lengthBeats, std::string text)
    {
        if (! std::isfinite (beat) || ! std::isfinite (lengthBeats))
            return invalidId;
        beat = std::clamp (beat, 0.0, 1.0e6);
        lengthBeats = std::clamp (lengthBeats, minLength, 1.0e4);
        clearSpan (p, beat, beat + lengthBeats, invalidId);
        if (p.lyrics.size() >= Project::maxLyricLines)
            return invalidId;
        LyricLine l;
        l.id = p.newId();
        l.beat = beat;
        l.lengthBeats = lengthBeats;
        l.text = cleanLine (text);
        p.lyrics.push_back (l);
        sortLane (p);
        return l.id;
    }

    LyricLine* findLine (Project& p, Id id)
    {
        for (auto& l : p.lyrics)
            if (l.id == id) return &l;
        return nullptr;
    }

    const LyricLine* findLine (const Project& p, Id id)
    {
        for (const auto& l : p.lyrics)
            if (l.id == id) return &l;
        return nullptr;
    }

    const LyricLine* lineAt (const Project& p, double beat)
    {
        for (const auto& l : p.lyrics)
            if (beat >= l.beat - 1.0e-9 && beat < l.beat + l.lengthBeats - 1.0e-9)
                return &l;
        return nullptr;
    }

    bool removeLine (Project& p, Id id)
    {
        const auto before = p.lyrics.size();
        p.lyrics.erase (std::remove_if (p.lyrics.begin(), p.lyrics.end(), [id] (const LyricLine& l) { return l.id == id; }), p.lyrics.end());
        return p.lyrics.size() != before;
    }

    bool setLineText (Project& p, Id id, std::string text)
    {
        auto* l = findLine (p, id);
        if (l == nullptr)
            return false;
        auto clean = cleanLine (text);
        if (clean == l->text)
            return false;
        l->text = std::move (clean);
        return true;
    }

    bool setLineTime (Project& p, Id id, double beat, double lengthBeats)
    {
        auto* l = findLine (p, id);
        if (l == nullptr || ! std::isfinite (beat) || ! std::isfinite (lengthBeats))
            return false;
        l->beat = std::clamp (beat, 0.0, 1.0e6);
        l->lengthBeats = std::clamp (lengthBeats, minLength, 1.0e4);
        const auto from = l->beat, to = l->beat + l->lengthBeats;
        clearSpan (p, from, to, id);
        sortLane (p);
        return true;
    }

    double freeBeatFrom (const Project& p, double beat)
    {
        for (int guard = 0; guard < 10000; ++guard)
        {
            const auto* l = lineAt (p, beat);
            if (l == nullptr)
                return beat;
            beat = l->beat + l->lengthBeats;
        }
        return beat;
    }

    int syllables (std::string_view text)
    {
        int total = 0;
        std::string word;
        for (const auto c : text)
        {
            if (std::isalpha (static_cast<unsigned char> (c)) || c == '\'')
                word += c;
            else
            {
                total += wordSyllables (word);
                word.clear();
            }
        }
        return total + wordSyllables (word);
    }

    int placeText (Project& p, std::string_view text, double beat, int barsPerLine)
    {
        const auto bar = p.beatsPerBar();
        const auto length = bar * std::clamp (barsPerLine, 1, 16);
        auto at = std::max (0.0, beat);
        int placed = 0;
        bool gapLeft = false;
        size_t start = 0;
        while (start <= text.size())
        {
            auto end = text.find ('\n', start);
            if (end == std::string_view::npos)
                end = text.size();
            const auto line = cleanLine (text.substr (start, end - start));
            const bool last = end >= text.size();
            if (line.empty())
            {
                if (! last && placed > 0 && ! gapLeft)
                {
                    at += bar;   // a blank line (or several) leaves one bar between sections
                    gapLeft = true;
                }
            }
            else
            {
                if (placeLine (p, at, length, line) == invalidId)
                    break;
                ++placed;
                at += length;
                gapLeft = false;
            }
            if (last)
                break;
            start = end + 1;
        }
        return placed;
    }

    std::string lyricsText (const Project& p)
    {
        std::string out;
        size_t marker = 0;
        for (const auto& l : p.lyrics)
        {
            // Headings for every marker at or before this line that has not been written yet.
            while (marker < p.markers.size() && p.markers[marker].beat <= l.beat + 1.0e-9)
            {
                if (! out.empty()) out += "\n";
                out += "[" + p.markers[marker].name + "]\n";
                ++marker;
            }
            out += l.text + "\n";
        }
        return out;
    }

    // ---------------------------------------------------------------- Lyrics sheet (ADR-0203)

    namespace
    {
        /** Length of the valid UTF-8 sequence at s[i], or 0 when it is not valid. */
        size_t utf8Length (std::string_view s, size_t i) noexcept
        {
            const auto c = static_cast<unsigned char> (s[i]);
            size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xe ? 3 : (c >> 3) == 0x1e ? 4 : 0;
            if (n == 0 || i + n > s.size())
                return 0;
            for (size_t k = 1; k < n; ++k)
                if ((static_cast<unsigned char> (s[i + k]) & 0xc0) != 0x80)
                    return 0;
            if (n == 2 && c < 0xc2) return 0;                                                   // overlong
            if (n == 3)
            {
                const auto c1 = static_cast<unsigned char> (s[i + 1]);
                if ((c == 0xe0 && c1 < 0xa0) || (c == 0xed && c1 >= 0xa0)) return 0;          // overlong, surrogate
            }
            if (n == 4)
            {
                const auto c1 = static_cast<unsigned char> (s[i + 1]);
                if ((c == 0xf0 && c1 < 0x90) || c > 0xf4 || (c == 0xf4 && c1 >= 0x90)) return 0;
            }
            return n;
        }

        std::string trimmed (std::string_view v)
        {
            const auto b = v.find_first_not_of (" \t");
            if (b == std::string_view::npos)
                return {};
            const auto e = v.find_last_not_of (" \t");
            return std::string (v.substr (b, e - b + 1));
        }
    }

    std::string cleanSheet (std::string_view in)
    {
        std::string out;
        out.reserve (std::min (in.size(), maxSheetBytes));
        for (size_t i = 0; i < in.size();)
        {
            const auto c = static_cast<unsigned char> (in[i]);
            std::string piece;
            size_t step = 1;
            if (c == '\r')
            {
                piece = "\n";
                if (i + 1 < in.size() && in[i + 1] == '\n')
                    step = 2;
            }
            else if (c == '\n' || c == '\t')
                piece = std::string (1, static_cast<char> (c));
            else if (c < 0x20 || c == 0x7f)
                piece.clear();   // other control characters are dropped
            else if (const auto n = utf8Length (in, i); n > 0)
            {
                piece = std::string (in.substr (i, n));
                step = n;
            }
            else
                piece = "\xef\xbf\xbd";   // U+FFFD for a broken byte
            if (out.size() + piece.size() > maxSheetBytes)
                break;
            out += piece;
            i += step;
        }
        return out;
    }

    bool setSheetText (Project& p, std::string_view text)
    {
        if (p.lyricsSheet.locked)
            return false;
        auto clean = cleanSheet (text);
        if (clean == p.lyricsSheet.text)
            return false;
        p.lyricsSheet.text = std::move (clean);
        return true;
    }

    bool setSheetLocked (Project& p, bool locked)
    {
        if (p.lyricsSheet.locked == locked)
            return false;
        p.lyricsSheet.locked = locked;
        return true;
    }

    std::string legacySheetPreview (const Project& p)
    {
        if (! p.lyricsSheet.text.empty())
            return {};
        return lyricsText (p);
    }

    std::string headingName (std::string_view line)
    {
        const auto t = trimmed (line);
        if (t.size() < 3 || t.front() != '[' || t.back() != ']')
            return {};
        return trimmed (std::string_view (t).substr (1, t.size() - 2));
    }

    PlacementPlan planPlacement (const Project& p, std::string_view sheet, double beat, int barsPerLine)
    {
        PlacementPlan plan;
        plan.barsPerLine = std::clamp (barsPerLine, 1, 16);
        const double bar = std::max (1.0, static_cast<double> (p.beatsPerBar()));
        const double lineLength = bar * plan.barsPerLine;
        double at = std::isfinite (beat) ? std::max (0.0, beat) : 0.0;
        plan.startBeat = at;
        std::vector<bool> markerUsed (p.markers.size(), false);

        size_t start = 0;
        int lineNo = 0;
        bool pendingGap = false;
        while (start <= sheet.size())
        {
            auto end = sheet.find ('\n', start);
            if (end == std::string_view::npos)
                end = sheet.size();
            const auto raw = sheet.substr (start, end - start);
            ++lineNo;
            const auto text = trimmed (raw);
            if (const auto heading = headingName (raw); ! heading.empty())
            {
                // The next marker of that name at or after the current position, in song order.
                bool matched = false;
                for (size_t m = 0; m < p.markers.size(); ++m)
                    if (! markerUsed[m] && p.markers[m].name == heading && p.markers[m].beat + 1.0e-9 >= at - (pendingGap ? bar : 0.0))
                    {
                        markerUsed[m] = true;
                        at = p.markers[m].beat;
                        matched = true;
                        break;
                    }
                (matched ? plan.matchedHeadings : plan.unmatchedHeadings).push_back (heading);
                pendingGap = false;   // the marker (or the heading) already separates the section
            }
            else if (text.empty())
            {
                if (! plan.lines.empty() && ! pendingGap)
                {
                    at += bar;   // a blank line leaves one bar free
                    pendingGap = true;
                }
            }
            else
            {
                if (text.size() > maxLineBytes)
                    plan.overlongLines.push_back (lineNo);
                plan.lines.push_back ({ at, lineLength, cleanLine (text) });
                at += lineLength;
                pendingGap = false;
            }
            if (end == sheet.size())
                break;
            start = end + 1;
        }
        plan.endBeat = at;
        plan.laneFull = plan.lines.size() > Project::maxLyricLines;

        for (const auto& existing : p.lyrics)
        {
            bool identical = false, overlaps = false;
            for (const auto& l : plan.lines)
            {
                if (std::abs (existing.beat - l.beat) < 1.0e-6 && std::abs (existing.lengthBeats - l.lengthBeats) < 1.0e-6
                    && existing.text == l.text)
                {
                    identical = true;
                    break;
                }
                if (existing.beat < l.beat + l.lengthBeats - 1.0e-9 && l.beat < existing.beat + existing.lengthBeats - 1.0e-9)
                    overlaps = true;
            }
            if (identical)
                ++plan.unchangedLines;
            else if (overlaps)
                ++plan.displacedLines;
        }
        return plan;
    }

    int applyPlacement (Project& p, const PlacementPlan& plan)
    {
        int placed = 0;
        for (const auto& l : plan.lines)
            if (placeLine (p, l.beat, l.lengthBeats, l.text) != invalidId)
                ++placed;
        return placed;
    }
}
