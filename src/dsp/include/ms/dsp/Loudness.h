#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace ms::dsp
{
    struct LoudnessReading
    {
        static constexpr float silence = -70.0f;

        float momentary = silence;    ///< LUFS, 400 ms window
        float shortTerm = silence;    ///< LUFS, 3 s window
        float integrated = silence;   ///< LUFS, gated, since the last reset
        float truePeakDb = -120.0f;   ///< dBTP, highest since the last reset (4x oversampled estimate)
        float range = 0.0f;           ///< LU, loudness range (EBU Tech 3342) since the last reset; 0 until 3 s
        float maxMomentary = silence; ///< LUFS, highest full 400 ms window since the last reset
        float maxShortTerm = silence; ///< LUFS, highest full 3 s window since the last reset
    };

    /** Stereo loudness meter after ITU-R BS.1770-4 / EBU R 128: K-weighting, 400 ms momentary,
        3 s short-term, integrated with the -70 LUFS absolute and -10 LU relative gates
        (histogram of 0.1 LU bins, so memory is fixed), loudness range after EBU Tech 3342
        (short-term values every 100 ms, -70 LUFS absolute and -20 LU relative gates, 10th to 95th
        percentile, same histogram scheme), and a 4x oversampled true-peak estimate.

        Threading: prepare() and reset() while not processing (or request a reset with
        requestReset() from any thread). process() on the audio thread. reading() from any thread. */
    class LoudnessMeter
    {
    public:
        void prepare (double sampleRate);
        void requestReset() noexcept { resetRequested.store (true); }
        void process (const float* left, const float* right, int numSamples) noexcept;
        [[nodiscard]] LoudnessReading reading() const noexcept;

    private:
        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
            double z1 = 0, z2 = 0;
            double run (double x) noexcept
            {
                const auto y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        void resetState() noexcept;
        void finishStep() noexcept;
        void updateRange (double shortTermEnergy) noexcept;
        float truePeakOf (float sample, int channel) noexcept;

        static constexpr int stepsPerMomentary = 4;    // 4 x 100 ms
        static constexpr int stepsPerShortTerm = 30;   // 30 x 100 ms
        static constexpr int histogramBins = 800;      // -70 .. +10 LUFS in 0.1 LU

        double sampleRate = 48000.0;
        int stepLength = 4800;
        std::array<Biquad, 2> shelf {}, highPass {};

        int stepFill = 0;
        double stepEnergy = 0.0;
        std::array<double, stepsPerShortTerm> steps {};
        int stepIndex = 0, stepsSeen = 0;

        std::array<std::uint32_t, histogramBins> binCount {};
        std::array<double, histogramBins> binEnergy {};
        std::array<std::uint32_t, histogramBins> rangeCount {};
        std::array<double, histogramBins> rangeEnergy {};

        static constexpr int tpTaps = 12;
        std::array<std::array<float, tpTaps>, 2> tpHistory {};
        int tpPos = 0;
        std::vector<std::array<float, tpTaps>> tpPhases;
        float maxTruePeak = 0.0f;

        std::atomic<bool> resetRequested { false };
        std::atomic<float> momentaryOut { LoudnessReading::silence }, shortTermOut { LoudnessReading::silence },
                           integratedOut { LoudnessReading::silence }, truePeakOut { -120.0f },
                           rangeOut { 0.0f }, maxMomentaryOut { LoudnessReading::silence },
                           maxShortTermOut { LoudnessReading::silence };
    };
}
