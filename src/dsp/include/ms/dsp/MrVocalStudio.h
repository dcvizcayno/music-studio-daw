#pragma once

#include <ms/dsp/Effects.h>
#include <ms/dsp/MrSoother.h>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Mr. Vocal Studio (ADR-0194):
    One-insert modular vocal production rack with up to 16 reorderable internal stages,
    real processor reuse (including optional 03b Mr. Soother with standalone parity),
    30 outer automatable parameters (18 globals + 6 Primary macros + 6 Creative macros),
    low-latency causal Tracking Mode (~2.0 ms / 96 samples @ 48 kHz), click-free Solo & Link,
    Vocal Stabilizer (VS-16), Adaptive Breath Control (VS-17), causal Live Reverse Swell / Stutter,
    and printable-ASCII atomic state persistence (<= 64 KB). */
namespace ms::dsp::mrVocalStudio
{
    inline constexpr int maxSlots = 16;
    inline constexpr int defaultPopulatedSlots = 13; // 12 core stages + optional bypassed 03b mrSoother
    inline constexpr int paramCount = 30;
    inline constexpr int waveformPoints = 128;
    inline constexpr int maxStateBytes = 65536;
    inline constexpr int trackingTunerLatencySamples = 96; // 2.0 ms @ 48 kHz (inside 1.5..3.0 ms target)

    // ---- 30 Outer Automatable Parameters (never renumber) ----------------------------------------
    inline constexpr int inputTrimDbIndex        = 0;  ///< -24..24 dB, def 0
    inline constexpr int outputTrimDbIndex       = 1;  ///< -24..24 dB, def 0
    inline constexpr int ceilingEnabledIndex     = 2;  ///< toggle, def 0
    inline constexpr int ceilingDbIndex          = 3;  ///< -6..0 dB, def -1.0
    inline constexpr int trackingModeIndex       = 4;  ///< Mixing|Tracking, def 0
    inline constexpr int analyzerMixIndex        = 5;  ///< 0..100 %, def 100
    inline constexpr int matchStrengthIndex      = 6;  ///< 0..100 %, def 100
    inline constexpr int levelMatchAuditionIndex = 7;  ///< toggle, def 0
    inline constexpr int voiceRegisterIndex      = 8;  ///< Auto|Low|Mid|High, def 0
    inline constexpr int followSongKeyIndex      = 9;  ///< toggle, def 1
    inline constexpr int manualKeyIndex          = 10; ///< C..B, def 0
    inline constexpr int manualScaleIndex        = 11; ///< Chromatic..Pentatonic Minor, def 1
    inline constexpr int stabilizerStrengthIndex = 12; ///< 0..100 %, def 0
    inline constexpr int stabilizerSpeedIndex    = 13; ///< 10..500 ms log, def 120
    inline constexpr int breathAttenDbIndex      = 14; ///< 0..24 dB, def 0
    inline constexpr int breathSensIndex         = 15; ///< 0..100 %, def 50
    inline constexpr int swellAmountIndex        = 16; ///< 0..100 %, def 0
    inline constexpr int stutterRateIndex        = 17; ///< 1/4|1/8|1/16|1/32, def 2

    // Primary Macro Bank (18..23)
    inline constexpr int macroWarmthIndex        = 18; ///< 0..100 %, def 0
    inline constexpr int macroPresenceIndex      = 19; ///< 0..100 %, def 0
    inline constexpr int macroAirIndex           = 20; ///< 0..100 %, def 0
    inline constexpr int macroCompIndex          = 21; ///< 0..100 %, def 0
    inline constexpr int macroDeEsserIndex       = 22; ///< 0..100 %, def 0
    inline constexpr int macroDriveIndex         = 23; ///< 0..100 %, def 0

    // Creative Macro Bank (24..29)
    inline constexpr int macroTuneIndex          = 24; ///< 0..100 %, def 0
    inline constexpr int macroWidthIndex         = 25; ///< 0..100 %, def 0
    inline constexpr int macroSpaceIndex         = 26; ///< 0..100 %, def 0
    inline constexpr int macroPunchIndex         = 27; ///< 0..100 %, def 0
    inline constexpr int macroMotionIndex        = 28; ///< 0..100 %, def 0
    inline constexpr int macroMixIndex           = 29; ///< 0..100 %, def 100

