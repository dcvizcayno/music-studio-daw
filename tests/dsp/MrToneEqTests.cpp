#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrToneEq.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <string>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;

namespace
{
    constexpr double sr = 48000.0;
    constexpr double pi = std::numbers::pi;

    std::unique_ptr<Effect> make (const std::vector<std::pair<int, float>>& params = {}, double rate = sr)
    {
        auto fx = createEffect (EffectType::mrToneEq);
        const auto& specs = paramSpecs (EffectType::mrToneEq);
        for (size_t i = 0; i < specs.size(); ++i)
            fx->setParam (static_cast<int> (i), specs[i].defaultValue);
        for (const auto& [index, value] : params)
            fx->setParam (index, value);
        fx->prepare (rate, 512);
        return fx;
    }

    struct ToneMetrics
    {
        double fundamentalDb = -120.0;
        double thdPercent = 0.0;
    };

    /** Runs a pure sine through the effect and measures the fundamental magnitude and THD (2nd-5th harmonics)
        on the settled second half of the buffer via coherent DFT bins. */
    ToneMetrics measureSine (Effect& fx, float amplitude, double freqHz, double rate = sr)
    {
        const int total = static_cast<int> (rate * 0.6);
        std::vector<float> l (static_cast<size_t> (total)), r (static_cast<size_t> (total));
        for (int i = 0; i < total; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)]
                = amplitude * static_cast<float> (std::sin (2.0 * pi * freqHz * i / rate));
        for (int i = 0; i < total; i += 256)
            fx.process (l.data() + i, r.data() + i, std::min (256, total - i), nullptr, nullptr, 120.0);

        // Analyze an integer number of cycles in the settled second half to eliminate spectral leakage.
        const int start = total / 2;
        const int cycles = std::max (8, static_cast<int> (std::floor ((total - start) * freqHz / rate)));
        const int win = std::min (total - start, static_cast<int> (std::lround (cycles * rate / freqHz)));

        auto harmonicMag = [&] (int h)
        {
            const double f = freqHz * h;
            if (f >= rate * 0.48)
                return 0.0;
            double c = 0.0, s = 0.0;
            for (int k = 0; k < win; ++k)
            {
                const double ph = 2.0 * pi * f * (start + k) / rate;
                const double sample = l[static_cast<size_t> (start + k)];
                c += sample * std::cos (ph);
                s += sample * std::sin (ph);
            }
            return 2.0 * std::hypot (c, s) / static_cast<double> (win);
        };

        const double f1 = harmonicMag (1);
        double h2Sum = 0.0;
        for (int h = 2; h <= 5; ++h)
        {
            const double m = harmonicMag (h);
            h2Sum += m * m;
        }
        ToneMetrics out;
        out.fundamentalDb = 20.0 * std::log10 (std::max (f1, 1.0e-12));
        out.thdPercent = f1 > 1.0e-9 ? 100.0 * std::sqrt (h2Sum) / f1 : 0.0;
        return out;
    }
}

TEST_CASE ("MrTone EQ is registered with stable id, parameters, and presets", "[dsp][mrToneEq]")
{
    CHECK (effectTypeFromString ("mrToneEq") == EffectType::mrToneEq);
    CHECK (std::string (toString (EffectType::mrToneEq)) == "mrToneEq");
    CHECK (std::string (displayName (EffectType::mrToneEq)) == "Mr Tone EQ");
    CHECK_FALSE (supportsSidechain (EffectType::mrToneEq));
    CHECK (std::count (allEffectTypes.begin(), allEffectTypes.end(), EffectType::mrToneEq) == 1);

    const auto& specs = paramSpecs (EffectType::mrToneEq);
    REQUIRE (specs.size() == 6);
    CHECK (paramIndex (EffectType::mrToneEq, "lowGain") == mrToneEq::lowGainIndex);
    CHECK (paramIndex (EffectType::mrToneEq, "lowFreq") == mrToneEq::lowFreqIndex);
    CHECK (paramIndex (EffectType::mrToneEq, "highFreq") == mrToneEq::highFreqIndex);
    CHECK (paramIndex (EffectType::mrToneEq, "highGain") == mrToneEq::highGainIndex);
    CHECK (paramIndex (EffectType::mrToneEq, "input") == mrToneEq::inputIndex);
    CHECK (paramIndex (EffectType::mrToneEq, "output") == mrToneEq::outputIndex);

    std::set<std::string> ids;
    for (const auto& s : specs)
    {
        ids.insert (s.id);
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }
    CHECK (ids.size() == specs.size());

    const auto& presets = builtInPresets (EffectType::mrToneEq);
    REQUIRE (presets.size() >= 5);
    for (const auto& p : presets)
        CHECK (findBuiltInPreset (p.id) != nullptr);
}

