#pragma once

#include <ms/dsp/MrVocalStudio.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Local-first vocal analysis, Smart Key Finder, Full-Chain Reference Match,
    12 Vocal Moments, Custom Assistant Flow, Singer Profiles and Portable Exchange
    for Mr. Vocal Studio (ADR-0194, VS-01..VS-20). Pure C++20, zero network/cloud dependency. */
namespace ms::dsp::mrVocalStudio
{
    // ==============================================================================================
    // VS-01, VS-02, VS-03, VS-06, VS-07, VS-10 : Smart Vocal Analyze
    // ==============================================================================================
    struct CorrectiveBandProposal
    {
        std::string ownerId;       ///< Stable generated-band tag (re-analysis updates without duplicating)
        float freqHz = 1000.0f;
        float gainDb = 0.0f;       ///< Negative for narrow cuts, small positive for optional broad fill
        float q = 4.0f;
        float dynamicRangeDb = 0.0f;
        bool isBroadFill = false;
        std::string reason;
    };

    struct AnalyzeOptions
    {
        float existingClipGainDb = 0.0f;
        float targetActiveRmsDb = -18.0f;
        bool existingLeadChainPresent = false;
        bool vocalsBusSootherActive = false;
        bool vocalsBusSootherBypassed = false;
    };

    struct VocalTakeAnalysis
    {
        bool valid = false;
        bool cancelled = false;
        std::string rejectionReason;

        double durationSec = 0.0;
        float activeRmsDb = -120.0f;
        float peakDb = -120.0f;
        float crestDb = 0.0f;
        float noiseFloorDb = -90.0f;
        float proposedInputTrimDb = 0.0f;       ///< Bounded [-12, +12] dB, respects clip gain & headroom
        bool duplicateChainWarning = false;

        // VS-03 Vocal Profiling (zero gender/identity inference)
        float voicedRatio = 0.0f;
        float voicedLowMidi = -1.0f;
        float voicedMedianMidi = -1.0f;
        float voicedHighMidi = -1.0f;
        int suggestedRegister = 0;              ///< 0 Auto, 1 Low, 2 Mid, 3 High
        float registerConfidence = 0.0f;        ///< 0..1
        float brightnessDb = 0.0f;              ///< High vs mid spectral tilt
        float proximityDb = 0.0f;               ///< Low-mid (120..300 Hz) excess

        // VS-06 Sibilance Calibration
        bool sibilanceDetected = false;
        float sibilanceFreqHz = 6800.0f;
        float sibilanceConfidence = 0.0f;
        float proposedDeEsserThreshDb = -26.0f;
        float proposedDeEsserRangeDb = -4.0f;

        // VS-07 Corrective Auto EQ (0..5 narrow dynamic cuts + at most 1 broad fill)
        std::vector<CorrectiveBandProposal> correctiveCuts;   ///< size 0..5
        std::optional<CorrectiveBandProposal> broadFill;

        // Section 4.1 Mr. Soother moving-resonance proposal (ALWAYS starts unchecked / disabled)
        bool movingResonanceDetected = false;
        float movingResonanceFreqHz = 0.0f;
        float movingResonanceConfidence = 0.0f;
        bool proposeSootherEnabled = false;     ///< Always false by default (explicit opt-in required)
        float sootherCandidateDepth = 0.0f;
        float sootherCandidateMaxCutDb = 3.0f;
        std::string sootherConflictNotice;

        // Secondary observations
        bool proposeVocalRider = false;
        bool proposeBreathControl = false;
        float proposedBreathAttenDb = 0.0f;
        int breathEventCount = 0;
        int plosiveEventCount = 0;

        // Suggested Primary Macro starting points
        float suggestedWarmth = 0.0f;
        float suggestedPresence = 0.0f;
        float suggestedAir = 0.0f;
        float suggestedComp = 0.0f;
        float suggestedDeEsser = 0.0f;
    };

    struct AnalysisApplySelection
    {
        bool applyTrim = true;
        bool applyAutoEq = true;
        bool applyDeEsser = true;
        bool applyMacros = true;
        bool applySoother = false; ///< Opt-in only
        bool applyBreath = false;
    };

    [[nodiscard]] VocalTakeAnalysis analyzeVocalTake (const float* left, const float* right, int numSamples,
                                                      double sampleRate, const AnalyzeOptions& options = {},
                                                      const std::atomic<bool>* cancel = nullptr);