    // Tracking substitution flags reported in Telemetry::trackingSubstitutionsMask
    inline constexpr std::uint32_t subPitchTrackingPath     = 1u << 0;
    inline constexpr std::uint32_t subSootherLowLatency     = 1u << 1;
    inline constexpr std::uint32_t subFabPiZeroLatency      = 1u << 2;
    inline constexpr std::uint32_t subLimiterZeroLatency    = 1u << 3;
    inline constexpr std::uint32_t subReverseSwellBypassed  = 1u << 4;
    inline constexpr std::uint32_t subDenoiseBypassed       = 1u << 5;

    /** Built-in child stage type ID for causal Live Reverse Swell + tempo-grid Stutter (stage 11). */
    inline constexpr const char* reverseSwellTypeId = "reverseSwell";

    /** Stable definition of one slot inside the 16-slot internal rack. */
    struct ChildNodeSpec
    {
        std::string childId;                         ///< Stable unique ID preserved across reorders
        std::string effectType;                      ///< Registered EffectType string or "reverseSwell"
        std::string label;                           ///< Display label
        bool bypassed = true;                        ///< Default dry on Init
        bool macroLinked = true;                     ///< Participates in macro bank modulation
        bool locked = false;                         ///< Protected from assistant / preset / analysis edits
        std::map<std::string, float> params;         ///< Native child parameter ID -> base value
        std::map<std::string, float> macroOffsets;   ///< Jump-free offsets recalculated on relink
        std::string childState;                      ///< Nested child saveState()/loadState() blob (e.g. mrSoother)
        bool opaqueUnknown = false;                  ///< Future unknown node preserved as bypassed data

        bool operator== (const ChildNodeSpec&) const = default;
    };

    /** Snapshot used by A/B slots and immutable Restore points. */
    struct RackSnapshot
    {
        std::array<float, paramCount> outerParams {};
        std::vector<ChildNodeSpec> children;
        bool valid = false;
    };

    /** Complete serializable state of Mr. Vocal Studio (saveState / loadState). */
    struct RackState
    {
        int schemaVersion = 1;
        int activeWorkspace = 0;       ///< 0..5 (Vocal Desk .. Preset Library)
        int activeMacroBank = 0;       ///< 0 Primary, 1 Creative
        int activeAbSlot = 0;          ///< 0 A, 1 B
        std::string activePresetId;
        std::string singerProfileName;
        std::string customFlowEncoded;
        std::vector<ChildNodeSpec> children;
        RackSnapshot slotA;
        RackSnapshot slotB;
    };

    /** Per-child real-time telemetry reported in Telemetry. */
    struct ChildTelemetry
    {
        bool active = false;
        bool bypassed = true;
        bool soloed = false;
        float gainReductionDb = 0.0f;
        int latencySamples = 0;
        float latencyMs = 0.0f;
    };

    /** Lock-free telemetry snapshot written by the audio thread. */
    struct Telemetry
    {
        std::array<float, waveformPoints> inputWave {};
        std::array<float, waveformPoints> outputWave {};
        bool voiced = false;
        float detectedPitchHz = 0.0f;
        float detectedMidi = -1.0f;
        int targetMidi = -1;
        float pitchConfidence = 0.0f;
        float inputVuDbL = -120.0f, inputVuDbR = -120.0f;
        float outputVuDbL = -120.0f, outputVuDbR = -120.0f;
        float inputPeakDbL = -120.0f, inputPeakDbR = -120.0f;
        float outputPeakDbL = -120.0f, outputPeakDbR = -120.0f;
        bool clipL = false, clipR = false;
        int childCount = 0;
        std::array<ChildTelemetry, maxSlots> children {};
        int totalLatencySamples = 0;
        float totalLatencyMs = 0.0f;
        bool trackingActive = false;
        std::uint32_t trackingSubstitutionsMask = 0;
        float levelMatchOffsetDb = 0.0f;            ///< Bounded +/-6 dB audition offset
        bool levelMatchRefusedSilence = false;
        float stabilizerTiltDb = 0.0f;              ///< Live broad tonal tilt correction
        float breathReductionDb = 0.0f;             ///< Live breath attenuation (<= 0 dB)
        mrSoother::KeyStatus sootherKeyStatus = mrSoother::KeyStatus::internal;
        float sootherDeepestCutDb = 0.0f;
        bool bypassed = false;
    };

    // ---- Core factory & specs --------------------------------------------------------------------
    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;

