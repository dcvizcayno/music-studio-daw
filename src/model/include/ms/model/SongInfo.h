#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/** Song info (ADR-0058): the title, release type, key, recording date and the people who
    made the song. Stage name, genre and URL are optional. Older projects
    open with it empty and can be filled in later. Saved in the song file and written into
    exported audio as tags. Pure model code, no JUCE. */
namespace ms::model
{
    enum class SongField
    {
        title, author, released, songwriter, beat, lyrics, produced, mastered, mixed,
        vocal, backgroundVocals, acousticGuitar, electricGuitar, keyboard, recordingEngineer,
        key, dateRecorded,
        // Appended after the original 17 so saved indices never move (ADR-0202).
        stageName,   ///< optional; displayed as Artist and Album artist in players (falls back to Author)
        albumTitle,  ///< required for Album/EP, optional for Single; written verbatim as Album tag
        genre, url,
        trackNumber, ///< optional; N or N/M (e.g. "1/12") for track sequence & Album ID
        discNumber   ///< optional; N or N/M (e.g. "1/1") for multi-disc sequence & Album ID
    };

    inline constexpr std::size_t songFieldCount = 23;

    /** How a field is entered and checked. */
    enum class SongFieldKind
    {
        text,      ///< free text (title, author)
        person,    ///< a name; "Fill empty credits" and remembered defaults apply
        release,   ///< one of releaseTypes()
        key,       ///< one of songKeys()
        date,      ///< ISO 8601 calendar date, YYYY-MM-DD
        optional   ///< free text that may stay blank; never filled by "Fill empty credits" (ADR-0202)
    };

    /** Which group the form shows a field in. */
    enum class SongFieldGroup { song, credits, performers };

    struct SongFieldSpec
    {
        SongField field;
        const char* label;     ///< shown in the form and in the credits text
        const char* jsonKey;   ///< stable key in the song file; never rename
        SongFieldKind kind;
        SongFieldGroup group;
    };

    /** Every field, in the order the credits list them. The form groups them by `group`. */
    [[nodiscard]] const std::array<SongFieldSpec, songFieldCount>& songFields() noexcept;
    [[nodiscard]] const SongFieldSpec& songFieldSpec (SongField) noexcept;

    /** "Single", "Album", "EP". */
    [[nodiscard]] const std::vector<std::string>& releaseTypes();
    /** The 24 keys as musicians write them: "C", "Db" ... "B", then "Cm", "C#m" ... "Bm". */
    [[nodiscard]] const std::vector<std::string>& songKeys();

    /** Longest value kept, in bytes of UTF-8. */
    inline constexpr std::size_t maxSongFieldBytes = 200;

    /** Trims, turns tabs and line breaks into spaces, drops other control characters and
        cuts to maxSongFieldBytes without splitting a UTF-8 character. */
    [[nodiscard]] std::string cleanSongText (std::string_view);

    /** True for a real calendar date written YYYY-MM-DD (years 1000 to 9999). */
    [[nodiscard]] bool isIsoDate (std::string_view) noexcept;

    /** True for a track or disc number written N or N/M where 1 <= N <= 999 and N <= M <= 999. */
    [[nodiscard]] bool isTrackOrDiscNumber (std::string_view) noexcept;

    /** Splits a valid N or N/M value into { number, total } (total is 0 when omitted). */
    [[nodiscard]] std::pair<int, int> parseTrackOrDiscNumber (std::string_view) noexcept;

    struct SongInfo
    {
        std::array<std::string, songFieldCount> values;

        [[nodiscard]] std::string& operator[] (SongField f) noexcept { return values[static_cast<std::size_t> (f)]; }
        [[nodiscard]] const std::string& operator[] (SongField f) const noexcept { return values[static_cast<std::size_t> (f)]; }

        /** True when no field has a value (a song from before song info existed). */
        [[nodiscard]] bool empty() const noexcept;
        [[nodiscard]] bool operator== (const SongInfo&) const = default;
    };

    /** Why a value is not acceptable for its field, or an empty string when it is. */
    [[nodiscard]] std::string songFieldProblem (SongField, std::string_view value);

    /** Fields that are missing or invalid, in field order. Empty means the info is complete. */
    [[nodiscard]] std::vector<SongField> songInfoProblems (const SongInfo&);
    [[nodiscard]] inline bool isSongInfoComplete (const SongInfo& i) { return songInfoProblems (i).empty(); }

    /** Cleans every value and drops a release type, key or date that is not valid. */
    [[nodiscard]] SongInfo sanitised (SongInfo);

    /** True for a value that says nobody did this role: "None", "N/A", "-" (any case). */
    [[nodiscard]] bool isNobody (std::string_view);

    /** Sets every empty person field to `name`. Returns how many it filled. */
    int fillEmptyPeople (SongInfo&, std::string_view name);

    /** The credits as "Label: value" lines (filled fields after the title and author), the
        text used for comment tags. Roles marked as nobody (isNobody) are left out. Empty
        when there is nothing to list. */
    [[nodiscard]] std::string songCredits (const SongInfo&);

    // Release tags (ADR-0202) ------------------------------------------------------------------

    /** The artist name shown in music players: Stage name when set, otherwise Author. */
    [[nodiscard]] std::string displayArtist (const SongInfo&);

    /** Combined Track & Disc identifier for Album ID (e.g. "1/12 1/1"), empty when neither is set. */
    [[nodiscard]] std::string trackDiscAlbumId (const SongInfo&);

    /** True when the release type is Album or EP, so an album title is needed. */
    [[nodiscard]] bool releaseNeedsAlbumTitle (const SongInfo&);

    /** The exact Album tag for the info, the one function behind the live preview and every
        export: exact Album title whenever filled (consistent across every track of an Album, EP
        or Single), falling back to "Song title - Single" for a Single without an Album title.
        Empty when the release type is not set or a needed part is blank. */
    [[nodiscard]] std::string albumTag (const SongInfo&);

    /** What albumTag() is missing ("Song title", "Album title", "Released"), or empty when it
        has everything it needs. */
    [[nodiscard]] std::string albumTagMissing (const SongInfo&);
}