    /** Non-accumulating 0..100% Analyzer Mix interpolation from immutable `baseline` to `analysis`.
        At analyzerMix01 == 0.0, restores exact baseline; at 1.0 reaches full proposal. */
    [[nodiscard]] RackState buildAnalysisBlendedState (const RackState& baseline,
                                                       const std::array<float, paramCount>& baselineOuter,
                                                       const VocalTakeAnalysis& analysis,
                                                       float analyzerMix01,
                                                       const AnalysisApplySelection& selection,
                                                       std::array<float, paramCount>& outOuter);

    // ==============================================================================================
    // VS-13 : Smart Key Finder (local Chroma Krumhansl-Schmuckler)
    // ==============================================================================================
    struct KeyCandidate
    {
        int tonic = 0;                ///< 0..11 (C..B)
        int scaleIndex = 1;           ///< 1 = Major, 2 = Minor (matches manualScale choices)
        std::string name;             ///< e.g. "A Minor", "C Major"
        float confidence = 0.0f;      ///< 0..1
        bool isRelativeAlternative = false;
    };

    struct AudioKeyAnalysis
    {
        bool valid = false;
        bool ambiguous = false;
        bool percussiveOrNoise = false;
        bool silent = false;
        std::string notice;
        std::vector<KeyCandidate> candidates; ///< Ranked best-first (with relative major/minor alternative)
    };

    [[nodiscard]] AudioKeyAnalysis detectAudioKey (const float* left, const float* right, int numSamples,
                                                   double sampleRate, const std::atomic<bool>* cancel = nullptr);

    // ==============================================================================================
    // VS-08, VS-09 : Full-Chain Reference Match (renders detached MrVocalStudio candidate!)
    // ==============================================================================================
    enum class MatchVerdict : int
    {
        matched = 0,
        closer,
        further,
        noChange,
        insufficientEvidence
    };

    [[nodiscard]] const char* matchVerdictLabel (MatchVerdict) noexcept;

    struct ReferenceChangeItem
    {
        std::string id;
        std::string section;          ///< "Tone", "Dynamics", "Sibilance", "Reverb", "Delay", "Resonance"
        std::string label;
        float beforeValue = 0.0f;
        float proposedValue = 0.0f;
        std::string unit;
        bool included = true;
    };

    struct ReferenceDistanceRow
    {
        std::string dimension;        ///< "Tonal Balance", "Dynamics", "Sibilance", "Reverb Tail", "Echo Timing"
        float beforeDistance = 0.0f;
        float afterDistance = 0.0f;
        float confidence = 0.0f;      ///< 0..1
        MatchVerdict verdict = MatchVerdict::noChange;
        std::string detail;
    };

    struct ReferenceMatchOptions
    {
        float matchStrength01 = 1.0f;
        bool includeTone = true;
        bool includeDynamics = true;
        bool includeSibilance = true;
        bool includeReverb = true;
        bool includeDelay = true;
        bool allowSootherAdjust = false; ///< Held unchanged by default per Section 4.1
    };

    struct ReferenceMatchReport
    {
        bool valid = false;
        bool cancelled = false;
        std::string notice;
        float loudnessDiffLu = 0.0f;     ///< Separate readout (ref - user)
        std::vector<ReferenceChangeItem> whatChanges;
        std::vector<ReferenceDistanceRow> howClose;
        RackState proposedState;
        std::array<float, paramCount> proposedOuter {};
        RackState restoreState;
        std::array<float, paramCount> restoreOuter {};
    };

    [[nodiscard]] ReferenceMatchReport computeReferenceMatch (
        const float* userL, const float* userR, int userSamples,
        const float* refL, const float* refR, int refSamples,
        double sampleRate,
        const RackState& baselineState,
        const std::array<float, paramCount>& baselineOuter,
        const ReferenceMatchOptions& options = {},
        const std::atomic<bool>* cancel = nullptr);

    // ==============================================================================================
    // VS-15 : 12 Vocal Moments (reversible phrase/word/syllable processing)
    // ==============================================================================================
    enum class MomentKind : int
    {
        lastWordEcho = 0,
        emotionalBloom,
        whisperShadow,
        reverseEntrance,
        telephoneWord,
        stutter,
        octaveDrop,
        octaveLift,
        stereoThrow,
        tapeStop,
        underwater,
        choirBloom
    };

    inline constexpr int momentCount = 12;

