#pragma once

#include "Project.h"

#include <string>
#include <string_view>
#include <vector>

/** Beatmaking helpers for the beat guide (ADR-0082). Each one is an ordinary edit of the song
    (instruments, rack steps, notes, tracks and clips), so the person can undo it or change any
    part by hand afterwards. None of them runs on its own: the guide's buttons call them. */
namespace ms::model::beats
{
    /** The rows a beat is made of. A row is found by instrument kind first (the built-in kick,
        snare ... voices), then by the instrument's role guessed from its name or sound. */
    enum class Part { kick, snare, clap, hat, openHat, bass };

    /** The instrument that plays `part`, or invalidId. */
    [[nodiscard]] Id find (const Project&, Part);

    /** Adds whatever is missing of a starter kit: kick, snare, clap, closed hat, open hat and a
        bass synth ("808 bass", the bass preset). Returns how many instruments it added. */
    int addStarterKit (Project&);

    /** Puts a plain backbeat in the pattern: kick on beats 1 and 3 (and the "and" of 3), snare
        on 2 and 4. Rows that already have steps are left alone. Returns the rows it wrote. */
    int placeBackbeat (Project&, Id patternId);

    /** Fills every eighth note of the closed hat row that is still empty, with downbeats louder
        than the offbeats. Returns the steps it set (0 when there is no hat or nothing to fill). */
    int fillEighths (Project&, Id patternId);

    /** A feel: the song's swing plus how much each hit's velocity varies. Swing is the song's
        own setting (ADR-0075), so the rack and the piano roll follow it. */
    struct Feel
    {
        const char* id;
        const char* name;
        double swing;          ///< 0..1, Project::swing
        int velocitySpread;    ///< +- this many velocity steps (of 127), applied to drum steps
        int offbeatDrop;       ///< offbeat 16ths this much softer, so the pulse stays clear
    };
    [[nodiscard]] const std::vector<Feel>& feels();
    [[nodiscard]] const Feel* findFeel (std::string_view id) noexcept;

    /** Applies a feel: sets the song swing and gives the drum steps of the pattern (only the hats
        when `hatsOnly`) varied velocities. The variation is the same every time for the same
        pattern, so pressing it twice does not drift. Returns the steps it changed. */
    int applyFeel (Project&, Id patternId, const Feel&, bool hatsOnly);

    /** Writes a bass line on the kick: a root note of the song key (from the song info, or C
        minor when it has none) on every kick step, each lasting until the next kick or one beat.
        It replaces the bass notes of that pattern and adds an "808 bass" synth when the song has no
        bass. Returns the notes written (0 when the pattern has no kick steps). */
    int bassFromKick (Project&, Id patternId);

    /** One section of the song shape the loop is laid out in. */
    struct Section
    {
        const char* name;
        int bars;
        bool drums, hats, bass, melody;
    };
    /** Intro 8, A 16, B 16, Break 8, A 16, Outro 8. */
    [[nodiscard]] const std::vector<Section>& songShape();

    struct BuildResult
    {
        int tracks = 0, clips = 0;
        double endBeat = 0.0;
    };
    /** Turns a loop into a song: splits the pattern into Drums, Hats, Bass and Melody patterns (by
        row), puts each on its own track with one clip per section it plays in (songShape(), from
        `startBeat`; the clip repeats the pattern), so parts drop in and out, and marks each section. Groups with no rows are skipped. */
    BuildResult buildSong (Project&, Id patternId, double startBeat = 0.0);

    /** Guide checks. */
    [[nodiscard]] bool hasKickAndSnare (const Project&);   ///< a pattern with 2+ kick steps and a snare or clap step
    [[nodiscard]] bool hasHats (const Project&);            ///< a closed or open hat row with 6+ steps
    [[nodiscard]] bool hasFeel (const Project&);            ///< swing on, or hat velocities that vary (3+ values)
    [[nodiscard]] bool hasBassLine (const Project&);        ///< a bass instrument with notes in a pattern that has kick steps
    [[nodiscard]] bool hasMelody (const Project&);          ///< notes on a non-drum, non-bass instrument, or an audio clip
    [[nodiscard]] bool isSong (const Project&);             ///< clips reach at least 32 bars
}
