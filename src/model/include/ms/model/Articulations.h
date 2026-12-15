#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

/** Articulation maps (ADR-0106): how an instrument library switches between playing techniques
    (legato, pizzicato) and add-on colours (con sordino), and how the player sends those switches
    ahead of the notes. The map follows the owner's articulation_map.json schema; the app reads and
    writes it (ArticulationMapFile), this file holds the data and the scheduling rules, with no
    JUCE, so every rule is testable on its own. */
namespace ms::model::articulation
{
    /** One message of a switch sequence. A note step is a key switch: a short note on that key. */
    struct Step
    {
        [[nodiscard]] bool operator== (const Step&) const = default;
        enum class Kind : std::uint8_t { cc, note, program };
        Kind kind = Kind::cc;
        int number = 0;   ///< CC number, key switch pitch or program
        int value = 0;    ///< CC value or key switch velocity
    };

    struct Group
    {
        [[nodiscard]] bool operator== (const Group&) const = default;
        std::string id;
        bool exclusive = true;   ///< one at a time (a technique); otherwise add-ons that stack (colours)
    };

    struct Articulation
    {
        [[nodiscard]] bool operator== (const Articulation&) const = default;
        std::string id;              ///< canonical id, "strings.legato"
        std::string label, group, colour;
        std::string remoteTrigger;   ///< controller key that picks it while recording ("D0"), shown in the UI
        std::string fallback;        ///< canonical id to use when a map lacks this one
        double timingOffsetMs = 0.0; ///< negative: the sample library speaks late, so notes start this much early
        int midi2Attribute = -1;     ///< MIDI 2.0 note attribute id, -1 none
        std::vector<Step> on, off;   ///< sent when it becomes active / stops being active
        int channel = 0;             ///< 1..16 sends its notes on that MIDI channel; 0 keeps the note's own
        float velocityScale = 1.0f;
        float lengthPercent = 100.0f;
    };

    struct Map
    {
        [[nodiscard]] bool operator== (const Map&) const = default;
        std::string name;            ///< the map's instrument name
        std::vector<Group> groups;
        std::vector<Articulation> articulations;

        [[nodiscard]] const Articulation* find (const std::string& id) const;
        [[nodiscard]] const Group* group (const std::string& id) const;
        /** True when `id` is an add-on (its group is not exclusive). Unknown ids count as techniques. */
        [[nodiscard]] bool isAddOn (const std::string& id) const;
    };

    /** Finds `id` in `map`, else follows fallbacks: the ones the map declares, then `learnt`
        (fallbacks remembered from maps used before, ADR-0106 ART-07). nullptr when none fits. */
    [[nodiscard]] const Articulation* resolve (const Map&, const std::string& id, const std::map<std::string, std::string>& learnt);

    /** A pitch name ("C-1", "D0", "C#1", "Eb3") as a MIDI key, octave -1 starting at 0. -1 if not a name. */
    [[nodiscard]] int keyFromName (const std::string&) noexcept;

    /** What one note asks for: a technique ("" = keep the current one) and the add-ons that should
        be on for it (nullopt = keep the current set). */
    struct Wanted
    {
        std::string technique;
        std::optional<std::vector<std::string>> addOns;
    };

    struct NoteIn
    {
        double on = 0.0, off = 0.25;   ///< beats
        int key = 60;                  ///< already transposed
        float velocity = 0.8f;
        std::uint8_t releaseVelocity = 0;
        std::uint8_t channel = 0;      ///< 0..15
        Wanted wanted;
        int tag = -1;                  ///< the caller's own number for the note, given back in Rendered::starts
    };

    /** A MIDI 1.0 message at a song beat. */
    struct EventOut
    {
        double beat = 0.0;
        std::uint8_t status = 0, data1 = 0, data2 = 0;
    };

    /** The state at one point: every articulation that is on (technique first). */
    using State = std::vector<std::string>;

    struct Rendered
    {
        std::vector<EventOut> events;   ///< notes and switches, sorted by beat; switches before notes on a tie
        /** Where the state changes, with the full state from there: chasing from a beat sends the
            switches of the last change at or before the next note. */
        std::vector<std::pair<double, State>> checkpoints;
        std::vector<std::string> warnings;   ///< ids no map entry or fallback could play (sent as plain notes)
        /** Each tagged note's tag with the beat it now starts on (after its timing offset), so the
            caller can move what belongs to the note (per-note expressions) with it. */
        std::vector<std::pair<int, double>> starts;
    };

    /** Switches lead their note by this much so a sampler has switched before the note arrives. */
    inline constexpr double switchLeadBeats = 1.0 / 960.0;

    /** Maximum negative attack lookahead required by any articulation in `map` (in ms, >= 0,
        clamped to 2000 ms). */
    [[nodiscard]] double maxNegativeLookaheadMs (const Map& map) noexcept;

    /** Minimum PDC pre-roll (in ms, >= 0) needed so no articulated note in `notes` would be
        clamped against beat 0. Returns 0.0 when all negative-offset notes already have enough
        headroom after beat 0, and exact underrun ms for bar-1 slow-attack notes (P2-3, ADR-0177). */
    [[nodiscard]] double requiredPreRollMs (const Map& map, const std::vector<NoteIn>& notes,
                                            const std::map<std::string, std::string>& learntFallbacks,
                                            const std::function<double (double beat)>& beatsPerSecondAt);

    /** Turns notes into MIDI with their switches. Notes are taken in start order. A changed
        exclusive technique sends the old one's off sequence, then the new one's on sequence; add-ons
        that end send their off, new ones their on; offs always before ons. A note moves by its
        technique's timing offset plus `lookaheadMs` (converted with `beatsPerSecondAt`), never before
        beat 0 plus the switch lead; its velocity and length follow the technique's scales, and it plays
        on the technique's channel when it names one, its note-off going to the same channel. */
    [[nodiscard]] Rendered render (const Map&, std::vector<NoteIn> notes, const std::map<std::string, std::string>& learntFallbacks,
                                   const std::function<double (double beat)>& beatsPerSecondAt,
                                   double lookaheadMs = 0.0);

    /** The on sequences of a whole state, in order, as MIDI at `beat` (for chasing). */
    [[nodiscard]] std::vector<EventOut> stateEvents (const Map&, const State&, double beat, std::uint8_t channel,
                                                     const std::map<std::string, std::string>& learntFallbacks);
}
