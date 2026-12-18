#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

/** Studio EQ (ADR-0080): low and high cut plus seven bands, the first a low shelf, the last a high
    shelf and five bells between. Its default band frequencies sit in the seven bands the Master tab
    and the Frequency view show, so each handle starts in the band of the same colour. */
namespace ms::dsp::studioEq
{
    inline constexpr int bandCount = 7;
    inline constexpr float minGainDb = -18.0f, maxGainDb = 18.0f;
    inline constexpr float minQ = 0.3f, maxQ = 10.0f;
    inline constexpr float cutOffLowHz = 20.0f;      ///< the low cut at this frequency is off
    inline constexpr float cutOffHighHz = 20000.0f;  ///< the high cut at this frequency is off

    /** Parameter indexes (stable: songs store parameters by id, these follow paramSpecs order). */
    inline constexpr int lowCutIndex = 0, highCutIndex = 1, steepIndex = 2, outputIndex = 3;
    /** The dynamic band (ADR-0092), after the seven static bands: a bell that moves only while the
        level in its own range passes the threshold. Range below 0 dips, above 0 lifts, 0 is off. */
    inline constexpr int dynFreqIndex = 23, dynQIndex = 24, dynThresholdIndex = 25, dynRangeIndex = 26,
                         dynAttackIndex = 27, dynReleaseIndex = 28;
    /** Eight free bands (ADR-0107), after the dynamic band: each picks a shape and whether it works on
        the whole stereo sound, the middle (what both sides share) or the sides (the width). Every
        one is off by default, so songs saved before sound the same. */
    inline constexpr int freeBandCount = 8;
    enum class Shape : int { off, bell, lowShelf, highShelf, lowCut, highCut, notch };
    enum class Place : int { stereo, mid, side };
    inline constexpr int freeParamsPerBand = 6;     ///< shape, freq, gain, q, slope, place
    inline constexpr int freeBaseIndex = 29;
    inline constexpr int amountIndex = freeBaseIndex + freeBandCount * freeParamsPerBand;   ///< 0..200 %: scales every band's gain
    inline constexpr int matchLevelIndex = amountIndex + 1;   ///< keeps loudness about the same while boosting or cutting
    inline constexpr int hearChangeIndex = amountIndex + 2;   ///< plays only what the EQ adds or removes
    [[nodiscard]] constexpr int freeShapeIndex (int b) noexcept { return freeBaseIndex + b * freeParamsPerBand; }
    [[nodiscard]] constexpr int freeFreqIndex (int b) noexcept { return freeShapeIndex (b) + 1; }
    [[nodiscard]] constexpr int freeGainIndex (int b) noexcept { return freeShapeIndex (b) + 2; }
    [[nodiscard]] constexpr int freeQIndex (int b) noexcept { return freeShapeIndex (b) + 3; }
    [[nodiscard]] constexpr int freeSlopeIndex (int b) noexcept { return freeShapeIndex (b) + 4; }
    [[nodiscard]] constexpr int freePlaceIndex (int b) noexcept { return freeShapeIndex (b) + 5; }

    /** When a free band works (ADR-0108): always, only on hits (the attack of each sound), or only on
        tails (what rings on after the attack). Appended after Hear the change; defaults to always. */
    enum class Timing : int { always, hits, tails };
    [[nodiscard]] constexpr int freeTimingIndex (int b) noexcept { return hearChangeIndex + 1 + b; }
    /** Linear phase (ADR-0108): the bands that are stereo and always on become one linear-phase
        filter. Mid, side, hits, tails and the dynamic band stay as they are. Adds linearPhaseLatency. */
    inline constexpr int linearPhaseIndex = hearChangeIndex + 1 + freeBandCount;
    inline constexpr int linearPhaseTaps = 8192;
    inline constexpr int linearPhaseBlock = 256;
    inline constexpr int linearPhaseLatency = linearPhaseTaps / 2 + linearPhaseBlock;

    /** F06 · Adaptive Resonance Control (ADR-0157): appended after Linear phase so all existing
        Studio EQ band parameter IDs and indices remain unchanged; defaults OFF for legacy sessions. */
    inline constexpr int resEnabledIndex   = linearPhaseIndex + 1; ///< 0/1 optional mode toggle (default OFF)
    inline constexpr int resLowHzIndex     = linearPhaseIndex + 2; ///< 80..12000 Hz lower limit (default 500 Hz)
    inline constexpr int resHighHzIndex    = linearPhaseIndex + 3; ///< 200..20000 Hz upper limit (default 10000 Hz)
    inline constexpr int resSensIndex      = linearPhaseIndex + 4; ///< 0..100 % sensitivity (default 50%)
    inline constexpr int resMaxCutIndex    = linearPhaseIndex + 5; ///< 1..18 dB strict reduction cap (default 6 dB)
    inline constexpr int resAttackIndex    = linearPhaseIndex + 6; ///< 5..200 ms attack (default 25 ms)
    inline constexpr int resReleaseIndex   = linearPhaseIndex + 7; ///< 20..600 ms release (default 140 ms)
    inline constexpr int resTransientIndex = linearPhaseIndex + 8; ///< 0..100 % transient protect (default 70%)
    inline constexpr int resListenIndex    = linearPhaseIndex + 9; ///< 0/1 removed-signal audition (default OFF)
    inline constexpr int resFftSize        = 1024;
    inline constexpr int resHopSize        = 256;
    inline constexpr int resLatency        = resFftSize;           ///< Exact 1024-sample APDC when resEnabled is ON
    inline constexpr int resCurvePoints    = 64;                   ///< Log-spaced 20 Hz..20 kHz live attenuation points
    [[nodiscard]] const char* timingName (Timing) noexcept;
    /** Cut slopes in dB per octave, by the slope parameter's value. */
    inline constexpr int cutSlopes[] { 12, 24, 48 };
    [[nodiscard]] const char* shapeName (Shape) noexcept;
    [[nodiscard]] const char* placeName (Place) noexcept;

