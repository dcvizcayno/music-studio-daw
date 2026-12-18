#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

/** Mr Vocal PitchTune (evolved from B1 Mr AutoPitch, ADR-0140 / ADR-0150):
    Real-time deterministic monophonic vocal pitch correction with Automatic Song Info Key Sync,
    vibrato retention, slide protection, sustain release, voice range bounds, sibilant/breath guard,
    and fixed 768-sample (~16.0 ms @ 48 kHz) APDC latency.
    Preserves stored effect ID "mrAutoPitch" and all legacy parameter IDs (0..19) for backward
    project, preset and automation compatibility. */
namespace ms::dsp::mrAutoPitch
{
    inline constexpr int reportedLatencySamples = 768;

    inline constexpr int keyIndex            = 0;   ///< Choice: C..B (0..11, default 0 = C)
    inline constexpr int scaleIndex          = 1;   ///< Choice: Chromatic|Major|Minor|Pent Major|Pent Minor|Custom|Harmonic Minor (default 1 = Major)
    inline constexpr int noteBaseIndex       = 2;   ///< note0..note11 (12 toggles, indices 2..13)
    inline constexpr int retuneMsIndex       = 14;  ///< Retune time: 0..400 ms (default 65 ms)
    inline constexpr int strengthIndex       = 15;  ///< Amount / correction strength: 0..1 (default 0.70)
    inline constexpr int toleranceIndex      = 16;  ///< Free zone: 0..50 ct (default 10 ct)
    inline constexpr int smoothIndex         = 17;  ///< Slide protection: 0..1 (default 0.55)
    inline constexpr int voicingGateIndex    = 18;  ///< Voiced confidence threshold: 0.2..0.9 (default 0.55)
    inline constexpr int refHzIndex          = 19;  ///< Local A4 reference: 430..450 Hz (default 440 Hz)
    inline constexpr int followSongKeyIndex  = 20;  ///< Toggle: 0 = Manual, 1 = Follow Song Info (default 1; legacy songs load as 0)
    inline constexpr int voiceRangeIndex     = 21;  ///< Choice: Auto|Low|Mid|High (default 0 = Auto)
    inline constexpr int sustainReleaseIndex  = 22;  ///< Sustain release: 0..1 (default 0.45)
    inline constexpr int vibratoKeepIndex     = 23;  ///< Vibrato retention: 0..1 (default 0.85)
    inline constexpr int outputDbIndex        = 24;  ///< Output trim: -12..+12 dB (default 0 dB)
    inline constexpr int formantPreserveIndex = 25;  ///< Toggle: 0 = Off, 1 = Preserve vocal formants (default 1, Stage C3)
    inline constexpr int formantShiftIndex    = 26;  ///< Manual formant shift: -6..+6 semitones (default 0 st, Stage C3)
    inline constexpr int vocalProfileIndex    = 27;  ///< Choice: Legacy|Bass|Baritone|Tenor|Alto|Mezzo Soprano|Soprano|Generic (default 0 = Legacy)

    /** Resolves effective detector search bounds in Hz for legacy `voiceRange` (0..3) and
        v5.1 `vocalProfile` (0 = Legacy, 1..7 = Bass..Generic). */
    void vocalRangeBoundsHz (int voiceRangeChoice, int vocalProfileChoice, double& minHz, double& maxHz) noexcept;

    /** 12-bit allowed pitch-class bitmask (bit 0 = C .. bit 11 = B) for a preset scale (0..4, 6). */
    [[nodiscard]] std::uint16_t scaleMask (int keyRoot, int scaleChoice) noexcept;

    /** Effective Song Info key state pushed atomically from the host (never parsed on the audio thread). */
    struct LinkedSongKey
    {
        bool hasSongKey = false;
        int tonic = 0;                 ///< 0..11 (C..B)
        int modeId = 0;                ///< model::scale::Mode index (0..9)
        std::uint16_t mask = 0x0FFFu;  ///< 12-bit allowed pitch-class mask (0x0FFF when unset)
    };

    inline constexpr int traceCapacity = 64;

    struct TraceSample
    {
        bool voiced = false;
        float inputMidi = -1.0f;       ///< measured input MIDI note
        float targetMidi = -1.0f;      ///< effective target MIDI note (input + appliedCents/100)
    };

    struct Telemetry
    {
        bool voiced = false;
        bool followingSongKey = true;
        bool songKeyAssigned = false;
        bool multiVoiceWarning = false;
        float confidence = 0.0f;
        float detectedMidi = -1.0f;    ///< continuous measured MIDI note (e.g. 69.30 for A4 +30 ct)
        float detectedHz = 0.0f;       ///< continuous measured frequency in Hz (same tap as detectedMidi)
        float refHz = 440.0f;          ///< A4 reference frequency active during measurement
        int targetMidi = -1;           ///< quantized allowed target MIDI note
        float appliedCents = 0.0f;     ///< active pitch shift applied in cents
        float vibratoScore = 0.0f;     ///< 0..1 detected periodic vibrato activity
        std::uint16_t effectiveMask = 0x0FFFu;
        std::uint64_t sequence = 0;    ///< monotonic snapshot counter for coherent UI reads
        std::array<TraceSample, traceCapacity> trace {};
        int traceCount = 0;            ///< valid oldest-to-newest samples in `trace`
    };

    /** Publishes the owning project's Song Info key atomically for the next audio block boundary.
        Safe to call from message/background threads (playback, freeze, offline export). */
    void applyLinkedSongKey (Effect& fx, bool hasSongKey, int tonic, int modeId, std::uint16_t mask) noexcept;
    [[nodiscard]] LinkedSongKey readLinkedSongKey (const Effect& fx) noexcept;

    /** Returns true if `paramId` belongs to the key/scale/reference group that character presets
        must preserve without overriding (followSongKey, key, scale, note0..note11, refHz). */
    [[nodiscard]] bool isKeyOrRefParamId (std::string_view paramId) noexcept;

    /** Returns true if `paramId` is one of the 7 character preset parameters
        (retuneMs, strength, tolerance, smooth, voicingGate, sustainRelease, vibratoKeep). */
    [[nodiscard]] bool isCharacterPresetParamId (std::string_view paramId) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
}
