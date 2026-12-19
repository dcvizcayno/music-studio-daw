#pragma once

#include <ms/model/Harmony.h>
#include <ms/model/Project.h>
#include <ms/model/Scales.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Guitar, bass and ukulele fretboard model (ADR-0130): tunings, capo transposition,
    ergonomic fret-position mapping for live playback and chord voicings, and strummed note
    generation. Pure C++20, no JUCE, fully unit-tested. */
namespace ms::model::fretboard
{
    inline constexpr int defaultMaxFret = 24;
    inline constexpr int maxCapo = 12;

    /** A stringed instrument tuning, strings ordered lowest-index = lowest/thickest string
        (string 0 = low E on a 6-string guitar, string N-1 = high E). */
    struct Tuning
    {
        std::string id;
        std::string name;
        std::vector<int> openMidi;   ///< sounding MIDI key of each open string, low to high
        bool isBass = false;

        [[nodiscard]] int stringCount() const noexcept { return static_cast<int> (openMidi.size()); }
    };

    /** All built-in tunings (6-string guitar, alternate tunings, 7-string, 4/5-string bass, ukulele). */
    [[nodiscard]] const std::vector<Tuning>& builtInTunings();
    /** Finds a tuning by id, or falls back to Standard 6-string guitar. */
    [[nodiscard]] const Tuning& tuningById (std::string_view id);

    /** One sounding location on the neck (`fret` is relative to the capo: 0 = open/capo string). */
    struct Position
    {
        int string = 0;   ///< 0 = lowest string .. stringCount - 1 = highest string
        int fret = 0;     ///< 0 = open (at nut or capo) .. maxFret
        int midi = -1;

        [[nodiscard]] bool operator== (const Position&) const = default;
    };

    /** Sounding MIDI key at `(string, fret)` with `capo` (0..12), or -1 if out of range. */
    [[nodiscard]] int midiAt (const Tuning&, int stringIndex, int fret, int capo = 0) noexcept;

    /** Spelled note name with octave (e.g. "E2", "F#4", "Bb3"), respecting `key` accidentals when set. */
    [[nodiscard]] std::string noteName (int midiKey, std::optional<scale::SongKey> key = {});

    /** Pitch class name only (e.g. "E", "F#", "Bb"), respecting `key` accidentals when set. */
    [[nodiscard]] std::string pitchName (int midiKey, std::optional<scale::SongKey> key = {});

    /** Scale-degree label for a MIDI key in `key` ("R", "2", "b3", "3", "4", "b5", "5", ...),
        or empty when `midiKey` is not in `key`. */
    [[nodiscard]] std::string degreeLabel (int midiKey, scale::SongKey key);

    /** Every valid `(string, fret)` on the neck that sounds `midiKey`. */
    [[nodiscard]] std::vector<Position> findPositions (const Tuning&, int midiKey, int capo = 0, int maxFret = defaultMaxFret);

    /** Most ergonomic `(string, fret)` for `midiKey` near `preferredFret`, or nullopt if unplayable. */
    [[nodiscard]] std::optional<Position> bestPosition (const Tuning&, int midiKey, int capo = 0,
                                                        int preferredFret = 5, int maxFret = defaultMaxFret);

    /** Assigns a simultaneous group of MIDI pitches onto distinct strings with minimal hand span,
        for live playback and chord display on the fretboard. */
    [[nodiscard]] std::vector<Position> assignPositions (const Tuning&, const std::vector<int>& midiKeys,
                                                         int capo = 0, int preferredFret = 5, int maxFret = defaultMaxFret);

    /** One playable chord grip across the strings of a tuning. */
    struct Voicing
    {
        std::vector<int> frets;   ///< size == stringCount(); -1 = muted (x), 0 = open, >= 1 = fret above capo
        int baseFret = 0;         ///< lowest fretted position (> 0), or 0 for open position
        std::string label;        ///< e.g. "Open", "Fret 3", "Fret 5"

        /** Sounding MIDI notes of this grip, ordered low string to high string (muted strings skipped). */
        [[nodiscard]] std::vector<int> midiNotes (const Tuning&, int capo = 0) const;

        /** Compact TAB string such as "x32010" or "320003". */
        [[nodiscard]] std::string fretString() const;

        [[nodiscard]] bool operator== (const Voicing&) const = default;
    };

    /** Generates ranked, ergonomically playable voicings (<= 4-fret span) for a chord across
        open and movable neck positions. `bassPitchClass < 0` defaults to `rootPitchClass`. */
    [[nodiscard]] std::vector<Voicing> chordVoicings (const Tuning&, const std::vector<int>& chordPitchClasses,
                                                      int rootPitchClass, int bassPitchClass = -1,
                                                      int capo = 0, int maxFret = 15, int maxResults = 6);

    /** Convenience overload deriving pitch classes, root and slash bass from a `ChordSymbol`. */
    [[nodiscard]] std::vector<Voicing> chordVoicings (const Tuning&, const ChordSymbol&, scale::SongKey,
                                                      int capo = 0, int maxFret = 15, int maxResults = 6);

    /** Turns a voicing into staggered guitar-strum `model::Note` objects (downstroke: low->high,
        upstroke: high->low; `strumMs == 0` writes a simultaneous block chord). */
    [[nodiscard]] std::vector<Note> strumNotes (const Tuning&, const Voicing&, double startBeat, double lengthBeats,
                                                double strumMs, double bpm, bool downstroke = true,
                                                float velocity = 0.82f, int capo = 0);

    /** Guitar dock neck size (ADR-0201): a display preference, never project data. */
    enum class NeckSize { small = 0, medium = 1, large = 2 };

    /** Logical pixels between adjacent strings for a neck size (12 / 15 / 20). */
    [[nodiscard]] constexpr float neckStringSpacing (NeckSize s) noexcept
    {
        return s == NeckSize::small ? 12.0f : (s == NeckSize::large ? 20.0f : 15.0f);
    }

    /** Height of the strings area for a neck size and string count: the compact default is
        90 px for six strings. Never below 48 px, so a 4-string neck stays legible. */
    [[nodiscard]] constexpr float neckHeight (NeckSize s, int strings) noexcept
    {
        const float h = neckStringSpacing (s) * static_cast<float> (strings < 1 ? 1 : strings);
        return h < 48.0f ? 48.0f : h;
    }

    /** Settings text <-> size ("small", "medium", "large"); unknown text gives medium. */
    [[nodiscard]] const char* neckSizeId (NeckSize) noexcept;
    [[nodiscard]] NeckSize neckSizeFromId (std::string_view) noexcept;
}