    /** Default 13-stage layout (12 core stages + optional bypassed 03b mrSoother), all bypassed for dry Init. */
    [[nodiscard]] RackState defaultRackState();

    /** Validates whether an effectType string is allowed inside Mr. Vocal Studio (rejects self-nesting & external binaries). */
    [[nodiscard]] bool isAllowedChildType (std::string_view typeId) noexcept;

    // ---- Rack configuration API (non-audio thread; publishes lock-free to process()) -------------
    [[nodiscard]] RackState readRackState (const Effect&);
    /** Validates and atomically applies `state`; returns false and leaves rack unchanged if invalid. */
    bool applyRackState (Effect&, const RackState& state, std::string* errorOut = nullptr);

    /** Inserts a new child stage (rejects when at maxSlots or invalid type). Returns new childId or empty. */
    [[nodiscard]] std::string insertChild (Effect&, std::string_view effectType, int insertIndex = -1, std::string* errorOut = nullptr);
    bool removeChild (Effect&, std::string_view childId);
    bool moveChild (Effect&, std::string_view childId, int newIndex);
    [[nodiscard]] std::string duplicateChild (Effect&, std::string_view childId, std::string* errorOut = nullptr);
    bool replaceChild (Effect&, std::string_view childId, std::string_view newEffectType, std::string* errorOut = nullptr);

    bool setChildBypass (Effect&, std::string_view childId, bool bypassed);
    bool setChildLocked (Effect&, std::string_view childId, bool locked);
    bool setChildParam (Effect&, std::string_view childId, std::string_view paramId, float value);
    [[nodiscard]] std::optional<float> getChildParam (const Effect&, std::string_view childId, std::string_view paramId);
    bool setChildState (Effect&, std::string_view childId, std::string_view childStateBlob);
    [[nodiscard]] std::string getChildState (const Effect&, std::string_view childId);

    /** VS-11 Link/Unlink: preserves audible parameter value on unlink and recalculates jump-free offset on relink. */
    bool setChildMacroLinked (Effect&, std::string_view childId, bool linked);

    /** Recalls a built-in module preset (e.g. any of the 44 mrSoother presets) onto one child without
        touching parent preset, unrelated modules, key, tempo, locks or bypass. */
    bool applyChildPreset (Effect&, std::string_view childId, std::string_view presetId);

    /** Returns the effective audible parameter value (base + macro delta + offset) for a child parameter. */
    [[nodiscard]] float effectiveChildParam (const Effect&, std::string_view childId, std::string_view paramId);

    // ---- Temporary audition & live host controls (lock-free, never saved in state/presets) -------
    void setBypass (Effect&, bool bypassed) noexcept;
    [[nodiscard]] bool isBypassed (const Effect&) noexcept;
    void resetClip (Effect&) noexcept;

    /** VS-11 Advanced Solo: isolates one child by stable childId (empty clears solo). Never persisted. */
    void setSoloChild (Effect&, std::string_view childId);
    [[nodiscard]] std::string soloChildId (const Effect&);

    /** Section 4.1 Mr. Soother child monitor controls (temporary, cleared on exit/A-B/load/export). */
    void setSootherAudition (Effect&, std::string_view childId, mrSoother::AuditionMode mode, int listenBand = 0);
    void clearTemporaryMonitorModes (Effect&) noexcept;

    /** Publishes the owning project's Song Info key atomically to the rack and its PitchTune child. */
    void applyLinkedSongKey (Effect&, bool hasSongKey, int tonic, int modeId, std::uint16_t mask) noexcept;

    /** Copies active state into A/B slot or switches slots (clears temporary monitor modes). */
    void captureAbSlot (Effect&, int slot);
    void switchAbSlot (Effect&, int slot);
    void copyAbSlot (Effect&, int fromSlot, int toSlot);

    // ---- Atomic printable-ASCII state codec (0x20..0x7E, <= 64 KB) -------------------------------
    [[nodiscard]] std::string encodeState (const RackState&);
    /** Atomic decode: returns false and leaves `out` untouched on malformed/oversized/recursive/unknown-version input. */
    bool decodeState (std::string_view text, RackState& out, std::string* warningOrErrorOut = nullptr);

    /** True if `paramId` belongs to the key/scale/follow group preserved across character preset changes. */
    [[nodiscard]] bool isKeyOrFollowParamId (std::string_view paramId) noexcept;
}
