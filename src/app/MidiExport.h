#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <map>
#include <string>
#include <vector>

namespace ms::app
{
    /** Options for whole-pattern Type 1 MIDI export (PR-06). Does not modify the source project. */
    struct PatternMidiExportOptions
    {
        std::map<model::Id, int> channelOverrides;        ///< optional explicit 1..16 output MIDI channel per instrument
        std::map<model::Id, int> builtInDrumKeyOverrides; ///< optional GM drum key (0..127) per built-in single drum voice
        bool includeSteps = true;                         ///< include active rack steps (with swing applied once)
    };

    struct PatternMidiExportTrackInfo
    {
        model::Id instrumentId = model::invalidId;
        std::string name;
        int baseChannel = 1;           ///< 1..16
        bool isDrumKit = false;
        bool isBuiltInDrumVoice = false;
        int mappedDrumKey = 60;
        int noteCount = 0;
        int stepCount = 0;
        int controlCount = 0;
        std::vector<int> usedChannels; ///< 1..16 including note colour offsets
        bool hasChannelCollision = false;
    };

    struct PatternMidiExportPlan
    {
        bool valid = false;
        std::vector<std::string> blockers;
        std::vector<std::string> warnings;
        double bpm = 120.0;
        int timeSigNumerator = 4;
        int timeSigDenominator = 4;
        double lengthBeats = 0.0;
        int endTick = 0;
        std::vector<PatternMidiExportTrackInfo> tracks;
        int totalNotes = 0;
        int totalStepNotes = 0;
        int totalControlPoints = 0;
        int excludedMutedNotes = 0;
        int excludedSlideNotes = 0;
        int unsupportedExpressionNotes = 0;
        bool hasChannelCollision = false;
        bool hasChannelShortage = false;
    };

    /** The piano roll's notes as a Standard MIDI File (ADR-0068, FL's "Export as MIDI file"):
        one instrument in one pattern, type 1, 480 ticks per quarter note. Track 1 holds the
        song's base tempo (tempo changes belong to the arrangement, not to a pattern) and effective
        meter, track 2 (named after the instrument) its notes and controller lanes. Notes play on
        the instrument's MIDI channel, each note colour one channel up from it; a General MIDI drum
        kit uses channel 10. Release velocities go on the note-offs. Muted notes and slide notes
        (which make no sound of their own) are left out. */
    [[nodiscard]] juce::MidiFile pianoRollMidi (const model::Project&, model::Id pattern, model::Id instrument);

    /** Writes pianoRollMidi() safely via a sibling temp file, verifying parseability before replacing `target`. */
    [[nodiscard]] core::Result exportPianoRollMidi (const model::Project&, model::Id pattern, model::Id instrument, const juce::File&);

    /** Plans a whole-pattern Standard MIDI Type 1 export (480 PPQ, conductor + one named track per
        instrument with musical data) without mutating `song` or writing to disk. */
    [[nodiscard]] PatternMidiExportPlan planPatternMidiExport (const model::Project&, model::Id pattern,
                                                               const PatternMidiExportOptions& = {});

    /** Builds a whole-pattern Standard MIDI Type 1 juce::MidiFile (PR-06). */
    [[nodiscard]] juce::MidiFile patternMidiFile (const model::Project&, model::Id pattern,
                                                  const PatternMidiExportOptions& = {},
                                                  PatternMidiExportPlan* outPlan = nullptr);

    /** Writes patternMidiFile() safely via a sibling temp file, verifying parseability before replacing `target`. */
    [[nodiscard]] core::Result exportPatternMidi (const model::Project&, model::Id pattern, const juce::File& target,
                                                  const PatternMidiExportOptions& = {},
                                                  PatternMidiExportPlan* outPlan = nullptr);

    /** Stage C4 (ADR-0150): Converts monophonic vocal PitchTune notes for `clipId` into a new
        tempo-map-aligned Pattern, Synth instrument, and arrangement MIDI track.
        When `includePitchBend` is true, writes residual cent offsets & curve anchors to
        `model::pitchBendLane` using a +/-2 semitone range with explicit 0.5 center reset at each note off. */
    struct VocalMidiBuildResult
    {
        model::Id patternId = model::invalidId;
        model::Id instrumentId = model::invalidId;
        model::Id trackId = model::invalidId;
        int noteCount = 0;
    };
    [[nodiscard]] VocalMidiBuildResult buildVocalMidiPattern (model::Project& song, model::Id clipId,
                                                              const std::vector<model::PitchTuneNote>& notes,
                                                              bool includePitchBend = false);
}
