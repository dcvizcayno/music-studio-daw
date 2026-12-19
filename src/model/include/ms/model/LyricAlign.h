#pragma once

#include <ms/model/Project.h>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

/** Syllables under melody notes (ADR-0206). Pure C++20, no JUCE. The canonical lyrics sheet
    (ADR-0203) is never changed: an approved alignment stores syllables against stable note ids. */
namespace ms::model::lyricalign
{
    /** One displayed syllable from the sheet. */
    struct Token
    {
        std::string text;      ///< as shown, punctuation and apostrophes kept, hyphen removed
        bool hyphen = false;   ///< the word continues on the next token
        bool extend = false;   ///< "_" in the sheet: hold the previous syllable over one more note
        int line = 0;          ///< 0-based sheet line it came from
    };

    /** Splits the sheet into syllables: headings ("[Chorus]") and blank lines are skipped;
        manual hyphens ("hap-py") are kept as written; other English words split at vowel
        groups to match lyrics::syllables; CJK characters are one syllable each; any other
        script stays a whole word unless hyphenated. "_" holds the previous syllable. */
    [[nodiscard]] std::vector<Token> tokenize (std::string_view sheet, int fromLine = 0);

    /** FNV-1a of the sheet text, to notice a changed sheet. */
    [[nodiscard]] std::uint64_t hashSheet (std::string_view) noexcept;

    /** A melody onset: notes that start together count once (the highest, the melody voice);
        muted notes are skipped. `chord` is true when the onset had several notes. */
    struct Onset
    {
        Id note = invalidId;
        double beat = 0.0;
        int key = 60;
        bool chord = false;
    };
    [[nodiscard]] std::vector<Onset> onsets (const std::vector<Note>&, double fromBeat = 0.0, double toBeat = 1.0e9);

    /** The preview shown before anything is saved. */
    struct Plan
    {
        LyricAlignment alignment;          ///< what Apply would store
        std::vector<Token> tokens;
        std::vector<Onset> onsets;
        int unassignedSyllables = 0;       ///< more syllables than notes: the rest wait for another passage
        int surplusNotes = 0;              ///< more notes than syllables
        int chordOnsets = 0;               ///< onsets that were chords (the top note takes the syllable)
        bool replacesExisting = false;     ///< an alignment for the same instrument, pattern and clip exists
    };
    [[nodiscard]] Plan plan (const Project&, Id instrument, Id pattern, Id clip = invalidId,
                             int fromLine = 0, double fromBeat = 0.0, double toBeat = 1.0e9);

    /** Stores the plan's alignment, replacing one for the same instrument, pattern and clip. */
    void apply (Project&, const Plan&);

    /** The underlay to draw for an instrument's notes in a pattern (and clip occurrence): note id
        to syllable. A clip-specific alignment wins over the all-occurrences one. */
    struct Shown
    {
        std::string text;
        bool hyphen = false;
        bool extend = false;
        bool stale = false;   ///< the sheet changed since approval: show, but mark for review
    };
    [[nodiscard]] std::map<Id, Shown> underlay (const Project&, Id instrument, Id pattern, Id clip = invalidId);

    /** Every syllable aligned to any instrument in the pattern with its note's beat (pattern
        time), sorted, for drawing under another part (the guitar's tab and print) on the same
        beats. Clip-specific alignments are left out (they belong to one occurrence). */
    struct Placed { double beat = 0.0; Shown shown; };
    [[nodiscard]] std::vector<Placed> placedInPattern (const Project&, Id pattern);

    /** Links needing review: syllables whose note no longer exists, and every syllable of an
        alignment approved against different sheet text. Nothing is re-attached silently. */
    [[nodiscard]] int staleCount (const Project&, const LyricAlignment&);

    /** After a pattern clone: copies alignments of `from` onto `to`, remapping note ids by their
        position in time and pitch (old and new notes must match one to one, as a clone does). */
    void remapClone (Project&, Id from, Id to);
}
