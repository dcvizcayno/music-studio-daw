#pragma once

#include "Fretboard.h"
#include "Harmony.h"
#include "Project.h"
#include "RhythmEngine.h"
#include "Scales.h"

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

/** Harmonic & Multi-Part Song Starter Generator (Milestone 5B, ADR-0132).
    Turns a musical style, key, bar length, energy/density/syncopation/complexity/swing/humanize
    controls, and deterministic seed into a complete multi-part song skeleton:
      - Style-matched chord progression placed on the Chord Lane
      - Multi-bar drum groove from ms::model::rhythm::generate()
      - Pocket-locked bassline following chord roots, 5ths and passing scale tones
      - Voice-led keys/pad comping or ergonomic strummed guitar chords (Fretboard.h)
      - Optional key-aware melodic motif
    Supports per-part locks (locking Chords regenerates Bass/Comp/Melody against the locked
    progression), single-transaction project application, and isolated audition copies.
    Pure C++20, no JUCE, platform-deterministic PRNG. */
namespace ms::model::starter
{
    enum class CompInstrument
    {
        keys = 0,
        guitar = 1,
        pad = 2
    };
    inline constexpr int compInstrumentCount = 3;

    [[nodiscard]] const char* compInstrumentName (CompInstrument) noexcept;

    /** Per-part locks: locked parts are preserved untouched when regenerating or applying. */
    struct PartLocks
    {
        bool chords = false;
        bool drums = false;
        bool bass = false;
        bool comp = false;
        bool melody = false;

        [[nodiscard]] bool operator== (const PartLocks&) const = default;
    };

    /** Generation parameters for starter::generate(). */
    struct Spec
    {
        rhythm::Style style = rhythm::Style::popRock;
        scale::SongKey key { 0, scale::Mode::major };
        int bars = 4;                     ///< 1, 2, 4 or 8 (clamped to maxPatternSteps / 16)
        double bpm = 0.0;                 ///< <= 0 uses style default BPM
        double energy = 0.60;             ///< 0..1: mellow -> energetic velocity/register/activity
        double density = 0.55;            ///< 0..1: sparse -> busy groove & part activity
        double syncopation = 0.35;        ///< 0..1: straight -> syncopated pushes & anticipations
        double complexity = 0.45;         ///< 0..1: triads & roots -> 7ths/9ths, passing tones, leaps
        double swing = -1.0;              ///< < 0 uses style default; 0..1 overrides song swing
        double humanize = 0.25;           ///< 0..1: deterministic velocity variation
        bool turnaroundFill = true;       ///< bar-end drum fill on final bar (when bars >= 2)
        bool includeMelody = true;        ///< generates a singable key-aware melodic motif
        CompInstrument compInstrument = CompInstrument::keys;
        std::uint32_t seed = 1;           ///< deterministic seed (same Spec -> identical pack)

        /** Optional fixed chord progression (e.g. when Chords is locked). When non-empty,
            generate() keeps these chords and locks Bass, Comp and Melody to them. */
        std::vector<ChordSymbol> fixedChords;
    };

    /** A complete generated multi-part starter pack ready to inspect, audition or apply. */
    struct StarterPack
    {
        Spec spec;
        int bars = 4;
        double bpm = 118.0;
        double swing = 0.0;
        std::string progressionName;
        std::string progressionNumerals;
        std::vector<ChordSymbol> chords;
        rhythm::RhythmPattern drums;
        std::vector<Note> bassNotes;
        std::vector<Note> compNotes;
        std::vector<Note> melodyNotes;
    };

    /** Generates a deterministic multi-part starter pack from `spec`. */
    [[nodiscard]] StarterPack generate (const Spec& spec);

    /** Convenience helper: if `locks.chords` is true and `song.chords` has chords inside
        `[0, bars * 4)`, copies them into `spec.fixedChords` before generating so regenerated
        bass, comping and melody follow the user's locked chord progression. */
    [[nodiscard]] StarterPack generateForProject (const Project& song, Spec spec, const PartLocks& locks = {});