TEST_CASE ("MrTone EQ is flat at 0 dB and reports exact 4x oversampling latency", "[dsp][mrToneEq]")
{
    auto fx = make();
    CHECK (fx->latencySamples() == 16);

    // Impulse peak lands at exact latencySamples().
    std::vector<float> l (128, 0.0f), r (128, 0.0f);
    l[0] = r[0] = 0.25f;
    fx->process (l.data(), r.data(), 128, nullptr, nullptr, 120.0);
    const auto peakIdx = static_cast<int> (std::distance (l.begin(), std::max_element (l.begin(), l.end())));
    CHECK (peakIdx == fx->latencySamples());

    // Flat response at nominal low level (-30 dBFS) across 60 Hz - 15 kHz.
    const float amp = std::pow (10.0f, -30.0f / 20.0f);
    for (double f : { 60.0, 200.0, 1000.0, 5000.0, 12000.0, 15000.0 })
    {
        auto flat = make();
        const auto m = measureSine (*flat, amp, f);
        CHECK (m.fundamentalDb == Approx (-30.0).margin (0.35));
        CHECK (m.thdPercent < 0.15);
    }
}

TEST_CASE ("MrTone EQ Baxandall shelves hit +/-16 dB with symmetric midpoint curves and uncramped highs", "[dsp][mrToneEq]")
{
    const float amp = std::pow (10.0f, -36.0f / 20.0f);
    const double inDb = -36.0;

    SECTION ("Low shelf boost and cut at 100 Hz are smooth, accurate, and symmetric")
    {
        auto boost = make ({ { mrToneEq::lowFreqIndex, 100.0f }, { mrToneEq::lowGainIndex, 16.0f } });
        auto cut = make ({ { mrToneEq::lowFreqIndex, 100.0f }, { mrToneEq::lowGainIndex, -16.0f } });

        // At 100 Hz midpoint, 1st-order Baxandall shelf sits at exactly half the gain (+/-8 dB).
        const double bMid = measureSine (*boost, amp, 100.0).fundamentalDb - inDb;
        const double cMid = measureSine (*cut, amp, 100.0).fundamentalDb - inDb;
        CHECK (bMid == Approx (8.0).margin (0.45));
        CHECK (cMid == Approx (-8.0).margin (0.45));
        CHECK (bMid + cMid == Approx (0.0).margin (0.35));

        // Well below corner (25 Hz) approaches full +/-16 dB; well above (4 kHz) returns near 0 dB.
        boost->reset();
        cut->reset();
        const double bLow = measureSine (*boost, amp, 25.0).fundamentalDb - inDb;
        const double cLow = measureSine (*cut, amp, 25.0).fundamentalDb - inDb;
        CHECK (bLow > 12.0);
        CHECK (cLow < -12.0);

        boost->reset();
        const double bHigh = measureSine (*boost, amp, 4000.0).fundamentalDb - inDb;
        CHECK (bHigh == Approx (0.0).margin (0.35));
    }

    SECTION ("High shelf at 10 kHz stays uncramped at 44.1 kHz thanks to 4x oversampling")
    {
        auto boost = make ({ { mrToneEq::highFreqIndex, 10000.0f }, { mrToneEq::highGainIndex, 16.0f } }, 44100.0);
        auto cut = make ({ { mrToneEq::highFreqIndex, 10000.0f }, { mrToneEq::highGainIndex, -16.0f } }, 44100.0);

        const double expectedMid = mrToneEq::shelfMagnitudeDb (10000.0, 100.0, 0.0, 10000.0, 16.0);
        CHECK (expectedMid == Approx (8.0).margin (0.01));

        const double bMid = measureSine (*boost, amp, 10000.0, 44100.0).fundamentalDb - inDb;
        const double cMid = measureSine (*cut, amp, 10000.0, 44100.0).fundamentalDb - inDb;
        CHECK (bMid == Approx (8.0).margin (0.6));
        CHECK (cMid == Approx (-8.0).margin (0.6));
        CHECK (bMid + cMid == Approx (0.0).margin (0.4));
    }
}

