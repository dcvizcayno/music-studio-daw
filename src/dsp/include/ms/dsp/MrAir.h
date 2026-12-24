#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

/** Mr Air (ADR-0216): two dials that lift presence and air, and ease off when the sound is already bright.

    Signal flow (parallel lift over an untouched dry signal, 0 samples of latency, no oversampling):

        u     = x + kp * bell(x)              3.2 kHz, Q 0.7
        y     = two half-gain first-order high shelves at 10 kHz over u
        out   = trim * (x + (y - x) + harmonics)

    kp and the shelf gain follow the two dials and a hold-back per band. The detector compares each band's
    energy with the whole signal's, linked across left and right, so the lift does not depend on level and the
    image does not move. With both dials at zero the added part is exactly zero.

    Pure C++20, no allocation, locks or files. */
namespace ms::dsp::mrAir
{
    inline constexpr float presenceMaxDb = 10.0f;
    inline constexpr float airMaxDb      = 12.0f;

    /** Which parts run. The effect uses holdBack; the others exist for the listening test. */
    enum class Voice
    {
        fixedLift,    ///< a plain lift, the same as an EQ
        holdBack,     ///< the lift eases off when its band is already bright
        harmonics     ///< holdBack plus a band-limited harmonic return
    };

    struct Settings
    {
        float presence = 0.0f;    ///< 0 .. 100 %
        float air      = 0.0f;    ///< 0 .. 100 %
        float smooth   = 50.0f;   ///< 0 .. 100 %, how firmly the lift is held back
        float trimDb   = 0.0f;    ///< -12 .. +12 dB
        Voice voice    = Voice::holdBack;
    };

    /** Dial to lift in dB: gentle at the bottom, strong at the top. */
    [[nodiscard]] float liftDb (float percent, float maxDb) noexcept;

    class Engine
    {
    public:
        void prepare (double sampleRate) noexcept;
        void reset() noexcept;

        /** In place. right may be null for mono. */
        void process (float* left, float* right, int numSamples, const Settings& settings) noexcept;

        /** Audio thread: hear only what is added (the output minus the input, after Trim). Fades over 20 ms. */
        void setHearAdded (bool on) noexcept { hearAdded = on; }

        [[nodiscard]] static constexpr int latencySamples() noexcept { return 0; }

        /** The lift in dB at `hz` for two band lifts in dB, from the same filters. For displays. */
        [[nodiscard]] static double responseDb (double hz, double sampleRate, double presenceDb, double airDb) noexcept;

        /** Deepest hold-back of the last block, 0 (full lift) .. 1 (no lift). Any thread. */
        [[nodiscard]] float presenceHeld() const noexcept { return heldPresence.load (std::memory_order_relaxed); }
        [[nodiscard]] float airHeld() const noexcept { return heldAir.load (std::memory_order_relaxed); }

    private:
        struct Biquad
        {
            double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            double run (double x) noexcept;
            void clear() noexcept { z1 = z2 = 0.0; }
            void bandPass (double sr, double hz, double q) noexcept;
            void lowPass (double sr, double hz, double q) noexcept;
            void highPass (double sr, double hz, double q) noexcept;
        };

        struct OnePoleHighPass
        {
            double b = 0, a = 0, z = 0;
            double run (double x) noexcept;
            void clear() noexcept { z = 0.0; }
            void set (double sr, double hz) noexcept;
        };

        struct Follower
        {
            double up = 1, down = 1, value = 0;
            double run (double energy) noexcept;
            void set (double sr, double attackMs, double releaseMs) noexcept;
        };

        struct Smoothed
        {
            double value = 0, coef = 1;
            bool primed = false;
            double next (double target) noexcept;
        };

        struct Channel
        {
            Biquad bell, airDetect;
            OnePoleHighPass shelfA, shelfB, bodyDetect;
            std::array<Biquad, 4> sourceLow {};
            Biquad sourceHigh;
            std::array<Biquad, 2> returnHigh {};
        };

        double rate = 48000.0;
        std::array<Channel, 2> channels {};
        Follower bodyLevel, presenceLevel, airLevel, sourceLevel, sourceJump;
        Smoothed presenceDb, airDb, smoothAmount, trimGain, harmonicMix, dynamicMix, addedOnly;
        bool hearAdded = false;
        std::atomic<float> heldPresence { 0.0f }, heldAir { 0.0f };
    };

    // ---- The registered effect ------------------------------------------------------------------------

    inline constexpr int presenceIndex = 0, airIndex = 1, smoothIndex = 2, trimIndex = 3, paramCount = 4;
    inline constexpr float clipThreshold = 0.999f;

    /** What the editor shows. Levels are after Trim. */
    struct Telemetry
    {
        float rmsDb = -120.0f;                              ///< louder side, about 300 ms
        float peakLeftDb = -120.0f, peakRightDb = -120.0f;
        float presenceHeld = 0.0f, airHeld = 0.0f;          ///< 0 (full lift) .. 1 (no lift)
        bool clipped = false;                               ///< latched until resetClip()
        bool hasSignal = false;
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;   ///< any thread
    void resetClip (Effect&) noexcept;                                ///< any thread

    /** Listening aid, not a parameter: never saved, and off in every new instance, so never in an export.
        On lasts half a second of sound, so the editor renews it while it is open. It cannot stay on without one:
        the editor cannot reach a bypassed effect to turn it off. */
    void setHearAdded (Effect&, bool) noexcept;                       ///< any thread
    [[nodiscard]] bool hearAdded (const Effect&) noexcept;
}
