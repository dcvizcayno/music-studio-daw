#pragma once

#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

namespace ms::dsp
{
    /** Outcome status for each analyzed Lead-to-Double vocal anchor (P3-D01). */
    enum class VocalAlignAnchorStatus
    {
        matched,        ///< confident phrase/consonant match applied to time map
        missingWord,    ///< word present in Lead but absent in Double - left unforced for manual review
        uncertain,      ///< weak or ambiguous correlation - left unforced for manual review
        manual,         ///< user-supplied anchor override
    };

    [[nodiscard]] const char* vocalAlignStatusText (VocalAlignAnchorStatus) noexcept;

    /** One matched, unforced, or manual timing anchor between Lead (reference) and Double (target). */
    struct VocalAlignAnchor
    {
        double leadTimeSec = 0.0;       ///< target timeline position (matches Lead)
        double doubleTimeSec = 0.0;     ///< source position in the Double recording
        double timingErrorMs = 0.0;     ///< (doubleTimeSec - leadTimeSec) * 1000 (+ = Double late, - = early)
        double confidence = 0.0;        ///< 0.0 .. 1.0
        VocalAlignAnchorStatus status = VocalAlignAnchorStatus::uncertain;
        bool isManual = false;
        std::string label;
    };

    /** Detected breath region in the Double recording protected from internal time-stretching (P3-D01). */
    struct ProtectedBreathSpan
    {
        double startSec = 0.0;
        double endSec = 0.0;
    };

    /** One knot on the bounded, strictly monotonic piecewise-linear time map (outputSec -> sourceDoubleSec). */
    struct VocalTimeMapPoint
    {
        double outputSec = 0.0;   ///< aligned timeline position
        double sourceSec = 0.0;   ///< position read from original Double recording
    };

    /** Complete analysis report for aligning one mono Double to one mono Lead over a selection (P3-D01). */
    struct VocalAlignAnalysis
    {
        double sampleRate = 48000.0;
        double durationSec = 0.0;
        std::vector<VocalAlignAnchor> anchors;
        std::vector<ProtectedBreathSpan> protectedBreaths;
        int matchedCount = 0;
        int missingWordCount = 0;
        int uncertainCount = 0;
        double medianAbsErrorMs = 0.0;
        std::string summary;
    };

    /** Configuration for Vocal Align analysis and bounded time-map generation (P3-D01). */
    struct VocalAlignOptions
    {
        double maxShiftMs = 180.0;      ///< maximum timing offset search radius per phrase/word
        double strength = 1.0;          ///< 0.0 (original Double) .. 1.0 (full alignment to Lead)
        bool protectBreaths = true;     ///< keep detected breaths at 1:1 local timing rate
        double minStretchRate = 0.65;   ///< lower bound on d(source)/d(output) slope
        double maxStretchRate = 1.50;   ///< upper bound on d(source)/d(output) slope
    };

    /** Analyzes immutable mono Lead and mono Double snapshots over a shared selection off the audio thread.
        Matches phrase starts and consonants, flags missing words and uncertain regions without forcing them,
        and detects breath spans in the Double for natural preservation. */
    [[nodiscard]] VocalAlignAnalysis analyzeVocalAlign (const std::vector<float>& leadMono,
                                                        const std::vector<float>& doubleMono,
                                                        double sampleRate,
                                                        const VocalAlignOptions& options = {});

    /** Builds a strictly monotonic, stretch-rate-bounded piecewise-linear time map from analyzed anchors
        plus optional manual anchors and protected breath spans. Guarantees anchors never cross and
        missing/uncertain anchors are never forced. */
    [[nodiscard]] std::vector<VocalTimeMapPoint> buildMonotonicTimeMap (
        double durationSec,
        const std::vector<VocalAlignAnchor>& anchors,
        const std::vector<ProtectedBreathSpan>& protectedBreaths,
        const VocalAlignOptions& options = {});

    /** Evaluates `sourceSec` and local rate `d(source)/d(output)` at `outputSec` along a monotonic time map. */
    [[nodiscard]] double evaluateTimeMap (const std::vector<VocalTimeMapPoint>& timeMap,
                                          double outputSec,
                                          double& localSlopeOut) noexcept;

    /** Renders a pitch-preserving time-aligned copy of a Double recording using symmetric dual-grain PSOLA
        driven by `timeMap`. Leaves the source buffer untouched, preserves pitch (1.0x ratio), keeps
        unmodified and protected-breath 1:1 spans natural, and supports cooperative cancellation. */
    [[nodiscard]] bool renderVocalAlign (const float* srcL, const float* srcR,
                                         int numSamples, double sampleRate,
                                         const std::vector<VocalTimeMapPoint>& timeMap,
                                         float* dstL, float* dstR,
                                         const std::atomic<bool>* cancelFlag = nullptr);
}
