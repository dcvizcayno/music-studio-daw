#include "ms/model/SongInfo.h"
#include "ms/model/Scales.h"

#include <algorithm>

namespace ms::model
{
    namespace
    {
        using K = SongFieldKind;
        using G = SongFieldGroup;

        constexpr std::array<SongFieldSpec, songFieldCount> specs { {
            { SongField::title,             "Song title",                         "title",             K::text,    G::song },
            { SongField::author,            "Author",                             "author",            K::text,    G::song },
            { SongField::released,          "Released",                           "released",          K::release, G::song },
            { SongField::songwriter,        "Songwriter / composer (legal name)", "songwriter",        K::person,  G::credits },
            { SongField::beat,              "Beat",                               "beat",              K::person,  G::credits },
            { SongField::lyrics,            "Lyrics",                             "lyrics",            K::person,  G::credits },
            { SongField::produced,          "Produced",                           "produced",          K::person,  G::credits },
            { SongField::mastered,          "Mastered",                           "mastered",          K::person,  G::credits },
            { SongField::mixed,             "Mixed",                              "mixed",             K::person,  G::credits },
            { SongField::vocal,             "Vocal",                              "vocal",             K::person,  G::performers },
            { SongField::backgroundVocals,  "Background vocals",                  "backgroundVocals",  K::person,  G::performers },
            { SongField::acousticGuitar,    "Acoustic guitar",                    "acousticGuitar",    K::person,  G::performers },
            { SongField::electricGuitar,    "Electric guitar",                    "electricGuitar",    K::person,  G::performers },
            { SongField::keyboard,          "Keyboard / piano",                   "keyboard",          K::person,  G::performers },
            { SongField::recordingEngineer, "Recording engineer",                 "recordingEngineer", K::person,  G::credits },
            { SongField::key,               "Key",                                "key",               K::key,     G::song },
            { SongField::dateRecorded,      "Date recorded",                      "dateRecorded",      K::date,    G::song },
            { SongField::stageName,         "Stage name",                         "stageName",         K::optional, G::song },
            { SongField::albumTitle,        "Album title",                        "albumTitle",        K::optional, G::song },
            { SongField::genre,             "Genre",                              "genre",             K::optional, G::song },
            { SongField::url,               "URL",                                "url",               K::optional, G::song },
            { SongField::trackNumber,       "Track number",                       "trackNumber",       K::optional, G::song },
            { SongField::discNumber,        "Disc number",                        "discNumber",        K::optional, G::song },
        } };

        // The table is indexed by the enum: keep them in the same order.
        constexpr bool tableMatchesEnum()
        {
            for (std::size_t i = 0; i < specs.size(); ++i)
                if (static_cast<std::size_t> (specs[i].field) != i)
                    return false;
            return true;
        }
        static_assert (tableMatchesEnum(), "songFields() must list SongField in enum order");

        bool isSpace (unsigned char c) noexcept { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

        bool contains (const std::vector<std::string>& list, std::string_view v)
        {
            return std::find (list.begin(), list.end(), v) != list.end();
        }
    }

    const std::array<SongFieldSpec, songFieldCount>& songFields() noexcept { return specs; }

    const SongFieldSpec& songFieldSpec (SongField f) noexcept { return specs[static_cast<std::size_t> (f)]; }

    const std::vector<std::string>& releaseTypes()
    {
        static const std::vector<std::string> types { "Single", "Album", "EP" };
        return types;
    }

    const std::vector<std::string>& songKeys()
    {
        // 12 major keys, 12 minor keys, then 12 keys of each other mode (ADR-0074).
        static const std::vector<std::string> keys = []
        {
            std::vector<std::string> out {
                "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B",
                "Cm", "C#m", "Dm", "Ebm", "Em", "Fm", "F#m", "Gm", "G#m", "Am", "Bbm", "Bm" };
            for (int m = 2; m < scale::modeCount; ++m)
                for (int t = 0; t < 12; ++t)
                    out.push_back (scale::songKeyText ({ t, static_cast<scale::Mode> (m) }));
            return out;
        }();
        return keys;
    }

