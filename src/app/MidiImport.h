#pragma once

#include <ms/core/Result.h>
#include <ms/model/MidiMerge.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ms::app
{
    struct MidiImportResult
    {
        int tracks = 0, notes = 0, skippedDrumNotes = 0;
        int controlPoints = 0;     ///< mod wheel, pedal, pitch bend ... values kept
        int patterns = 0;          ///< patterns made (one per part unless splitBars is set)
        double fileBpm = 0.0;      ///< first tempo in the file, 0 if none
        bool tempoAdopted = false;

        // Extended commit metadata (v5.1 Piano Roll & shared import)
        int excludedDrumNotes = 0;
        int unpairedNotes = 0;
        int ambiguousRepeatedNotes = 0;
        int droppedControls = 0;
        std::vector<model::Id> createdTrackIds;
        std::vector<model::Id> createdPatternIds;
        std::vector<model::Id> createdClipIds;
        std::vector<model::Id> createdInstrumentIds;
        model::Id selectedPatternId = model::invalidId;
        model::Id selectedInstrumentId = model::invalidId;
        model::Id selectedClipId = model::invalidId;
        std::vector<model::Id> addedNoteIds;
        double importedStartBeat = 0.0;
        double importedEndBeat = 0.0;
        std::vector<std::string> warnings;
        std::string summary;
    };

    /** One part of a MIDI file as the import will make it: a MIDI track and channel with notes. */
    struct MidiPart
    {
        model::MidiPartKey key;    ///< stable identity: (scanId, sourceTrack, channel)
        int sourceTrack = 0;       ///< 0-based SMF track index (display as sourceTrack + 1)
        std::string name;          ///< the track's name in the file (may be empty)
        std::string trackName;     ///< the name the new track gets
        int channel = 0;           ///< 0..15; 9 is General MIDI percussion
        int notes = 0;
        int program = -1;          ///< the program in force at the first note (-1: none given)
        double firstBeat = 0.0, lastBeat = 0.0;   ///< from the file start, in beats
        int unpairedNotes = 0;
        int ambiguousRepeatedNotes = 0;
        int droppedControls = 0;
        int controlPoints = 0;
        [[nodiscard]] bool drums() const noexcept { return channel == 9; }
    };

    /** The parts of a MIDI file, in the order the import makes them, and its first tempo. */
    struct MidiScan
    {
        std::uint64_t scanId = 0;
        size_t fileSizeBytes = 0;
        int fileType = 1;
        int ticksPerQuarter = 480;
        std::vector<MidiPart> parts;
        double fileBpm = 0.0;
        int tempoChangeCount = 0;
        int fileTimeSigNum = 4;
        int fileTimeSigDen = 4;
        bool hasFileTimeSig = false;
        std::string fallbackName;
        std::vector<std::string> warnings;
    };

    /** How a MIDI file is imported (ADR-0061). */
    struct MidiImportOptions
    {
        bool generalMidi = false;  ///< the General MIDI sounds are installed (see importMidiFile)
        /** 0: one pattern per part, as long as the part (up to model::maxPatternSteps, then
            more). Above 0: patterns of at most this many bars, silent stretches left out. */
        int splitBars = 0;
        /** The sound each part plays, by part index; a missing or empty entry is automatic.
            "synth:keys" (bass, lead, pad): a new built-in synth. "gm:<bank>:<program>": a new
            General MIDI sound or kit. "plugin:<path>": a new plugin instrument. "rack:<id>": an
            instrument already in the song (not a single drum voice). */
        std::vector<std::string> sounds;
        /** With exactly one part, its clips go on this track (one that holds clips and no
            audio clips) instead of a new one. A track with a default name takes the part's. */
        model::Id targetTrack = model::invalidId;
        /** The song tempo (ADR-0089). automatic: the file's tempo (and tempo changes) is taken only
            when the arrangement is empty. useFile: always taken. keepSong: never; the notes keep
            their beats and play at the song's tempo. */
        enum class Tempo { automatic, useFile, keepSong };
        Tempo tempo = Tempo::automatic;
    };

    enum class MidiImportEntry
    {
        arrangement,
        pianoRoll
    };

    /** Typed request for the shared MIDI import preview & commit contract. */
    struct MidiImportPlanRequest
    {
        MidiImportEntry entry = MidiImportEntry::arrangement;
        double anchorBeat = 0.0;
        bool alignFirstNote = false;

        // Arrangement output mode (ignored for Piano Roll, which always targets a pattern)
        model::MidiOutputMode outputMode = model::MidiOutputMode::separateTracks;

        // Piano Roll pattern edit mode
        model::PatternEditMode patternEditMode = model::PatternEditMode::blend;
        bool makeIndependentCopy = false;
        bool confirmReplaceInstrument = false;

        // Destination identity
        model::Id targetTrackId = model::invalidId;
        model::Id targetClipId = model::invalidId;
        model::Id targetPatternId = model::invalidId;
        model::Id targetInstrumentId = model::invalidId;
        std::string oneInstrumentSoundSpec;

        // Part selection & per-part sound overrides keyed by stable MidiPartKey
        bool usePartFilter = false;
        std::vector<model::MidiPartKey> selectedParts;
        std::map<model::MidiPartKey, std::string> partSounds;

        // Sound, drum, program & conflict policies
        bool generalMidi = false;
        int splitBars = 0;   ///< honoured only in Separate tracks mode
        MidiImportOptions::Tempo tempo = MidiImportOptions::Tempo::automatic;
        bool includeDrumsInPitched = false;
        bool stripProgramChangesInOneInstrument = true;
        model::ConflictResolution conflictPolicy = model::ConflictResolution::keepFirst;
        int preferredConflictSource = 0;
        model::OverflowPolicy overflowPolicy = model::OverflowPolicy::reject;
    };

    struct ParsedMidiPayload;   // opaque immutable parsed events shared by preview & commit

    /** Pure preview and commit plan computed from scanned MIDI bytes and live project state. */
    struct MidiImportPlan
    {
        bool valid = false;
        std::vector<std::string> blockers;
        std::vector<std::string> warnings;
        std::vector<model::ExclusionCount> exclusions;
        std::vector<model::LaneConflict> conflicts;
        std::vector<model::KeyOverlapWarning> keyOverlaps;

        MidiScan scan;
        std::vector<MidiPart> includedParts;

        // Timing & capacity
        double commonOffsetBeat = 0.0;
        double startBeat = 0.0;
        double endBeat = 0.0;
        double lengthBeats = 0.0;
        int requiredSteps = 0;
        bool exceedsPatternLimit = false;
        int chunkCount = 0;
        int splitRetriggeredNotes = 0;

        // Counts
        int totalNotes = 0;
        int totalControlPoints = 0;
        int excludedDrumNotes = 0;
        int skippedUnsupportedDrumNotes = 0;
        int unpairedNotes = 0;
        int ambiguousRepeatedNotes = 0;
        int droppedControls = 0;
        int trackCount = 0;
        int patternCount = 0;
        int clipCount = 0;
        int builtInDrumVoiceLanes = 0;

        // Destination preview details
        bool usesTargetTrack = false;
        model::Id resolvedTargetTrackId = model::invalidId;
        std::string destinationSummary;
        std::vector<std::string> resolvedPartSoundDescriptions;

        // Piano Roll safety details
        int patternReferenceCount = 0;
        bool recommendIndependentCopy = false;
        bool extendsBeyondActiveClip = false;
        int existingNotesToReplace = 0;
        int existingStepsToReplace = 0;
        int existingControlsToReplace = 0;

        // Tempo details (Arrangement only)
        bool tempoWillAdopt = false;
        bool willReplaceTempoPoints = false;

        // Immutable parsed payload retained from scan so commit uses exact previewed data
        std::shared_ptr<const ParsedMidiPayload> payload;
    };

    /** Case-insensitive .mid / .midi check. */
    [[nodiscard]] bool isMidiFileExtension (const juce::File& file) noexcept;

    /** Builds a pure preview + commit plan from in-memory MIDI bytes without mutating `song`. */
    [[nodiscard]] core::Result planMidiImportData (const void* data, size_t size, const std::string& fallbackName,
                                                   const model::Project& song, const MidiImportPlanRequest& request,
                                                   MidiImportPlan& outPlan);

    /** Builds a pure preview + commit plan from a MIDI file without mutating `song`. */
    [[nodiscard]] core::Result planMidiImportFile (const juce::File& file, const model::Project& song,
                                                   const MidiImportPlanRequest& request, MidiImportPlan& outPlan);

    /** Commits a validated MidiImportPlan to `song` using the exact previewed payload. */
    [[nodiscard]] core::Result applyMidiImportPlan (model::Project& song, const MidiImportPlan& plan,
                                                    const MidiImportPlanRequest& request, MidiImportResult& out);

    /** Legacy overloads (preserved unchanged for existing callers and tests). */
    [[nodiscard]] core::Result importMidiFile (const juce::File&, model::Project&, double atBeat, MidiImportResult&,
                                               const MidiImportOptions&);
    [[nodiscard]] core::Result importMidiFile (const juce::File&, model::Project&, double atBeat, MidiImportResult&,
                                               bool generalMidi = false);

    [[nodiscard]] core::Result importMidiData (const void* data, size_t size, const std::string& fallbackName,
                                               model::Project&, double atBeat, MidiImportResult&, const MidiImportOptions&);
    [[nodiscard]] core::Result importMidiData (const void* data, size_t size, const std::string& fallbackName,
                                               model::Project&, double atBeat, MidiImportResult&, bool generalMidi = false);

    [[nodiscard]] core::Result scanMidiFile (const juce::File&, MidiScan&);
    [[nodiscard]] core::Result scanMidiData (const void* data, size_t size, const std::string& fallbackName, MidiScan&);
}
