#include <ms/dsp/Interpolation.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace ms::dsp;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double pi = 3.14159265358979323846;

    /** Largest error reading a sine of `cyclesPerSample` at many fractional positions. */
    double worstError (Resampling quality, double cyclesPerSample)
    {
        prepareResampling();
        std::vector<float> wave (4096);
        for (size_t i = 0; i < wave.size(); ++i)
            wave[i] = static_cast<float> (std::sin (2.0 * pi * cyclesPerSample * static_cast<double> (i)));
        double worst = 0.0;
        for (double pos = 100.0; pos < 4000.0; pos += 0.37)
        {
            const auto expected = std::sin (2.0 * pi * cyclesPerSample * pos);
            worst = std::max (worst, std::abs (readAt (wave.data(), static_cast<int> (wave.size()), pos, false, quality) - expected));
        }
        return worst;
    }
}

TEST_CASE ("Every quality returns the samples themselves at whole positions", "[dsp][resampling]")
{
    const std::vector<float> data { 0.1f, -0.4f, 0.9f, 0.3f, -0.7f, 0.2f, 0.5f, -0.1f };
    for (const auto q : { Resampling::linear, Resampling::cubic, Resampling::sinc })
        for (int i = 0; i < static_cast<int> (data.size()); ++i)
            CHECK_THAT (readAt (data.data(), static_cast<int> (data.size()), i, false, q), WithinAbs (data[static_cast<size_t> (i)], 1.0e-6));
}

TEST_CASE ("Higher qualities follow a high sine more closely", "[dsp][resampling]")
{
    // 10 kHz at 44.1 kHz: where linear reading audibly dulls and distorts the top end.
    const auto cycles = 10000.0 / 44100.0;
    const auto linear = worstError (Resampling::linear, cycles);
    const auto cubic = worstError (Resampling::cubic, cycles);
    const auto sinc = worstError (Resampling::sinc, cycles);
    CHECK (cubic < linear);
    CHECK (sinc < cubic);
    CHECK (sinc < 0.02);   // within -34 dB of the true wave at 10 kHz
}

TEST_CASE ("Sinc reading keeps a steady level for a low tone", "[dsp][resampling]")
{
    CHECK (worstError (Resampling::sinc, 440.0 / 48000.0) < 0.005);
    CHECK (worstError (Resampling::cubic, 440.0 / 48000.0) < 0.005);
}

TEST_CASE ("Reading past the ends gives silence, or wraps for a loop", "[dsp][resampling]")
{
    const std::vector<float> data { 1.0f, 1.0f, 1.0f, 1.0f };
    for (const auto q : { Resampling::linear, Resampling::cubic, Resampling::sinc })
    {
        CHECK_THAT (readAt (data.data(), 4, 20.0, false, q), WithinAbs (0.0, 1.0e-6));
        CHECK_THAT (readAt (data.data(), 4, -9.0, false, q), WithinAbs (0.0, 1.0e-6));
        CHECK_THAT (readAt (data.data(), 4, 3.5, true, q), WithinAbs (1.0, 1.0e-3));   // last into first
    }
}

TEST_CASE ("Resampling names and indices round-trip", "[dsp][resampling]")
{
    CHECK (resamplingFromIndex (0) == Resampling::linear);
    CHECK (resamplingFromIndex (1) == Resampling::cubic);
    CHECK (resamplingFromIndex (2) == Resampling::sinc);
    CHECK (resamplingFromIndex (99) == Resampling::cubic);
    CHECK (std::string (resamplingName (Resampling::sinc)).find ("Sinc") == 0);
}

TEST_CASE ("Steep sinc downsampling attenuates tones above the target Nyquist", "[dsp][resampling]")
{
    // A 30 kHz tone sampled at 96 kHz, downsampled to 44.1 kHz (above 22.05 kHz Nyquist).
    constexpr double srcRate = 96000.0, dstRate = 44100.0;
    const auto ratio = srcRate / dstRate;
    std::vector<float> wave (2048);
    for (size_t i = 0; i < wave.size(); ++i)
        wave[i] = static_cast<float> (std::sin (2.0 * pi * 30000.0 * static_cast<double> (i) / srcRate));
    float peak = 0.0f;
    for (int out = 100; out < 700; ++out)
        peak = std::max (peak, std::abs (readAt (wave.data(), static_cast<int> (wave.size()), out * ratio, false, Resampling::sinc, ratio)));
    CHECK (peak < 0.05f);   // > 26 dB stopband rejection on a 16-tap window
}
