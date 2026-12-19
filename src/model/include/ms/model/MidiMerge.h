#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ms::model
{
    /** Stable identity of a parsed MIDI part (never relies on display name or filtered row index). */
    struct MidiPartKey
    {
        std::uint64_t scanId = 0;
        int sourceTrack = 0;   ///< 0-based SMF track index (display as sourceTrack + 1)
        int channel = 0;       ///< 0..15 (display as channel + 1; 9 is GM percussion)

        [[nodiscard]] bool drums() const noexcept { return channel == 9; }
        [[nodiscard]] bool operator== (const MidiPartKey& o) const noexcept = default;
        [[nodiscard]] bool operator< (const MidiPartKey& o) const noexcept
        {
            if (scanId != o.scanId) return scanId < o.scanId;
            if (sourceTrack != o.sourceTrack) return sourceTrack < o.sourceTrack;
            return channel < o.channel;
        }
    };

    enum class MidiOutputMode
    {
        separateTracks,
        oneClipKeepInstruments,
        oneClipOneInstrument
    };

    enum class PatternEditMode
    {
        blend,
        replaceInstrument,
        newPattern
    };

    enum class ConflictResolution
    {
        keepFirst,
        keepSourceIndex,
        notesOnly
    };

    enum class OverflowPolicy
    {
        reject,
        splitSequential
    };

    enum class SourceClipPolicy
    {
        muteContributors,
        keepPlaying
    };

    struct PlannedNote
    {
        double startBeat = 0.0;
        double lengthBeats = 0.25;
        int key = 60;
        float velocity = 0.8f;
        float release = 0.5f;
        float pan = 0.5f;
        float finePitch = 0.5f;
        float modX = 0.5f;
        float modY = 0.5f;
        std::uint8_t group = 0;
        bool slide = false;
        bool porta = false;
        std::uint8_t articulations = 0;
        std::int8_t spelling = 0;
        std::string articulation;
        std::optional<std::vector<std::string>> articulationAddOns;
        int sourceIndex = 0;
        bool fromStep = false;
    };

    struct PlannedControl
    {
        int lane = 0;
        double beat = 0.0;
        float value = 0.0f;
        int sourceIndex = 0;
    };

    struct PlannedStep
    {
        int stepIndex = 0;
        std::uint8_t velocity = 0;
    };

    struct LaneConflict
    {
        Id targetInstrument = invalidId;
        int lane = 0;
        std::vector<int> sourceIndices;
        double startBeat = 0.0;
        double endBeat = 0.0;
        std::string description;
    };

    struct KeyOverlapWarning
    {
        Id targetInstrument = invalidId;
        int key = 0;
        double beat = 0.0;
        std::vector<int> sourceIndices;
    };

    struct ExclusionCount
    {
        std::string reason;
        int count = 0;
    };

    /** One instrument's materialized data inside a single planned pattern chunk (0-based local beats). */
    struct PlannedLaneData
    {
        Id instrumentId = invalidId;
        std::vector<PlannedNote> notes;
        std::vector<PlannedStep> steps;
        std::map<int, std::vector<ControlPoint>> controls;
    };

    /** One sequential pattern chunk within the 4096-step (1024-beat) pattern capacity. */
    struct PlannedPatternChunk
    {
        double startBeat = 0.0;      ///< absolute or anchor-relative start beat
        double lengthBeats = 0.0;    ///< exact audible clip length in beats
        int lengthSteps = 16;        ///< pattern storage capacity in steps (1..maxPatternSteps)
        std::string name;
        std::map<Id, PlannedLaneData> lanes;
        int retriggeredNotes = 0;
    };

    /** Exact ProjectPlayer-equivalent scheduled events extracted from one Arrangement pattern clip. */
    struct ScheduledClipEvents
    {
        Id clipId = invalidId;
        Id trackId = invalidId;
        Id patternId = invalidId;
        double startBeat = 0.0;
        double endBeat = 0.0;
        int sourceIndex = 0;
        std::string sourceLabel;
        std::map<Id, std::vector<PlannedNote>> notesByInstrument;
        std::map<Id, std::vector<PlannedStep>> preservedStepsByInstrument;
        std::map<Id, std::map<int, std::vector<PlannedControl>>> controlsByInstrument;
        int convertedStepCount = 0;
        int excludedMutedNotes = 0;
    };

    /** Counts total pattern references across the active arrangement and all alternate arrangements. */
    [[nodiscard]] int countPatternReferences (const Project& song, Id patternId) noexcept;

    /** Duplicates a pattern with fresh IDs and remaps only the verified active clipId, preserving its
        start, length, patternOffsetBeats, and all other instruments. Returns the new pattern ID or invalidId. */
    [[nodiscard]] Id clonePatternForClip (Project& song, Id clipId);

    /** Returns whether a track is eligible to host MIDI pattern clips (clip-holding, not frozen, no audio clips). */
    [[nodiscard]] bool isMidiClipTrackEligible (const Project& song, const Track* track) noexcept;

    /** Projects one Arrangement pattern clip into absolute song-beat events matching ProjectPlayer.cpp.
        `originBeat` is used to determine whether step grid parity aligns cleanly when merging. */
    [[nodiscard]] ScheduledClipEvents projectClipEvents (const Project& song, const Track& track, const Clip& clip,
                                                         int sourceIndex, double originBeat, bool forceStepsToNotes = false);

    /** Detects lane-level controller/sustain/bend/program conflicts and same-key overlapping notes
        among multi-source events routed to a single target instrument. */
    void analyzeTargetConflicts (Id targetInstrument,
                                 const std::vector<PlannedNote>& notes,
                                 const std::map<int, std::vector<PlannedControl>>& controlsByLane,
                                 std::vector<LaneConflict>& outConflicts,
                                 std::vector<KeyOverlapWarning>& outOverlaps);

    /** Resolves multi-source controls for one lane according to the chosen conflict policy and simplifies them. */
    [[nodiscard]] std::vector<ControlPoint> resolveControlLane (int lane,
                                                                const std::vector<PlannedControl>& points,
                                                                ConflictResolution policy,
                                                                int preferredSourceIndex);

    /** Splits multi-instrument local events spanning `[0, totalLengthBeats]` into 1..N chunks each
        fitting `maxPatternSteps` (1024 beats), avoiding cuts through held notes where possible and
        carrying boundary controller state across chunk boundaries. */
    [[nodiscard]] std::vector<PlannedPatternChunk> splitIntoPatternChunks (
        const std::map<Id, PlannedLaneData>& localLanes,
        double originBeat,
        double totalLengthBeats,
        const std::string& baseName,
        bool roundUpToWholeSteps = true);

    /** Request for merging 2+ selected Arrangement MIDI pattern clips. */
    struct ClipMergeRequest
    {
        std::vector<Id> clipIds;
        MidiOutputMode outputMode = MidiOutputMode::oneClipKeepInstruments;
        Id targetInstrumentId = invalidId;           ///< required for oneClipOneInstrument unless creating new
        bool includeDrumsInPitched = false;          ///< pitched target excludes drum instruments unless enabled
        bool stripProgramChanges = true;             ///< oneClipOneInstrument removes program & bank-select CCs by default
        Id targetTrackId = invalidId;                ///< invalidId = create a new MIDI track
        SourceClipPolicy sourcePolicy = SourceClipPolicy::muteContributors;
        ConflictResolution conflictPolicy = ConflictResolution::keepFirst;
        int preferredConflictSource = 0;             ///< index into contributingClipIds for keepSourceIndex
        OverflowPolicy overflowPolicy = OverflowPolicy::reject;
        std::string outputName;
        bool allowPartialGroupEdit = false;
    };

    /** Pure preview and commit plan for Arrangement MIDI clip merge. */
    struct ClipMergePlan
    {
        bool valid = false;
        std::vector<std::string> blockers;
        std::vector<std::string> warnings;
        std::vector<Id> contributingClipIds;
        std::vector<Id> excludedMutedClipIds;
        std::vector<Id> unmutedDueToExclusionsClipIds;
        std::vector<std::string> sourceLabels;

        double originBeat = 0.0;
        double endBeat = 0.0;
        double lengthBeats = 0.0;
        int requiredSteps = 0;
        bool exceedsPatternLimit = false;
        int chunkCount = 0;
        int splitRetriggeredNotes = 0;

        int totalNotes = 0;
        int totalControlPoints = 0;
        int convertedStepCount = 0;
        int excludedDrumNotes = 0;
        int excludedMutedNotes = 0;
        bool skippedPlayableMaterial = false;

        std::vector<LaneConflict> conflicts;
        std::vector<KeyOverlapWarning> keyOverlaps;
        std::vector<ExclusionCount> exclusions;

        bool targetUsesNewTrack = true;
        Id resolvedTargetTrackId = invalidId;
        std::string targetTrackName;
        std::string resolvedOutputName;
        Id primaryInstrumentId = invalidId;

        std::vector<PlannedPatternChunk> chunks;
    };

    struct ClipMergeResult
    {
        bool ok = false;
        std::string error;
        std::string summary;
        Id trackId = invalidId;
        std::vector<Id> patternIds;
        std::vector<Id> clipIds;
        Id selectedInstrumentId = invalidId;
        std::vector<Id> mutedClipIds;
        int notes = 0;
        int controlPoints = 0;
        int convertedSteps = 0;
        int excludedDrumNotes = 0;
    };

    /** Pure preview: validates selection, computes exact scheduled events, detects conflicts/overflows,
        and builds chunks without mutating `song` or allocating permanent IDs. */
    [[nodiscard]] ClipMergePlan planClipMerge (const Project& song, const ClipMergeRequest& request);

    /** Materializes a validated ClipMergePlan onto `song`. Does not call `song.changed()` until complete.
        Never deletes source clips, never mutates source patterns, never mutes whole tracks or instruments. */
    [[nodiscard]] ClipMergeResult applyClipMerge (Project& song, const ClipMergePlan& plan, const ClipMergeRequest& request);
}
