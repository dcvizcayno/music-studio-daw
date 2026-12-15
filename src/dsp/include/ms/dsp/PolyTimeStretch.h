#pragma once

#include <atomic>
#include <vector>

namespace ms::dsp::polyStretch
{
    struct Options
    {
        double sampleRate = 48000.0;
        double factor = 1.0;              ///< output length / input length (clamped to [0.25, 4.0])
        bool preserveTransients = true;   ///< onset phase-reset to keep percussive attacks sharp
        bool stereoPhaseLock = true;      ///< lock multi-channel phase propagation to dominant channel
    };

    /** Phase-locked polyphonic time-stretcher (Laroche & Dolson identity phase locking) with
        transient onset phase-reset and stereo phase coherence (P2-4, ADR-0178).

        Pure C++20, off-audio-thread only. Supports cooperative cancellation via `cancel`
        (returns an empty outer vector when cancelled). */
    [[nodiscard]] std::vector<std::vector<float>> stretch (
        const std::vector<const float*>& channels,
        int numSamples,
        const Options& options,
        const std::atomic<bool>* cancel = nullptr);
}
