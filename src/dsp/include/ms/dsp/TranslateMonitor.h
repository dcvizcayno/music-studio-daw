#pragma once

#include <ms/dsp/TranslateProfiles.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace ms::dsp
{
    /** Monitor source selected inside Mr Translate. */
    enum class TranslateSource : std::uint8_t
    {
        mix = 0,
        reference = 1
    };

    /** Why Mr Translate refused or released live audition on the audio thread. */
    enum class TranslateSafetyReason : std::uint8_t
    {
        none = 0,
        recording,
        latencyProbe,
        outputPairConflictCue,
        outputPairConflictDirectOut,
        outputPairUnavailable,
        referenceUnavailable
    };

    /** Exact timeline segment inside one audio callback (supports mid-block loop wraps and tempo changes). */
    struct TranslateBlockSpan
    {
        int sampleOffset = 0;
        int numSamples = 0;
        double startSeconds = 0.0;
        bool playing = false;
    };

    inline constexpr int translateMaxBlockSpans = 64;

    /** Per-block context passed from EngineProcessor through ControlRoom to TranslateMonitor. */
    struct TranslateBlockContext
    {
        const TranslateBlockSpan* spans = nullptr;
        int numSpans = 0;
        std::uint32_t directOutPairMask = 0;
        bool inhibitForSafety = false;
        TranslateSafetyReason inhibitReason = TranslateSafetyReason::none;
    };

    /** Immutable decoded reference buffer published atomically to TranslateMonitor.
        Allocated and retired strictly off the audio thread. */
    struct TranslateReferenceBuffer
    {
        std::vector<float> left;
        std::vector<float> right;
        double sampleRate = 48000.0;
        float matchGainLinear = 0.70794578f;  ///< -3.0 dB fallback until measured loudness match finishes
        std::uint64_t generation = 0;

        [[nodiscard]] int numSamples() const noexcept { return static_cast<int> (left.size()); }
        [[nodiscard]] double lengthSeconds() const noexcept
        {
            return (sampleRate > 0.0 && ! left.empty()) ? static_cast<double> (left.size()) / sampleRate : 0.0;
        }
    };

    /** Wait-free control snapshot pushed from the message thread to the audio thread. */
    struct TranslateControlState
    {
        bool open = false;             ///< true while Mr Translate editor is open (enables bounded analysis tap)
        bool active = false;           ///< true when device simulation & monitor trim are engaged
        TranslateSource source = TranslateSource::mix;
        TranslateProfile profile {};
    };

    /** Wait-free telemetry read back by the UI timer. */
    struct TranslateTelemetry
    {
        float matchTrimDb = 0.0f;
        float sourceCorrelation = 0.0f;
        bool correlationValid = false;
        float monitorPeakDbfs = -120.0f;
        bool activeEngaged = false;
        bool referenceAudible = false;
        bool referencePastEof = false;
        bool hostMonoActive = false;
        TranslateSafetyReason safetyReason = TranslateSafetyReason::none;
        std::uint64_t processedBlocks = 0;
    };

    /** Lock-free, allocation-free, zero-latency monitor-only translation processor (ADR-0200).
        Runs strictly inside ControlRoom::process on the validated isolated speaker feed
        (after Cue tap, before Room-EQ / Dim / Mute / Speaker Trim). */
    class TranslateMonitor
    {
    public:
        static constexpr int analysisRingCapacity = 16384;

        TranslateMonitor();

        /** Message/device thread: pre-allocates scratch buffers and initializes filter/smoothing constants. */
        void prepare (double sampleRate, int maximumBlockSize);

        /** Message/device thread: clears filter states, smoothers, telemetry, and analysis rings. */
        void reset() noexcept;

        /** Message thread: updates active/source/profile atomically (wait-free). */
        void setControlState (const TranslateControlState& state) noexcept;
        [[nodiscard]] TranslateControlState controlState() const noexcept;

        /** Message thread: atomically publishes a prepared reference buffer (or nullptr to clear).
            Returns the previously published pointer so the caller can retire it after the audio thread moves on. */
        const TranslateReferenceBuffer* swapReferenceBuffer (const TranslateReferenceBuffer* next) noexcept;

        /** Message thread: immediate safe disengage (sets active=false, source=Mix, open=false). */
        void disengage() noexcept;

        /** Audio thread: reports whether ControlRoom needs to invoke TranslateMonitor this block. */
        [[nodiscard]] bool wantsProcessing() const noexcept;

        /** Audio thread: current block counter for lock-free buffer retirement checks on the message thread. */
        [[nodiscard]] std::uint64_t processedBlockCount() const noexcept
        {
            return aProcessedBlocks.load (std::memory_order_acquire);
        }

        /** Audio thread: called by ControlRoom when an output pair conflict or safety inhibit prevents audition. */
        void notifySafetyDisengage (TranslateSafetyReason reason) noexcept;

        /** Audio thread (noexcept, zero alloc, zero locks):
            Processes `numSamples` stereo monitor samples in-place in `bufL`/`bufR`.
            Returns true if `bufL`/`bufR` were modified (active audition or crossfade tail);
            returns false if output audio is bit-exact clean passthrough (e.g., panel open with Active OFF). */
        bool processMonitorBlock (float* bufL, float* bufR, int numSamples,
                                  const TranslateBlockContext& ctx, bool hostMonoActive) noexcept;

        /** Audio/ControlRoom scratch access (pre-allocated in prepare(), safely chunked if callback > maxBlock). */
        [[nodiscard]] int scratchCapacity() const noexcept { return static_cast<int> (scratchL.size()); }
        [[nodiscard]] float* scratchLeft() noexcept { return scratchL.data(); }
        [[nodiscard]] float* scratchRight() noexcept { return scratchR.data(); }

        /** Message thread: reads latest lock-free telemetry snapshot. */
        [[nodiscard]] TranslateTelemetry telemetry() const noexcept;

        /** Background analyzer thread (single reader): copies up to `count` most-recent stereo frames
            of monitored output, clean Mix, and aligned Reference. Returns frames copied (0 if not enough). */
        struct AnalysisTap
        {
            std::vector<float> monitoredL;
            std::vector<float> monitoredR;
            std::vector<float> mixL;
            std::vector<float> mixR;
            std::vector<float> refL;
            std::vector<float> refR;
            bool hasReference = false;
            double sampleRate = 48000.0;
        };
        int readAnalysisTap (AnalysisTap& dst, int count) const;

    private:
        struct BiquadState
        {
            double z1L = 0.0, z2L = 0.0;
            double z1R = 0.0, z2R = 0.0;

            void reset() noexcept { z1L = z2L = z1R = z2R = 0.0; }
            void processSample (const TranslateBiquadCoeffs& c, float& l, float& r) noexcept;
        };

        void updateWeightingCoeffs() noexcept;
        void resetAudioState() noexcept;
        void sampleReferenceAt (const TranslateReferenceBuffer& ref, double srcPos, float& outL, float& outR) const noexcept;
        void writeAnalysisSample (float monL, float monR, float mL, float mR, float rL, float rR, bool refValid) noexcept;

        // Wait-free control atomics (message thread -> audio thread)
        std::atomic<bool> aOpen { false };
        std::atomic<bool> aActive { false };
        std::atomic<std::uint8_t> aSource { 0 };
        std::atomic<float> aLowCutHz { 20.0f };
        std::atomic<float> aHighCutHz { 20000.0f };
        std::atomic<float> aWidthPct { 100.0f };
        std::atomic<bool> aMono { false };
        std::atomic<float> aBassDb { 0.0f };
        std::atomic<float> aPresenceDb { 0.0f };
        std::atomic<float> aAirDb { 0.0f };
        std::atomic<float> aLevelDb { 0.0f };
        std::atomic<bool> aMatchLevels { true };
        std::atomic<std::uint32_t> aResetSeq { 0 };
        std::atomic<const TranslateReferenceBuffer*> aReference { nullptr };

        // Wait-free telemetry atomics (audio thread -> UI thread)
        std::atomic<float> tMatchTrimDb { 0.0f };
        std::atomic<float> tCorrelation { 0.0f };
        std::atomic<bool> tCorrelationValid { false };
        std::atomic<float> tMonitorPeakLin { 0.0f };
        std::atomic<bool> tActiveEngaged { false };
        std::atomic<bool> tReferenceAudible { false };
        std::atomic<bool> tReferencePastEof { false };
        std::atomic<bool> tHostMonoActive { false };
        std::atomic<std::uint8_t> tSafetyReason { 0 };
        std::atomic<std::uint64_t> aProcessedBlocks { 0 };

        // Audio-thread DSP state (exclusively touched on audio thread / prepare)
        double sampleRate = 48000.0;
        std::uint32_t lastResetSeq = 0;
        TranslateProfile cachedProfile {};
        bool chainInitialized = false;
        TranslateFilterChain chain {};
        std::array<BiquadState, 5> filterStates {};

        // Analysis-only K-like weighting filter (70 Hz HPF + +4 dB @ 1650 Hz shelf)
        TranslateBiquadCoeffs weightHpf {};
        TranslateBiquadCoeffs weightShelf {};
        BiquadState dryWeightHpf {}, dryWeightShelf {};
        BiquadState profWeightHpf {}, profWeightShelf {};

        // Smoothers & state
        float crossfadeStep = 0.002f;       ///< ~10 ms complementary linear crossfade
        float wetMix = 0.0f;                ///< 0 = dry Mix passthrough, 1 = active Translate output
        float refMix = 0.0f;                ///< 0 = Mix, 1 = Reference
        float curSideScale = 1.0f;
        float curLevelGain = 1.0f;
        float curMatchDb = 0.0f;
        float paramSmoothAlpha = 0.005f;
        float meterAlpha = 0.0002f;
        float corrAlpha = 0.0004f;
        float matchSmoothAlpha = 0.001f;
        double dryWeightPow = 0.0;
        double profWeightPow = 0.0;
        double corrLL = 0.0, corrRR = 0.0, corrLR = 0.0;
        TranslateSource prevSource = TranslateSource::mix;
        std::uint64_t prevRefGen = 0;

        // Pre-allocated scratch buffers for ControlRoom isolation
        std::vector<float> scratchL;
        std::vector<float> scratchR;

        // Lock-free SPSC analysis ring (power-of-two capacity, heap-allocated once in ctor
        // so EngineProcessor/Studio stay compact on Windows' 1 MB default thread stack).
        struct AnalysisRings
        {
            std::array<float, analysisRingCapacity> monL {};
            std::array<float, analysisRingCapacity> monR {};
            std::array<float, analysisRingCapacity> mixL {};
            std::array<float, analysisRingCapacity> mixR {};
            std::array<float, analysisRingCapacity> refL {};
            std::array<float, analysisRingCapacity> refR {};
        };
        std::unique_ptr<AnalysisRings> rings;
        std::atomic<std::uint64_t> ringWritePos { 0 };
        std::atomic<bool> ringRefValid { false };
    };
}
