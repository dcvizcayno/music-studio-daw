#pragma once

#include <ms/dsp/Effects.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

/** Mr Compressor v5.1 parameter contract, static transfer helper, and lock-free telemetry
    for dsp::EffectType::compressor (serialized type "compressor").
    Indices 0..6 preserve the original 7-parameter contract verbatim; indices 7..11 append
    wet input gain, soft saturation, sustain hold, Comp/Limit mode, and release curve shape
    with neutral defaults (0) for exact backward compatibility. */
namespace ms::dsp::mrCompressor
{
    inline constexpr int thresholdIndex = 0;   ///< -60.0 .. 0.0 dBFS (default -18.0 dB)
    inline constexpr int ratioIndex     = 1;   ///< 1.0 .. 20.0 :1, log (default 4.0:1)
    inline constexpr int attackIndex    = 2;   ///< 0.1 .. 100.0 ms, log (default 10.0 ms)
    inline constexpr int releaseIndex   = 3;   ///< 10.0 .. 1000.0 ms, log (default 120.0 ms)
    inline constexpr int kneeIndex      = 4;   ///< 0.0 .. 12.0 dB (default 6.0 dB)
    inline constexpr int makeupIndex    = 5;   ///< 0.0 .. 24.0 dB on wet signal (default 0.0 dB)
    inline constexpr int mixIndex       = 6;   ///< 0.0 .. 1.0 stored, 0..100% shown (default 1.0)
    inline constexpr int inputIndex     = 7;   ///< -18.0 .. +18.0 dB wet input gain (default 0.0 dB)
    inline constexpr int satIndex       = 8;   ///< 0.0 .. 1.0 wet soft saturation (default 0.0)
    inline constexpr int holdIndex      = 9;   ///< 0.0 .. 500.0 ms sustain hold before release (default 0.0 ms)
    inline constexpr int limitIndex     = 10;  ///< 0 = Comp, 1 = infinite-ratio Limit (default 0)
    inline constexpr int shapeIndex     = 11;  ///< 0 = Natural, 1 = Fast tail (0.5x), 2 = Slow tail (2.0x)

    inline constexpr int legacyParamCount = 7;
    inline constexpr int paramCount       = 12;

    inline constexpr int kHistoryBinMs        = 5;
    inline constexpr int kHistoryWindowBins   = 600;   ///< 3.0 s at 5 ms/bin
    inline constexpr int kHistoryRingCapacity = 1024;  ///< Power of 2 > kHistoryWindowBins

    struct HistoryBin
    {
        float inputPeakDb  = -120.0f; ///< Pre-process stereo peak in dBFS
        float outputPeakDb = -120.0f; ///< Post-mix stereo peak in dBFS
        float grDb         = 0.0f;    ///< Deepest pre-makeup, pre-sat, pre-mix GR in dB (<= 0)
        float detectorDb   = -120.0f; ///< Peak detector envelope in dBFS
    };

    struct Telemetry
    {
        float grDb         = 0.0f;    ///< Deepest pre-makeup, pre-sat, pre-mix GR in block (<= 0)
        float inputPeakDb  = -120.0f; ///< Stereo input peak in block (dBFS)
        float outputPeakDb = -120.0f; ///< Post-mix stereo output peak in block (dBFS)
        float detectorDb   = -120.0f; ///< Detector envelope peak in block (dBFS)
        bool  extKeyActive = false;   ///< True when external sidechain pointer was supplied
        std::uint64_t writeSeq = 0;   ///< Monotonic 5 ms history bin counter
    };

    /** Exact static soft-knee gain change in dB (<= 0) before makeup, saturation, and blend. */
    [[nodiscard]] inline float staticGainChangeDb (float detectorDb,
                                                   float thresholdDb,
                                                   float ratio,
                                                   float kneeDb,
                                                   bool limitMode) noexcept
    {
        const float safeRatio = std::max (1.0f, ratio);
        const float safeKnee = std::max (0.0f, kneeDb);
        const float slope = (limitMode ? 0.0f : (1.0f / safeRatio)) - 1.0f;
        const float over = detectorDb - thresholdDb;
        if (over <= -safeKnee * 0.5f || slope == 0.0f)
            return 0.0f;
        if (safeKnee > 0.0f && std::fabs (over) <= safeKnee * 0.5f)
        {
            const float k = over + safeKnee * 0.5f;
            return slope * k * k / (2.0f * safeKnee);
        }
        return slope * std::max (0.0f, over);
    }

    /** Reads the latest lock-free block telemetry from a dsp::EffectType::compressor instance. */
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;

    /** Copies up to `maxBins` (typically kHistoryWindowBins) oldest-to-newest 5 ms bins
        from the compressor's lock-free ring buffer. Returns the number of bins written. */
    [[nodiscard]] int readHistory (const Effect&, HistoryBin* dest, int maxBins) noexcept;
}
