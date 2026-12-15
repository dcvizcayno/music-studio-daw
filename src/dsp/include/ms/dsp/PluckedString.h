#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string_view>

/** F14 · Modeled Plucked Strings (ADR-0165): original pure C++20 digital-waveguide / Karplus-Strong
    polyphonic plucked-string synthesizer with fractional-delay Thiran allpass tuning (< 3 cents error
    across bass & guitar range), comb-filtered excitation pluck position, velocity-responsive attack,
    loop damping, acoustic body resonance, CC 64 sustain, note-off release damping, click-free voice
    stealing, and MIDI panic. Zero audio-thread heap allocations or locks after prepare(). */
namespace ms::dsp::plucked
{
    inline constexpr int maxVoices = 16;

    struct Params
    {
        float excitationPosition = 0.22f;   ///< 0.05 (bridge, bright/twangy) .. 0.50 (neck, warm/hollow)
        float damping = 0.28f;              ///< 0.0 (long bright sustain) .. 1.0 (heavily damped/muted)
        float velocityResponse = 0.72f;     ///< 0.0 (flat) .. 1.0 (wide dynamic & brightness response)
        float tuningCents = 0.0f;           ///< -100 .. +100 cents fine tuning
        float release = 0.16f;              ///< 0.015 .. 2.0 s note-off damping time
        float bodyResonance = 0.38f;        ///< 0.0 .. 1.0 acoustic body air/top-plate resonance mix

        [[nodiscard]] bool operator== (const Params&) const = default;
    };

    struct PresetInfo
    {
        const char* id;
        const char* name;
        Params params;
    };

    [[nodiscard]] const std::array<PresetInfo, 5>& presets() noexcept;
    [[nodiscard]] Params presetParams (std::string_view id) noexcept;

    class PluckedStringSynth
    {
    public:
        PluckedStringSynth();

        void prepare (double sampleRate);
        void reset() noexcept;

        /** Thread-safe live parameter update (lock-free atomics). Playing strings stay uninterrupted. */
        void setParams (const Params& p) noexcept;
        [[nodiscard]] Params currentParams() const noexcept;

        void noteOn (int midiKey, float velocity) noexcept;
        void noteOff (int midiKey) noexcept;
        void setSustainPedal (bool down) noexcept;
        void setPitchBendSemitones (float semitones) noexcept;
        void allNotesOff() noexcept;     ///< CC 123: release all sounding voices smoothly
        void allSoundOff() noexcept;     ///< CC 120 / MIDI panic: fast click-free mute to silence

        /** Adds stereo output into left/right buffers (additive, matching BuiltInInstrument). */
        void render (float* left, float* right, int numSamples) noexcept;

        [[nodiscard]] int activeVoiceCount() const noexcept;

    private:
        struct BodyFilter
        {
            double b0 = 0.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1 = 0.0, z2 = 0.0;
            void reset() noexcept { z1 = z2 = 0.0; }
            void setBandpass (double fc, double q, double sr) noexcept;
            inline float process (float x) noexcept
            {
                const double in = static_cast<double> (x);
                const double out = b0 * in + z1;
                z1 = b1 * in - a1 * out + z2;
                z2 = b2 * in - a2 * out;
                return static_cast<float> (out);
            }
        };

        struct Voice
        {
            static constexpr int maxDelay = 4096;   // supports down to ~23.5 Hz @ 96 kHz
            std::array<float, maxDelay> delayLine {};
            int writePos = 0;
            int delayInt = 100;
            float apEta = 0.0f;
            float apPrevIn = 0.0f;
            float apPrevOut = 0.0f;
            float lpPrev = 0.0f;
            float lpAlpha = 0.25f;
            float loopGain = 0.996f;
            float dcPrevIn = 0.0f;
            float dcPrevOut = 0.0f;

            bool active = false;
            bool held = false;
            bool releasing = false;
            bool panicMuting = false;
            int midiKey = -1;
            std::uint64_t age = 0;
            float envGain = 1.0f;
            float releaseCoef = 0.999f;
            float stealFade = 1.0f;
            float panL = 0.7071f;
            float panR = 0.7071f;
            float energyEst = 0.0f;
            int quietSamples = 0;

            void clear() noexcept;
        };

        void updateVoicePitch (Voice& v, const Params& p) noexcept;
        float nextNoise() noexcept;

        double sampleRate = 48000.0;
        std::array<Voice, maxVoices> voices {};
        std::uint64_t voiceAgeCounter = 0;
        std::uint32_t rng = 0x51a7c3d9u;
        bool sustainDown = false;
        float pitchBendSt = 0.0f;
        float panicFade = 1.0f;
        bool panicActive = false;

        BodyFilter bodyAirL, bodyAirR;
        BodyFilter bodyTopL, bodyTopR;

        // Lock-free parameters published from any thread.
        std::atomic<float> pExcitation { 0.22f };
        std::atomic<float> pDamping { 0.28f };
        std::atomic<float> pVelocity { 0.72f };
        std::atomic<float> pTuning { 0.0f };
        std::atomic<float> pRelease { 0.16f };
        std::atomic<float> pBody { 0.38f };
    };
}
