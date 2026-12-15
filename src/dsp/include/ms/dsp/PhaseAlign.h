#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace ms::dsp
{
    /** Bounded positive cross-correlation lag search shared with MrAmp IR alignment (P3-E03).
        Returns the lag in [-maxLag, +maxLag] that maximizes unnormalized positive correlation
        between `a` and `b` (0 when no positive correlation exists). Preserves existing MrAmp behavior. */
    [[nodiscard]] int findPositiveCorrelationLag (const std::vector<float>& aL, const std::vector<float>& aR,
                                                  const std::vector<float>& bL, const std::vector<float>& bR,
                                                  int maxLag = 512) noexcept;

    /** Diagnostic outcome of two-microphone phase & time alignment analysis (P3-E03). */
    enum class PhaseAlignStatus
    {
        confident,       ///< strong single correlation peak — safe to suggest shift & polarity
        silent,          ///< reference or target window is silent
        unrelated,       ///< peak normalized correlation is too weak (unrelated sources)
        ambiguousPeaks,  ///< competing correlation peaks at different lags (periodic/uncertain material)
    };

    [[nodiscard]] const char* phaseAlignStatusText (PhaseAlignStatus) noexcept;

    /** Result of signed-lag normalized cross-correlation between Reference mic A (fixed) and Target mic B.

        Sign convention:
        - `suggestedShiftSamples > 0` means Target B arrived LATE by that many samples, so
          advancing Target B earlier by `suggestedShiftSamples` aligns it to Reference A.
          (Example: B arrives 48 samples late at 48 kHz -> `suggestedShiftSamples == +48`, `+1.0 ms`.)
        - `suggestedShiftSamples < 0` means Target B arrived EARLY, so delaying Target B later
          by `|suggestedShiftSamples|` aligns it to Reference A.
        - `invertPolarity == true` means flipping Target B polarity (180 deg) maximizes correlation.
        - When `confident == false`, `suggestedShiftSamples` is 0 and `invertPolarity` is false
          so uncertain material never receives an automatic change. */
    struct PhaseAlignResult
    {
        PhaseAlignStatus status = PhaseAlignStatus::silent;
        bool confident = false;
        int suggestedShiftSamples = 0;
        double suggestedShiftMs = 0.0;
        bool invertPolarity = false;
        double confidence = 0.0;          ///< 0.0 .. 1.0
        double correlationBefore = 0.0;   ///< signed normalized correlation at lag 0 (before invert)
        double correlationAfter = 0.0;    ///< signed normalized correlation after shift + polarity
        double secondPeakAbs = 0.0;       ///< strongest competing peak outside main lobe
        std::string explanation;
    };

    /** Analyzes immutable mono snapshots of Reference mic A and Target mic B over a representative window.
        Evaluates normalized signed-lag correlation, retains polarity, compares competing peaks, and
        rejects silence, unrelated sources, and ambiguous periodic peaks. Pure C++20, off audio thread. */
    [[nodiscard]] PhaseAlignResult analyzePhaseAlign (const std::vector<float>& referenceMono,
                                                      const std::vector<float>& targetMono,
                                                      double sampleRate,
                                                      double maxLagMs = 20.0);
}