    [[nodiscard]] int freqIndex (int band) noexcept;   ///< band 0..6
    [[nodiscard]] int gainIndex (int band) noexcept;
    [[nodiscard]] int qIndex (int band) noexcept;      ///< -1 for the two shelves
    [[nodiscard]] bool isShelf (int band) noexcept;
    [[nodiscard]] float minFreq (int band) noexcept;
    [[nodiscard]] float maxFreq (int band) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();

    /** Every setting, read from parameter values in paramSpecs order (missing values = defaults). */
    struct Settings
    {
        float lowCut = cutOffLowHz, highCut = cutOffHighHz;
        bool steep = false;                  ///< 24 dB per octave cuts instead of 12
        float outputDb = 0.0f;
        std::array<float, bandCount> freq {}, gain {}, q {};
        float dynFreq = 3000.0f, dynQ = 2.0f, dynThreshold = -24.0f, dynRange = 0.0f, dynAttack = 5.0f, dynRelease = 120.0f;
        struct FreeBand
        {
            Shape shape = Shape::off;
            float freq = 1000.0f, gain = 0.0f, q = 1.0f;
            int slope = 0;                ///< index into cutSlopes
            Place place = Place::stereo;
            Timing timing = Timing::always;
            [[nodiscard]] bool active() const noexcept
            {
                return shape == Shape::lowCut || shape == Shape::highCut || shape == Shape::notch
                       || (shape != Shape::off && std::abs (gain) > 0.01f);
            }
        };
        std::array<FreeBand, freeBandCount> free {};
        float amount = 1.0f;         ///< 0..2
        bool matchLevel = false, hearChange = false;
        bool linearPhase = false;
        // F06 · Adaptive Resonance Control (ADR-0157) — defaults inactive for legacy compatibility
        bool resEnabled = false;
        float resLowHz = 500.0f, resHighHz = 10000.0f;
        float resSens = 50.0f, resMaxCutDb = 6.0f;
        float resAttackMs = 25.0f, resReleaseMs = 140.0f;
        float resTransientProtect = 70.0f;
        bool resListen = false;

        [[nodiscard]] static Settings fromValues (const std::vector<float>& values);
        [[nodiscard]] bool lowCutOn() const noexcept { return lowCut > cutOffLowHz + 0.5f; }
        [[nodiscard]] bool highCutOn() const noexcept { return highCut < cutOffHighHz - 50.0f; }
        [[nodiscard]] bool dynamicOn() const noexcept { return std::abs (dynRange) > 0.01f; }
    };

    /** The level change the EQ makes at a frequency, in dB, from its filter coefficients.
        dynamicGainDb is where the dynamic band sits now (0: at rest, as drawn when stopped). */
    [[nodiscard]] float responseDb (const Settings&, double frequencyHz, double sampleRate = 48000.0, float dynamicGainDb = 0.0f);

    /** One free band's own curve in dB (its gain scaled by Amount), for drawing its shape. 0 when off. */
    [[nodiscard]] float freeBandResponseDb (const Settings&, int band, double frequencyHz, double sampleRate = 48000.0);

    /** The output change Match level makes: minus the curve's average over 50 Hz to 10 kHz, in dB. */
    [[nodiscard]] float matchGainDb (const Settings&, double sampleRate = 48000.0);

    /** The gain the dynamic band asks for at a detected level (dBFS), before attack and release. */
    [[nodiscard]] float dynamicGainFor (const Settings&, float levelDb) noexcept;

    [[nodiscard]] std::unique_ptr<Effect> create();

    /** The newest `count` samples (left and right mixed) that went into a running Studio EQ, oldest
        first, for its Watch mode. Lock-free; returns how many were copied (0 for another effect). */
    int readInput (const Effect&, float* dest, int count) noexcept;
    inline constexpr int inputHistory = 8192;

    /** Copies the live adaptive resonance reduction curve (dB <= 0.0 across 64 log-spaced points from
        20 Hz to 20 kHz) from a running Studio EQ. Lock-free; returns count copied (0 if inactive). */
    int readResonanceCurve (const Effect&, float* destDb, int count) noexcept;

    /** Read-only live metering and dynamics telemetry snapshot (lock-free, zero audio modification). */
    struct LiveTelemetry
    {
        float outputPeakLinearL = 0.0f;
        float outputPeakLinearR = 0.0f;
        float dynamicGainDb = 0.0f;
        float hitWeight = 0.0f;
        float resMaxCutDb = 0.0f;
        bool active = false;
    };

    /** Reads and resets the held L/R post-output peaks plus current dynamic/hit/resonance telemetry
        from a running Studio EQ. Lock-free; returns false for any other effect type. */
    bool readLiveTelemetry (const Effect&, LiveTelemetry& dest) noexcept;
}
