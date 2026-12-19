#pragma once

#include <ms/model/Fretboard.h>
#include <ms/model/Project.h>

#include <optional>
#include <string>
#include <vector>

/** Guitar tablature (ADR-0205): a pure, deterministic fingering of MIDI notes onto a tuning's
    strings. MIDI notes stay authoritative: the tab is derived, and only an explicit string pin
    (Note::tabString) or a technique (Note::tab) is stored. Pure C++20, no JUCE. */
namespace ms::model::tab
{
    /** One placed note. `string` and `fret` are -1 when the note cannot be played. */
    struct Cell
    {
        Id note = invalidId;
        double startBeat = 0.0;
        double lengthBeats = 0.0;
        int key = 60;           ///< the note's MIDI key, unchanged
        int string = -1;        ///< 0 = lowest string
        int fret = -1;          ///< relative to the capo: 0 = open
        bool pinned = false;    ///< the user's string choice was used
        bool pinInvalid = false;///< the user pinned a string that cannot play this pitch here; auto used instead
        bool unplayable = false;///< no free string can play it (out of range, or too many at once)
        TabTechnique technique {};
    };

    /** The fret that sounds `key` on `string` with `capo`, or nothing when it cannot. */
    [[nodiscard]] std::optional<int> fretOn (const fretboard::Tuning&, int key, int string, int capo = 0,
                                             int maxFret = fretboard::defaultMaxFret) noexcept;

    /** Places every note (sorted by start, then key, then id) deterministically:
        valid pins are reserved first; notes that start together go on distinct strings; a string
        stays busy while its note sounds; among the rest the choice minimises the hand's span and
        its travel from the previous position, ties broken by lower strings first. Notes are never
        deleted or transposed: an impossible one is flagged `unplayable`. */
    [[nodiscard]] std::vector<Cell> layout (const fretboard::Tuning&, int capo, const std::vector<Note>&,
                                            int maxFret = fretboard::defaultMaxFret);

    /** Manual string change: keeps the pitch and pins the string. False (nothing changed) when
        that string cannot sound the note. A negative string clears the pin. */
    bool pinString (Note&, const fretboard::Tuning&, int capo, int string, int maxFret = fretboard::defaultMaxFret);

    /** The MIDI key a fret entry on a string makes, or -1 when out of range. */
    [[nodiscard]] int keyForFret (const fretboard::Tuning&, int string, int fret, int capo = 0,
                                  int maxFret = fretboard::defaultMaxFret) noexcept;

    /** After a tuning or capo change: clears pins that are no longer playable and returns how
        many were cleared (valid overrides are kept). */
    int dropInvalidPins (std::vector<Note>&, const fretboard::Tuning&, int capo, int maxFret = fretboard::defaultMaxFret);

    /** A technique that does not fit its neighbours (ADR-0205). */
    struct Issue
    {
        Id note = invalidId;
        std::string message;   ///< "Hammer-on needs an earlier note on the same string" ...
    };
    /** Hammer-ons and pull-offs need an earlier note on the same string (higher fret for a
        hammer-on, lower for a pull-off); slides need a following note on the same string in
        the right direction; a release needs a bend on the note or just before it on that string;
        ghost and dead are exclusive. */
    [[nodiscard]] std::vector<Issue> validate (const std::vector<Cell>&);

    /** The tab text drawn next to a fret: "5", "(5)" ghost, "x" dead, plus "h"/"p" before it,
        "b½"/"b" + "r" after, "/" or "\\" after a slide, "~" vibrato. UTF-8. */
    [[nodiscard]] std::string cellText (const Cell&);

    /** Plain-text tab for evidence and copy: one line per string, highest first, `columnsPerBeat`
        characters per beat. Unplayable notes are listed underneath, never dropped. */
    [[nodiscard]] std::string asciiTab (const fretboard::Tuning&, const std::vector<Cell>&, double lengthBeats,
                                        int columnsPerBeat = 4);

    /** Playback shaping for techniques on instruments without native support (ADR-0205): ghost
        notes play softer, dead notes very short and soft, hammer-ons and pull-offs softer
        (connected attack), palm-muted notes shorter and softer, and a bend raises the
        pitch by its target through finePitch only when it fits (half bend on the built-in synth
        and sampler; finePitch spans one semitone). Plain notes are returned unchanged. */
    [[nodiscard]] Note shapedForPlayback (const Note&) noexcept;
}
