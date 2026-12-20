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

    bool SongInfo::empty() const noexcept
    {
        return std::all_of (values.begin(), values.end(), [] (const std::string& v) { return v.empty(); });
    }

    std::string songFieldProblem (SongField f, std::string_view value)
    {
        const auto& spec = songFieldSpec (f);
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
                    || (spec.kind == K::date && ! isIsoDate (v)));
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
        if (cleanSongText (info[SongField::title]).empty())
            return "Song title";
        if (releaseNeedsAlbumTitle (info) && cleanSongText (info[SongField::albumTitle]).empty())
            return "Album title";
        return {};
    }

    std::string albumTag (const SongInfo& info)
    {
        if (! albumTagMissing (info).empty())
            return {};
        const auto title = cleanSongText (info[SongField::title]);
        if (! releaseNeedsAlbumTitle (info))
            return title + " - Single";
        return cleanSongText (info[SongField::albumTitle]) + " - " + title;
    }
}