    struct MomentInfo
    {
        MomentKind kind;
        const char* id;
        const char* name;
        const char* description;
        float defaultPreRollSec;
        float defaultTailSec;
        float defaultFadeMs;
    };

    [[nodiscard]] const std::array<MomentInfo, momentCount>& allMoments() noexcept;
    [[nodiscard]] const MomentInfo& momentInfo (MomentKind) noexcept;

    struct MomentSpec
    {
        MomentKind kind = MomentKind::lastWordEcho;
        int startSample = 0;
        int endSample = 0;
        float wetMix = 0.65f;         ///< 0..1
        float fadeMs = 15.0f;         ///< Entry/exit crossfade
        float preRollSec = 0.0f;      ///< >0 used by Reverse Entrance (clamped to clip start)
        float tailSec = 1.2f;         ///< Tail extension past endSample
        int stutterDivision = 2;      ///< 0=1/4, 1=1/8, 2=1/16, 3=1/32
        bool bypassed = false;
    };

    struct MomentRenderResult
    {
        bool ok = false;
        int actualStartSample = 0;
        int actualEndSample = 0;      ///< Includes tail extension
        std::vector<float> left;
        std::vector<float> right;
    };

    [[nodiscard]] MomentRenderResult renderVocalMoment (const float* srcL, const float* srcR, int totalSamples,
                                                        double sampleRate, double bpm, const MomentSpec& spec);

    // ==============================================================================================
    // VS-18 : Custom Assistant Flow
    // ==============================================================================================
    enum class FlowStepKind : int
    {
        analyze = 0,
        trim,
        tune,
        cleanup,
        resonance,
        dynamics,
        color,
        space,
        review
    };

    struct FlowStep
    {
        FlowStepKind kind = FlowStepKind::analyze;
        bool enabled = true;
        bool locked = false;
        bool requireApproval = false;
    };

    struct CustomFlow
    {
        std::string name = "Standard Vocal Flow";
        std::vector<FlowStep> steps;
    };

    [[nodiscard]] CustomFlow defaultCustomFlow();
    [[nodiscard]] const char* flowStepName (FlowStepKind) noexcept;
    [[nodiscard]] bool validateCustomFlow (const CustomFlow&, std::string* errorOut = nullptr);
    [[nodiscard]] std::string encodeCustomFlow (const CustomFlow&);
    bool decodeCustomFlow (std::string_view text, CustomFlow& out);

    struct CustomFlowExecutionResult
    {
        bool ok = false;
        std::vector<FlowStepKind> executedSteps;
        VocalTakeAnalysis analysis;
        RackState resultingState;
        std::array<float, paramCount> resultingOuter {};
        std::string summary;
    };

    /** Executes CustomFlow deterministically offline without requiring any AI provider. */
    [[nodiscard]] CustomFlowExecutionResult executeCustomFlow (
        const CustomFlow& flow,
        const float* left, const float* right, int numSamples, double sampleRate,
        const RackState& baselineState, const std::array<float, paramCount>& baselineOuter,
        const AnalyzeOptions& analyzeOptions = {});

    // ==============================================================================================
    // VS-20 : Singer Profiles & Validated Portable Local Exchange
    // ==============================================================================================
    struct SingerProfile
    {
        std::string name;
        int preferredRegister = 0;          ///< 0 Auto, 1 Low, 2 Mid, 3 High
        float targetActiveRmsDb = -18.0f;
        bool protectTuning = false;
        bool protectDynamics = false;
        bool protectTiming = false;
        std::string rackStateBlob;
    };

    struct PortablePresetPackage
    {
        int schemaVersion = 1;
        std::string id;
        std::string name;
        std::string role;
        std::string collection;
        std::string author;
        std::string description;
        std::array<float, paramCount> outerParams {};
        std::string rackStateBlob;
    };

    [[nodiscard]] std::string exportPortablePresetJson (const PortablePresetPackage& pkg);
    /** Strictly validates incoming JSON as pure data: rejects executable payloads, path traversal,
        URLs, oversized blobs (> 64 KB), invalid UTF-8/non-ASCII, or recursive/unknown rack dependencies. */
    bool importPortablePresetJson (std::string_view jsonText, PortablePresetPackage& out, std::string* errorOut = nullptr);

    [[nodiscard]] std::string exportSingerProfileJson (const SingerProfile& profile);
    bool importSingerProfileJson (std::string_view jsonText, SingerProfile& out, std::string* errorOut = nullptr);
}