TEST_CASE ("MrTone EQ IN is gain-compensated transformer drive and OUT is fully clean", "[dsp][mrToneEq]")
{
    const float amp = std::pow (10.0f, -18.0f / 20.0f);   // nominal -18 dBFS

    auto at0 = make ({ { mrToneEq::inputIndex, 0.0f } });
    auto at12 = make ({ { mrToneEq::inputIndex, 12.0f } });
    auto at18 = make ({ { mrToneEq::inputIndex, 18.0f } });

    const auto m0 = measureSine (*at0, amp, 200.0);
    const auto m12 = measureSine (*at12, amp, 200.0);
    const auto m18 = measureSine (*at18, amp, 200.0);

    // Gain-compensated: fundamental level stays close to -18 dBFS even as drive increases +18 dB
    // (only gentle transformer peak compression at high drive).
    CHECK (m0.fundamentalDb == Approx (-18.0).margin (0.3));
    CHECK (m12.fundamentalDb == Approx (-18.0).margin (1.0));
    CHECK (m18.fundamentalDb > -21.5);
    CHECK (m18.fundamentalDb < -17.5);

    // Output transformer distortion increases monotonically with IN drive.
    CHECK (m12.thdPercent > m0.thdPercent * 3.0);
    CHECK (m18.thdPercent > m12.thdPercent * 1.5);

    // OUT is fully clean: +12 dB OUT raises level by +12 dB without adding harmonic distortion.
    auto outClean0 = make ({ { mrToneEq::inputIndex, 0.0f }, { mrToneEq::outputIndex, 0.0f } });
    auto outClean12 = make ({ { mrToneEq::inputIndex, 0.0f }, { mrToneEq::outputIndex, 12.0f } });
    const auto c0 = measureSine (*outClean0, amp * 0.25f, 1000.0);
    const auto c12 = measureSine (*outClean12, amp * 0.25f, 1000.0);
    CHECK (c12.fundamentalDb - c0.fundamentalDb == Approx (12.0).margin (0.05));
    CHECK (c12.thdPercent == Approx (c0.thdPercent).margin (0.02));
}

TEST_CASE ("MrTone EQ stays finite and speaker-safe under extreme drive and NaN input", "[dsp][mrToneEq]")
{
    auto fx = make ({
        { mrToneEq::lowGainIndex, 16.0f },
        { mrToneEq::lowFreqIndex, 400.0f },
        { mrToneEq::highFreqIndex, 3000.0f },
        { mrToneEq::highGainIndex, 16.0f },
        { mrToneEq::inputIndex, 18.0f },
        { mrToneEq::outputIndex, 0.0f } });

    std::vector<float> l (1024), r (1024);
    for (int i = 0; i < 1024; ++i)
        l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (std::sin (2.0 * pi * 120.0 * i / sr));
    l[100] = std::numeric_limits<float>::quiet_NaN();
    r[100] = std::numeric_limits<float>::infinity();

    fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);
    float peak = 0.0f;
    for (int i = 0; i < 1024; ++i)
    {
        REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
        REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
        peak = std::max ({ peak, std::fabs (l[static_cast<size_t> (i)]), std::fabs (r[static_cast<size_t> (i)]) });
    }
    CHECK (peak < 4.0f);   // bounded well below speaker-safety ceiling
}