    struct ApplyOptions
    {
        PartLocks locks;
        bool applyKey = true;                         ///< writes spec.key into Project::info[SongField::key]
        bool applyBpm = true;                         ///< writes pack.bpm into Project::bpm
        bool applySwing = true;                       ///< writes pack.swing into Project::swing
        std::set<grooves::Voice> lockedDrumVoices;    ///< fine-grained voice locks forwarded to RhythmEngine
        std::function<std::string (grooves::Voice)> sampleFor;
    };

    struct ApplyResult
    {
        int instrumentsAdded = 0;
        int chordsWritten = 0;
        int drumStepsWritten = 0;
        int bassNotesWritten = 0;
        int compNotesWritten = 0;
        int melodyNotesWritten = 0;
        Id bassInstrument = invalidId;
        Id compInstrument = invalidId;
        Id melodyInstrument = invalidId;
    };

    /** Applies `pack` to `song`'s pattern `patternId` (and chord lane) in a single edit:
        reuses or creates role-tagged built-in drum and synth instruments, writes all unlocked
        parts, resizes the pattern to `pack.bars * 16`, and calls `song.changed()` once.
        Caller takes the undo checkpoint. */
    ApplyResult applyToProject (Project& song, Id patternId, const StarterPack& pack,
                                const ApplyOptions& options = {});

    /** Prepares an isolated copy of `song` that plays only `pack` from beat 0 for live audition.
        Returns the beats to loop/play (0 on failure). Never call on the real song. */
    double makeAuditionCopy (Project& copy, const StarterPack& pack,
                             const ApplyOptions& options = {}, int repeats = 2);

    // ----- Milestone 5D: Variation, Arrangement Builder & Section Transitions (ADR-0134) -----

    enum class ArrangementForm
    {
        popStandard = 0,   ///< Intro(4) -> Verse1(8) -> Pre(4) -> Chorus1(8) -> Verse2(8) -> Chorus2(8) -> Bridge(8) -> Chorus3(8) -> Outro(4) = 60 bars
        clubBuild = 1,     ///< Intro(8) -> Groove A(8) -> Breakdown(4) -> Drop(8) -> Groove B(8) -> Outro(4) = 40 bars
        compactSketch = 2  ///< Intro(4) -> Verse(8) -> Chorus(8) -> Outro(4) = 24 bars
    };
    inline constexpr int arrangementFormCount = 3;

    [[nodiscard]] const char* arrangementFormName (ArrangementForm) noexcept;

    /** Blueprint for one section inside a generated full-song arrangement. */
    struct SectionPlan
    {
        const char* name = "";
        int bars = 4;
        double energyDelta = 0.0;      ///< added to Spec::energy (clamped 0.15..1.0)
        double densityDelta = 0.0;     ///< added to Spec::density (clamped 0.15..1.0)
        bool drums = true;             ///< plays drum kit in this section
        bool hatsOnly = false;         ///< when drums == false and hatsOnly == true, keeps soft hats/perc only
        bool bass = true;
        bool comp = true;
        bool melody = true;
        bool contrastChords = false;   ///< shifts progression seed for Pre-Chorus / Bridge / Breakdown contrast
        bool transitionFill = false;   ///< forces turnaround fill on the section's final bar into the next section
    };

    [[nodiscard]] const std::vector<SectionPlan>& arrangementTemplate (ArrangementForm);
    [[nodiscard]] int arrangementTotalBars (ArrangementForm) noexcept;

    struct ArrangementOptions
    {
        ArrangementForm form = ArrangementForm::popStandard;
        double startBeat = 0.0;
        bool clearExistingArrangement = false;
        ApplyOptions apply;
    };

    struct ArrangementResult
    {
        int sectionsBuilt = 0;
        int tracksCreated = 0;
        int patternsCreated = 0;
        int clipsPlaced = 0;
        int markersAdded = 0;
        int chordsWritten = 0;
        double startBeat = 0.0;
        double endBeat = 0.0;
    };

    /** Expands `baseSpec` into a complete multi-section song arrangement with per-section energy
        ramps, drop-outs, contrasting Bridge/Pre-Chorus progressions, bar-end transition fills,
        dedicated part tracks, Chord Lane harmonic arc, and section markers — all in a single edit
        (`song.changed()` called once; caller takes the undo checkpoint). */
    ArrangementResult buildArrangement (Project& song, const Spec& baseSpec,
                                        const ArrangementOptions& options = {});
}
