#pragma once

#include "Project.h"
#include "Roles.h"

#include <string_view>
#include <vector>

namespace ms::model::patterns
{
    /** True when the pattern plays nothing: no step on, no note, no controller point. */
    [[nodiscard]] bool isEmpty (const Pattern&) noexcept;

    /** The pattern after (direction 1) or before (-1) `current` in the song's list, or
        invalidId at either end (Numpad + and -, ADR-0064). */
    [[nodiscard]] Id neighbour (const Project&, Id current, int direction) noexcept;

    /** FL's "next empty pattern" (F4): the first empty pattern after `current` in the list, or
        a new one named "Pattern N" at the end when none is empty. Calls changed() when it adds. */
    Id nextEmpty (Project&, Id current);

    /** Pattern mode (ADR-0064): a copy of the song that plays only `patternId`, looped from
        beat 0 over its length, on one track. Instruments, mixer, effects and the tempo stay;
        the arrangement's clips, automation, tempo changes and video are left out, as Pattern
        mode plays the pattern and not the song. A missing pattern gives a song with no clips. */
    [[nodiscard]] Project playOnly (const Project&, Id patternId);

    /** True when the rack has a step switched on in the pattern (a drum loop). */
    [[nodiscard]] bool hasSteps (const Pattern&) noexcept;

    /** Makes a piano roll pattern as long as `beats` of it that a clip plays (ADR-0221). An empty
        pattern takes that length. One with notes gets its repeats written out, in whole repeats,
        so every clip sounds as it did; notes that lay past the old end are muted. Patterns with
        rack steps, or too long to write out, stay as they are and loop. True when it changed.
        Does not call changed(). */
    bool followLength (Project&, Id patternId, double beats);

    /** Makes room for notes up to `lastStart` / `lastEnd`, in whole bars, never shorter than now.
        The pattern's only clip grows with it, up to the next clip on its track. Does not call
        changed(). */
    void growForRecording (Project&, Id patternId, double lastStart, double lastEnd);

    /** The track that plays `patternId` (ADR-0087, a click in the rack selects it): `preferred`
        when one of its clips plays the pattern, otherwise the first track in song order with
        such a clip. invalidId when no clip plays it. */
    [[nodiscard]] Id trackPlaying (const Project&, Id patternId, Id preferred = invalidId) noexcept;

    /** The instrument whose notes the piano roll should show for `patternId`: `preferred` when it
        has notes there, otherwise the first instrument in rack order that has. invalidId when
        the pattern has no notes (it is steps only). */
    [[nodiscard]] Id instrumentWithNotes (const Project&, Id patternId, Id preferred = invalidId) noexcept;

    // ------------------------------------------------------------ Membership (ADR-0204)

    /** True when the instrument has steps on, notes or controller points in the pattern. */
    [[nodiscard]] bool hasData (const Pattern&, Id instrument) noexcept;

    /** The rows the rack shows for the pattern, in rack order: every instrument for a legacy
        pattern; otherwise its members plus any instrument with data there (playable material is
        never hidden). Stale and duplicate member ids are ignored. Empty for a missing pattern. */
    [[nodiscard]] std::vector<Id> visibleInstruments (const Project&, Id patternId);

    /** Turns every legacy pattern into an explicit one holding what it shows now, leaving out
        `except` (an instrument just added). Call right before the first scoped addition, inside
        the same undo step. Returns how many patterns changed. Opening a song never calls it. */
    int materialiseLegacy (Project&, Id except = invalidId);

    /** Shows the instrument in the pattern (materialising legacy patterns first). */
    bool addMember (Project&, Id patternId, Id instrument);

    enum class RemoveResult { removed, notMember, hasData, missing };
    /** Hides the instrument from the pattern. Refused when it plays there (hasData). */
    RemoveResult removeMember (Project&, Id patternId, Id instrument);

    // Return an empty error on success. Callers publish one undoable edit.
    std::string moveRows (Project&, Id source, Id destination, const std::vector<Id>& instruments);
    std::string deletePattern (Project&, Id pattern, int confirmedClips);

    /** + : a new pattern with an explicit, empty membership. */
    Id addEmptyPattern (Project&, std::string name = {});

    /** Clone: an independent pattern right after the source with a new id and fresh note ids;
        name "<name> #2" (next free number); role, colour, length, meter, membership, steps,
        notes and controllers copied. Instruments, plugins, mixer tracks and clips are shared,
        never duplicated. invalidId when the source is missing. */
    Id clonePattern (Project&, Id patternId);

    // ------------------------------------------------------------ Role families (ADR-0204)

    enum class RoleFamily { none, drums, bass, keys, guitar, vocals, other };
    [[nodiscard]] const char* familyId (RoleFamily) noexcept;      ///< "drums" ... "" for none
    [[nodiscard]] const char* familyName (RoleFamily) noexcept;    ///< "Drums" ... shown to the user
    /** The suggested pattern name for a family ("Drums", "Bass", "Keys and Pianos" ...). */
    [[nodiscard]] const char* familyPatternName (RoleFamily) noexcept;
    [[nodiscard]] RoleFamily familyFromId (std::string_view) noexcept;
    [[nodiscard]] RoleFamily familyOf (roles::Role) noexcept;
    /** A sound's family: its built-in kind or General MIDI program first, then its name;
        none when unsure (a plugin with an unknown name, an untitled sample). */
    [[nodiscard]] RoleFamily soundFamily (const Instrument&, RoleRules = RoleRules::original) noexcept;

    /** The advisory destination check for adding a sound to a pattern. `mismatch` only when
        both the sound and the pattern have a clear, different family; `suggestions` then lists
        patterns whose role is the sound's family, in list order. */
    struct DestinationCheck
    {
        enum class Verdict { ok, mismatch } verdict = Verdict::ok;
        RoleFamily sound = RoleFamily::none, target = RoleFamily::none;
        std::vector<Id> suggestions;
    };
    [[nodiscard]] DestinationCheck checkDestination (const Project&, Id targetPattern, RoleFamily sound);
    /** The prompt line: "Electric Piano 1 is a keys sound. You selected Drums." */
    [[nodiscard]] std::string mismatchText (std::string_view soundName, const DestinationCheck&);
}
