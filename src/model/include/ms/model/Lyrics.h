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
}
