#pragma once

#include <ms/dsp/TranslateMonitor.h>

#include <array>
#include <atomic>
#include <cstdint>

namespace ms::dsp
{
    /** One speaker output configuration inside the isolated Control Room (P2-1, ADR-0175). */
    struct MonitorSpeakerConfig
    {
        int outputPair = 0;     ///< 0 = Out 1-2, 1 = Out 3-4, 2 = Out 5-6 ...
        float trimDb = 0.0f;    ///< calibrated level trim (-18..+12 dB)
        bool operator== (const MonitorSpeakerConfig&) const noexcept = default;
    };

    /** Plain snapshot of all Control Room / Monitor Bus settings (persisted per-machine,
        strictly isolated from Master offline export, stems, and track freeze). */
    struct ControlRoomState
    {
        bool enabled = false;        ///< off by default: bit-transparent unity passthrough
        float monitorLevelDb = 0.0f; ///< -60..+6 dB
        bool dim = false;
        float dimDb = -20.0f;        ///< -30..-6 dB attenuation when Dim is active
        bool mute = false;
        bool mono = false;           ///< click-free mono sum check
        bool swapLR = false;         ///< L/R swap balance check
        bool invertLeft = false;     ///< invert L polarity (reveals L-R side difference in mono)

        int activeSpeaker = 0;       ///< 0 = A, 1 = B, 2 = C
        std::array<MonitorSpeakerConfig, 3> speakers {{
            { 0, 0.0f },   // Speaker A -> Out 1-2
            { 1, 0.0f },   // Speaker B -> Out 3-4
            { 2, 0.0f },   // Speaker C -> Out 5-6
        }};

        // Monitor-only 3-band calibrated Room-EQ (never affects Master export or Cue mix!)
        bool roomEqEnabled = false;
        float lowFreqHz = 100.0f;
        float lowGainDb = 0.0f;      ///< -12..+12 dB
        float midFreqHz = 600.0f;
        float midQ = 1.0f;           ///< 0.5..8.0
        float midGainDb = 0.0f;      ///< -12..+12 dB
        float highFreqHz = 8000.0f;
        float highGainDb = 0.0f;     ///< -12..+12 dB

        // Performer Cue Mix (pre-Room-EQ, pre-Dim/Mono feed to an independent output pair)
        bool cueEnabled = false;
        int cueOutputPair = 1;       ///< default Out 3-4 (pair index >= 1 to stay separate from Out 1-2)
        float cueLevelDb = 0.0f;     ///< -60..+6 dB
        bool cueDim = false;         ///< -18 dB cue dim (e.g. during talkback)

        bool operator== (const ControlRoomState&) const noexcept = default;
    };

    /** Wait-free, real-time safe Control Room / Monitor Bus DSP processor (P2-1, ADR-0175).
        Runs strictly on the live audio output path in EngineProcessor (after ProjectPlayer,
        before OutputGuard). Never instantiated in offline export or track freeze.
        Zero heap allocations, zero mutexes, per-sample smoothed transitions. */
    class ControlRoom
    {
    public:
        ControlRoom() noexcept;

        void prepare (double sampleRate) noexcept;
        void reset() noexcept;

        /** Message thread: updates all monitor parameters atomically (wait-free). */
        void setState (const ControlRoomState& state) noexcept;
        [[nodiscard]] ControlRoomState state() const noexcept;

        /** Audio thread (noexcept, allocation-free, lock-free):
            Reads Master stereo from `outputs[0..1]` and applies Cue tap, Room-EQ, Mono/Swap/Invert,
            Monitor Level/Dim/Mute, and Speaker A/B/C routing across `outputs[0..numOutputs-1]`.
            When `enabled == false` and `cueEnabled == false`, leaves `outputs` bit-exact untouched. */
        void process (float* const* outputs, int numOutputs, int numSamples) noexcept;

        /** Audio thread overload integrating monitor-only Mr Translate (ADR-0200):
            1. Performer Cue Mix tap runs FIRST on untouched Master (pre-Translate, pre-Room-EQ).
            2. Mr Translate runs ONLY on the validated isolated speaker feed (refusing Cue/direct-out
               collisions, recording, or latency-probe safety inhibits cleanly before block 0).
            3. Control Room Room-EQ / Swap / Invert / Host Mono / Dim / Mute / Speaker Trim run
               AFTER Mr Translate when Control Room is enabled (skipped when Control Room is OFF). */
        void process (float* const* outputs, int numOutputs, int numSamples,
                      TranslateMonitor* translate, const TranslateBlockContext& ctx) noexcept;

    private:
        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1L = 0.0, z2L = 0.0, z1R = 0.0, z2R = 0.0;
            void reset() noexcept { z1L = z2L = z1R = z2R = 0.0; }
            void processSample (float& l, float& r) noexcept;
        };

        void updateEqCoefficients (float lowHz, float lowDb, float midHz, float midQ, float midDb,
                                   float highHz, float highDb) noexcept;

        // Atomic wait-free parameter store (zero locks, 100% TSan-safe)
        std::atomic<bool> aEnabled { false };
        std::atomic<float> aMonitorLevelDb { 0.0f };
        std::atomic<bool> aDim { false };
        std::atomic<float> aDimDb { -20.0f };
        std::atomic<bool> aMute { false };
        std::atomic<bool> aMono { false };
        std::atomic<bool> aSwapLR { false };
        std::atomic<bool> aInvertLeft { false };

        std::atomic<int> aActiveSpeaker { 0 };
        std::array<std::atomic<int>, 3> aSpeakerPair;
        std::array<std::atomic<float>, 3> aSpeakerTrimDb;

        std::atomic<bool> aRoomEqEnabled { false };
        std::atomic<float> aLowFreqHz { 100.0f };
        std::atomic<float> aLowGainDb { 0.0f };
        std::atomic<float> aMidFreqHz { 600.0f };
        std::atomic<float> aMidQ { 1.0f };
        std::atomic<float> aMidGainDb { 0.0f };
        std::atomic<float> aHighFreqHz { 8000.0f };
        std::atomic<float> aHighGainDb { 0.0f };

        std::atomic<bool> aCueEnabled { false };
        std::atomic<int> aCueOutputPair { 1 };
        std::atomic<float> aCueLevelDb { 0.0f };
        std::atomic<bool> aCueDim { false };

        // Audio-thread DSP state
        double sampleRate = 48000.0;
        float smoothAlpha = 0.005f;
        float curMonitorGain = 1.0f;
        float curMonoMix = 0.0f;
        float curEqMix = 0.0f;
        float curCueGain = 1.0f;
        int prevEffectivePair = 0;

        float cachedLowHz = -1.0f, cachedLowDb = 0.0f;
        float cachedMidHz = -1.0f, cachedMidQ = 1.0f, cachedMidDb = 0.0f;
        float cachedHighHz = -1.0f, cachedHighDb = 0.0f;
        Biquad lowShelf, midBell, highShelf;
    };
}
