#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

/** Mr Utility (ADR-0136, v5.1): zero-latency gain-staging, Stereoize, four-band complementary
    side-width shaping, global stereo width, balance, independent L/R polarity, mono fold,
    channel swap, live phase correlation, sample peaks, and lock-free analyzer telemetry.
    - 0-sample latency; bit-transparent passthrough at neutral defaults.
    - Exact legacy processing path whenever all 15 extension parameters are at settled neutral.
    - Audio thread performs zero allocations, zero locks, and zero FFT work; analyzer snapshots
      and correlation telemetry are published via lock-free ring and relaxed/release atomics. */
namespace ms::dsp::mrUtility
{
    // Original 7 parameters (ADR-0136) - indices and IDs are permanent and never shift.
    inline constexpr int gainDbIndex     = 0;   ///< Trim: -36.0 .. +36.0 dB (default 0.0 dB)
    inline constexpr int widthIndex      = 1;   ///< Stereo width: 0.0 (mono) .. 2.0 (200% wide), default 1.0 (100%)
    inline constexpr int balanceIndex    = 2;   ///< Stereo balance: -1.0 (L) .. +1.0 (R), default 0.0 (Center)
    inline constexpr int invertLIndex    = 3;   ///< Invert left polarity: 0 / 1
    inline constexpr int invertRIndex    = 4;   ///< Invert right polarity: 0 / 1
    inline constexpr int monoIndex       = 5;   ///< Mono collapse: 0 / 1
    inline constexpr int swapLRIndex     = 6;   ///< Swap L/R channels: 0 / 1

    // v5.1 appended extensions (indices 7..21) - all default to neutral for legacy sessions & presets.
    inline constexpr int stereoizeIndex  = 7;   ///< Enable synthetic side signal: 0 / 1 (default 0)
    inline constexpr int amountIndex     = 8;   ///< Stereoize amount: 0.0 .. 1.0 (default 0.30)
    inline constexpr int delayMsIndex    = 9;   ///< Stereoize delay: 1.0 .. 30.0 ms (default 12.0 ms)
    inline constexpr int bandModeIndex   = 10;  ///< Enable four-band side multipliers: 0 / 1 (default 1, all unity)
    inline constexpr int band1WidthIndex = 11;  ///< Bass width: 0.0 .. 2.0 (default 1.0)
    inline constexpr int band2WidthIndex = 12;  ///< Low mid width: 0.0 .. 2.0 (default 1.0)
    inline constexpr int band3WidthIndex = 13;  ///< High mid width: 0.0 .. 2.0 (default 1.0)
    inline constexpr int band4WidthIndex = 14;  ///< Air width: 0.0 .. 2.0 (default 1.0)
    inline constexpr int band1OnIndex    = 15;  ///< Bass enabled: 0 / 1 (default 1)
    inline constexpr int band2OnIndex    = 16;  ///< Low mid enabled: 0 / 1 (default 1)
    inline constexpr int band3OnIndex    = 17;  ///< High mid enabled: 0 / 1 (default 1)
    inline constexpr int band4OnIndex    = 18;  ///< Air enabled: 0 / 1 (default 1)
    inline constexpr int split1Index     = 19;  ///< Low split: 60 .. 200 Hz (default 120 Hz)
    inline constexpr int split2Index     = 20;  ///< Mid split: 400 .. 1200 Hz (default 650 Hz)
    inline constexpr int split3Index     = 21;  ///< High split: 2500 .. 7000 Hz (default 3600 Hz)

    inline constexpr int paramCount      = 22;
    inline constexpr int analyzerFftSize = 4096;

    /** Bounded post-output stereo snapshot copied off the audio thread for vectorscope,
        4096-point Hann FFT spectrum, correlation, and sample-peak metering. */
    struct AnalyzerSnapshot
    {
        std::array<float, static_cast<size_t> (analyzerFftSize)> left {};
        std::array<float, static_cast<size_t> (analyzerFftSize)> right {};
        double sampleRate = 48000.0;
        float correlation = 0.0f;
        float peakL = 0.0f;
        float peakR = 0.0f;
        bool hasSignal = false;
        int validSamples = 0;
        std::uint64_t sampleCounter = 0;
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();

    /** Post-processed stereo phase correlation in [-1.0, +1.0] (0.0 when silent or not a Mr Utility). */
    [[nodiscard]] float correlation (const Effect&) noexcept;

    /** True when post-processed RMS exceeds the -60 dBFS silence floor. */
    [[nodiscard]] bool hasSignal (const Effect&) noexcept;

    /** Post-balance sample peak over the recent ~150 ms metering window (linear amplitude). */
    [[nodiscard]] float peakLeft (const Effect&) noexcept;
    [[nodiscard]] float peakRight (const Effect&) noexcept;

    /** Copies a tear-free lock-free post-output snapshot for UI analysis. Returns false if unavailable. */
    [[nodiscard]] bool readAnalyzerSnapshot (const Effect&, AnalyzerSnapshot& out) noexcept;
}
