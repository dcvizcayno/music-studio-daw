#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace ms::dsp::mrinstruments
{
    inline constexpr int maxVoices = 24;
    inline constexpr int stringBufSize = 4096;
    inline constexpr int macroCount = 8;
    inline constexpr int postFilterCount = 22;
    inline constexpr int scopeSamples = 256;

    enum class EngineType : int
    {
        multisample = 0,
        modeledStrings = 1,
        subtractive = 2,
        fmAm = 3,
        wavetable = 4,
        percussion = 5
    };

    enum class FamilyArchetype : int
    {
        concertPiano = 0,
        electricKeys,
        organ,
        acousticGuitar,
        electricGuitar,
        bassGuitar,
        sub808,
        drumKit,
        percussion,
        loopSlicer,
        bowedStrings,
        pluckedVoices,
        brass,
        winds,
        vocalEnsemble,
        malletsBells,
        leadSynth,
        atmospheres,
        wavetable,
        bassSynth,
        patternSynth,
        chipSynth,
        soundDesign,
        orchestralLayers
    };

    /** Immutable shared sample zone for real multisample packs (never mutated on audio thread). */
    struct SharedSampleZone
    {
        int rootKey = 60;
        int lowKey = 0, highKey = 127;
        int lowVel = 1, highVel = 127;
        bool releaseTrigger = false;
        double sampleRate = 48000.0;
        float gain = 1.0f;
        std::shared_ptr<const std::vector<float>> left;
        std::shared_ptr<const std::vector<float>> right;
    };

    /** Real-time POD parameter snapshot published atomically from message/worker thread. */
    struct EngineParams
    {
        EngineType engine = EngineType::modeledStrings;
        FamilyArchetype family = FamilyArchetype::bassGuitar;
        int voiceCap = 8;
        int quality = 1;           ///< 0 Eco, 1 Balanced, 2 Studio
        bool active = true;
        bool missingDefinition = false;

        std::array<float, macroCount> macros { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };

        int transposeSemitones = 0;
        float tuneCents = 0.0f;
        float ampAttack = 0.008f, ampHold = 0.0f, ampDecay = 0.35f, ampSustain = 0.72f, ampRelease = 0.25f;
        float fltAttack = 0.005f, fltHold = 0.0f, fltDecay = 0.30f, fltSustain = 0.40f, fltRelease = 0.20f;
        float voiceCutoffHz = 8000.0f;
        float voiceResonance = 0.18f;
        float voiceEnvAmount = 0.25f;

        bool postFilterOn = false;
        int postFilterMode = 1;    ///< 0..21 matching model::instruments::PostFilterMode
        float postFilterCutoffHz = 12000.0f;
        float postFilterRes = 0.15f;
        float postFilterGainDb = 0.0f;

        bool echoOn = false;
        int echoMode = 1;          ///< 0 monoDualTap, 1 stereo, 2 pingPong
        float echoTimeMs = 280.0f;
        float echoFeedback = 0.32f;
        float echoMix = 0.22f;
        float echoDamping = 0.35f;
        float echoMod = 0.10f;

        bool spaceOn = true;
        float spaceDecay = 0.45f;
        float spaceSize = 0.55f;
        float spaceMix = 0.18f;
        float spaceDamping = 0.40f;
        float spaceModDepth = 0.15f;
        float spaceModRate = 0.40f;

        bool dynamicsOn = false;
        int dynamicsMode = 0;      ///< 0 patch, 1 limiter, 2 softSat, 3 hardSat, 4 distortion
        float dynamicsDrive = 0.15f;
        float dynamicsMix = 1.0f;
        float outputTrimDb = 0.0f;

        std::uint32_t seed = 0x51a7f321u;
    };

    struct Telemetry
    {
        float peakL = 0.0f;
        float peakR = 0.0f;
        int activeVoices = 0;
        std::uint64_t totalSteals = 0;
        bool sleeping = true;
        std::array<float, scopeSamples> scopeL {};
        std::array<float, scopeSamples> scopeR {};
    };

    /** Standalone 22-mode stereo post-filter (also directly unit-testable for I09). */
    class PostFilter
    {
    public:
        void prepare (double sampleRate);
        void reset() noexcept;
        void setParameters (int mode, float cutoffHz, float resonance, float gainDb) noexcept;
        void processSample (float& left, float& right) noexcept;

    private:
        struct SvfStage
        {
            float ic1 = 0.0f, ic2 = 0.0f;
            void reset() noexcept { ic1 = ic2 = 0.0f; }
        };
        struct BiquadState
        {
            float z1 = 0.0f, z2 = 0.0f;
            void reset() noexcept { z1 = z2 = 0.0f; }
        };
        double sr = 48000.0;
        int mode = 1;
        float cutoff = 12000.0f;
        float res = 0.15f;
        float gainDb = 0.0f;
        float g = 0.2f, k = 1.0f, a1 = 0.5f, a2 = 0.2f, a3 = 0.04f;
        float lp1Coeff = 0.2f;
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, ba1 = 0.0f, ba2 = 0.0f;
        float lp1L = 0.0f, lp1R = 0.0f;
        SvfStage svf1L, svf1R, svf2L, svf2R;
        BiquadState bqL, bqR;
        std::array<float, 6> apL {}, apR {};
        float phaserFbL = 0.0f, phaserFbR = 0.0f;
        float lfoPhase = 0.0f;
        SvfStage v1L, v1R, v2L, v2R;
        std::array<float, 2048> combL {}, combR {};
        int combIdx = 0;

        void updateCoeffs() noexcept;
    };

    /** Unified real-time instrument engine supporting all 65 Mr Instruments across 6 shared renderers.
        Zero audio-thread allocations, locks, I/O or UI calls after prepare(). */
    class MrInstrumentEngine
    {
    public:
        MrInstrumentEngine();
        ~MrInstrumentEngine();

        void prepare (double sampleRate, int maxBlockSize = 512);
        void setParams (const EngineParams& params) noexcept;
        void setSampleZones (std::shared_ptr<const std::vector<SharedSampleZone>> zones);
        void setTelemetryEnabled (bool enabled) noexcept { telemetryEnabled.store (enabled, std::memory_order_relaxed); }

        void noteOn (int midiNote, float velocity) noexcept;
        void noteOff (int midiNote) noexcept;
        void setSustainPedal (bool down) noexcept;
        void setPitchBendSemitones (float semitones) noexcept;
        void setChannelPressure (float pressure) noexcept;
        void allNotesOff() noexcept;
        void panic() noexcept;

        /** Adds stereo output into left/right for numSamples frames. Real-time safe. */
        void render (float* left, float* right, int numSamples) noexcept;

        [[nodiscard]] bool isSleeping() const noexcept { return sleeping; }
        [[nodiscard]] int activeVoiceCount() const noexcept { return currentActiveVoices.load (std::memory_order_relaxed); }
        [[nodiscard]] std::uint64_t stealCount() const noexcept { return totalSteals.load (std::memory_order_relaxed); }
        [[nodiscard]] Telemetry readTelemetry() const noexcept;

    private:
        enum class EnvStage : std::uint8_t { off = 0, attack, hold, decay, sustain, release };

        struct Voice
        {
            bool active = false;
            bool sustained = false;
            int key = 60;
            int chokeGroup = 0;
            float velocity = 0.8f;
            float age = 0.0f;
            float freqHz = 440.0f;
            float targetFreqHz = 440.0f;
            float phase = 0.0f;
            float phase2 = 0.0f;
            float phase3 = 0.0f;
            float modPhase = 0.0f;
            float panL = 0.707f, panR = 0.707f;
            float ampEnv = 0.0f;
            float holdTimer = 0.0f;
            EnvStage ampStage = EnvStage::off;
            float fltEnv = 0.0f;
            EnvStage fltStage = EnvStage::off;
            float svfIc1 = 0.0f, svfIc2 = 0.0f;
            float stealRamp = 1.0f;
            float stealTail = 0.0f;
            // Modeled string waveguide state (indexed into engine's preallocated stringPool)
            int voiceIndex = 0;
            int stringPos = 0;
            float stringLen = 100.0f;
            float stringLp = 0.0f;
            float bodyZ1 = 0.0f, bodyZ2 = 0.0f;
            // Multisample zone cursor
            int zoneIndex = -1;
            double samplePos = 0.0;
            // Percussion / noise state
            std::uint32_t rng = 0x1234567u;
        };

        struct DoubleBufferParams
        {
            EngineParams slots[2] {};
            std::atomic<int> activeIndex { 0 };
        };

        double sampleRate = 48000.0;
        EngineParams live {};
        DoubleBufferParams pendingParams;
        std::atomic<bool> paramsDirty { false };

        std::shared_ptr<const std::vector<SharedSampleZone>> activeZones;
        std::array<Voice, maxVoices> voices {};
        std::vector<float> stringPool;
        int lastPlayedKey = -1;
        bool sustainPedal = false;
        float pitchBendSemis = 0.0f;
        float channelPressure = 0.0f;
        float globalLfoPhase = 0.0f;
        std::uint32_t masterRng = 0x51a7f321u;

        // Sleep / idle gate
        bool sleeping = true;
        int quietFrames = 0;
        std::atomic<int> currentActiveVoices { 0 };
        std::atomic<std::uint64_t> totalSteals { 0 };

        // Post-mix stereo bus FX (all buffers allocated once in prepare())
        PostFilter postFilter;
        std::vector<float> echoBufL, echoBufR;
        int echoPos = 0;
        float echoLpL = 0.0f, echoLpR = 0.0f;
        float echoModPhase = 0.0f;

        // 4-line Hadamard FDN Space reverb
        std::array<std::vector<float>, 4> revLines;
        std::array<int, 4> revPos {};
        std::array<float, 4> revLp {};
        float revModPhase = 0.0f;

        // Dynamics limiter envelope
        float limEnv = 1.0f;

        // Lock-free telemetry (only written when editor is visible)
        std::atomic<bool> telemetryEnabled { false };
        std::atomic<float> telPeakL { 0.0f };
        std::atomic<float> telPeakR { 0.0f };
        std::array<float, scopeSamples> telScopeL {};
        std::array<float, scopeSamples> telScopeR {};
        std::atomic<int> telScopeWrite { 0 };

        void pullPendingParams() noexcept;
        float nextNoise (std::uint32_t& state) noexcept;
        Voice* allocateVoice (int midiNote) noexcept;
        void triggerVoice (Voice& v, int midiNote, float velocity) noexcept;
        void renderVoiceSample (Voice& v, float& outL, float& outR) noexcept;
        void processEcho (float& l, float& r) noexcept;
        void processSpace (float& l, float& r) noexcept;
        void processDynamics (float& l, float& r) noexcept;
        float sampleWavetable (float phase01, float morph01, float freqHz) const noexcept;
    };
}
