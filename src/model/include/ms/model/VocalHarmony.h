#pragma once

#include <ms/model/Harmony.h>
#include <ms/model/Project.h>
#include <ms/model/Scales.h>

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/** F03 · Harmony Builder (ADR-0154):
    Pure C++20 vocal harmony generation model reusing ms::model::scale and ms::model::harmony.
    - Follows Song Info -> Key by default; never silently invents C major when key is unset.
    - Supports Chord-follow (using Project::chords chord lane, splitting held notes across chord changes)
      and Scale-follow modes, plus explicit chromatic/scale fallback reporting.
    - Supports 1 to 8 independent voices (above/below, chord/scale, octave, playable range,
      gain, pan, formant shift, deterministic timing variation/offset, independent mute and solo).
    - Skips ambiguous pitch, unvoiced sibilants/breaths, and silence explicitly. */
namespace ms::model::vocalHarmony
{
    inline constexpr int maxVoices = 8;

    enum class Mode
    {
        chordFollow = 0, ///< Next higher/lower chord tone from Project::chords (splits across chord changes)
        scaleFollow = 1  ///< Diatonic scale steps in active Song Info key (e.g. +2 = diatonic 3rd above)
    };

    enum class FallbackKind
    {
        none = 0,
        missingSongKey,              ///< Song Info key is unset (explicit Chromatic fallback; never invents C major)
        missingChordUsingScale,      ///< Chord-follow requested where chord lane is empty; fell back to Song Key scale
        missingKeyAndChordChromatic  ///< Both Song Info key and chord lane missing; explicit Chromatic interval fallback
    };

    struct LeadNoteInput
    {
        std::uint64_t id    = 0;
        double startSec     = 0.0;
        double endSec       = 0.0;
        float midi          = 60.0f; ///< analyzed or PitchTune-edited MIDI pitch
        float confidence    = 1.0f;  ///< 0..1 YIN pitch confidence
        float rmsDb         = -18.0f;
        bool isVoiced       = true;  ///< false for sibilants ('s'/'sh'), breaths, or silence
    };

    struct VoiceSpec
    {
        std::string name          = "High 3rd";
        bool enabled              = true;
        bool muted                = false;
        Mode mode                 = Mode::chordFollow;
        /** Signed step count:
            - chordFollow: +1 = next higher chord tone, +2 = 2nd higher, -1 = next lower chord tone, 0 = unison
            - scaleFollow: +2 = diatonic 3rd above, -2 = diatonic 3rd below, +4 = 5th above, etc. */
        int step                  = 1;
        int octaveOffset          = 0;     ///< -2..+2 octaves
        int minMidi               = 48;    ///< C3
        int maxMidi               = 84;    ///< C6
        float gainDb              = -6.0f; ///< -24..+6 dB
        float pan                 = 0.0f;  ///< -1..+1
        float formantShiftSt      = 0.6f;  ///< -6..+6 st
        float timingVariationMs   = 12.0f; ///< 0..35 ms deterministic micro-timing humanization
        // VS-14 8-voice extensions (backward-compatible trailing defaults; existing 1..4 voice configs stay intact)
        bool mute                 = false; ///< Alias for muted; either mute or muted mutes this voice
        bool solo                 = false; ///< Isolates soloed voices when one or more voices are soloed
        float formantSemitones    = 0.0f;  ///< Explicit formant override in semitones (-6..+6; 0 falls back to formantShiftSt)
        float timingOffsetMs      = 0.0f;  ///< Explicit signed timing offset in ms (-40..+40 ms) added to micro-timing

        [[nodiscard]] bool isMuted() const noexcept { return muted || mute; }
        [[nodiscard]] float effectiveFormantShiftSt() const noexcept
        {
            return std::abs (formantSemitones) > 1.0e-5f ? formantSemitones : formantShiftSt;
        }
        bool operator== (const VoiceSpec&) const = default;
    };

    struct BuilderConfig
    {
        bool followSongKey              = true;
        std::optional<scale::SongKey> manualKey; ///< Used only when followSongKey == false
        float minPitchConfidence        = 0.55f; ///< Notes below this are explicitly skipped as ambiguous
        /** Optional beat-range restriction (e.g. chorus-only). Disabled when rangeEndBeat <= rangeStartBeat. */
        double rangeStartBeat           = 0.0;
        double rangeEndBeat             = 0.0;
        /** Optional phrase/note ID whitelist; empty = all voiced notes in range. */
        std::vector<std::uint64_t> selectedNoteIds;
        std::uint32_t humanizeSeed      = 0xF03BEEFu; ///< Deterministic seed for repeatable exports
        std::vector<VoiceSpec> voices;
    };

    struct HarmonyNote
    {
        std::uint64_t sourceNoteId = 0;
        double startSec            = 0.0;
        double endSec              = 0.0;
        double startBeat           = 0.0;
        double endBeat             = 0.0;
        float sourceMidi           = 60.0f;
        int targetMidi             = 64;
        float shiftCents           = 400.0f;
        double timingOffsetSec     = 0.0;
        std::uint8_t velocity      = 90;
        FallbackKind fallbackUsed  = FallbackKind::none;
        std::string chordLabel;
    };

    struct VoicePlan
    {
        int voiceIndex = 0;
        VoiceSpec spec;
        std::vector<HarmonyNote> notes;
    };

    struct HarmonyPlan
    {
        std::optional<scale::SongKey> resolvedKey;
        std::string keyDisplay;                ///< e.g. "C major", "F# minor", or "No song key (Chromatic)"
        FallbackKind summaryFallback = FallbackKind::none;
        std::string fallbackBanner;            ///< Explicit human-readable fallback note (empty when none)
        int skippedAmbiguousCount    = 0;
        int skippedUnvoicedCount     = 0;
        int skippedOutOfRangeCount   = 0;
        std::vector<VoicePlan> voices;
    };

    /** Returns the default 4-voice backing harmony setup (preserved for backward compatibility). */
    [[nodiscard]] std::vector<VoiceSpec> defaultVoices();

    /** Returns the full 8-voice harmony setup (VS-14: 4 classic voices + 4 extended choir/stack voices). */
    [[nodiscard]] std::vector<VoiceSpec> defaultEightVoices();

    /** Computes a complete deterministic harmony plan from `leadNotes` aligned to `clipStartBeat`,
        using `project`'s Song Info key (when followSongKey is on) and `project.chords` chord lane. */
    [[nodiscard]] HarmonyPlan buildHarmonyPlan (const Project& project,
                                                double clipStartBeat,
                                                double clipAudioOffsetSec,
                                                const std::vector<LeadNoteInput>& leadNotes,
                                                const BuilderConfig& config);

    /** Returns the active chord at `beat` from `project.chords`, or std::nullopt if none covers `beat`. */
    [[nodiscard]] std::optional<ChordSymbol> activeChordAtBeat (const Project& project, double beat) noexcept;
}