    std::string cleanSongText (std::string_view in)
    {
        std::string out;
        out.reserve (std::min (in.size(), maxSongFieldBytes));
        bool pendingSpace = false;
        for (const char ch : in)
        {
            const auto c = static_cast<unsigned char> (ch);
            if (isSpace (c))
            {
                pendingSpace = ! out.empty();   // collapse runs, drop leading space
                continue;
            }
            if (c < 0x20 || c == 0x7f)
                continue;   // other control characters
            if (pendingSpace)
            {
                out.push_back (' ');
                pendingSpace = false;
            }
            out.push_back (ch);
        }

        if (out.size() > maxSongFieldBytes)
        {
            auto cut = maxSongFieldBytes;
            while (cut > 0 && (static_cast<unsigned char> (out[cut]) & 0xc0) == 0x80)
                --cut;   // back to the start of the character that would be split
            out.resize (cut);
            while (! out.empty() && out.back() == ' ')
                out.pop_back();
        }
        return out;
    }

    bool isIsoDate (std::string_view s) noexcept
    {
        if (s.size() != 10 || s[4] != '-' || s[7] != '-')
            return false;
        auto digits = [&s] (std::size_t from, std::size_t count, int& value)
        {
            value = 0;
            for (std::size_t i = from; i < from + count; ++i)
            {
                if (s[i] < '0' || s[i] > '9')
                    return false;
                value = value * 10 + (s[i] - '0');
            }
            return true;
        };
        int y = 0, m = 0, d = 0;
        if (! digits (0, 4, y) || ! digits (5, 2, m) || ! digits (8, 2, d))
            return false;
        if (y < 1000 || m < 1 || m > 12 || d < 1)
            return false;
        static constexpr int days[] { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
        const int last = m == 2 && leap ? 29 : days[m - 1];
        return d <= last;
    }

    std::pair<int, int> parseTrackOrDiscNumber (std::string_view s) noexcept
    {
        if (s.empty())
            return { 0, 0 };
        const auto slash = s.find ('/');
        auto parsePart = [] (std::string_view part) noexcept -> int
        {
            if (part.empty() || part.size() > 3)
                return 0;
            int value = 0;
            for (const char ch : part)
            {
                if (ch < '0' || ch > '9')
                    return 0;
                value = value * 10 + (ch - '0');
            }
            return (value >= 1 && value <= 999) ? value : 0;
        };
        if (slash == std::string_view::npos)
            return { parsePart (s), 0 };
        const int num = parsePart (s.substr (0, slash));
        const int tot = parsePart (s.substr (slash + 1));
        if (num == 0 || tot == 0 || num > tot)
            return { 0, 0 };
        return { num, tot };
    }

    bool isTrackOrDiscNumber (std::string_view s) noexcept
    {
        return parseTrackOrDiscNumber (s).first > 0;
    }

    std::string displayArtist (const SongInfo& info)
    {
        const auto stage = cleanSongText (info[SongField::stageName]);
        if (! stage.empty())
            return stage;
        return cleanSongText (info[SongField::author]);
    }

    std::string trackDiscAlbumId (const SongInfo& info)
    {
        const auto tr = cleanSongText (info[SongField::trackNumber]);
        const auto ds = cleanSongText (info[SongField::discNumber]);
        const bool okTr = ! tr.empty() && isTrackOrDiscNumber (tr);
        const bool okDs = ! ds.empty() && isTrackOrDiscNumber (ds);
        if (okTr && okDs) return tr + " " + ds;
        if (okTr)         return tr;
        if (okDs)         return ds;
        return {};
    }

    bool SongInfo::empty() const noexcept
    {
        return std::all_of (values.begin(), values.end(), [] (const std::string& v) { return v.empty(); });
    }

    std::string songFieldProblem (SongField f, std::string_view value)
    {
        const auto& spec = songFieldSpec (f);
        if (f == SongField::trackNumber || f == SongField::discNumber)
        {
            const auto clean = cleanSongText (value);
            if (! clean.empty() && ! isTrackOrDiscNumber (clean))
                return f == SongField::trackNumber ? "Use N or N/M (e.g. 1/12)." : "Use N or N/M (e.g. 1/1).";
            return {};
        }
        if (spec.kind == K::optional)
            return {};   // blank is allowed; the album title rule needs the release, see songInfoProblems
        if (cleanSongText (value).empty())
            return spec.kind == K::person ? "Required. Type None if nobody did this." : "Required.";
        switch (spec.kind)
        {
            case K::release: return contains (releaseTypes(), value) ? std::string() : "Choose Single, Album or EP.";
            case K::key:     return contains (songKeys(), value) ? std::string() : "Choose a key.";
            case K::date:    return isIsoDate (value) ? std::string() : "Choose a real date.";
            case K::text:
            case K::person:
            case K::optional: break;
        }
        return {};
    }

    std::vector<SongField> songInfoProblems (const SongInfo& info)
    {
        std::vector<SongField> out;
        for (const auto& spec : specs)
        {
            if (spec.field == SongField::albumTitle)
            {
                if (releaseNeedsAlbumTitle (info) && cleanSongText (info[spec.field]).empty())
                    out.push_back (spec.field);
                continue;
            }
            if (! songFieldProblem (spec.field, info[spec.field]).empty())
                out.push_back (spec.field);
        }
        return out;
    }

    SongInfo sanitised (SongInfo info)
    {
        for (const auto& spec : specs)
        {
            auto& v = info[spec.field];
            v = cleanSongText (v);
            const bool invalidChoice = ! v.empty()
                && ((spec.kind == K::release && ! contains (releaseTypes(), v))
                    || (spec.kind == K::key && ! contains (songKeys(), v))
                    || (spec.kind == K::date && ! isIsoDate (v))
                    || ((spec.field == SongField::trackNumber || spec.field == SongField::discNumber) && ! isTrackOrDiscNumber (v)));
            if (invalidChoice)
                v.clear();
        }
        return info;
    }

    bool isNobody (std::string_view v)
    {
        std::string lower;
        for (const char c : v)
            if (! isSpace (static_cast<unsigned char> (c)))
                lower.push_back (static_cast<char> (c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c));
        return lower == "none" || lower == "n/a" || lower == "na" || lower == "-" || lower == "--";
    }

    int fillEmptyPeople (SongInfo& info, std::string_view name)
    {
        const auto clean = cleanSongText (name);
        if (clean.empty())
            return 0;
        int filled = 0;
        for (const auto& spec : specs)
            if (spec.kind == K::person && cleanSongText (info[spec.field]).empty())
            {
                info[spec.field] = clean;
                ++filled;
            }
        return filled;
    }

    std::string songCredits (const SongInfo& info)
    {
        std::string out;
        for (const auto& spec : specs)
        {
            if (spec.field == SongField::title || spec.field == SongField::author
                || spec.kind == K::optional)   // stage name and album title have their own tags
                continue;
            const auto v = cleanSongText (info[spec.field]);
            if (v.empty() || isNobody (v))
                continue;
            if (! out.empty())
                out += '\n';
            // The credits read as a list, so the long form label is shortened.
            out += spec.field == SongField::songwriter ? std::string ("Songwriter / composer") : std::string (spec.label);
            out += ": ";
            out += v;
        }
        return out;
    }

    bool releaseNeedsAlbumTitle (const SongInfo& info)
    {
        const auto r = cleanSongText (info[SongField::released]);
        return r == "Album" || r == "EP";
    }

    std::string albumTagMissing (const SongInfo& info)
    {
        const auto release = cleanSongText (info[SongField::released]);
        if (release.empty() || ! contains (releaseTypes(), release))
            return "Released";
        const auto album = cleanSongText (info[SongField::albumTitle]);
        if (releaseNeedsAlbumTitle (info))
            return album.empty() ? std::string ("Album title") : std::string();
        if (album.empty() && cleanSongText (info[SongField::title]).empty())
            return "Song title";
        return {};
    }

    std::string albumTag (const SongInfo& info)
    {
        if (! albumTagMissing (info).empty())
            return {};
        const auto album = cleanSongText (info[SongField::albumTitle]);
        if (! album.empty())
            return album;
        return cleanSongText (info[SongField::title]) + " - Single";
    }
}
