#pragma once

#include "Grooves.h"
#include "Project.h"

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

/** Parametric Rhythm & Groove Pattern Engine (Milestone 5A, ADR-0131).
    Builds on Grooves.h and DrumStyles.h to generate deterministic, multi-bar, style-aware
    drum patterns, Euclidean rhythms, turnaround fills, and pocket-locked bass/comping
    rhythmic onset grids. Pure C++20, no JUCE, platform-deterministic PRNG. */
namespace ms::model::rhythm
{
    enum class Style
    {
        popRock = 0,
        hipHop = 1,
        house = 2,
        funk = 3,
        rnb = 4,
        latin = 5,
        metalRock = 6,
        lofiChill = 7
    };
    inline constexpr int styleCount = 8;

    struct StyleInfo
    {
        Style style = Style::popRock;
        const char* id = "";
        const char* name = "";
        const char* description = "";
        double defaultBpm = 118.0;
        double defaultSwing = 0.0;
        double defaultDensity = 0.55;
        double defaultSyncopation = 0.35;
    };

    [[nodiscard]] const std::vector<StyleInfo>& allStyles();
    [[nodiscard]] const StyleInfo& styleInfo (Style) noexcept;
    [[nodiscard]] Style styleById (std::string_view id) noexcept;

    /** Exact Bjorklund Euclidean rhythm generator: distributes `pulses` evenly across `steps`,
        rotated right by `rotation` steps. */
    [[nodiscard]] std::vector<bool> euclidean (int steps, int pulses, int rotation = 0);

    /** Generation parameters for RhythmEngine::generate(). */
    struct Spec
    {
        Style style = Style::popRock;
        int bars = 2;                     ///< 1, 2, 4 or 8 (clamped to maxPatternSteps / 16)
        double density = 0.55;            ///< 0..1: sparse minimal -> busy full groove
        double syncopation = 0.35;        ///< 0..1: straight on-beat -> pushed off-beats & ghosts
        double complexity = 0.45;         ///< 0..1: core kit -> adds open hats, ghosts, perc/claps
        double swing = -1.0;              ///< < 0 uses style default; 0..1 overrides song swing
        double humanize = 0.25;           ///< 0..1: deterministic velocity variation
        bool turnaroundFill = true;       ///< adds a bar-end fill on the final bar (when bars >= 2)
        std::uint32_t seed = 1;           ///< deterministic seed (same Spec -> identical pattern)
    };

    /** A generated multi-bar drum pattern ready to inspect, extract rhythmic slots from,
        audition, or commit into a model::Project pattern. */
    struct RhythmPattern
    {
        Style style = Style::popRock;
        int bars = 2;
        int steps = 32;                   ///< 1/16 steps (bars * 16)
        double recommendedBpm = 118.0;
        double swing = 0.0;
        grooves::Grid grid;

        [[nodiscard]] const std::vector<std::uint8_t>* stepsFor (grooves::Voice) const noexcept;
        [[nodiscard]] int hitCount (grooves::Voice) const noexcept;
        [[nodiscard]] int totalHits() const noexcept;
    };

    /** Generates a deterministic multi-bar rhythm pattern from `spec`. */
    [[nodiscard]] RhythmPattern generate (const Spec& spec);

    /** One rhythmic onset slot extracted from a drum pocket for locking basslines,
        guitar strums, or keyboard comping in Milestone 5B. */
    struct RhythmSlot
    {
        double startBeat = 0.0;
        double lengthBeats = 0.5;
        float velocity = 0.8f;
        bool accent = false;
        bool downstroke = true;

        [[nodiscard]] bool operator== (const RhythmSlot&) const = default;
    };

    /** Extracts a pocket-locked bass onset grid from the pattern's kick and backbeat anchors. */
    [[nodiscard]] std::vector<RhythmSlot> extractBassSlots (const RhythmPattern&);

    /** Extracts a style-appropriate chord/guitar/keys comping rhythm grid locked to the groove. */
    [[nodiscard]] std::vector<RhythmSlot> extractCompSlots (const RhythmPattern&);

    struct ApplyOptions
    {
        bool applySwing = true;                       ///< sets Project::swing to pattern.swing
        bool applyBpm = false;                        ///< optionally sets Project::bpm to recommendedBpm
        std::set<grooves::Voice> lockedVoices;        ///< locked voices are left untouched in the pattern
        std::function<std::string (grooves::Voice)> sampleFor;
    };

    struct ApplyResult
    {
        int instrumentsAdded = 0;
        int stepsWritten = 0;
        int voicesSkippedLocked = 0;
    };

    /** Applies `pattern` to `song`'s pattern `patternId`: reuses or creates built-in drum
        instruments, writes unlocked voices into `Pattern::steps`, resizes pattern length, and
        calls `song.changed()`. Caller takes the undo checkpoint. */
    ApplyResult applyToProject (Project& song, Id patternId, const RhythmPattern& pattern,
                                const ApplyOptions& options = {});

    /** Prepares an isolated copy of `song` that plays only `pattern` from beat 0 for live audition.
        Returns the beats to loop/play (0 on failure). Never call on the real song. */
    double makeAuditionCopy (Project& copy, const RhythmPattern& pattern,
                             const ApplyOptions& options = {}, int repeats = 2);
}
