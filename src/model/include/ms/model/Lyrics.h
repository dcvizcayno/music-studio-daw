#pragma once

#include <ms/model/Project.h>

#include <string>
#include <string_view>
#include <vector>

/** The lyrics lane (ADR-0076): lines of lyrics placed in song time, like chords, so a
    songwriter sees each phrase over its bars and chords. Plain functions on Project; none of
    them calls changed(). */
namespace ms::model::lyrics
{
    inline constexpr size_t maxLineBytes = 400;
    inline constexpr double minLength = 0.25;

    /** Puts a line at [beat, beat + length): lines it overlaps are trimmed or removed. Text is
        cut to one line of at most maxLineBytes. invalidId when the lane is full or the values
        are not finite. */
    Id placeLine (Project&, double beat, double lengthBeats, std::string text);
    [[nodiscard]] LyricLine* findLine (Project&, Id);
    [[nodiscard]] const LyricLine* findLine (const Project&, Id);
    [[nodiscard]] const LyricLine* lineAt (const Project&, double beat);
    bool removeLine (Project&, Id);
    bool setLineText (Project&, Id, std::string text);
    /** Moves or resizes a line (it then replaces what it lands on). */
    bool setLineTime (Project&, Id, double beat, double lengthBeats);
    /** The first free beat at or after `beat` (the end of the line covering it). */
    [[nodiscard]] double freeBeatFrom (const Project&, double beat);

    /** One line of text: newlines and tabs become spaces, ends trimmed, cut at maxLineBytes on
        a UTF-8 character boundary. */
    [[nodiscard]] std::string cleanLine (std::string_view);

    /** Syllables in a line of English (vowel groups with the usual silent-e and -le rules); a
        guide for matching lines, not a dictionary count. Words without vowels count as one. */
    [[nodiscard]] int syllables (std::string_view);

    /** Places pasted lyrics from `beat` on: each non-empty line takes `barsPerLine` bars, an
        empty line leaves one bar free (a gap between sections). Returns how many lines were
        placed. */
    int placeText (Project&, std::string_view text, double beat, int barsPerLine);

    /** All lyrics as text, one line per lyric line, with "[Marker]" headings where the song's
        markers fall and an empty line before each heading. */
    [[nodiscard]] std::string lyricsText (const Project&);

    // ---------------------------------------------------------------- Lyrics sheet (ADR-0203)

    inline constexpr size_t maxSheetBytes = 64 * 1024;

    /** Sheet text as stored: CR LF and CR become LF, other control characters except tab are
        dropped, invalid UTF-8 is replaced, and the text is cut at maxSheetBytes on a character
        boundary. Punctuation, headings, blank lines and Unicode are kept exactly. */
    [[nodiscard]] std::string cleanSheet (std::string_view);

    /** The one mutation path for the sheet text: every edit (typing, paste, cut, delete,
        drop, replace, import, co-producer) goes through here. Refused (false) while the sheet
        is locked; false too when nothing changes. */
    bool setSheetText (Project&, std::string_view text);
    /** Lock or unlock the sheet; false when it already is. */
    bool setSheetLocked (Project&, bool locked);

    /** For an older song with timed lines but no sheet: the lane as text, to preview. It is
        never stored unless the user saves it. Empty when the song has a sheet. */
    [[nodiscard]] std::string legacySheetPreview (const Project&);

    /** "[Verse]" -> "Verse" for a heading line, empty otherwise. */
    [[nodiscard]] std::string headingName (std::string_view line);

    /** What Place on lyrics lane would do, shown before applying. */
    struct PlacementPlan
    {
        struct Line { double beat = 0.0; double lengthBeats = 4.0; std::string text; };
        std::vector<Line> lines;                    ///< in song order; headings never appear here
        std::vector<std::string> matchedHeadings;   ///< headings that moved to a marker
        std::vector<std::string> unmatchedHeadings; ///< headings with no marker left to match
        std::vector<int> overlongLines;             ///< 1-based sheet line numbers cut at maxLineBytes
        int displacedLines = 0;                     ///< lane lines that would be trimmed or replaced
        int unchangedLines = 0;                     ///< planned lines already on the lane exactly
        double startBeat = 0.0, endBeat = 0.0;
        int barsPerLine = 1;
        bool laneFull = false;                      ///< more lines than the lane can hold
    };

    /** Plans the sheet from `beat`: each text line takes `barsPerLine` bars, a blank line one
        free bar, and a "[Section]" heading jumps to the next marker of that name at or after
        the current position (repeated names match repeated markers in song order). */
    [[nodiscard]] PlacementPlan planPlacement (const Project&, std::string_view sheet, double beat, int barsPerLine);

    /** Applies a plan with placeLine (lines it lands on are trimmed or replaced; an identical
        line is replaced by itself, so placing twice never duplicates). Returns lines placed. */
    int applyPlacement (Project&, const PlacementPlan&);
}
