#include <ms/dsp/PolyTimeStretch.h>
#include <ms/dsp/Spectrum.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>
#include <vector>

namespace
{
    using namespace ms::dsp;

    [[nodiscard]] double dominantFreqInBand (const std::vector<float>& x, double sr, int from, int count, double loHz, double hiHz)
    {
        int n = 2048;
        while (n * 2 <= count && n < 16384)
            n <<= 1;
        std::vector<float> buf (static_cast<size_t> (2 * n), 0.0f);
        for (int i = 0; i < n && from + i < static_cast<int> (x.size()); ++i)
        {
            const float w = static_cast<float> (0.5 * (1.0 - std::cos (2.0 * std::numbers::pi * i / n)));
            buf[static_cast<size_t> (2 * i)] = x[static_cast<size_t> (from + i)] * w;
        }
        spectrum::fft (buf, n);
        const int kLo = std::max (1, static_cast<int> (std::floor (loHz * n / sr)));
        const int kHi = std::min (n / 2 - 1, static_cast<int> (std::ceil (hiHz * n / sr)));
        int bestK = kLo;
        double bestMag = -1.0;
        for (int k = kLo; k <= kHi; ++k)
        {
            const double m = std::hypot (buf[static_cast<size_t> (2 * k)], buf[static_cast<size_t> (2 * k + 1)]);
            if (m > bestMag)
            {
                bestMag = m;
                bestK = k;
            }
        }
        return static_cast<double> (bestK) * sr / static_cast<double> (n);
    }

    [[nodiscard]] double stereoCorrelation (const std::vector<float>& l, const std::vector<float>& r, int from, int to)
    {
        double num = 0.0, eL = 0.0, eR = 0.0;
        for (int i = from; i < to; ++i)
        {
            const double a = l[static_cast<size_t> (i)];
            const double b = r[static_cast<size_t> (i)];
            num += a * b;
            eL += a * a;
            eR += b * b;
        }
        return (eL > 1.0e-12 && eR > 1.0e-12) ? num / std::sqrt (eL * eR) : 0.0;
    }
}

TEST_CASE ("P2-4: PolyTimeStretch preserves polyphonic chord pitches and stereo coherence", "[dsp][stretch][p2-4]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const int n = static_cast<int> (sr * 0.75);
        std::vector<float> left (static_cast<size_t> (n));
        std::vector<float> right (static_cast<size_t> (n));
        // C major triad (C4 = 261.63 Hz, E4 = 329.63 Hz, G4 = 392.00 Hz) with identical L/R phase.
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float s = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 261.63 * t)
                                                        + std::sin (2.0 * std::numbers::pi * 329.63 * t)
                                                        + std::sin (2.0 * std::numbers::pi * 392.00 * t));
            left[static_cast<size_t> (i)] = s;
            right[static_cast<size_t> (i)] = s * 0.8f;
        }

        for (const double factor : { 0.75, 1.0, 1.35 })
        {
            polyStretch::Options opts;
            opts.sampleRate = sr;
            opts.factor = factor;
            const auto out = polyStretch::stretch ({ left.data(), right.data() }, n, opts);
            REQUIRE (out.size() == 2);
            const int expectedLen = static_cast<int> (std::llround (n * factor));
            REQUIRE (static_cast<int> (out[0].size()) == expectedLen);

            const int margin = std::min (expectedLen / 6, static_cast<int> (sr * 0.1));
            const int span = expectedLen - 2 * margin;
            CHECK (dominantFreqInBand (out[0], sr, margin, span, 220.0, 295.0) == Catch::Approx (261.63).margin (15.0));
            CHECK (dominantFreqInBand (out[0], sr, margin, span, 300.0, 360.0) == Catch::Approx (329.63).margin (15.0));
            CHECK (dominantFreqInBand (out[0], sr, margin, span, 365.0, 430.0) == Catch::Approx (392.00).margin (15.0));
            CHECK (stereoCorrelation (out[0], out[1], margin, expectedLen - margin) > 0.95);
        }
    }
}

TEST_CASE ("P2-4: PolyTimeStretch preserves percussive transient peaks and beat spacing", "[dsp][stretch][p2-4]")
{
    const double sr = 48000.0;
    const int n = static_cast<int> (sr * 2.0);
    std::vector<float> clicks (static_cast<size_t> (n), 0.0f);
    for (int beat = 0; beat < 4; ++beat)
    {
        const int start = static_cast<int> (beat * 0.5 * sr);
        for (int i = 0; i < 400 && start + i < n; ++i)
            clicks[static_cast<size_t> (start + i)] = 0.85f * std::exp (-static_cast<float> (i) / 80.0f);
    }

    polyStretch::Options opts;
    opts.sampleRate = sr;
    opts.factor = 1.2;
    const auto out = polyStretch::stretch ({ clicks.data() }, n, opts);
    REQUIRE (out.size() == 1);
    REQUIRE (static_cast<int> (out[0].size()) == static_cast<int> (std::llround (n * 1.2)));

    std::vector<double> onsets;
    float maxPeak = 0.0f;
    for (size_t i = 0; i < out[0].size(); ++i)
    {
        const float a = std::abs (out[0][i]);
        maxPeak = std::max (maxPeak, a);
        if (a > 0.45f && (onsets.empty() || static_cast<double> (i) / sr - onsets.back() > 0.25))
            onsets.push_back (static_cast<double> (i) / sr);
    }
    CHECK (maxPeak > 0.6f);
    REQUIRE (onsets.size() == 4);
    for (size_t k = 1; k < onsets.size(); ++k)
        CHECK (onsets[k] - onsets[k - 1] == Catch::Approx (0.6).margin (0.025));
}

TEST_CASE ("P2-4: PolyTimeStretch honours cooperative cancellation", "[dsp][stretch][p2-4]")
{
    std::vector<float> audio (48000, 0.25f);
    std::atomic<bool> cancel { true };
    polyStretch::Options opts;
    opts.sampleRate = 48000.0;
    opts.factor = 1.3;
    const auto out = polyStretch::stretch ({ audio.data() }, static_cast<int> (audio.size()), opts, &cancel);
    CHECK (out.empty());
}