TEST_CASE ("MrTone EQ read-only analysis tap is lock-free, latency-aligned, and bit-transparent", "[dsp][mrToneEq]")
{
    auto fxTap = make ({ { mrToneEq::lowGainIndex, 4.5f }, { mrToneEq::highGainIndex, -3.5f }, { mrToneEq::inputIndex, 6.0f } });
    auto fxRef = make ({ { mrToneEq::lowGainIndex, 4.5f }, { mrToneEq::highGainIndex, -3.5f }, { mrToneEq::inputIndex, 6.0f } });

    CHECK_FALSE (mrToneEq::isAnalysisActive (*fxTap));
    mrToneEq::addAnalysisSubscriber (*fxTap);
    CHECK (mrToneEq::isAnalysisActive (*fxTap));

    constexpr int total = mrToneEq::analysisFftSize + 1024;
    std::vector<float> l1 (static_cast<size_t> (total)), r1 (static_cast<size_t> (total));
    std::vector<float> l2 (static_cast<size_t> (total)), r2 (static_cast<size_t> (total));
    for (int i = 0; i < total; ++i)
    {
        l1[static_cast<size_t> (i)] = l2[static_cast<size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * pi * 220.0 * i / sr));
        r1[static_cast<size_t> (i)] = r2[static_cast<size_t> (i)] = -0.15f * static_cast<float> (std::sin (2.0 * pi * 1800.0 * i / sr));
    }

    for (int pos = 0; pos < total; pos += 256)
    {
        const int n = std::min (256, total - pos);
        fxTap->process (l1.data() + pos, r1.data() + pos, n, nullptr, nullptr, 120.0);
        fxRef->process (l2.data() + pos, r2.data() + pos, n, nullptr, nullptr, 120.0);
    }

    // Enabling the analysis tap must not alter a single output bit.
    float maxDiff = 0.0f;
    for (int i = 0; i < total; ++i)
    {
        maxDiff = std::max (maxDiff, std::fabs (l1[static_cast<size_t> (i)] - l2[static_cast<size_t> (i)]));
        maxDiff = std::max (maxDiff, std::fabs (r1[static_cast<size_t> (i)] - r2[static_cast<size_t> (i)]));
    }
    CHECK (maxDiff == 0.0f);

    // Snapshot returns latency-aligned pre/post windows and independent L/R peaks.
    auto snap = std::make_unique<mrToneEq::AnalysisSnapshot>();
    REQUIRE (mrToneEq::readAnalysisSnapshot (*fxTap, *snap, 0, true));
    CHECK (snap->validFrames == mrToneEq::analysisFftSize);
    CHECK (snap->sampleRate == Approx (sr));
    CHECK (snap->peakL > 0.05f);
    CHECK (snap->peakR > 0.05f);
    CHECK (snap->peakL != Approx (snap->peakR).margin (0.01f));

    // Re-reading with the same writePosition reports no new audio.
    CHECK_FALSE (mrToneEq::readAnalysisSnapshot (*fxTap, *snap, snap->writePosition, true));

    // Unsubscribing cleanly disables tap writes.
    mrToneEq::removeAnalysisSubscriber (*fxTap);
    CHECK_FALSE (mrToneEq::isAnalysisActive (*fxTap));
    const auto wpBefore = snap->writePosition;
    fxTap->process (l1.data(), r1.data(), 256, nullptr, nullptr, 120.0);
    CHECK_FALSE (mrToneEq::readAnalysisSnapshot (*fxTap, *snap, wpBefore, true));
}
